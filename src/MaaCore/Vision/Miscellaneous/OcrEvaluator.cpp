#include "OcrEvaluator.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>

#include "MaaUtils/ImageIo.h"
#include "Utils/Logger.hpp"
#include "Utils/WorkingDir.hpp"
#include "Vision/OCRer.h"

namespace asst
{
static bool has_non_finite_score(const OCRer::RawCache& raw_cache)
{
    for (const auto& entry : raw_cache.entries) {
        for (const auto& res : entry.results) {
            if (!std::isfinite(res.score)) {
                return true;
            }
        }
    }
    return false;
}

std::optional<cv::Mat> OcrEvaluator::load_eval_image(const std::string& utf8_path)
{
    cv::Mat image = MAA_NS::imread(utils::path(utf8_path));
    if (image.empty()) {
        LogError << __FUNCTION__ << "failed to load image:" << utf8_path;
        return std::nullopt;
    }
    if (image.cols * 9 != image.rows * 16) {
        // 线上遇到非 16:9 截图会直接报 Unsupported resolution，这里拉伸后仍可评估，
        // 但结果与该分辨率的线上行为没有可比性
        LogWarn << __FUNCTION__ << "image is not 16:9, will be stretched to 1280x720:" << utf8_path;
    }
    if (image.cols != 1280 || image.rows != 720) {
        cv::resize(image, image, { 1280, 720 }, 0, 0, cv::INTER_AREA);
    }
    return image;
}

OcrEvalOutcome OcrEvaluator::eval_case(const OcrEvalCase& eval_case, OcrPack* ocr_pack)
{
    OcrEvalOutcome outcome;
    OcrPack& pack = ocr_pack != nullptr ? *ocr_pack
                                        : (eval_case.use_char_model ? static_cast<OcrPack&>(CharOcr::get_instance())
                                                                    : WordOcr::get_instance());

    auto start = std::chrono::steady_clock::now();
    bool measured = false;
    try {
        auto image_opt = load_eval_image(eval_case.image_path);
        if (!image_opt) {
            outcome.error = "failed to load image";
            outcome.runtime_status = pack.runtime_status();
            return outcome;
        }

        start = std::chrono::steady_clock::now();
        measured = true;

        // 不设 required/replace，返回 OCR 引擎原始识别文本，确保兼容校验直面模型输出
        OCRer analyzer(*image_opt, eval_case.roi);
        if (ocr_pack != nullptr) {
            analyzer.set_ocr_pack(ocr_pack);
        }
        analyzer.set_use_char_model(eval_case.use_char_model);
        analyzer.set_without_det(eval_case.without_det);
        OCRer::RawCache raw_cache;
        auto results_opt = analyzer.analyze(&raw_cache);
        if (raw_cache.entries.empty()) {
            outcome.error = "OCR ROI is empty";
        }
        else if (!pack.last_recognize_ok()) {
            outcome.error =
                pack.last_recognize_error().empty() ? "OCR recognition failed" : pack.last_recognize_error();
        }
        else if (has_non_finite_score(raw_cache)) {
            outcome.error = "non-finite OCR score detected";
        }
        else {
            if (results_opt) {
                outcome.results = std::move(*results_opt);
            }
            outcome.ok = true;
        }
    }
    catch (const std::exception& e) {
        LogError << __FUNCTION__ << eval_case.image_path << e.what();
        outcome.error = e.what();
    }
    catch (...) {
        LogError << __FUNCTION__ << eval_case.image_path << "unknown exception";
        outcome.error = "unknown exception";
    }

    if (measured) {
        outcome.elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    }
    outcome.runtime_status = pack.runtime_status();
    return outcome;
}

json::object OcrEvaluator::runtime_status_to_json(const OcrRuntimeStatus& status)
{
    return json::object {
        { "active_backend", std::string(ocr_runtime_backend_name(status.active_backend)) },
        { "fell_back_to_cpu", status.fell_back_to_cpu },
        { "fallback_reason", status.fallback_reason },
    };
}

bool OcrEvaluator::run_batch_json(
    const std::string& request_json,
    const std::function<void(AsstMsg, const json::value&)>& emit)
{
    LogTraceFunction;

    using namespace utils::path_literals;

    auto parsed_opt = json::parse(request_json);
    if (!parsed_opt || !parsed_opt->is_object()) {
        LogError << __FUNCTION__ << "invalid request json";
        return false;
    }

    const auto& req = *parsed_opt;
    auto res_dir_opt = req.find<std::string>("resource_dir");
    if (!res_dir_opt || res_dir_opt->empty()) {
        LogError << __FUNCTION__ << "resource_dir is required";
        return false;
    }

    std::filesystem::path raw_res = std::filesystem::absolute(utils::path(*res_dir_opt));
    std::filesystem::path res_dir =
        std::filesystem::exists(raw_res / "PaddleOCR"_p) ? raw_res : (raw_res / "resource"_p);
    if (!std::filesystem::exists(res_dir / "PaddleOCR"_p)) {
        LogError << __FUNCTION__ << "PaddleOCR directory not found under:" << raw_res;
        return false;
    }

    if (UserDir.empty()) {
        UserDir.set(res_dir.parent_path());
    }
    if (ResDir.empty()) {
        ResDir.set(res_dir);
    }

    const std::string global_client = req.get("global_client", "");
    std::filesystem::path override_word_dir;
    if (!global_client.empty()) {
        const auto candidate = res_dir / "global"_p / utils::path(global_client) / "resource"_p / "PaddleOCR"_p;
        if (std::filesystem::exists(candidate)) {
            override_word_dir = candidate;
        }
    }

    auto cases_val_opt = req.find("cases");
    if (!cases_val_opt || !cases_val_opt->is_array() || cases_val_opt->as_array().empty()) {
        LogError << __FUNCTION__ << "cases array is required";
        return false;
    }

    std::vector<OcrEvalCase> cases;
    bool need_word = false;
    bool need_char = false;

    for (const auto& item : cases_val_opt->as_array()) {
        if (!item.is_object()) {
            LogError << __FUNCTION__ << "invalid case item";
            return false;
        }
        auto image_opt = item.find<std::string>("image");
        if (!image_opt || image_opt->empty()) {
            LogError << __FUNCTION__ << "case image is required";
            return false;
        }

        OcrEvalCase c;
        c.id = item.get("id", *image_opt);
        std::filesystem::path img_path = utils::path(*image_opt);
        if (!img_path.is_absolute()) {
            img_path = res_dir / img_path;
        }
        c.image_path = utils::path_to_utf8_string(img_path);

        if (item.contains("roi")) {
            auto roi_opt = item.find<Rect>("roi");
            if (!roi_opt) {
                LogError << __FUNCTION__ << "invalid roi for case:" << c.id;
                return false;
            }
            c.roi = *roi_opt;
        }

        c.use_char_model = item.get("use_char_model", false);
        c.without_det = item.get("without_det", false);

        need_word = need_word || !c.use_char_model;
        need_char = need_char || c.use_char_model;
        cases.emplace_back(std::move(c));
    }

    auto apply_configured_device = [](OcrPack& dst, const OcrPack& src) {
        if (const auto& selector = src.gpu_selector()) {
            dst.use_gpu(*selector);
        }
        else {
            dst.use_cpu();
        }
    };

    std::unique_ptr<OcrPack> word_ocr;
    if (need_word) {
        word_ocr = std::make_unique<OcrPack>();
        apply_configured_device(*word_ocr, WordOcr::get_instance());
        const auto word_dir = res_dir / "PaddleOCR"_p;
        if (!word_ocr->load_with_override(word_dir, override_word_dir)) {
            LogError << __FUNCTION__ << "failed to load WordOcr from:" << word_dir;
            return false;
        }
    }

    std::unique_ptr<OcrPack> char_ocr;
    if (need_char) {
        char_ocr = std::make_unique<OcrPack>();
        apply_configured_device(*char_ocr, CharOcr::get_instance());
        const auto char_dir = res_dir / "PaddleCharOCR"_p;
        if (!char_ocr->load(char_dir)) {
            LogError << __FUNCTION__ << "failed to load CharOcr from:" << char_dir;
            return false;
        }
    }

    bool all_ok = true;
    const size_t total = cases.size();
    for (size_t i = 0; i < total; ++i) {
        const auto& c = cases[i];
        OcrPack* target_pack = c.use_char_model ? char_ocr.get() : word_ocr.get();
        OcrEvalOutcome outcome = eval_case(c, target_pack);
        if (!outcome.ok) {
            all_ok = false;
        }

        json::array results;
        for (const auto& r : outcome.results) {
            results.emplace_back(
                json::object {
                    { "text", r.text },
                    { "score", r.score },
                    { "rect", static_cast<json::value>(r.rect) },
                });
        }

        json::object detail {
            { "id", c.id },
            { "image", c.image_path },
            { "index", i },
            { "total", total },
            { "use_char_model", c.use_char_model },
            { "without_det", c.without_det },
            { "ok", outcome.ok },
            { "elapsed_ms", outcome.elapsed_ms },
            { "active_backend", std::string(ocr_runtime_backend_name(outcome.runtime_status.active_backend)) },
            { "fell_back_to_cpu", outcome.runtime_status.fell_back_to_cpu },
            { "fallback_reason", outcome.runtime_status.fallback_reason },
            { "results", std::move(results) },
        };
        if (!outcome.error.empty()) {
            detail["error"] = outcome.error;
        }

        if (emit) {
            emit(
                AsstMsg::SubTaskExtraInfo,
                json::object {
                    { "what", "OcrEvalItem" },
                    { "details", std::move(detail) },
                });
        }
    }

    if (emit) {
        json::object summary {
            { "total", total },
            { "all_ok", all_ok },
        };
        if (word_ocr) {
            summary["word_ocr"] = runtime_status_to_json(word_ocr->runtime_status());
        }
        if (char_ocr) {
            summary["char_ocr"] = runtime_status_to_json(char_ocr->runtime_status());
        }
        emit(
            AsstMsg::SubTaskExtraInfo,
            json::object {
                { "what", "OcrEvalSummary" },
                { "details", std::move(summary) },
            });
    }

    return all_ok;
}
} // namespace asst
