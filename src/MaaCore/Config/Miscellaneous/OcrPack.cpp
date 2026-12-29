#ifndef __ANDROID__

#include "OcrPack.h"

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#include "Config/GpuDeviceError.h"
#include "Config/WebGpuDevice.h"
#ifdef _WIN32
#if __has_include(<onnxruntime_c_api.h>)
#include <onnxruntime_c_api.h>
#elif __has_include(<onnxruntime/onnxruntime_c_api.h>)
#include <onnxruntime/onnxruntime_c_api.h>
#else
#include <onnxruntime/core/session/onnxruntime_c_api.h>
#endif
#endif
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
#include <ranges>

namespace asst
{

#ifdef _WIN32
static bool is_directml_provider_available()
{
    const OrtApi* api = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (api == nullptr) {
        LogError << __FUNCTION__ << "| failed to get the onnxruntime C API";
        return false;
    }

    char** providers = nullptr;
    int provider_count = 0;
    if (OrtStatus* status = api->GetAvailableProviders(&providers, &provider_count)) {
        LogError << __FUNCTION__
                 << "| failed to query onnxruntime execution providers:" << api->GetErrorMessage(status);
        api->ReleaseStatus(status);
        return false;
    }

    bool has_dml = false;
    for (int index = 0; index < provider_count; ++index) {
        if (std::string_view(providers[index]) == "DmlExecutionProvider") {
            has_dml = true;
            break;
        }
    }
    if (OrtStatus* status = api->ReleaseAvailableProviders(providers, provider_count)) {
        api->ReleaseStatus(status);
    }
    return has_dml;
}
#endif

struct OcrPack::Impl
{
    std::unique_ptr<fastdeploy::vision::ocr::DBDetector> det;
    std::unique_ptr<fastdeploy::vision::ocr::Recognizer> rec;
    std::unique_ptr<fastdeploy::pipeline::PPOCRv6> ocr;

    std::filesystem::path det_model_path;
    std::filesystem::path rec_model_path;
    std::filesystem::path rec_label_path;

    // WebGPU 的 Dawn instance/device 句柄，生命周期需覆盖会话创建（见 WebGpuDevice.h）
    std::unordered_map<std::string, std::string> webgpu_options;
};

OcrPack::OcrPack() :
    m_impl(std::make_unique<Impl>())
{
}

OcrPack::~OcrPack()
{
    LogTraceFunction;
    if (m_impl) {
        // FIXME: intentionally leak fastdeploy objects at process exit to avoid
        // static-destruction crashes (e.g. double free or ORT mutex lock failed)
        (void)m_impl->det.release();
        (void)m_impl->rec.release();
        (void)m_impl->ocr.release();
    }
}

void OcrPack::use_cpu()
{
    if (!m_gpu_selector && !m_gpu_active) {
        return;
    }

    release_models();
    m_gpu_selector = std::nullopt;
    m_gpu_active = false;
    m_runtime_status = {};
}

void OcrPack::use_gpu(GpuDeviceSelector selector)
{
    if (m_gpu_selector == selector) {
        return;
    }

    release_models();
    m_gpu_selector = std::move(selector);
    m_gpu_active = false;
    m_runtime_status = {};
}

bool OcrPack::apply_model_paths(const std::filesystem::path& path)
{
    using namespace asst::utils::path_literals;
    bool path_changed = false;
    const auto det_dir = path / "det"_p;
    const auto det_model_file = det_dir / "inference.onnx"_p;

    if (std::filesystem::exists(det_model_file) && m_impl->det_model_path != det_model_file) {
        m_impl->det_model_path = det_model_file;
        path_changed = true;
    }
    else if (m_impl->det_model_path.empty()) {
        const auto fallback_det_file = path.parent_path() / "PaddleOCR" / "det" / "inference.onnx"_p;
        if (std::filesystem::exists(fallback_det_file)) {
            m_impl->det_model_path = fallback_det_file;
            path_changed = true;
        }
    }

    const auto rec_dir = path / "rec"_p;
    const auto rec_model_file = rec_dir / "inference.onnx"_p;
    const auto rec_label_file = rec_dir / "keys.txt"_p;

    if (std::filesystem::exists(rec_model_file) && m_impl->rec_model_path != rec_model_file) {
        m_impl->rec_model_path = rec_model_file;
        path_changed = true;
    }
    if (std::filesystem::exists(rec_label_file) && m_impl->rec_label_path != rec_label_file) {
        m_impl->rec_label_path = rec_label_file;
        path_changed = true;
    }

    if (path_changed) {
        release_models();
        m_gpu_active = false;
        m_runtime_status = {};
    }

    return !m_impl->det_model_path.empty() && !m_impl->rec_model_path.empty() && !m_impl->rec_label_path.empty();
}

bool OcrPack::finalize_load()
{
    if (m_impl->det && m_impl->rec) {
        m_impl->ocr = std::make_unique<fastdeploy::pipeline::PPOCRv6>(m_impl->det.get(), m_impl->rec.get());
    }

    const bool paths_ready =
        !m_impl->det_model_path.empty() && !m_impl->rec_model_path.empty() && !m_impl->rec_label_path.empty();
    if (!paths_ready) {
        return false;
    }

    // WebGPU 的 shader 编译发生在 session 的第一次推理上。这里在资源加载阶段就把
    // session 建好并预热（check_and_load 内部会预热），避免这笔开销落在第一次识别上。
    // 初始化失败时 check_and_load 会退回 CPU，不把整次资源加载标成失败。
    // 其它后端保持原来的懒加载行为。
    if (m_gpu_selector && m_gpu_selector->backend() == InferenceBackend::WebGPU) {
        return check_and_load();
    }

    return true;
}

bool OcrPack::load(const std::filesystem::path& path)
{
    LogInfo << __FUNCTION__ << "path:" << format_log_path(path);

    apply_model_paths(path);
    return finalize_load();
}

bool OcrPack::load_with_override(const std::filesystem::path& base_path, const std::filesystem::path& override_path)
{
    LogInfo << __FUNCTION__ << "base:" << format_log_path(base_path);
    apply_model_paths(base_path);
    if (!override_path.empty() && std::filesystem::exists(override_path)) {
        LogInfo << __FUNCTION__ << "override:" << format_log_path(override_path);
        apply_model_paths(override_path);
    }
    return finalize_load();
}

OcrPack::ResultsVec OcrPack::recognize(const cv::Mat& image, bool without_det, const std::optional<Rect>& base_roi)
{
    m_last_recognize_ok = true;
    m_last_recognize_error.clear();

    if (!check_and_load()) {
        m_last_recognize_ok = false;
        m_last_recognize_error = m_runtime_status.fallback_reason.empty() ? "OCR pipeline initialization failed"
                                                                          : m_runtime_status.fallback_reason;
        LogError << __FUNCTION__ << "check_and_load failed:" << m_last_recognize_error;
        return {};
    }

    fastdeploy::vision::OCRResult ocr_result;

    // 注意：使用 DirectML 时，调试器下会出现大量 _com_error 异常
    // 不影响程序运行但会导致调试器频繁中断，造成响应停顿
    // 即使禁用 C++ 的 "_com_error" 异常中断，调试器仍可能频繁中断
    // 推荐在挂调试器的情况下禁用 GPU 推理
    // 或等待两轮 Predict 卡个几十秒之后正常运行
    const bool is_webgpu = m_runtime_status.active_backend == OcrRuntimeBackend::WebGPU;
    const GpuDeviceSelector* selector = m_gpu_selector ? &*m_gpu_selector : nullptr;
    if (is_webgpu) {
        // 推理前先检测 Dawn 设备状态，避免失效后进入 ORT WebGPU Upload 对空映射指针执行 memcpy。
        throw_if_webgpu_device_lost(selector);
    }

    auto start_time = std::chrono::steady_clock::now();
    bool predicted = false;
    try {
        if (!without_det) {
            predicted = m_impl->ocr->Predict(image, &ocr_result);
        }
        else {
            std::string rec_text;
            float rec_score = 0;
            predicted = m_impl->rec->Predict(image, &rec_text, &rec_score);
            if (predicted) {
                ocr_result.text.emplace_back(std::move(rec_text));
                ocr_result.rec_scores.emplace_back(rec_score);
            }
        }
    }
    catch (const std::exception& e) {
        if (is_webgpu) {
            try {
                throw_if_webgpu_device_lost(selector);
            }
            catch (const GpuDeviceRemovedException&) {
                LogError << __FUNCTION__ << "underlying OCR inference exception before device-lost throw:" << e.what();
                throw;
            }
        }
        throw;
    }

    if (!predicted) {
        if (is_webgpu) {
            // FastDeploy 会捕获 session_.Run 抛出的异常并转为 false，这里补查设备丢失状态。
            throw_if_webgpu_device_lost(selector);
        }
        m_last_recognize_ok = false;
        m_last_recognize_error = without_det ? "OCR recognizer inference failed" : "OCR pipeline inference failed";
        LogError << __FUNCTION__ << m_last_recognize_error;
        return {};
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
        Log.trace(class_type, raw_results, without_det ? "by OCR Rec" : "by OCR Pipeline", ", cost", costs, "ms");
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
        Log.trace(class_type, output, without_det ? "by OCR Rec" : "by OCR Pipeline", ", cost", costs, "ms");
    }
    return raw_results;
}

bool OcrPack::pipeline_ready() const
{
    return m_impl->det && m_impl->det->Initialized() && m_impl->rec && m_impl->rec->Initialized() && m_impl->ocr &&
           m_impl->ocr->Initialized();
}

void OcrPack::release_models()
{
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
    m_runtime_status = {};

    if (create_pipeline(false)) {
        return true;
    }

    // 只在 GPU 会话已经配上、但建模型失败时再试一次 CPU。
    // 设备解析失败时 create_pipeline 自己就会落到 CPU，这里不再重试。
    if (!m_gpu_active) {
        return false;
    }

    const std::string gpu_failure_reason =
        m_runtime_status.fallback_reason.empty() ? "GPU OCR init failed" : m_runtime_status.fallback_reason;
    Log.error(__FUNCTION__, "| GPU OCR init failed, falling back to CPU");
    m_gpu_active = false;
    if (!create_pipeline(true)) {
        return false;
    }

    m_runtime_status.active_backend = OcrRuntimeBackend::Cpu;
    m_runtime_status.fell_back_to_cpu = true;
    m_runtime_status.fallback_reason = gpu_failure_reason;
    return true;
}

bool OcrPack::create_pipeline(bool force_cpu)
{
    // 先按当前 m_gpu_active 释放上一轮残留。GPU 对象在这里被泄漏，
    // 随后标志清掉，本轮从 CPU 状态开始配。
    release_models();
    m_gpu_active = false;
    m_runtime_status = {};
    OcrRuntimeBackend configured_backend = OcrRuntimeBackend::Cpu;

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

    if (!force_cpu) {
        if (backend == InferenceBackend::WebGPU) {
            if (!device_id) {
                m_runtime_status.fell_back_to_cpu = true;
                m_runtime_status.fallback_reason = "failed to resolve the configured WebGPU device";
                Log.error(__FUNCTION__, "| failed to resolve the configured WebGPU device, falling back to CPU");
            }
            else if (auto webgpu_options = make_webgpu_provider_options(*m_gpu_selector); webgpu_options) {
                m_gpu_active = true;
                configured_backend = OcrRuntimeBackend::WebGPU;
                // FastDeploy 建 OrtSessionOptions 时只给 deviceId 不满足 WebGPU EP 的要求（见 WebGpuDevice.h），
                // 这里接管会话配置，把 Dawn 的 instance/device 一并交给 WebGPU EP。
                // UseWebGPU 的参数只是适配器序号；真正的 ORT context id 在 webgpu_options 里。
                m_impl->webgpu_options = std::move(*webgpu_options);
                const auto configure_session = [](OrtSessionOptions* options, void* data) {
                    if (!configure_webgpu_session(options, data)) {
                        // FastDeploy aborts when this callback returns false. Unwind to the CPU retry instead.
                        throw std::runtime_error("Failed to configure the OCR WebGPU execution provider");
                    }
                    return true;
                };
                det_option.ort_option.configure_session_callback = configure_session;
                det_option.ort_option.configure_session_callback_data = &m_impl->webgpu_options;
                rec_option.ort_option.configure_session_callback = configure_session;
                rec_option.ort_option.configure_session_callback_data = &m_impl->webgpu_options;
                det_option.UseWebGPU(*device_id);
                rec_option.UseWebGPU(*device_id);
                Log.info(__FUNCTION__, "| FastDeploy WebGPU mode with device", *device_id);
            }
            else {
                m_runtime_status.fell_back_to_cpu = true;
                m_runtime_status.fallback_reason = "failed to prepare the WebGPU execution provider";
                Log.error(__FUNCTION__, "| failed to prepare the WebGPU execution provider, falling back to CPU");
            }
        }
#ifdef _WIN32
        else if (device_id) {
            // FastDeploy 在 DmlExecutionProvider 不可用时会静默切回 CPU 并继续初始化成功，
            // 先查 ORT 可用执行提供程序，避免把实际运行在 CPU 上的会话误报为 DirectML。
            if (is_directml_provider_available()) {
                m_gpu_active = true;
                configured_backend = OcrRuntimeBackend::DirectML;
                det_option.UseDirectML(*device_id);
                rec_option.UseDirectML(*device_id);
                Log.info(__FUNCTION__, "| FastDeploy DirectML mode with device", *device_id);
            }
            else {
                m_runtime_status.fell_back_to_cpu = true;
                m_runtime_status.fallback_reason = "DirectML execution provider is unavailable";
                LogError << __FUNCTION__ << "| DirectML execution provider is unavailable, falling back to CPU";
            }
        }
#endif
        else if (backend == InferenceBackend::DirectML) {
            m_runtime_status.fell_back_to_cpu = true;
#ifdef _WIN32
            m_runtime_status.fallback_reason = "failed to resolve the configured DirectML device";
            Log.error(__FUNCTION__, "| failed to resolve the configured DirectML device, falling back to CPU");
#else
            m_runtime_status.fallback_reason = "DirectML backend is only available on Windows";
            Log.error(__FUNCTION__, "| DirectML backend is only available on Windows, falling back to CPU");
#endif
        }
        else if (m_gpu_selector) {
            m_runtime_status.fell_back_to_cpu = true;
            m_runtime_status.fallback_reason = device_id ? "GPU backend is not available for the configured selector"
                                                         : "failed to resolve the configured GPU";
            Log.error(__FUNCTION__, "|", m_runtime_status.fallback_reason, ", falling back to CPU");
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
        Log.info(__FUNCTION__, "| FastDeploy CPU mode with", cpu_threads, "threads");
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
        m_runtime_status.fallback_reason = e.what();
        Log.error(__FUNCTION__, "| failed to create OCR pipeline:", e.what());
        release_models();
        return false;
    }
    catch (...) {
        m_runtime_status.fallback_reason = "unknown exception while creating OCR pipeline";
        Log.error(__FUNCTION__, "| failed to create OCR pipeline: unknown exception");
        release_models();
        return false;
    }

    const bool det_inited = m_impl->det && m_impl->det->Initialized();
    const bool rec_inited = m_impl->rec && m_impl->rec->Initialized();
    const bool ocr_inited = m_impl->ocr && m_impl->ocr->Initialized();
    Log.info("det", det_inited, "rec", rec_inited, "ocr", ocr_inited);

    if (!pipeline_ready()) {
        m_runtime_status.fallback_reason = "OCR pipeline is not initialized";
        Log.error(__FUNCTION__, "| OCR pipeline is not initialized");
        release_models();
        return false;
    }

    if (m_gpu_active && backend == InferenceBackend::WebGPU && !warmup()) {
        m_runtime_status.fallback_reason = "WebGPU warmup failed";
        Log.error(__FUNCTION__, "| WebGPU warmup failed, falling back to CPU");
        release_models();
        return false;
    }

    m_runtime_status.active_backend = configured_backend;
    return true;
}

bool OcrPack::warmup()
{
    LogTraceFunction;

    // WebGPU compiles its shaders on the first inference of a session (a few
    // hundred ms per model). One dummy inference per model moves that cost into
    // the loading phase instead of the first recognition.
    const GpuDeviceSelector* selector = m_gpu_selector ? &*m_gpu_selector : nullptr;
    try {
        throw_if_webgpu_device_lost(selector);
        const cv::Mat det_dummy = cv::Mat::zeros(960, 960, CV_8UC3);
        std::vector<std::array<int, 8>> boxes;
        if (!m_impl->det->Predict(det_dummy, &boxes)) {
            Log.warn(__FUNCTION__, "| det warmup failed");
            return false;
        }

        throw_if_webgpu_device_lost(selector);
        const cv::Mat rec_dummy = cv::Mat::zeros(48, 320, CV_8UC3);
        std::string text;
        float score = 0.0F;
        if (!m_impl->rec->Predict(rec_dummy, &text, &score)) {
            Log.warn(__FUNCTION__, "| rec warmup failed");
            return false;
        }
    }
    catch (const std::exception& e) {
        Log.warn(__FUNCTION__, "| warmup failed:", e.what());
        return false;
    }
    catch (...) {
        Log.warn(__FUNCTION__, "| warmup failed: unknown exception");
        return false;
    }

    return true;
}

} // namespace asst

#endif // __ANDROID__
