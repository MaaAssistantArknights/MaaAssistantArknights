#include "VisionHelper.h"

#include "Common/WindowScale.h"

#include "MaaUtils/NoWarningCV.hpp"

#include "Assistant.h"
#include "InstHelper.h"
#include "MaaUtils/ImageIo.h"
#include "MaaUtils/Time.hpp"
#include "Utils/DebugImageHelper.hpp"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

using namespace asst;

VisionHelper::VisionHelper(const cv::Mat& image, const Rect& roi, Assistant* inst) :
    InstHelper(inst),
    m_image(image)
#ifdef ASST_DEBUG
    ,
    m_image_draw(image.clone())
#endif
{
    if (roi.empty()) {
        m_roi = { 0, 0, image.cols, image.rows };
    }
    else {
        m_roi = correct_rect(roi, image);
    }
}

void VisionHelper::set_image(const cv::Mat& image)
{
    m_image = image;
#ifdef ASST_DEBUG
    m_image_draw = image.clone();
#endif

    if (m_reference_roi) {
        update_reference_roi();
    }
    else {
        set_roi(m_roi);
    }
}

void VisionHelper::set_reference_roi(const Rect& roi)
{
    m_reference_roi = roi;
    update_reference_roi();
}

void VisionHelper::update_reference_roi()
{
    const Rect roi = *m_reference_roi;
    if (m_image.rows == WindowHeightDefault && m_image.cols > WindowWidthDefault) {
        // Some UI elements follow the edge of the viewport, others move proportionally.
        // Include both possible positions while keeping the original template unscaled.
        Rect bounds = map_reference_rect(roi, m_image.cols);
        if (!roi.empty()) {
            const int excess = m_image.cols - WindowWidthDefault;
            const int right =
                std::max(bounds.x + bounds.width, roi.x + roi.width + (roi.x >= WindowWidthDefault / 2 ? excess : 0));
            bounds.x = roi.x + roi.width <= WindowWidthDefault / 2 ? roi.x : bounds.x;
            bounds.width = right - bounds.x;
        }
        m_roi = correct_rect(bounds, m_image);
    }
    else {
        m_roi = correct_rect(roi, m_image);
    }
}

void VisionHelper::set_roi(const Rect& roi)
{
    m_reference_roi.reset();
    m_roi = correct_rect(roi, m_image);
}

void VisionHelper::set_log_tracing(bool enable)
{
    m_log_tracing = enable;
}

Rect asst::VisionHelper::correct_rect(const Rect& rect, const Rect& main_roi)
{
    if (main_roi.empty()) {
        return { 0, 0, 0, 0 };
    }

    Rect res = rect;
    if (res.x < 0) {
        res.x = 0;
        res.width = rect.width + rect.x;
    }
    if (res.y < 0) {
        res.y = 0;
        res.height = rect.height + rect.y;
    }
    if (res.x < main_roi.x) {
        res.width = res.width - (main_roi.x - res.x);
        res.x = main_roi.x;
    }
    if (res.y < main_roi.y) {
        res.height = res.height - (main_roi.y - res.y);
        res.y = main_roi.y;
    }
    if (res.x + res.width > main_roi.x + main_roi.width) {
        res.width = main_roi.x + main_roi.width - res.x;
    }
    if (res.y + res.height > main_roi.y + main_roi.height) {
        res.height = main_roi.y + main_roi.height - res.y;
    }
    return res;
}

Rect VisionHelper::correct_rect(const Rect& rect, const cv::Mat& image)
{
    if (image.empty() || image.cols <= 0 || image.rows <= 0) {
        Log.error(__FUNCTION__, "image is empty");
        return rect;
    }
    if (rect.x == 0 && rect.y == 0 && rect.width == 0 && rect.height == 0) {
        LogWarn << __FUNCTION__ << "roi is empty, use whole image";
        return { 0, 0, image.cols, image.rows };
    }
    else if (rect.empty()) {
        Log.warn(__FUNCTION__, "roi is empty");
        return rect;
    }
    if (rect.x >= image.cols || rect.y >= image.rows) {
        Log.error(__FUNCTION__, "roi is out of range", image.cols, image.rows, rect.to_string());
        return { 1, 1, 0, 0 }; // 临时修复, 后续需调整默认rect的行为
    }

    Rect res = rect;
    if (res.x < 0) {
        res.x = 0;
        res.width += rect.x;
    }
    if (res.y < 0) {
        res.y = 0;
        res.height += rect.y;
    }
    res.x = std::clamp(res.x, 0, image.cols - 1);
    res.y = std::clamp(res.y, 0, image.rows - 1);
    res.width = std::clamp(res.width, 0, image.cols - res.x);
    res.height = std::clamp(res.height, 0, image.rows - res.y);

    if (res.empty()) {
        Log.warn(__FUNCTION__, "roi is empty after correction");
        return { 1, 1, 0, 0 }; // 临时修复, 后续需调整默认rect的行为
    }

    if (res != rect) {
        Log.warn(__FUNCTION__, "roi is out of range", image.cols, image.rows, rect.to_string(), "clamped");
    }

    return res;
}

cv::Mat asst::VisionHelper::create_mask(const cv::Mat& image, bool green_mask)
{
    cv::Mat mask = cv::Mat::ones(image.size(), CV_8UC1);
    if (green_mask) {
        cv::inRange(image, cv::Scalar(0, 255, 0), cv::Scalar(0, 255, 0), mask);
        mask = ~mask;
    }
    return mask;
}

cv::Mat asst::VisionHelper::create_mask(const cv::Mat& image, const cv::Rect& roi)
{
    cv::Mat mask = cv::Mat::zeros(image.size(), CV_8UC1);
    mask(roi) = 255;
    return mask;
}

bool VisionHelper::save_img(const std::filesystem::path& relative_dir)
{
    bool ret = utils::save_debug_image(m_image, relative_dir, true);

#ifdef ASST_DEBUG
    utils::save_debug_image(m_image_draw, relative_dir, true, "", "draw");
#endif

    return ret;
}

cv::Mat VisionHelper::draw_roi(const cv::Rect& roi, const cv::Mat& base) const
{
    cv::Mat image_draw = base.empty() ? m_image.clone() : base;
    const cv::Scalar color(0, 255, 0);

    // cv::putText(image_draw, name_, cv::Point(5, m_image.rows - 5), cv::FONT_HERSHEY_SIMPLEX, 1, color, 2);

    cv::rectangle(image_draw, roi, color, 1);
    // std::string flag = MAA_FMT::format("ROI: [{}, {}, {}, {}]", roi.x, roi.y, roi.width, roi.height);
    std::string flag = "ROI: [" + std::to_string(roi.x) + ", " + std::to_string(roi.y) + ", " +
                       std::to_string(roi.width) + ", " + std::to_string(roi.height) + "]";
    cv::putText(image_draw, flag, cv::Point(roi.x, roi.y - 5), cv::FONT_HERSHEY_PLAIN, 1.2, color, 1);

    return image_draw;
}
