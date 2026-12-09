#ifndef __ANDROID__

#include "OcrPack.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_map>

#include "Config/BackendTensorCheck.h"
#include "Config/OnnxSessions.h"
#include "Config/OpenVinoPlugin.h"
#include "Config/WebGpuDevice.h"
#include "MaaUtils/NoWarningCV.hpp"
MAA_SUPPRESS_CV_WARNINGS_BEGIN
#include "fastdeploy/vision/ocr/ppocr/dbdetector.h"
#include "fastdeploy/vision/ocr/ppocr/ppocr_v6.h"
#include "fastdeploy/vision/ocr/ppocr/recognizer.h"
MAA_SUPPRESS_CV_WARNINGS_END

#include "Utils/Demangle.hpp"
#include "Utils/Logger.hpp"
#include "Utils/Platform.hpp"
#include "Utils/StringMisc.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <ranges>
#include <set>
#include <span>
#include <string>

#include "db_postprocess.h"

namespace asst
{

namespace ocr_ov
{

struct DetBucketSize
{
    int width = 0;
    int height = 0;

    bool operator==(const DetBucketSize&) const = default;

    bool operator<(const DetBucketSize& rhs) const noexcept
    {
        return width != rhs.width ? width < rhs.width : height < rhs.height;
    }
};

struct DetInputScratch
{
    cv::Mat canvas;
    cv::Mat resized;
    cv::Mat float_image;
    cv::Mat normalised;
    std::vector<cv::Mat> channels { 3 };
    cv::Mat bitmap;
};

struct RecInputScratch
{
    cv::Mat resized;
    cv::Mat padded;
    cv::Mat float_image;
    std::vector<cv::Mat> channels { 3 };
};

constexpr DetBucketSize DefaultDetBucket { 960, 544 };
// Compact static buckets prevent upscaling small UI ROIs onto the 960x544
// canvas, which enlarges text boxes and triggers prefix misreads. Larger
// buckets come last; DefaultDetBucket is precompiled and serves as fallback.
constexpr std::array<DetBucketSize, 3> DetBuckets { {
    { 320, 192 },
    { 640, 384 },
    DefaultDetBucket,
} };
constexpr int RecHeight = 48;
// Recognition buckets are compiled lazily. Lines wider than the largest bucket
// are split into overlapping chunks instead of being clipped.
constexpr int RecWidthShort = 320;
constexpr int RecChunkWidth = 960;
constexpr int RecChunkOverlap = 32;
constexpr std::array<int, 3> RecWidthBuckets { 320, 640, 960 };

constexpr float DetBinThreshold = 0.2F;
constexpr float BoxThreshold = 0.45F;
constexpr float UnclipRatio = 1.4F;
constexpr int MaxCandidates = 3000;

std::vector<std::string> load_keys(const std::filesystem::path& path)
{
    std::vector<std::string> keys;
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return keys;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        keys.emplace_back(std::move(line));
    }
    return keys;
}

std::string
    ctc_decode(const float* logits, int steps, int classes, const std::vector<std::string>& keys, float& out_score)
{
    std::string text;
    float score_sum = 0.0F;
    int score_count = 0;
    int prev = -1;

    for (int step = 0; step < steps; ++step) {
        const float* row = logits + static_cast<std::size_t>(step) * static_cast<std::size_t>(classes);
        int best = 0;
        float best_value = row[0];
        float row_sum = row[0];
        for (int c = 1; c < classes; ++c) {
            row_sum += row[c];
            if (row[c] > best_value) {
                best_value = row[c];
                best = c;
            }
        }

        // Some exports emit probabilities (sum ~= 1) while others emit logits;
        // only the former can be averaged directly as a confidence score.
        float confidence = best_value;
        if (best_value > 1.0F || row_sum < 0.9F || row_sum > 1.1F) {
            double denominator = 0.0;
            for (int c = 0; c < classes; ++c) {
                denominator += std::exp(static_cast<double>(row[c] - best_value));
            }
            confidence = denominator > 0.0 ? static_cast<float>(1.0 / denominator) : 0.0F;
        }

        if (best != 0 && best != prev) {
            const int index = best - 1;
            if (index >= 0 && index < static_cast<int>(keys.size())) {
                text += keys[index];
                score_sum += confidence;
                ++score_count;
            }
            else if (index == static_cast<int>(keys.size())) {
                // PaddleOCR appends one extra space class after the keys table;
                // dropping it strips spaces from recognized sentences.
                text += ' ';
                score_sum += confidence;
                ++score_count;
            }
        }
        prev = best;
    }

    out_score = score_count > 0 ? score_sum / static_cast<float>(score_count) : 0.0F;
    return text;
}

// Byte offsets of every UTF-8 character boundary, plus the end offset. Used to
// drop chunk overlaps without splitting a multi-byte character.
std::vector<std::size_t> utf8_char_offsets(const std::string& text)
{
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < text.size();) {
        offsets.push_back(i);
        const auto byte = static_cast<unsigned char>(text[i]);
        std::size_t length = 1;
        if ((byte & 0xE0) == 0xC0) {
            length = 2;
        }
        else if ((byte & 0xF0) == 0xE0) {
            length = 3;
        }
        else if ((byte & 0xF8) == 0xF0) {
            length = 4;
        }
        i += std::min(length, text.size() - i);
    }
    offsets.push_back(text.size());
    return offsets;
}

DetBucketSize select_det_bucket(int cols, int rows) noexcept
{
    for (const auto& bucket : DetBuckets) {
        if (cols <= bucket.width && rows <= bucket.height) {
            return bucket;
        }
    }
    return DefaultDetBucket;
}

void fill_det_input(
    const cv::Mat& image,
    const DetBucketSize& bucket,
    DetInputScratch& scratch,
    std::vector<float>& dst,
    float& out_scale)
{
    // Clamp scale <= 1.0 to match FastDeploy DBDetectorPreprocessor and avoid
    // upscaling small ROIs, which inflates text boxes and hurts prefix accuracy.
    const float scale = std::min(
        {
            1.0F,
            static_cast<float>(bucket.width) / static_cast<float>(image.cols),
            static_cast<float>(bucket.height) / static_cast<float>(image.rows),
        });
    const int resized_w = std::max(1, static_cast<int>(static_cast<float>(image.cols) * scale));
    const int resized_h = std::max(1, static_cast<int>(static_cast<float>(image.rows) * scale));

    scratch.canvas.create(bucket.height, bucket.width, CV_8UC3);
    scratch.canvas.setTo(cv::Scalar(114, 114, 114));
    if (resized_w == image.cols && resized_h == image.rows) {
        image.copyTo(scratch.canvas(cv::Rect(0, 0, resized_w, resized_h)));
    }
    else {
        cv::resize(image, scratch.resized, cv::Size(resized_w, resized_h), 0, 0, cv::INTER_LINEAR);
        scratch.resized.copyTo(scratch.canvas(cv::Rect(0, 0, resized_w, resized_h)));
    }

    scratch.canvas.convertTo(scratch.float_image, CV_32FC3, 1.0 / 255.0);
    // PaddleOCR/FastDeploy/NCNN feed the OpenCV BGR image as-is and apply the
    // ImageNet constants in BGR order; do not swap to RGB here.
    cv::subtract(scratch.float_image, cv::Scalar(0.485, 0.456, 0.406), scratch.normalised);
    cv::divide(scratch.normalised, cv::Scalar(0.229, 0.224, 0.225), scratch.normalised);

    const std::size_t plane = static_cast<std::size_t>(bucket.height) * static_cast<std::size_t>(bucket.width);
    dst.resize(plane * 3);
    scratch.channels.resize(3);
    cv::split(scratch.normalised, scratch.channels);
    for (int c = 0; c < 3; ++c) {
        std::memcpy(
            dst.data() + static_cast<std::size_t>(c) * plane,
            scratch.channels[c].ptr<float>(),
            sizeof(float) * plane);
    }
    out_scale = scale;
}

int rec_scaled_width(const cv::Mat& crop)
{
    return std::max(1, static_cast<int>(static_cast<float>(crop.cols) * RecHeight / static_cast<float>(crop.rows)));
}

void fill_rec_input(const cv::Mat& crop, RecInputScratch& scratch, std::vector<float>& dst, int bucket_width)
{
    const float scale = static_cast<float>(RecHeight) / static_cast<float>(crop.rows);
    cv::resize(
        crop,
        scratch.resized,
        cv::Size(std::max(1, static_cast<int>(static_cast<float>(crop.cols) * scale)), RecHeight),
        0,
        0,
        cv::INTER_LINEAR);

    // Match the NCNN/FastDeploy preprocessing: neutral gray padding, not black.
    scratch.padded.create(RecHeight, bucket_width, CV_8UC3);
    scratch.padded.setTo(cv::Scalar(127, 127, 127));
    const int copy_w = std::min(bucket_width, scratch.resized.cols);
    scratch.resized(cv::Rect(0, 0, copy_w, RecHeight)).copyTo(scratch.padded(cv::Rect(0, 0, copy_w, RecHeight)));

    scratch.padded.convertTo(scratch.float_image, CV_32FC3, 1.0 / 255.0);
    cv::subtract(scratch.float_image, cv::Scalar::all(0.5), scratch.float_image);
    cv::divide(scratch.float_image, cv::Scalar::all(0.5), scratch.float_image);

    const std::size_t plane = static_cast<std::size_t>(RecHeight) * static_cast<std::size_t>(bucket_width);
    dst.resize(plane * 3);
    scratch.channels.resize(3);
    cv::split(scratch.float_image, scratch.channels);
    for (int c = 0; c < 3; ++c) {
        std::memcpy(
            dst.data() + static_cast<std::size_t>(c) * plane,
            scratch.channels[c].ptr<float>(),
            sizeof(float) * plane);
    }
}

template <typename Key, typename BucketMap>
MaaBackendStatus compile_static_bucket_locked(
    const std::filesystem::path& model_path,
    std::span<const int64_t> shape,
    const std::string& device,
    BucketMap& buckets,
    const Key& key,
    std::string_view log_label,
    std::string& error)
{
    MaaBackendSessionHandle handle = 0;
    std::string exec_device;
    const MaaBackendStatus st =
        OpenVinoPlugin::instance().compile_static(model_path, device, "ocr", shape, handle, exec_device, error);
    if (st != MAA_BACKEND_OK || handle == 0) {
        return st;
    }

    if (const auto old_it = buckets.find(key); old_it != buckets.end()) {
        OpenVinoPlugin::instance().release_model(old_it->second.handle, false);
        buckets.erase(old_it);
    }
    buckets.emplace(key, typename BucketMap::mapped_type { handle });
    LogInfo << log_label << "execution devices" << exec_device;
    return MAA_BACKEND_OK;
}
} // namespace ocr_ov

struct OcrPack::Impl
{
    std::unique_ptr<fastdeploy::vision::ocr::DBDetector> det;
    std::unique_ptr<fastdeploy::vision::ocr::Recognizer> rec;
    std::unique_ptr<fastdeploy::pipeline::PPOCRv6> ocr;

    std::filesystem::path det_model_path;
    std::filesystem::path rec_model_path;
    std::filesystem::path rec_label_path;

    struct FileStamp
    {
        std::filesystem::file_time_type mtime {};
        std::uint64_t content_hash = 0;

        bool operator==(const FileStamp&) const = default;
    };

    FileStamp det_stamp;
    FileStamp rec_stamp;
    FileStamp label_stamp;

    // WebGPU 的 Dawn instance/device 句柄，生命周期需覆盖会话创建（见 WebGpuDevice.h）
    std::unordered_map<std::string, std::string> webgpu_options;

    // NPU 锁等待超时：让 recognize() 放弃 OpenVINO 结果并回退 FastDeploy CPU
    bool ov_lock_timeout = false;

    // OpenVINO 推理/桶编译失败：让 recognize() 回退 FastDeploy CPU，而不是继续返回部分结果
    bool ov_failed = false;

    struct ModelBucket
    {
        MaaBackendSessionHandle handle = 0;
    };

    std::map<ocr_ov::DetBucketSize, ModelBucket> ov_det_buckets;
    std::set<ocr_ov::DetBucketSize> ov_failed_det_buckets;

    std::map<int, ModelBucket> ov_rec_buckets;
    std::set<int> ov_failed_buckets;

    std::string ov_device;
    std::vector<std::string> ov_keys;
    std::vector<float> ov_det_in;
    std::vector<float> ov_rec_in;
    ocr_ov::DetInputScratch ov_det_scratch;
    ocr_ov::RecInputScratch ov_rec_scratch;
    OpenVinoPlugin::OutputBuffer ov_det_out;
    OpenVinoPlugin::OutputBuffer ov_rec_out;
};

OcrPack::OcrPack() :
    m_impl(std::make_unique<Impl>())
{
}

OcrPack::~OcrPack()
{
    LogTraceFunction;
    if (m_gpu_active) {
        // FIXME: leak fastdeploy objects to avoid crash (double free?)
        (void)m_impl->det.release();
        (void)m_impl->rec.release();
        (void)m_impl->ocr.release();
    }

    if (m_ov_active) {
        release_openvino();
    }
}

bool OcrPack::load(const std::filesystem::path& path)
{
    const std::lock_guard recognize_lock(m_recognize_mutex);

    LogTraceFunction;
    LogInfo << "load" << path.lexically_relative(UserDir.get());

    bool models_changed = false;

    const auto file_stamp = [](const std::filesystem::path& p) -> Impl::FileStamp {
        std::error_code ec;
        const auto mtime = std::filesystem::last_write_time(p, ec);
        // FNV-1a over the file contents catches same-size replacements whose
        // timestamp did not change (e.g. resource archives extracted in place).
        std::uint64_t hash = 1'469'598'103'934'665'603ULL;
        std::ifstream ifs(p, std::ios::binary);
        std::array<char, 64 * 1024> buffer {};
        while (ifs) {
            ifs.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const auto read = ifs.gcount();
            for (std::streamsize i = 0; i < read; ++i) {
                hash ^= static_cast<unsigned char>(buffer[static_cast<std::size_t>(i)]);
                hash *= 1'099'511'628'211ULL;
            }
        }
        return { mtime, ec ? 0 : hash };
    };

    using namespace asst::utils::path_literals;
    const auto det_dir = path / "det"_p;
    const auto det_model_file = det_dir / "inference.onnx"_p;

    if (std::filesystem::exists(det_model_file)) {
        const auto stamp = file_stamp(det_model_file);
        if (m_impl->det_model_path != det_model_file || m_impl->det_stamp != stamp) {
            m_impl->det_model_path = det_model_file;
            m_impl->det_stamp = stamp;
            models_changed = true;
        }
    }
    else {
        const auto fallback_det_file = path.parent_path() / "PaddleOCR" / "det" / "inference.onnx"_p;
        if (std::filesystem::exists(fallback_det_file)) {
            const auto stamp = file_stamp(fallback_det_file);
            if (m_impl->det_model_path != fallback_det_file || m_impl->det_stamp != stamp) {
                m_impl->det_model_path = fallback_det_file;
                m_impl->det_stamp = stamp;
                models_changed = true;
            }
        }
    }

    const auto rec_dir = path / "rec"_p;
    const auto rec_model_file = rec_dir / "inference.onnx"_p;
    const auto rec_label_file = rec_dir / "keys.txt"_p;

    if (std::filesystem::exists(rec_model_file)) {
        const auto stamp = file_stamp(rec_model_file);
        if (m_impl->rec_model_path != rec_model_file || m_impl->rec_stamp != stamp) {
            m_impl->rec_model_path = rec_model_file;
            m_impl->rec_stamp = stamp;
            models_changed = true;
        }
    }
    else if (!m_impl->rec_model_path.empty()) {
        m_impl->rec_model_path.clear();
        m_impl->rec_stamp = {};
        models_changed = true;
    }
    if (std::filesystem::exists(rec_label_file)) {
        const auto stamp = file_stamp(rec_label_file);
        if (m_impl->rec_label_path != rec_label_file || m_impl->label_stamp != stamp) {
            m_impl->rec_label_path = rec_label_file;
            m_impl->label_stamp = stamp;
            models_changed = true;
        }
    }
    else if (!m_impl->rec_label_path.empty()) {
        m_impl->rec_label_path.clear();
        m_impl->label_stamp = {};
        models_changed = true;
    }

    if (models_changed) {
        // 与 release_models 一致：GPU 生效时泄漏旧对象，避免在途推理析构时崩溃。
        if (m_gpu_active) {
            (void)m_impl->det.release();
            (void)m_impl->rec.release();
            (void)m_impl->ocr.release();
        }
        else {
            m_impl->det.reset();
            m_impl->rec.reset();
            m_impl->ocr.reset();
        }
    }

    if (models_changed) {
        // Only drop compiled models when a path actually changed; reloading the
        // same resource must not abandon a healthy NPU pipeline.
        release_openvino();
        m_impl->ov_keys.clear();
    }

    if (m_impl->det && m_impl->rec) {
        m_impl->ocr = std::make_unique<fastdeploy::pipeline::PPOCRv6>(m_impl->det.get(), m_impl->rec.get());
    }

    const bool paths_ready =
        !m_impl->det_model_path.empty() && !m_impl->rec_model_path.empty() && !m_impl->rec_label_path.empty();
    if (!paths_ready) {
        return false;
    }

    // WebGPU 的 shader 编译与 OpenVINO NPU 的设备编译都发生在第一次推理上。这里在资源
    // 加载阶段就把模型建好并预热（check_and_load 内部会预热），避免这笔开销落在第一次识别上。
    // 初始化失败时 check_and_load 会退回 CPU，不把整次资源加载标成失败。
    // 其它后端保持原来的懒加载行为。
    if (m_gpu_selector && (m_gpu_selector->backend() == InferenceBackend::WebGPU ||
                           m_gpu_selector->backend() == InferenceBackend::OpenVINO)) {
        return check_and_load();
    }

    return true;
}

OcrPack::ResultsVec OcrPack::recognize(const cv::Mat& image, bool without_det, const std::optional<Rect>& base_roi)
{
    const std::lock_guard recognize_lock(m_recognize_mutex);

    if (!check_and_load()) {
        LogError << __FUNCTION__ << "check_and_load failed";
        return {};
    }

    if (m_ov_active) {
        m_impl->ov_lock_timeout = false;
        m_impl->ov_failed = false;
        try {
            std::optional<ResultsVec> results = recognize_openvino(image, without_det, base_roi);
            if (results && !m_impl->ov_lock_timeout && !m_impl->ov_failed) {
                return *results;
            }
            if (m_impl->ov_lock_timeout) {
                LogWarn << __FUNCTION__ << "OpenVINO NPU lock timed out; falling back to FastDeploy CPU";
            }
            else if (m_impl->ov_failed) {
                LogError << __FUNCTION__ << "OpenVINO OCR failed; falling back to FastDeploy CPU";
            }
        }
        catch (const std::exception& e) {
            LogError << __FUNCTION__ << "OpenVINO OCR failed:" << e.what() << "falling back to FastDeploy CPU";
        }
        catch (...) {
            LogError << __FUNCTION__ << "OpenVINO OCR failed with unknown exception; falling back to FastDeploy CPU";
        }

        abandon_openvino_objects();
        if (!create_pipeline(true)) {
            return {};
        }
    }

    fastdeploy::vision::OCRResult ocr_result;

    // 注意：使用 DirectML 时，调试器下会出现大量 _com_error 异常
    // 不影响程序运行但会导致调试器频繁中断，造成响应停顿
    // 即使禁用 C++ 的 "_com_error" 异常中断，调试器仍可能频繁中断
    // 推荐在挂调试器的情况下禁用 GPU 推理
    // 或等待两轮 Predict 卡个几十秒之后正常运行
    auto start_time = std::chrono::steady_clock::now();
    if (!without_det) {
        m_impl->ocr->Predict(image, &ocr_result);
    }
    else {
        std::string rec_text;
        float rec_score = 0;
        m_impl->rec->Predict(image, &rec_text, &rec_score);
        ocr_result.text.emplace_back(std::move(rec_text));
        ocr_result.rec_scores.emplace_back(rec_score);
    }

#ifdef ASST_DEBUG
    cv::Mat draw = image.clone();
#endif

    ResultsVec raw_results;
    for (size_t i = 0; i != ocr_result.text.size(); ++i) {
        // the box rect like ↓
        // 0 - 1
        // 3 - 2
        Rect det_rect;
        if (!without_det && i < ocr_result.boxes.size()) {
            const auto& box = ocr_result.boxes.at(i);
            int x_collect[] = { box[0], box[2], box[4], box[6] };
            int y_collect[] = { box[1], box[3], box[5], box[7] };
            auto [left, right] = std::ranges::minmax(x_collect);
            auto [top, bottom] = std::ranges::minmax(y_collect);
            det_rect = Rect(left, top, right - left, bottom - top);
        }
        else {
            det_rect = Rect(0, 0, image.cols, image.rows);
        }

#ifdef ASST_DEBUG
        cv::rectangle(draw, make_rect<cv::Rect>(det_rect), cv::Scalar(0, 0, 255), 2);
#endif
        raw_results.emplace_back(Result(det_rect, ocr_result.rec_scores.at(i), std::move(ocr_result.text.at(i))));
    }

    auto costs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_time).count();
    std::string class_type = utils::demangle(typeid(*this).name());
    if (!base_roi) {
        LogTrace << class_type << (without_det ? "by OCR Rec" : "by OCR Pipeline") << raw_results << ", cost" << costs
                 << "ms";
    }
    else {
        std::string output = "[";
        for (size_t i = 0; i < raw_results.size(); ++i) {
            if (i != 0) {
                output += ", ";
            }
            output += std::format(
                "{{ text: {}, rect: [ {} ({}), {} ({}), {}, {} ], score: {:.6f} }}",
                raw_results[i].text,
                raw_results[i].rect.x,
                raw_results[i].rect.x + base_roi->x,
                raw_results[i].rect.y,
                raw_results[i].rect.y + base_roi->y,
                raw_results[i].rect.width,
                raw_results[i].rect.height,
                raw_results[i].score);
        }
        output += "]";
        LogTrace << class_type << (without_det ? "by OCR Rec" : "by OCR Pipeline") << output << ", cost" << costs
                 << "ms";
    }
    return raw_results;
}

bool OcrPack::pipeline_ready() const
{
    if (m_ov_active) {
        return !m_impl->ov_det_buckets.empty() && !m_impl->ov_rec_buckets.empty();
    }
    return m_impl->det && m_impl->det->Initialized() && m_impl->rec && m_impl->rec->Initialized() && m_impl->ocr &&
           m_impl->ocr->Initialized();
}

void OcrPack::release_models()
{
    release_openvino();
    // GPU 会话在进程退出时销毁会和 ORT 双重释放，和析构函数一样先泄漏。
    // 运行期退回 CPU 时也走这里，避免 reset() 立刻把刚建失败的 GPU 对象析构掉。
    if (m_gpu_active) {
        (void)m_impl->det.release();
        (void)m_impl->rec.release();
        (void)m_impl->ocr.release();
        return;
    }

    m_impl->det.reset();
    m_impl->rec.reset();
    m_impl->ocr.reset();
}

bool OcrPack::check_and_load()
{
    if (pipeline_ready()) {
        return true;
    }

    LogTraceFunction;

    if (create_pipeline(false)) {
        return true;
    }

    // 只在 GPU 会话已经配上、但建模型失败时再试一次 CPU。
    // 设备解析失败时 create_pipeline 自己就会落到 CPU，这里不再重试。
    if (!m_gpu_active) {
        return false;
    }

    LogError << __FUNCTION__ << "| GPU OCR init failed, falling back to CPU";
    m_gpu_active = false;
    return create_pipeline(true);
}

bool OcrPack::create_pipeline(bool force_cpu)
{
    // 先按当前 m_gpu_active 释放上一轮残留。GPU 对象在这里被泄漏，
    // 随后标志清掉，本轮从 CPU 状态开始配。
    release_models();
    m_gpu_active = false;

    int logical = std::max(1u, std::thread::hardware_concurrency());
    int cpu_threads;
    if (logical <= 2) {
        cpu_threads = 1;
    }
    else if (logical <= 4) {
        cpu_threads = 2;
    }
    else if (logical <= 12) {
        cpu_threads = 3;
    }
    else {
        cpu_threads = 4;
    }

    fastdeploy::RuntimeOption det_option;
    fastdeploy::RuntimeOption rec_option;
    det_option.UseOrtBackend();
    rec_option.UseOrtBackend();

    const auto backend = m_gpu_selector ? m_gpu_selector->backend() : InferenceBackend::Auto;
    const auto device_id = m_gpu_selector ? m_gpu_selector->resolve_device_id() : std::nullopt;

    if (!force_cpu && backend == InferenceBackend::OpenVINO) {
        if (create_openvino_pipeline()) {
            return true;
        }
        LogError << __FUNCTION__ << "| OpenVINO OCR init failed, falling back to FastDeploy CPU";
    }

    if (!force_cpu) {
        if (backend == InferenceBackend::WebGPU) {
            if (!device_id) {
                LogError << __FUNCTION__ << "| failed to resolve the configured WebGPU device, falling back to CPU";
            }
            else if (auto webgpu_options = make_webgpu_provider_options(*m_gpu_selector); webgpu_options) {
                m_gpu_active = true;
                // FastDeploy 建 OrtSessionOptions 时只给 deviceId 不满足 WebGPU EP 的要求（见 WebGpuDevice.h），
                // 这里接管会话配置，把 Dawn 的 instance/device 一并交给 WebGPU EP。
                // UseWebGPU 的参数只是适配器序号；真正的 ORT context id 在 webgpu_options 里。
                m_impl->webgpu_options = std::move(*webgpu_options);
                det_option.ort_option.configure_session_callback = &configure_webgpu_session;
                det_option.ort_option.configure_session_callback_data = &m_impl->webgpu_options;
                rec_option.ort_option.configure_session_callback = &configure_webgpu_session;
                rec_option.ort_option.configure_session_callback_data = &m_impl->webgpu_options;
                det_option.UseWebGPU(*device_id);
                rec_option.UseWebGPU(*device_id);
                LogInfo << __FUNCTION__ << "| FastDeploy WebGPU mode with device" << *device_id;
            }
            else {
                LogError << __FUNCTION__ << "| failed to create the WebGPU device, falling back to CPU";
            }
        }
#ifdef _WIN32
        else if (backend != InferenceBackend::OpenVINO && device_id) {
            m_gpu_active = true;
            det_option.UseDirectML(*device_id);
            rec_option.UseDirectML(*device_id);
            LogInfo << __FUNCTION__ << "| FastDeploy DirectML mode with device" << *device_id;
        }
#endif
        else if (backend == InferenceBackend::DirectML) {
#ifdef _WIN32
            LogError << __FUNCTION__ << "| failed to resolve the configured DirectML device, falling back to CPU";
#else
            LogError << __FUNCTION__ << "| DirectML backend is only available on Windows, falling back to CPU";
#endif
        }
        else if (m_gpu_selector && !device_id) {
            LogError << __FUNCTION__ << "| failed to resolve the configured GPU, falling back to CPU";
        }
    }

    if (!m_gpu_active) {
        // macOS 上 CoreML 的 det/rec 结果不对（疑似丢精度），继续禁用：
        // https://github.com/microsoft/onnxruntime/blob/main/include/onnxruntime/core/providers/coreml/coreml_provider_factory.h
        // COREML_FLAG_ONLY_ENABLE_DEVICE_WITH_ANE
        // det_option.UseCoreML(0x004);
        // rec_option.UseCoreML(0x004);
        det_option.UseCpu();
        rec_option.UseCpu();
        // CPU 模式下限制线程数，避免过高的 CPU 占用
        det_option.SetCpuThreadNum(cpu_threads);
        rec_option.SetCpuThreadNum(cpu_threads);
        LogInfo << __FUNCTION__ << "| FastDeploy CPU mode with" << cpu_threads << "threads";
    }

    try {
        m_impl->det = std::make_unique<fastdeploy::vision::ocr::DBDetector>(
            platform::path_to_utf8_string(m_impl->det_model_path),
            std::string(),
            det_option,
            fastdeploy::ModelFormat::ONNX);

        // 针对 PP-OCRv6 检测模型调优后处理参数
        if (m_impl->det && m_impl->det->Initialized()) {
            m_impl->det->GetPostprocessor().SetDetDBThresh(0.2);
            m_impl->det->GetPostprocessor().SetDetDBBoxThresh(0.45);
            m_impl->det->GetPostprocessor().SetDetDBUnclipRatio(1.4);
            m_impl->det->GetPostprocessor().SetDetDBMaxCandidates(3000);
        }

        m_impl->rec = std::make_unique<fastdeploy::vision::ocr::Recognizer>(
            platform::path_to_utf8_string(m_impl->rec_model_path),
            std::string(),
            platform::path_to_utf8_string(m_impl->rec_label_path),
            rec_option,
            fastdeploy::ModelFormat::ONNX);

        if (m_impl->det && m_impl->rec) {
            m_impl->ocr = std::make_unique<fastdeploy::pipeline::PPOCRv6>(m_impl->det.get(), m_impl->rec.get());
        }
    }
    catch (const std::exception& e) {
        LogError << __FUNCTION__ << "| failed to create OCR pipeline:" << e.what();
        release_models();
        return false;
    }
    catch (...) {
        LogError << __FUNCTION__ << "| failed to create OCR pipeline: unknown exception";
        release_models();
        return false;
    }

    const bool det_inited = m_impl->det && m_impl->det->Initialized();
    const bool rec_inited = m_impl->rec && m_impl->rec->Initialized();
    const bool ocr_inited = m_impl->ocr && m_impl->ocr->Initialized();
    LogInfo << "det" << det_inited << "rec" << rec_inited << "ocr" << ocr_inited;

    if (!pipeline_ready()) {
        LogError << __FUNCTION__ << "| OCR pipeline is not initialized";
        release_models();
        return false;
    }

    if (m_gpu_active && backend == InferenceBackend::WebGPU && !warmup()) {
        LogError << __FUNCTION__ << "| WebGPU warmup failed, falling back to CPU";
        release_models();
        return false;
    }

    return true;
}

bool OcrPack::warmup()
{
    LogTraceFunction;

    // WebGPU compiles its shaders on the first inference of a session (a few
    // hundred ms per model). One dummy inference per model moves that cost into
    // the loading phase instead of the first recognition.
    try {
        const cv::Mat det_dummy = cv::Mat::zeros(960, 960, CV_8UC3);
        std::vector<std::array<int, 8>> boxes;
        if (!m_impl->det->Predict(det_dummy, &boxes)) {
            LogWarn << __FUNCTION__ << "| det warmup failed";
            return false;
        }

        const cv::Mat rec_dummy = cv::Mat::zeros(48, 320, CV_8UC3);
        std::string text;
        float score = 0.0F;
        if (!m_impl->rec->Predict(rec_dummy, &text, &score)) {
            LogWarn << __FUNCTION__ << "| rec warmup failed";
            return false;
        }
    }
    catch (const std::exception& e) {
        LogWarn << __FUNCTION__ << "| warmup failed:" << e.what();
        return false;
    }
    catch (...) {
        LogWarn << __FUNCTION__ << "| warmup failed: unknown exception";
        return false;
    }

    return true;
}

void OcrPack::release_openvino()
{
    if (m_impl->ov_device.starts_with("NPU") && (!m_impl->ov_det_buckets.empty() || !m_impl->ov_rec_buckets.empty())) {
        // Destroying compiled NPU objects outside of process teardown can also
        // crash in the plugin; abandon them instead of releasing.
        abandon_openvino_objects();
        m_impl->ov_device.clear();
        return;
    }

    m_ov_active = false;
    for (const auto& [size, bucket] : m_impl->ov_det_buckets) {
        OpenVinoPlugin::instance().release_model(bucket.handle, false);
    }
    for (const auto& [width, bucket] : m_impl->ov_rec_buckets) {
        OpenVinoPlugin::instance().release_model(bucket.handle, false);
    }
    m_impl->ov_det_buckets.clear();
    m_impl->ov_failed_det_buckets.clear();
    m_impl->ov_rec_buckets.clear();
    m_impl->ov_failed_buckets.clear();
    m_impl->ov_det_in.clear();
    m_impl->ov_rec_in.clear();
    m_impl->ov_device.clear();
}

void OcrPack::abandon_openvino_objects()
{
    const bool is_npu = m_impl->ov_device.starts_with("NPU");
    if (!is_npu) {
        // Only NPU plugin objects crash on teardown; release CPU objects normally
        // without incrementing the NPU abandonment threshold.
        release_openvino();
        return;
    }

    static std::atomic<int> leak_count { 0 };
    if (leak_count.fetch_add(1) >= 32) {
        static std::atomic<bool> warned { false };
        if (!warned.exchange(true)) {
            LogWarn << __FUNCTION__ << "| too many abandoned OpenVINO OCR models; restart MAA to release NPU memory";
        }
        OpenVinoPlugin::instance().mark_npu_unavailable("too many abandoned OpenVINO OCR models");
    }

    // Releasing a partially initialized NPU model can crash inside
    // openvino_intel_npu_plugin.dll. The MaaOpenVino plugin owns the live
    // objects and abandons them on request so CPU/FastDeploy fallback proceeds safely.
    for (const auto& [size, bucket] : m_impl->ov_det_buckets) {
        OpenVinoPlugin::instance().release_model(bucket.handle, true);
    }
    for (const auto& [width, bucket] : m_impl->ov_rec_buckets) {
        OpenVinoPlugin::instance().release_model(bucket.handle, true);
    }

    m_impl->ov_det_buckets.clear();
    m_impl->ov_failed_det_buckets.clear();
    m_impl->ov_rec_buckets.clear();
    m_impl->ov_failed_buckets.clear();
    m_impl->ov_det_in.clear();
    m_impl->ov_rec_in.clear();
    m_ov_active = false;
}

bool OcrPack::create_openvino_pipeline()
{
    LogTraceFunction;

    if (!m_gpu_selector) {
        return false;
    }
    if (!OpenVinoPlugin::instance().ensure_loaded()) {
        return false;
    }
    if (m_impl->det_model_path.empty() || m_impl->rec_model_path.empty() || m_impl->rec_label_path.empty()) {
        LogError << __FUNCTION__ << "| OCR model paths are incomplete";
        return false;
    }

    if (m_impl->ov_keys.empty()) {
        m_impl->ov_keys = ocr_ov::load_keys(m_impl->rec_label_path);
        if (m_impl->ov_keys.empty()) {
            LogError << __FUNCTION__ << "| failed to load keys from" << m_impl->rec_label_path;
            return false;
        }
    }

    // OpenVINO has no cancellable compile API. The capability probe runs before
    // resource loading, so a broken or hung device is rejected before reaching
    // this point; a driver that stalls only on a specific model remains a
    // documented limitation.
    const auto compile_all = [this](const std::string& device) -> bool {
        const std::array<int64_t, 4> det_shape {
            1,
            3,
            static_cast<int64_t>(ocr_ov::DefaultDetBucket.height),
            static_cast<int64_t>(ocr_ov::DefaultDetBucket.width),
        };
        std::string err;
        if (ocr_ov::compile_static_bucket_locked(
                m_impl->det_model_path,
                det_shape,
                device,
                m_impl->ov_det_buckets,
                ocr_ov::DefaultDetBucket,
                "OpenVINO det",
                err) != MAA_BACKEND_OK) {
            LogWarn << __FUNCTION__ << "OpenVINO" << device << "det compile failed:" << err;
            return false;
        }

        const std::array<int64_t, 4> rec_shape { 1, 3, ocr_ov::RecHeight, ocr_ov::RecWidthShort };
        if (ocr_ov::compile_static_bucket_locked(
                m_impl->rec_model_path,
                rec_shape,
                device,
                m_impl->ov_rec_buckets,
                ocr_ov::RecWidthShort,
                "OpenVINO rec",
                err) != MAA_BACKEND_OK) {
            LogWarn << __FUNCTION__ << "OpenVINO" << device << "rec compile failed:" << err;
            return false;
        }
        return true;
    };

    const auto warmup = [this](const std::string& device) -> bool {
        const OpenVinoPlugin::NpuLockGuard npu_lock(device.starts_with("NPU"));
        if (npu_lock.timed_out()) {
            LogError << __FUNCTION__ << "| skip OpenVINO warmup on" << device << "because the NPU lock is busy";
            return false;
        }

        float scale = 1.0F;
        const cv::Mat det_dummy =
            cv::Mat::zeros(ocr_ov::DefaultDetBucket.height, ocr_ov::DefaultDetBucket.width, CV_8UC3);
        ocr_ov::fill_det_input(det_dummy, ocr_ov::DefaultDetBucket, m_impl->ov_det_scratch, m_impl->ov_det_in, scale);
        const std::array<int64_t, 4> det_shape {
            1,
            3,
            static_cast<int64_t>(ocr_ov::DefaultDetBucket.height),
            static_cast<int64_t>(ocr_ov::DefaultDetBucket.width),
        };
        std::string err;
        const MaaBackendSessionHandle det_handle = m_impl->ov_det_buckets.at(ocr_ov::DefaultDetBucket).handle;
        if (OpenVinoPlugin::instance().infer(det_handle, m_impl->ov_det_in, det_shape, m_impl->ov_det_out, true, err) !=
            MAA_BACKEND_OK) {
            LogWarn << __FUNCTION__ << "OpenVINO" << device << "det warmup failed:" << err;
            return false;
        }

        const cv::Mat rec_dummy = cv::Mat::zeros(ocr_ov::RecHeight, ocr_ov::RecWidthShort, CV_8UC3);
        ocr_ov::fill_rec_input(rec_dummy, m_impl->ov_rec_scratch, m_impl->ov_rec_in, ocr_ov::RecWidthShort);
        const std::array<int64_t, 4> rec_shape { 1, 3, ocr_ov::RecHeight, ocr_ov::RecWidthShort };
        const MaaBackendSessionHandle rec_handle = m_impl->ov_rec_buckets.at(ocr_ov::RecWidthShort).handle;
        if (OpenVinoPlugin::instance().infer(rec_handle, m_impl->ov_rec_in, rec_shape, m_impl->ov_rec_out, true, err) !=
            MAA_BACKEND_OK) {
            LogWarn << __FUNCTION__ << "OpenVINO" << device << "rec warmup failed:" << err;
            return false;
        }
        return true;
    };

    // Hybrid keeps OCR on OpenVINO CPU; the NPU is reserved for ONNX sessions.
    std::string requested_device = m_gpu_selector->openvino_ocr_device() == OpenVINODevice::NPU ? "NPU" : "CPU";
    if (requested_device.starts_with("NPU") && OpenVinoPlugin::instance().npu_unavailable()) {
        LogWarn << __FUNCTION__ << "| NPU disabled after a driver stall; using OpenVINO CPU";
        requested_device = "CPU";
    }
    if (auto device_id = m_gpu_selector->resolve_device_id(); device_id && *device_id > 0) {
        requested_device += "." + std::to_string(*device_id);
    }

    const auto bring_up = [this, &compile_all, &warmup](const std::string& device) -> bool {
        // Set ov_device before compiling so abandon_openvino_objects() knows
        // whether partial models belong to NPU on failure.
        m_impl->ov_device = device;
        try {
            return compile_all(device) && warmup(device);
        }
        catch (const std::exception& e) {
            LogWarn << __FUNCTION__ << "OpenVINO" << device << "compile failed:" << e.what();
            return false;
        }
    };

    if (bring_up(requested_device)) {
        m_ov_active = true;
        LogInfo << __FUNCTION__ << "OpenVINO OCR ready on" << requested_device << "det bucket"
                << ocr_ov::DefaultDetBucket.width << "x" << ocr_ov::DefaultDetBucket.height << "rec bucket"
                << ocr_ov::RecWidthShort << "x" << ocr_ov::RecHeight << "keys" << m_impl->ov_keys.size();
        return true;
    }

    if (requested_device != "CPU") {
        LogWarn << __FUNCTION__ << "OpenVINO" << requested_device << "unavailable; falling back to OpenVINO CPU";
        abandon_openvino_objects();
        if (bring_up("CPU")) {
            m_ov_active = true;
            LogInfo << __FUNCTION__ << "OpenVINO OCR ready on CPU after fallback";
            return true;
        }
    }

    LogError << __FUNCTION__ << "OpenVINO CPU fallback failed";
    abandon_openvino_objects();
    return false;
}

std::optional<OcrPack::ResultsVec>
    OcrPack::recognize_openvino(const cv::Mat& image, bool without_det, const std::optional<Rect>& base_roi)
{
    if (image.empty()) {
        return ResultsVec {};
    }

    const auto start_time = std::chrono::steady_clock::now();
    ResultsVec raw_results;

    const auto ensure_det_bucket = [this](const ocr_ov::DetBucketSize& size) -> bool {
        if (m_impl->ov_det_buckets.contains(size) && !m_impl->ov_failed_det_buckets.contains(size)) {
            return true;
        }
        if (m_impl->ov_failed_det_buckets.contains(size)) {
            return false;
        }
        const std::array<int64_t, 4> shape {
            1,
            3,
            static_cast<int64_t>(size.height),
            static_cast<int64_t>(size.width),
        };
        const std::string label =
            "OpenVINO extra det bucket " + std::to_string(size.width) + "x" + std::to_string(size.height);
        std::string err;
        const MaaBackendStatus st = ocr_ov::compile_static_bucket_locked(
            m_impl->det_model_path,
            shape,
            m_impl->ov_device,
            m_impl->ov_det_buckets,
            size,
            label,
            err);
        if (st != MAA_BACKEND_OK) {
            if (st == MAA_BACKEND_ERR_LOCK_TIMEOUT) {
                m_impl->ov_lock_timeout = true;
            }
            LogWarn << __FUNCTION__ << "failed to compile det bucket" << size.width << "x" << size.height << ":" << err;
            m_impl->ov_failed_det_buckets.insert(size);
            return false;
        }
        return true;
    };

    const auto ensure_bucket = [this](int width) -> bool {
        if (m_impl->ov_rec_buckets.contains(width) && !m_impl->ov_failed_buckets.contains(width)) {
            return true;
        }
        if (m_impl->ov_failed_buckets.contains(width)) {
            return false;
        }
        const std::array<int64_t, 4> shape { 1, 3, ocr_ov::RecHeight, static_cast<int64_t>(width) };
        const std::string label = "OpenVINO extra rec bucket " + std::to_string(width);
        std::string err;
        const MaaBackendStatus st = ocr_ov::compile_static_bucket_locked(
            m_impl->rec_model_path,
            shape,
            m_impl->ov_device,
            m_impl->ov_rec_buckets,
            width,
            label,
            err);
        if (st != MAA_BACKEND_OK) {
            if (st == MAA_BACKEND_ERR_LOCK_TIMEOUT) {
                m_impl->ov_lock_timeout = true;
            }
            LogWarn << __FUNCTION__ << "failed to compile rec bucket" << width << ":" << err;
            m_impl->ov_failed_buckets.insert(width);
            return false;
        }
        return true;
    };

    const auto run_rec = [this](int bucket, float& out_score, bool lock_held) -> std::string {
        const auto bucket_iter = m_impl->ov_rec_buckets.find(bucket);
        if (bucket_iter == m_impl->ov_rec_buckets.end()) {
            out_score = 0.0F;
            return {};
        }
        const std::array<int64_t, 4> shape { 1, 3, ocr_ov::RecHeight, static_cast<int64_t>(bucket) };
        std::string err;
        {
            const OpenVinoPlugin::NpuLockGuard npu_lock(!lock_held && m_impl->ov_device.starts_with("NPU"));
            if (npu_lock.timed_out()) {
                m_impl->ov_lock_timeout = true;
                out_score = 0.0F;
                return {};
            }
            const MaaBackendStatus st =
                OpenVinoPlugin::instance()
                    .infer(bucket_iter->second.handle, m_impl->ov_rec_in, shape, m_impl->ov_rec_out, true, err);
            if (st == MAA_BACKEND_ERR_LOCK_TIMEOUT) {
                m_impl->ov_lock_timeout = true;
                out_score = 0.0F;
                return {};
            }
            if (st != MAA_BACKEND_OK) {
                m_impl->ov_failed = true;
                LogError << __FUNCTION__ << "OpenVINO rec inference failed:" << err;
                out_score = 0.0F;
                return {};
            }
        }

        const MaaBackendOutputBuffer* output = m_impl->ov_rec_out.raw();
        // The shape comes from the extension: ctc_decode walks logits + step * classes, so every dimension has to be
        // positive and really covered by element_count before it becomes a loop bound. backend_output_consistent
        // caps the product far below INT_MAX, which is what makes the narrowing casts below safe.
        size_t rec_elements = 0;
        if (!output || !backend_output_consistent(*output, rec_elements) || output->rank < 2) {
            out_score = 0.0F;
            return {};
        }
        const int64_t steps = output->shape[output->rank - 2];
        const int64_t classes = output->shape[output->rank - 1];
        if (steps * classes > static_cast<int64_t>(rec_elements)) {
            LogError << __FUNCTION__ << "OpenVINO rec output shape does not describe its buffer";
            out_score = 0.0F;
            return {};
        }
        return ocr_ov::ctc_decode(
            output->data, static_cast<int>(steps), static_cast<int>(classes), m_impl->ov_keys, out_score);
    };

    const auto select_rec_bucket = [&](const cv::Mat& crop) -> std::optional<int> {
        const int scaled_width = ocr_ov::rec_scaled_width(crop);
        for (int bucket : ocr_ov::RecWidthBuckets) {
            if (scaled_width <= bucket && ensure_bucket(bucket)) {
                return bucket;
            }
        }
        if (ensure_bucket(ocr_ov::RecChunkWidth)) {
            return ocr_ov::RecChunkWidth;
        }
        return std::nullopt;
    };

    const auto run_line_with_bucket =
        [&](const cv::Mat& crop, int selected_bucket, float& out_score, bool lock_held) -> std::string {
        if (ocr_ov::rec_scaled_width(crop) <= selected_bucket) {
            ocr_ov::fill_rec_input(crop, m_impl->ov_rec_scratch, m_impl->ov_rec_in, selected_bucket);
            return run_rec(selected_bucket, out_score, lock_held);
        }

        // Wider than every bucket: split into overlapping chunks instead of
        // dropping the right-hand side.
        const float scale = static_cast<float>(ocr_ov::RecHeight) / static_cast<float>(crop.rows);
        cv::Mat resized;
        cv::resize(
            crop,
            resized,
            cv::Size(std::max(1, static_cast<int>(static_cast<float>(crop.cols) * scale)), ocr_ov::RecHeight),
            0,
            0,
            cv::INTER_LINEAR);

        std::string text;
        double score_sum = 0.0;
        int score_count = 0;
        const int step = ocr_ov::RecChunkWidth - ocr_ov::RecChunkOverlap;
        for (int x = 0; x < resized.cols; x += step) {
            const int width = std::min(ocr_ov::RecChunkWidth, resized.cols - x);
            if (width < 4) {
                break;
            }

            const cv::Mat chunk = resized(cv::Rect(x, 0, width, ocr_ov::RecHeight));
            ocr_ov::fill_rec_input(chunk, m_impl->ov_rec_scratch, m_impl->ov_rec_in, ocr_ov::RecChunkWidth);
            float chunk_score = 0.0F;
            std::string part = run_rec(ocr_ov::RecChunkWidth, chunk_score, lock_held);
            if (!part.empty()) {
                if (!text.empty()) {
                    const auto text_offsets = ocr_ov::utf8_char_offsets(text);
                    const auto part_offsets = ocr_ov::utf8_char_offsets(part);
                    const int max_overlap = std::min(
                        { static_cast<int>(text_offsets.size()) - 1, static_cast<int>(part_offsets.size()) - 1, 8 });
                    for (int k = max_overlap; k > 0; --k) {
                        const auto text_start = text_offsets[text_offsets.size() - 1 - static_cast<std::size_t>(k)];
                        const auto part_end = part_offsets[static_cast<std::size_t>(k)];
                        if (text.compare(text_start, text.size() - text_start, part, 0, part_end) == 0) {
                            part.erase(0, part_end);
                            break;
                        }
                    }
                }
                if (!part.empty()) {
                    text += part;
                    score_sum += static_cast<double>(chunk_score) * static_cast<double>(part.size());
                    score_count += static_cast<int>(part.size());
                }
            }

            if (x + ocr_ov::RecChunkWidth >= resized.cols) {
                break;
            }
        }

        out_score = score_count > 0 ? static_cast<float>(score_sum / score_count) : 0.0F;
        return text;
    };

    const auto run_line = [&](const cv::Mat& crop, float& out_score) -> std::string {
        const auto selected = select_rec_bucket(crop);
        if (!selected) {
            // No usable recognition bucket: let recognize() fall back to
            // FastDeploy CPU instead of silently dropping this line.
            m_impl->ov_failed = true;
            LogError << __FUNCTION__ << "no OpenVINO recognition bucket available";
            return {};
        }
        return run_line_with_bucket(crop, *selected, out_score, false);
    };

    try {
        if (without_det) {
            float score = 0.0F;
            std::string text = run_line(image, score);
            raw_results.emplace_back(Rect(0, 0, image.cols, image.rows), score, std::move(text));
        }
        else {
            ocr_ov::DetBucketSize det_bucket = ocr_ov::select_det_bucket(image.cols, image.rows);
            if (!ensure_det_bucket(det_bucket)) {
                if (m_impl->ov_lock_timeout) {
                    return std::nullopt;
                }
                det_bucket = ocr_ov::DefaultDetBucket;
                if (!ensure_det_bucket(det_bucket)) {
                    if (m_impl->ov_lock_timeout) {
                        return std::nullopt;
                    }
                    m_impl->ov_failed = true;
                    LogError << __FUNCTION__ << "no OpenVINO detection bucket available";
                    return std::nullopt;
                }
            }

            float det_scale = 1.0F;
            ocr_ov::fill_det_input(image, det_bucket, m_impl->ov_det_scratch, m_impl->ov_det_in, det_scale);
            const std::array<int64_t, 4> det_in_shape {
                1,
                3,
                static_cast<int64_t>(det_bucket.height),
                static_cast<int64_t>(det_bucket.width),
            };
            const MaaBackendSessionHandle det_handle = m_impl->ov_det_buckets.at(det_bucket).handle;
            {
                const OpenVinoPlugin::NpuLockGuard npu_lock(m_impl->ov_device.starts_with("NPU"));
                if (npu_lock.timed_out()) {
                    m_impl->ov_lock_timeout = true;
                    return {};
                }
                std::string err;
                const MaaBackendStatus st =
                    OpenVinoPlugin::instance()
                        .infer(det_handle, m_impl->ov_det_in, det_in_shape, m_impl->ov_det_out, true, err);
                if (st == MAA_BACKEND_ERR_LOCK_TIMEOUT) {
                    m_impl->ov_lock_timeout = true;
                    return {};
                }
                if (st != MAA_BACKEND_OK) {
                    m_impl->ov_failed = true;
                    LogError << __FUNCTION__ << "OpenVINO detection inference failed:" << err;
                    return std::nullopt;
                }
            }

            const MaaBackendOutputBuffer* det_output = m_impl->ov_det_out.raw();
            // prob wraps the buffer in place, so a shape the extension merely claims would read past it.
            size_t det_elements = 0;
            if (!det_output || !backend_output_consistent(*det_output, det_elements) || det_output->rank < 2) {
                m_impl->ov_failed = true;
                LogError << __FUNCTION__ << "OpenVINO detection returned an inconsistent output";
                return std::nullopt;
            }
            const int prob_h = static_cast<int>(det_output->shape[det_output->rank - 2]);
            const int prob_w = static_cast<int>(det_output->shape[det_output->rank - 1]);
            if (static_cast<size_t>(prob_h) * static_cast<size_t>(prob_w) > det_elements) {
                m_impl->ov_failed = true;
                LogError << __FUNCTION__ << "OpenVINO detection shape does not describe its buffer";
                return std::nullopt;
            }

            cv::Mat prob(prob_h, prob_w, CV_32FC1, const_cast<float*>(det_output->data));
            // Match the NCNN detector: quantize to 8-bit first (truncating),
            // then threshold at 0.2 * 255 so borderline probabilities produce
            // the same contours on both backends.
            m_impl->ov_det_scratch.bitmap.create(prob_h, prob_w, CV_8UC1);
            cv::Mat& bitmap = m_impl->ov_det_scratch.bitmap;
            for (int y = 0; y < prob_h; ++y) {
                const float* src = prob.ptr<float>(y);
                unsigned char* dst = bitmap.ptr<unsigned char>(y);
                for (int x = 0; x < prob_w; ++x) {
                    dst[x] = static_cast<unsigned char>(src[x] * 255.0F);
                }
            }
            cv::threshold(bitmap, bitmap, ocr_ov::DetBinThreshold * 255.0F, 255.0, cv::THRESH_BINARY);

            const auto boxes = db_postprocess::boxes_from_bitmap(
                prob,
                bitmap,
                ocr_ov::BoxThreshold,
                ocr_ov::UnclipRatio,
                ocr_ov::MaxCandidates);

            if (boxes.empty()) {
                // Match FastDeploy / NCNN: when detection finds no box, treat
                // the whole frame as one text line instead of dropping it.
                float score = 0.0F;
                std::string text = run_line(image, score);
                if (!text.empty()) {
                    raw_results.emplace_back(Rect(0, 0, image.cols, image.rows), score, std::move(text));
                }
            }

            // The probability map may be smaller than the network input; map
            // its coordinates back to the selected det bucket before undoing the
            // letterbox scale.
            const float prob_to_input_x = static_cast<float>(det_bucket.width) / static_cast<float>(prob_w);
            const float prob_to_input_y = static_cast<float>(det_bucket.height) / static_cast<float>(prob_h);

            struct PendingCrop
            {
                Rect rect;
                cv::Mat crop;
                int bucket = 0;
            };

            std::vector<PendingCrop> pending;
            pending.reserve(boxes.size());

            for (auto quad : boxes) {
                for (auto& point : quad) {
                    point.x = point.x * prob_to_input_x / det_scale;
                    point.y = point.y * prob_to_input_y / det_scale;
                }

                const int left = std::clamp(
                    static_cast<int>(std::min({ quad[0].x, quad[1].x, quad[2].x, quad[3].x })),
                    0,
                    image.cols - 1);
                const int right = std::clamp(
                    static_cast<int>(std::max({ quad[0].x, quad[1].x, quad[2].x, quad[3].x })),
                    0,
                    image.cols - 1);
                const int top = std::clamp(
                    static_cast<int>(std::min({ quad[0].y, quad[1].y, quad[2].y, quad[3].y })),
                    0,
                    image.rows - 1);
                const int bottom = std::clamp(
                    static_cast<int>(std::max({ quad[0].y, quad[1].y, quad[2].y, quad[3].y })),
                    0,
                    image.rows - 1);
                if (right <= left || bottom <= top) {
                    continue;
                }

                cv::Mat crop = db_postprocess::get_rotate_crop_image(image, quad);
                if (crop.empty() || crop.rows < 4 || crop.cols < 4) {
                    continue;
                }

                const auto selected = select_rec_bucket(crop);
                if (!selected) {
                    if (m_impl->ov_lock_timeout) {
                        return std::nullopt;
                    }
                    m_impl->ov_failed = true;
                    LogError << __FUNCTION__ << "no OpenVINO recognition bucket available for crop";
                    return std::nullopt;
                }
                pending.push_back(
                    PendingCrop { Rect(left, top, right - left, bottom - top), std::move(crop), *selected });
            }

            if (!pending.empty()) {
                // Pre-compiled buckets are already ready above, so one NPU lock
                // covers all crops in this frame without re-entering the mutex.
                const OpenVinoPlugin::NpuLockGuard rec_lock(m_impl->ov_device.starts_with("NPU"));
                if (rec_lock.timed_out()) {
                    m_impl->ov_lock_timeout = true;
                    return std::nullopt;
                }
                for (const auto& item : pending) {
                    float score = 0.0F;
                    std::string text = run_line_with_bucket(item.crop, item.bucket, score, true);
                    if (m_impl->ov_lock_timeout) {
                        return std::nullopt;
                    }
                    if (m_impl->ov_failed) {
                        return std::nullopt;
                    }
                    if (!text.empty()) {
                        raw_results.emplace_back(item.rect, score, std::move(text));
                    }
                }
            }
        }
    }
    catch (const std::exception& e) {
        m_impl->ov_failed = true;
        LogError << __FUNCTION__ << "OpenVINO inference failed:" << e.what();
        return std::nullopt;
    }
    catch (...) {
        m_impl->ov_failed = true;
        LogError << __FUNCTION__ << "OpenVINO inference failed with unknown exception";
        return std::nullopt;
    }

    if (m_impl->ov_failed) {
        return std::nullopt;
    }

    if (raw_results.size() > 1) {
        std::stable_sort(raw_results.begin(), raw_results.end(), [](const Result& lhs, const Result& rhs) {
            if (lhs.rect.y != rhs.rect.y) {
                return lhs.rect.y < rhs.rect.y;
            }
            return lhs.rect.x < rhs.rect.x;
        });
    }

    const auto costs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_time).count();
    std::string class_type = utils::demangle(typeid(*this).name());
    if (!base_roi) {
        LogTrace << class_type << raw_results << (without_det ? "by OCR Rec (OpenVINO)" : "by OCR Pipeline (OpenVINO)")
                 << ", cost" << costs << "ms";
    }
    else {
        std::string output = "[";
        for (std::size_t i = 0; i < raw_results.size(); ++i) {
            if (i != 0) {
                output += ", ";
            }
            output += std::format(
                "{{ text: {}, rect: [ {} ({}), {} ({}), {}, {} ], score: {:.6f} }}",
                raw_results[i].text,
                raw_results[i].rect.x,
                raw_results[i].rect.x + base_roi->x,
                raw_results[i].rect.y,
                raw_results[i].rect.y + base_roi->y,
                raw_results[i].rect.width,
                raw_results[i].rect.height,
                raw_results[i].score);
        }
        output += "]";
        LogTrace << class_type << output << (without_det ? "by OCR Rec (OpenVINO)" : "by OCR Pipeline (OpenVINO)")
                 << ", cost" << costs << "ms";
    }
    return raw_results;
}

} // namespace asst

#endif // __ANDROID__
