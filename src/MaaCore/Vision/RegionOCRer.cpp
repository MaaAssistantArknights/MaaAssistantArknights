#include "RegionOCRer.h"

#include "MaaUtils/NoWarningCV.hpp"

using namespace asst;

RegionOCRer::ResultOpt RegionOCRer::analyze() const
{
    if (m_roi.empty()) {
        return std::nullopt;
    }
    cv::Mat img_roi = make_roi(m_image, m_roi);
    cv::Mat bin;
    if (m_params.color_filter) {
        bin = make_color_mask(img_roi, *m_params.color_filter);
    }
    else {
        cv::Mat img_roi_gray;
        cv::cvtColor(img_roi, img_roi_gray, cv::COLOR_BGR2GRAY);
        cv::inRange(img_roi_gray, m_params.bin_threshold_lower, m_params.bin_threshold_upper, bin);
    }

    bin_left_trim(bin);
    bin_right_trim(bin);

    auto bounding_rect = make_rect<Rect>(cv::boundingRect(bin));

    if (bounding_rect.empty()) {
        return std::nullopt;
    }
    auto expand_roi = [](Rect& roi, int exp) {
        if (exp == 0) {
            return;
        }
        roi.x -= exp;
        roi.y -= exp;
        roi.width += 2 * exp;
        roi.height += 2 * exp;
    };
    expand_roi(bounding_rect, m_params.bin_expansion);
    if (bounding_rect.width <= 0 || bounding_rect.height <= 0) {
        return std::nullopt;
    }

    auto new_roi = bounding_rect;
    new_roi.x += m_roi.x;
    new_roi.y += m_roi.y;

#ifdef ASST_DEBUG
    cv::rectangle(m_image_draw, make_rect<cv::Rect>(new_roi), cv::Scalar(0, 0, 255), 1);
#endif // ASST_DEBUG
    new_roi = correct_rect(new_roi, m_roi);

    auto config = m_params;
    auto use_raw = config.use_raw;
    OCRer ocr_analyzer(m_image, new_roi);

    config.without_det = true;
    ocr_analyzer.set_params(std::move(config));

    OCRer::ResultsVecOpt result;
    if (m_params.color_filter) {
        const cv::Rect mask_crop(new_roi.x - m_roi.x, new_roi.y - m_roi.y, new_roi.width, new_roi.height);
        cv::Mat binary;
        cv::cvtColor(bin(mask_crop), binary, cv::COLOR_GRAY2BGR);
        result = ocr_analyzer.analyze_roi(binary, nullptr);
    }
    else {
        result = use_raw ? ocr_analyzer.analyze() : ocr_analyzer.analyze_masked(bin, m_roi);
    }
    if (!result) {
        return std::nullopt;
    }
    m_result = result->front();
    return m_result;
}

void asst::RegionOCRer::bin_left_trim(cv::Mat& bin) const
{
    if (!m_params.bin_left_trim_threshold) {
        return;
    }

    int pre_white_col = 0;
    for (int i = 0; i < bin.cols; ++i) {
        bool has_white = false;
        for (int j = 0; j < bin.rows; ++j) {
            if (bin.at<uchar>(j, i)) {
                has_white = true;
                break;
            }
        }
        if (has_white) {
            pre_white_col = i;
        }
        else if (i - pre_white_col > m_params.bin_left_trim_threshold) {
            bin.colRange(0, i).setTo(0);
            break;
        }
    }
}

void asst::RegionOCRer::bin_right_trim(cv::Mat& bin) const
{
    if (!m_params.bin_right_trim_threshold) {
        return;
    }

    int pre_white_col = bin.cols - 1;
    for (int i = bin.cols - 1; i >= 0; --i) {
        bool has_white = false;
        for (int j = 0; j < bin.rows; ++j) {
            if (bin.at<uchar>(j, i)) {
                has_white = true;
                break;
            }
        }
        if (has_white) {
            pre_white_col = i;
        }
        else if (pre_white_col - i > m_params.bin_right_trim_threshold) {
            bin.colRange(i, bin.cols).setTo(0);
            break;
        }
    }
}
