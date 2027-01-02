#include "OCRer.h"

#include <algorithm>
#include <shared_mutex>
#include <unordered_map>

#include <boost/regex.hpp>

#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/Miscellaneous/OcrPack.h"
#include "Config/TaskData.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/Logger.hpp"

using namespace asst;

OCRer::ResultsVecOpt OCRer::analyze(RawCache* frame_cache) const
{
    if (m_image.empty() || m_roi.empty()) {
        LogWarn << __FUNCTION__ << "image or roi is empty";
        return std::nullopt;
    }
    const auto image_roi = make_roi(m_image, m_roi);
    if (!m_params.filter_direct_ocr) {
        return analyze_roi(image_roi, frame_cache);
    }
    const cv::Mat mask = make_color_mask(image_roi, m_params.color_filter);
    LogTrace << "OCR colorFilter" << m_roi.to_string() << "active pixels:" << cv::countNonZero(mask);
    if (mask.empty() || cv::countNonZero(mask) == 0) {
        return std::nullopt;
    }
    if (m_params.use_raw) {
        return analyze_masked(mask, m_roi);
    }
    return analyze_binary_roi(mask);
}

OCRer::ResultsVecOpt OCRer::analyze_binary_roi(const cv::Mat& binary_roi) const
{
    if (binary_roi.empty() || binary_roi.type() != CV_8UC1 || binary_roi.cols != m_roi.width ||
        binary_roi.rows != m_roi.height || cv::countNonZero(binary_roi) == 0) {
        return std::nullopt;
    }
    cv::Mat input;
    cv::cvtColor(binary_roi, input, cv::COLOR_GRAY2BGR);
    return analyze_roi(input, nullptr);
}

OCRer::ResultsVecOpt OCRer::analyze_masked(const cv::Mat& mask, const Rect& mask_roi) const
{
    if (m_roi.empty()) {
        return std::nullopt;
    }
    const auto crop = make_rect<cv::Rect>(m_roi);
    const auto bounds = make_rect<cv::Rect>(mask_roi);
    const auto overlap = crop & bounds;
    cv::Mat masked = cv::Mat::zeros(crop.size(), m_image.type());
    if (!overlap.empty()) {
        m_image(overlap).copyTo(masked(overlap - crop.tl()), mask(overlap - bounds.tl()));
    }
    return analyze_roi(masked, nullptr);
}

OCRer::ResultsVecOpt OCRer::analyze_roi(const cv::Mat& image_roi, RawCache* frame_cache) const
{
    const RawCache::Entry* cached = nullptr;
    if (frame_cache) {
        auto it = std::ranges::find_if(frame_cache->entries, [&](const RawCache::Entry& entry) {
            return entry.roi == m_roi && entry.use_char_model == m_params.use_char_model &&
                   entry.without_det == m_params.without_det;
        });
        if (it != frame_cache->entries.end()) {
            cached = &*it;
        }
    }

    ResultsVec raw_results;
    if (cached) {
        raw_results = cached->results;
    }
    else {
        OcrPack& model =
            m_ocr_pack != nullptr
                ? *m_ocr_pack
                : (m_params.use_char_model ? static_cast<OcrPack&>(CharOcr::get_instance()) : WordOcr::get_instance());
        raw_results = model.recognize(image_roi, m_params.without_det, m_roi);
        if (frame_cache) {
            frame_cache->entries.push_back({ m_roi, m_params.use_char_model, m_params.without_det, raw_results });
        }
    }

    /* post process */
    ResultsVec results_vec;
    for (Result& res : raw_results) {
        if (res.text.empty() || std::isnan(res.score) || std::isinf(res.score)) {
            continue;
        }

        postproc_rect_(res);
        postproc_trim_(res);
        postproc_replace_(res);

        if (!filter_and_replace_by_required_(res)) {
            continue;
        }
#ifdef ASST_DEBUG
        cv::rectangle(m_image_draw, make_rect<cv::Rect>(res.rect), cv::Scalar(0, 255, 0), 2);
        cv::putText(
            m_image_draw,
            std::to_string(res.score) + " | " + res.text,
            cv::Point(res.rect.x, res.rect.y - 5),
            cv::FONT_HERSHEY_SIMPLEX,
            0.7,
            cv::Scalar(0, 255, 0),
            2);
#endif // !ASST_DEBUG

        results_vec.emplace_back(std::move(res));
    }

    if (results_vec.empty()) {
        return std::nullopt;
    }

    switch (m_params.order_by) {
    case ResultOrderBy::Horizontal:
        sort_by_horizontal_(results_vec);
        break;
    case ResultOrderBy::Vertical:
        sort_by_vertical_(results_vec);
        break;
    case ResultOrderBy::Score:
        sort_by_score_(results_vec);
        break;
    case ResultOrderBy::None: // 按识别顺序，不重排
        break;
    }

    Log.trace("Proceed", results_vec);

    m_result = std::move(results_vec);
    return m_result;
}

void OCRer::postproc_rect_(Result& res) const
{
    if (m_params.without_det) {
        res.rect = m_roi;
    }
    else {
        res.rect.x += m_roi.x;
        res.rect.y += m_roi.y;
    }
}

void OCRer::postproc_trim_(Result& res) const
{
    utils::string_trim(res.text);
}

static const boost::wregex& gen_regex(const std::wstring& pattern)
{
    static std::shared_mutex mtx;
    static std::unordered_map<std::wstring, boost::wregex> s_cache;

    {
        std::shared_lock slock(mtx);
        if (auto it = s_cache.find(pattern); it != s_cache.end()) {
            return it->second;
        }
    }

    std::unique_lock ulock(mtx);
    return s_cache.emplace(pattern, boost::wregex(pattern)).first->second;
}

void OCRer::postproc_replace_(Result& res) const
{
    if (m_params.replace.empty()) {
        return;
    }

    std::wstring text_u16 = MAA_NS::to_u16(res.text);
    for (const auto& [regex, new_str] : m_params.replace) {
        std::wstring regex_u16 = MAA_NS::to_u16(regex);
        std::wstring new_str_u16 = MAA_NS::to_u16(new_str);
        if (m_params.replace_full) {
            if (boost::regex_search(text_u16, gen_regex(regex_u16), boost::regex_constants::match_not_dot_newline)) {
                text_u16 = new_str_u16;
            }
        }
        else {
            text_u16 = boost::regex_replace(
                text_u16,
                gen_regex(regex_u16),
                new_str_u16,
                boost::regex_constants::match_not_dot_newline);
        }
    }
    res.text = MAA_NS::from_u16(text_u16);
}

bool OCRer::filter_and_replace_by_required_(Result& res) const
{
    if (m_params.required.empty()) {
        return true;
    }
    auto& ocr_config = OcrConfig::get_instance();
    auto equ_text = ocr_config.process_equivalence_class(res.text);

    if (m_params.full_match) {
        auto required = m_params.required | std::views::transform([&](const auto& str) { return str.second; });
        return std::ranges::find(required, equ_text) != required.end();
    }
    else {
        auto is_sub = [&](const auto& p) -> bool {
            if (equ_text.find(p.second) == std::string::npos) {
                return false;
            }
            res.text = p.first;
            return true;
        };
        return std::ranges::find_if(m_params.required, is_sub) != m_params.required.cend();
    };
}
