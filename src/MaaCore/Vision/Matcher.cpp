#include "Matcher.h"

#include "MaaUtils/NoWarningCV.hpp"

#include "Config/TaskData.h"
#include "Config/TemplResource.h"
#include "MaaUtils/ImageIo.h"
#include "MaskedCcoeffMatcher.h"
#include "Utils/DebugImageHelper.hpp"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

using namespace asst;

namespace asst::matcher_detail
{
// 按模板顺序执行匹配；回调返回 true 时停止，函数返回 false 时表示模板处理失败。
// Match templates in order; stop when the callback returns true, or return false on template processing failure.
template <typename Callback>
bool for_each_match_result(const cv::Mat& image, const MatcherConfig::Params& params, Callback&& callback);
}

Matcher::ResultOpt Matcher::analyze() const
{
    if (m_image.empty() || m_roi.empty()) {
        LogWarn << __FUNCTION__ << "image or roi is empty";
        return std::nullopt;
    }

    // 单结果识别按顺序返回首个达到各自阈值的模板，而不是所有模板中的全局最高分。
    // Single-result matching returns the first template meeting its own threshold, not the global best score.
    ResultOpt result;
    matcher_detail::for_each_match_result(
        make_roi(m_image, m_roi),
        m_params,
        [this, &result](size_t i, const RawResult& raw_result) {
            const auto& [matched, templ, templ_name, path] = raw_result;
            if (matched.empty()) {
                return false;
            }

            double max_val = 0.0;
            cv::Point max_loc(-1, -1);
            bool found_valid = false;
            constexpr float kMaxValid = 1.0f + 1e-5f;
            for (int y = 0; y < matched.rows; ++y) {
                const float* row = matched.ptr<float>(y);
                for (int x = 0; x < matched.cols; ++x) {
                    const float v = row[x];
                    if (v >= 0.0f && v <= kMaxValid) {
                        const double dv = static_cast<double>(v);
                        if (!found_valid || dv > max_val) {
                            max_val = dv;
                            max_loc = cv::Point(x, y);
                            found_valid = true;
                        }
                    }
                }
            }

            Rect rect(max_loc.x + m_roi.x, max_loc.y + m_roi.y, templ.cols, templ.rows);

            double threshold = m_params.templ_thres[i];
            const char* path_tag = path == Matcher::MatchPath::Optimized ? "optimized" : "opencv";
            const auto& method_i = m_params.methods.size() > i ? m_params.methods[i] : MatchMethod::Ccoeff;
            std::string tag = "[";
            tag += path_tag;
            if (method_i == MatchMethod::HSVCount) {
                tag += "|hsv";
            }
            else if (method_i == MatchMethod::RGBCount) {
                tag += "|rgb";
            }
            tag += "]";
            if (m_log_tracing && max_val > 0.5 && max_val > threshold - 0.2) { // 得分太低的肯定不对，没必要打印
                Log.trace("match_templ |", templ_name, tag, "score:", max_val, "rect:", rect, "roi:", m_roi);
#ifdef ASST_DEBUG
                if (!m_params.methods.empty() && m_params.methods[0] == MatchMethod::HSVCount) {
                    const cv::Rect expanded_roi(
                        std::max(rect.x - 200, 0),
                        std::max(rect.y - 50, 0),
                        std::min(rect.width + 400, m_image.cols - std::max(rect.x - 200, 0)),
                        std::min(rect.height + 100, m_image.rows - std::max(rect.y - 50, 0)));
                    cv::Mat cropped = m_image(expanded_roi).clone();
                    const cv::Rect roi_in_cropped(
                        rect.x - expanded_roi.x,
                        rect.y - expanded_roi.y,
                        rect.width,
                        rect.height);
                    cv::rectangle(cropped, roi_in_cropped, cv::Scalar(0, 0, 255), 1);
                    const std::string name = std::filesystem::path(templ_name).stem().string();
                    const std::string text = name + " " + std::to_string(max_val);
                    const cv::Size text_size = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, 0.5, 1, nullptr);
                    const cv::Point text_pos(
                        std::max(roi_in_cropped.x + roi_in_cropped.width / 2 - text_size.width / 2, 0),
                        std::max(roi_in_cropped.y - 5, text_size.height));
                    cv::putText(cropped, text, text_pos, cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(0, 0, 255), 1);

                    const static std::vector<int> jpeg_params = { cv::IMWRITE_JPEG_QUALITY,
                                                                  95,
                                                                  cv::IMWRITE_JPEG_OPTIMIZE,
                                                                  1 };
                    utils::save_debug_image(cropped, utils::path("debug") / "hsv", true, text, "", "jpeg", jpeg_params);
                }
#endif
            }
            else {
                Log.debug("match_templ |", templ_name, tag, "score:", max_val, "rect:", rect, "roi:", m_roi);
            }
            if (max_val < threshold) {
                return false;
            }

            // FIXME: 老接口太难重构了，先弄个这玩意兼容下，后续慢慢全删掉
            m_result.rect = rect;
            m_result.score = max_val;
            m_result.templ_name = templ_name;
            result = m_result;
            return true;
        });

    return result;
}

template <typename Callback>
bool asst::matcher_detail::for_each_match_result(
    const cv::Mat& image,
    const MatcherConfig::Params& params,
    Callback&& callback)
{
    // 图像侧颜色转换按需执行，并在已处理的模板之间复用。
    // Convert image colors lazily and reuse them across processed templates.
    auto ranges_need_gray = [](const MatchTaskInfo::Ranges& ranges) {
        return std::any_of(ranges.begin(), ranges.end(), [](const auto& r) {
            return std::holds_alternative<MatchTaskInfo::GrayRange>(r);
        });
    };
    const bool need_gray = ranges_need_gray(params.mask_ranges) || ranges_need_gray(params.color_scales);

    cv::Mat image_match;
    cv::Mat image_gray;
    if (need_gray) {
        cv::cvtColor(image, image_gray, cv::COLOR_BGR2GRAY);
    }

    cv::Mat image_hsv;

    for (size_t i = 0; i != params.templs.size(); ++i) {
        const auto& ptempl = params.templs[i];
        auto method = MatchMethod::Ccoeff;
        if (params.methods.size() <= i) {
            Log.warn("methods is empty, use default method: Ccoeff");
        }
        else {
            method = params.methods[i];
        }

        if (method == MatchMethod::Invalid) {
            Log.error(__FUNCTION__, "| invalid method");
            return false;
        }

        cv::Mat templ;
        std::string templ_name;

        if (std::holds_alternative<std::string>(ptempl)) {
            templ_name = std::get<std::string>(ptempl);
            if (templ_name == "empty.png") {
                LogError << __FUNCTION__ << "| template is empty.png";
            }
            templ = TemplResource::get_instance().get_templ(templ_name);
        }
        else if (std::holds_alternative<cv::Mat>(ptempl)) {
            templ = std::get<cv::Mat>(ptempl);
        }
        else {
            Log.error("templ is none");
        }

        if (templ.empty()) {
            Log.error("templ is empty!", templ_name);
#ifdef ASST_DEBUG
            throw std::runtime_error("templ is empty: " + templ_name);
#else
            return false;
#endif
        }

        if (templ.cols > image.cols || templ.rows > image.rows) {
            Log.error(
                "templ size is too large",
                templ_name,
                "image size:",
                image.cols,
                image.rows,
                "templ size:",
                templ.cols,
                templ.rows);
            return false;
        }

        const bool is_color_count = (method == MatchMethod::RGBCount || method == MatchMethod::HSVCount);
        const bool skip_template_match = is_color_count && params.pure_color;

        cv::Mat matched;
        auto match_path = Matcher::MatchPath::OpenCV;
        cv::Mat templ_match, templ_count, templ_gray;
        if (!skip_template_match || method == MatchMethod::RGBCount) {
            if (image_match.empty()) {
                cv::cvtColor(image, image_match, cv::COLOR_BGR2RGB);
            }
            cv::cvtColor(templ, templ_match, cv::COLOR_BGR2RGB);
        }
        if (!image_gray.empty()) {
            cv::cvtColor(templ, templ_gray, cv::COLOR_BGR2GRAY);
        }

        cv::Mat image_count;
        if (method == MatchMethod::HSVCount) {
            if (image_hsv.empty()) {
                cv::cvtColor(image, image_hsv, cv::COLOR_BGR2HSV);
            }
            image_count = image_hsv;
            cv::cvtColor(templ, templ_count, cv::COLOR_BGR2HSV);
        }
        else if (method == MatchMethod::RGBCount) {
            image_count = image_match;
            templ_count = templ_match;
        }

        // 目前所有的匹配都是用 TM_CCOEFF_NORMED
        int match_algorithm = cv::TM_CCOEFF_NORMED;

        auto calc_mask = [&templ_name](
                             const MatchTaskInfo::Ranges& mask_ranges,
                             const cv::Mat& src,
                             const cv::Mat& src_gray,
                             bool with_close) -> std::optional<cv::Mat> {
            // Union all masks, not intersection
            cv::Mat mask;
            for (const auto& range : mask_ranges) {
                cv::Mat current_mask;
                if (std::holds_alternative<MatchTaskInfo::GrayRange>(range)) {
                    const auto& gray_range = std::get<MatchTaskInfo::GrayRange>(range);
                    cv::inRange(src_gray, gray_range.first, gray_range.second, current_mask);
                }
                else if (std::holds_alternative<MatchTaskInfo::ColorRange>(range)) {
                    const auto& color_range = std::get<MatchTaskInfo::ColorRange>(range);
                    cv::inRange(src, color_range.first, color_range.second, current_mask);
                }
                else {
                    Log.error("The task with template", templ_name, "holds invalid mask range");
                    return std::nullopt;
                }
                if (mask.empty()) {
                    mask = std::move(current_mask);
                }
                else {
                    cv::bitwise_or(mask, current_mask, mask);
                }
            }
            if (mask.empty()) {
                mask = cv::Mat::zeros(src.size(), CV_8UC1);
            }

            if (with_close) {
                cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
                cv::morphologyEx(mask, mask, cv::MORPH_CLOSE, kernel);
            }
            return mask;
        };

        if (skip_template_match) {
            // pure_color 模式下模板匹配结果会被忽略，直接跳到下面的数色阶段
        }
        else if (params.mask_ranges.empty()) {
            cv::matchTemplate(image_match, templ_match, matched, match_algorithm);
        }
        else {
            // match 时使用的 mask_range 当作 RGB 的
            auto mask_opt = calc_mask(
                params.mask_ranges,
                params.mask_src ? image_match : templ_match,
                params.mask_src ? image_gray : templ_gray,
                params.mask_close);
            if (!mask_opt) {
                return false;
            }
            // mask_src=false 时 mask 完全由模板决定，用 FFT 路径替代标量滑窗
            if (!params.mask_src) {
                const int mask_pixels = cv::countNonZero(mask_opt.value());
                if (mask_pixels == mask_opt.value().rows * mask_opt.value().cols) {
                    cv::matchTemplate(image_match, templ_match, matched, match_algorithm);
                }
                else if (
                    MaskedCcoeffMatcher::should_fallback_to_opencv(
                        mask_pixels,
                        (image_match.rows - templ_match.rows + 1) * (image_match.cols - templ_match.cols + 1))) {
                    // matched 保持 empty，统一落到下面的 OpenCV masked matchTemplate
                }
                else {
                    auto& masked_ccoeff_matcher = MaskedCcoeffMatcher::get_instance();
                    const uint64_t templ_revision = TemplResource::get_instance().revision();
                    masked_ccoeff_matcher.sync_cache_revision(templ_revision);

                    // cache key：templ_name + mask_ranges
                    // 资源模板绑定 revision；cv::Mat 模板使用 row-wise 内容 hash
                    std::string fft_key = templ_name.empty()
                                              ? MaskedCcoeffMatcher::make_mat_cache_key(templ)
                                              : "res:" + std::to_string(templ_revision) + ":" + templ_name;
                    for (const auto& r : params.mask_ranges) {
                        if (std::holds_alternative<MatchTaskInfo::GrayRange>(r)) {
                            const auto& g = std::get<MatchTaskInfo::GrayRange>(r);
                            fft_key += ":G" + std::to_string(g.first) + '_' + std::to_string(g.second);
                        }
                        else if (std::holds_alternative<MatchTaskInfo::ColorRange>(r)) {
                            const auto& col = std::get<MatchTaskInfo::ColorRange>(r);
                            fft_key += ":C";
                            for (auto v : col.first) {
                                fft_key += std::to_string(v) + ',';
                            }
                            fft_key += '_';
                            for (auto v : col.second) {
                                fft_key += std::to_string(v) + ',';
                            }
                        }
                    }
                    fft_key += params.mask_close ? ":1" : ":0";

                    matched =
                        masked_ccoeff_matcher.match(image_match, templ_match, mask_opt.value(), fft_key, mask_pixels);
                    if (!matched.empty()) {
                        match_path = Matcher::MatchPath::Optimized;
                    }
                }
            }
            if (matched.empty()) {
                cv::matchTemplate(image_match, templ_match, matched, match_algorithm, mask_opt.value());
                match_path = Matcher::MatchPath::OpenCV;
            }
        }

        if (is_color_count) {
            auto templ_active_opt = calc_mask(params.color_scales, templ_count, templ_gray, params.color_close);
            auto image_active_opt = calc_mask(params.color_scales, image_count, image_gray, params.color_close);
            if (!image_active_opt || !templ_active_opt) [[unlikely]] {
                return false;
            }
            cv::Mat templ_active = std::move(templ_active_opt).value();
            cv::Mat image_active = std::move(image_active_opt).value();

            cv::threshold(templ_active, templ_active, 1, 1, cv::THRESH_BINARY);
            cv::threshold(image_active, image_active, 1, 1, cv::THRESH_BINARY);
            // tp = image_active 与 templ_active 的共激活像素数（TM_CCORR 当 count 用）
            cv::Mat tp;
            const int tp_fn = cv::countNonZero(templ_active);
            cv::matchTemplate(image_active, templ_active, tp, cv::TM_CCORR);
            // sum_active = 每个窗口内 image_active 的总激活数；直接对 CV_8UC1 求 CV_32S 积分图，
            // 并单遍融合 F1 计算与 matched 点积，省去 7 份中间矩阵分配
            cv::Mat integ;
            cv::integral(image_active, integ, CV_32S);
            const int kh = templ_active.rows, kw = templ_active.cols;
            if (skip_template_match) {
                matched.create(tp.rows, tp.cols, CV_32F);
            }
            for (int y = 0; y < tp.rows; ++y) {
                const float* tp_p = tp.ptr<float>(y);
                const int32_t* top_p = integ.ptr<int32_t>(y);
                const int32_t* bot_p = integ.ptr<int32_t>(y + kh);
                float* dst_p = matched.ptr<float>(y);
                for (int x = 0; x < tp.cols; ++x) {
                    const int32_t sum_active = bot_p[x + kw] - bot_p[x] - top_p[x + kw] + top_p[x];
                    const int32_t denom = sum_active + tp_fn;
                    const float f1 =
                        denom != 0 ? static_cast<float>(2 * cv::saturate_cast<int>(tp_p[x])) / static_cast<float>(denom)
                                   : 0.0f;
                    dst_p[x] = skip_template_match ? f1 : (dst_p[x] * f1);
                }
            }
        }
        if (callback(
                i,
                Matcher::RawResult {
                    .matched = matched,
                    .templ = templ,
                    .templ_name = templ_name,
                    .path = match_path,
                })) {
            return true;
        }
    }
    return true;
}

std::vector<Matcher::RawResult> Matcher::preproc_and_match(const cv::Mat& image, const MatcherConfig::Params& params)
{
    // MultiMatcher 和 BlackFlow 依赖全部模板结果，因此这里始终遍历到底，不使用单结果提前退出。
    // MultiMatcher and BlackFlow require every template result, so this interface always traverses all templates.
    std::vector<RawResult> results;
    if (!matcher_detail::for_each_match_result(image, params, [&results](size_t, RawResult result) {
            results.emplace_back(std::move(result));
            return false;
        })) {
        // 丢弃错误前的部分结果，保持原公共接口在任一模板失败时返回空数组的约定。
        // Discard partial results to preserve the public interface's empty-on-error contract.
        return {};
    }
    return results;
}
