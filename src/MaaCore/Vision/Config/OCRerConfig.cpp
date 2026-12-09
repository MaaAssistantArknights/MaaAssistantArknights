#include "OCRerConfig.h"

#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"
#include "MaaUtils/NoWarningCV.hpp"

using namespace asst;

void OCRerConfig::set_params(Params params)
{
    m_params = std::move(params);
}

cv::Mat OCRerConfig::make_color_mask(const cv::Mat& image, const OcrColorFilter& filter)
{
    cv::Mat converted = image;
    if (filter.color_space == OcrColorFilter::ColorSpace::Gray) {
        if (image.channels() != 1) {
            cv::cvtColor(image, converted, cv::COLOR_BGR2GRAY);
        }
    }
    else {
        if (image.channels() == 4) {
            cv::cvtColor(image, converted, cv::COLOR_BGRA2BGR);
        }
        else if (image.channels() == 1) {
            cv::cvtColor(image, converted, cv::COLOR_GRAY2BGR);
        }
        if (filter.color_space == OcrColorFilter::ColorSpace::HSV) {
            cv::Mat hsv;
            cv::cvtColor(converted, hsv, cv::COLOR_BGR2HSV);
            converted = std::move(hsv);
        }
    }

    // RGB thresholds are specified in RGB order, while the OpenCV image is BGR.
    const auto to_scalar = [space = filter.color_space](const OcrColorFilter::Channels& channels) {
        if (space == OcrColorFilter::ColorSpace::RGB) {
            return cv::Scalar(channels[2], channels[1], channels[0]);
        }
        return cv::Scalar(channels[0], channels[1], channels[2]);
    };

    cv::Mat mask = cv::Mat::zeros(image.size(), CV_8UC1);
    cv::Mat current;
    for (const auto& [lower, upper] : filter.ranges) {
        cv::inRange(converted, to_scalar(lower), to_scalar(upper), current);
        cv::bitwise_or(mask, current, mask);
    }
    return mask;
}

cv::Mat OCRerConfig::make_bin_mask(const cv::Mat& image) const
{
    if (m_params.color_filter) {
        return make_color_mask(image, *m_params.color_filter);
    }
    return make_color_mask(image, OcrColorFilter::gray(m_params.bin_threshold_lower, m_params.bin_threshold_upper));
}

void OCRerConfig::set_required(std::vector<std::string> required) noexcept
{
    m_params.required.clear();
    m_params.required.reserve(required.size());

    auto& ocr_config = OcrConfig::get_instance();
    for (auto& str : required) {
        std::string equ_str = ocr_config.process_equivalence_class(str);
        m_params.required.emplace_back(std::move(str), std::move(equ_str));
    }
}

void OCRerConfig::set_replace(
    const std::vector<std::pair<std::string, std::string>>& replace,
    bool replace_full) noexcept
{
    m_params.replace.clear();
    m_params.replace.reserve(replace.size());

    for (auto&& [key, val] : replace) {
        auto& ocr_config = OcrConfig::get_instance();
        std::string new_key = key;
        for (const auto& eq_class : ocr_config.get_eq_classes()) {
            if (eq_class.size() <= 1) {
                continue;
            }

            // eq_class: [s, S] -> regex: "(?:s|S)"
            std::string eq_classes_regex = "(?:";
            for (const auto& elem : eq_class) {
                (eq_classes_regex += elem) += '|';
            }
            eq_classes_regex.pop_back();
            eq_classes_regex += ')';
            std::ranges::for_each(eq_class, [&](std::string_view elem) {
                utils::string_replace_all_in_place(new_key, elem, eq_classes_regex);
            });
        }
        // do not create new_val as val is user-provided, and can avoid issues like 夕 and katakana タ
        m_params.replace.emplace_back(std::move(new_key), val);
    }
    m_params.replace_full = replace_full;
}

void OCRerConfig::set_task_info(std::shared_ptr<TaskInfo> task_ptr)
{
    _set_task_info(*std::dynamic_pointer_cast<OcrTaskInfo>(task_ptr));
}

void OCRerConfig::set_task_info(const std::string& task_name)
{
    set_task_info(Task.get(task_name));
}

void asst::OCRerConfig::set_without_det(bool without_det) noexcept
{
    m_params.without_det = without_det;
}

void OCRerConfig::set_use_char_model(bool enable) noexcept
{
    m_params.use_char_model = enable;
}

void asst::OCRerConfig::set_use_raw(bool value) noexcept
{
    m_params.use_raw = value;
}

void OCRerConfig::set_bin_threshold(int lower, int upper)
{
    m_params.bin_threshold_lower = lower;
    m_params.bin_threshold_upper = upper;
}

void OCRerConfig::set_bin_expansion(int expansion)
{
    m_params.bin_expansion = expansion;
}

void asst::OCRerConfig::set_bin_trim_threshold(int left, int right)
{
    m_params.bin_left_trim_threshold = left;
    m_params.bin_right_trim_threshold = right;
}

void OCRerConfig::_set_task_info(OcrTaskInfo task_info)
{
    set_required(std::move(task_info.text));
    m_params.full_match = task_info.full_match;
    set_replace(task_info.replace_map, task_info.replace_full);
    m_params.use_char_model = task_info.is_ascii;
    m_params.without_det = task_info.without_det;
    m_params.bin_threshold_lower = task_info.bin_threshold[0];
    m_params.bin_threshold_upper = task_info.bin_threshold[1];
    m_params.use_raw = task_info.use_raw;
    m_params.order_by = task_info.order_by;
    m_params.color_filter = std::move(task_info.color_filter);

    _set_roi(task_info.roi);
}
