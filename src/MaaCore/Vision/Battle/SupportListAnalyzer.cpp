#include "SupportListAnalyzer.h"

#include "Config/TaskData.h"
#include "MaaUtils/ImageIo.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/DebugImageHelper.hpp"
#include "Vision/Miscellaneous/PixelAnalyzer.h"
#include "Vision/SupportUnitAnalyzer.h"

bool asst::SupportListAnalyzer::analyze(const battle::Role role)
{
    LogTraceFunction;

    static constexpr std::string_view LOG_PREFIX = "SupportListAnalyzer";

    const auto cards = SupportUnitAnalyzer::analyze_cards(m_image);
    if (cards.empty()) {
        Log.error(LOG_PREFIX, "| Failed to recognise any support unit");
        save_img(m_image, "m_image");
        return false;
    }
#ifdef ASST_DEBUG
    save_img(m_image, "m_image");
#endif

#ifndef ASST_DEBUG
    bool need_save_img = false;
#endif

#ifdef ASST_DEBUG
    const MatchTaskPtr elite_task_ptr = Task.get<MatchTaskInfo>("SupportListAnalyzer-Elite");
    const OcrTaskPtr level_task_ptr = Task.get<OcrTaskInfo>("SupportListAnalyzer-LevelOcr");
#endif
    const MatchTaskPtr potential_task_ptr = Task.get<MatchTaskInfo>("SupportListAnalyzer-Potential");
    const MatchTaskPtr module_status_task_ptr = Task.get<MatchTaskInfo>("SupportListAnalyzer-ModuleDisabled");
    const MatchTaskPtr friendship_task_ptr = Task.get<MatchTaskInfo>("SupportListAnalyzer-Friendship");
    const MatchTaskPtr templ_task_ptr = Task.get<MatchTaskInfo>("SupportListAnalyzer-SupportUnit");

    std::vector<SupportUnit> results;
    for (const auto& card : cards) {
#ifdef ASST_DEBUG
        cv::rectangle(m_image_draw, make_rect<cv::Rect>(card.flag_rect), cv::Scalar(0, 255, 0), 2);
        cv::rectangle(m_image_draw, make_rect<cv::Rect>(card.name_rect), cv::Scalar(0, 255, 0), 2);
        cv::rectangle(
            m_image_draw,
            make_rect<cv::Rect>(card.flag_rect.move(elite_task_ptr->rect_move)),
            cv::Scalar(0, 255, 0),
            2);
        cv::rectangle(
            m_image_draw,
            make_rect<cv::Rect>(card.flag_rect.move(level_task_ptr->rect_move)),
            cv::Scalar(0, 255, 0),
            2);
#endif

        // ————————————————————————————————————————————————————————————————
        // Potential
        // ————————————————————————————————————————————————————————————————
        const Rect potential_roi = card.flag_rect.move(potential_task_ptr->rect_move);
#ifdef ASST_DEBUG
        cv::rectangle(m_image_draw, make_rect<cv::Rect>(potential_roi), cv::Scalar(0, 255, 0), 2);
#endif

        MultiMatcher potential_analyzer(m_image);
        potential_analyzer.set_task_info(potential_task_ptr);
        potential_analyzer.set_roi(potential_roi);
        if (!potential_analyzer.analyze()) [[unlikely]] {
            Log.error(LOG_PREFIX, "| Failed to analyze the current support unit's potential; skipping to the next one");
#ifndef ASST_DEBUG
            need_save_img = true;
#endif
            continue;
        }
        std::optional<int> ret =
            SupportUnitAnalyzer::get_suffix_num(potential_analyzer.get_result().front().templ_name);
        if (!ret) [[unlikely]] {
            Log.error(LOG_PREFIX, "| Failed to analyze the current support unit's potential; skipping to the next one");
            continue;
        }
        const int potential = ret.value();

        // ————————————————————————————————————————————————————————————————
        // Module Status
        // ————————————————————————————————————————————————————————————————
        const Rect module_status_roi = card.flag_rect.move(module_status_task_ptr->rect_move);
#ifdef ASST_DEBUG
        cv::rectangle(m_image_draw, make_rect<cv::Rect>(module_status_roi), cv::Scalar(0, 255, 0), 2);
#endif

        Matcher module_analyzer(m_image);
        module_analyzer.set_task_info(module_status_task_ptr);
        module_analyzer.set_roi(module_status_roi);
        const bool module_enabled = !module_analyzer.analyze();

        // ————————————————————————————————————————————————————————————————
        // Friendship
        // ————————————————————————————————————————————————————————————————
        Friendship friendship;

        if (card.is_friend) {
            const Rect friendship_roi = card.flag_rect.move(friendship_task_ptr->rect_move);
#ifdef ASST_DEBUG
            cv::rectangle(m_image_draw, make_rect<cv::Rect>(friendship_roi), cv::Scalar(0, 255, 0), 2);
#endif

            PixelAnalyzer pixel_analyzer(m_image);
            pixel_analyzer.set_roi(friendship_roi);
            pixel_analyzer.set_filter(PixelAnalyzer::Filter::HSV);

            MatchTaskInfo::ColorRange color_range =
                std::get<MatchTaskInfo::ColorRange>(friendship_task_ptr->color_scales[0]);
            pixel_analyzer.set_lb(color_range.first);
            pixel_analyzer.set_ub(color_range.second);

            if (pixel_analyzer.analyze()) {
                friendship = Friendship::BestFriend;
            }
            else {
                friendship = Friendship::Friend;
            }
        }
        else {
            friendship = Friendship::Stranger;
        }

        // ————————————————————————————————————————————————————————————————
        Rect templ_rect = templ_task_ptr->specific_rect;
        templ_rect.x = card.flag_rect.x;

        SupportUnit support_unit { .templ = make_roi(m_image, templ_rect),
                                   .role = role,
                                   .name = card.name,
                                   .elite = card.elite,
                                   .level = card.level,
                                   .potential = potential,
                                   .module_enabled = module_enabled,
                                   .friendship = friendship };
        Log.info(
            std::format(
                "SupportListAnalyzer"
                " | Found support unit {} from {} with elite {}, level {}, potential {} and module {}",
                support_unit.name,
                support_unit.friendship == Friendship::BestFriend
                    ? "a best friend"
                    : (support_unit.friendship == Friendship::Friend ? "a friend" : "a stranger"),
                support_unit.elite,
                support_unit.level,
                support_unit.potential,
                support_unit.module_enabled ? "enabled" : "disabled"));
        results.emplace_back(std::move(support_unit));
    }

#ifdef ASST_DEBUG
    save_img(utils::path("debug") / utils::path("SupportListAnalyzer"));
#else
    if (need_save_img) {
        save_img(utils::path("debug") / utils::path("SupportListAnalyzer"));
    }
#endif

    m_result = std::move(results);

    return !m_result.empty();
}

std::optional<int> asst::SupportListAnalyzer::merge_image(const cv::Mat& new_img)
{
    LogTraceFunction;

    // ————————————————————————————————————————————————————————————————
    // handle special cases
    // ————————————————————————————————————————————————————————————————
    const int last_support_unit_x_in_new_img = get_last_support_unit_x(new_img);
    if (last_support_unit_x_in_new_img == UNDEFINED) [[unlikely]] {
        Log.error(__FUNCTION__, "| No support unit is recognised in new_img; failed to merge images");
        save_img(new_img, "new_img");
        return std::nullopt;
    }

    if (m_image.empty()) {
        Log.info(__FUNCTION__, "| m_image is empty; replace m_image with new_img");
        set_image(new_img);
        set_last_support_unit_x(last_support_unit_x_in_new_img);
        return new_img.cols;
    }

    if (new_img.rows != m_image.rows) [[unlikely]] {
        Log.error(
            __FUNCTION__,
            std::format(
                "| new_img height ({}) does not match m_image height ({}); failed to merge images",
                new_img.rows,
                m_image.rows));
        return std::nullopt;
    }

    // ————————————————————————————————————————————————————————————————
    // initialise m_last_support_unit_x when needed
    // ————————————————————————————————————————————————————————————————
    if (m_last_support_unit_x == UNDEFINED) {
        Log.info(__FUNCTION__, "| Initialising m_last_support_unit_x...");
        const int last_support_unit_x = get_last_support_unit_x(m_image);
        if (last_support_unit_x == UNDEFINED) {
            Log.warn(__FUNCTION__, "| No support unit is recognised in m_image; replace m_image with new_img");
            set_image(new_img);
            set_last_support_unit_x(last_support_unit_x_in_new_img);
            return new_img.cols;
        }
        set_last_support_unit_x(last_support_unit_x);
    }

    // ————————————————————————————————————————————————————————————————
    // calculate offset and rel_x
    // ————————————————————————————————————————————————————————————————
    Rect overlap_rect_in_m_image = Task.get<MatchTaskInfo>("SupportListAnalyzer-SupportUnit")->specific_rect;
    overlap_rect_in_m_image.x = m_last_support_unit_x;
    cv::Mat overlap_option_templ = make_roi(m_image, overlap_rect_in_m_image);

    Matcher::ResultOpt overlap_match_ret = match_support_unit(new_img, overlap_option_templ);
    if (!overlap_match_ret) {
        Log.error(__FUNCTION__, "Overlap match failed; failed to merge images");
        save_img(m_image, "m_image");
        save_img(new_img, "new_img");
        save_img(overlap_option_templ, "overlap_option_templ");
        return std::nullopt;
    }
    const Rect& overlap_rect_in_new_img = overlap_match_ret.value().rect;

    const int offset = (new_img.cols - overlap_rect_in_new_img.x) - (m_image.cols - overlap_rect_in_m_image.x);
    if (offset <= 0) {
        Log.info("The offset", offset, "is less than or equal to zero; cancel the image merging");
        return offset;
    }
    const int rel_x = m_image.cols + offset - new_img.cols;

    // ————————————————————————————————————————————————————————————————
    // prepare overlay rects
    // ————————————————————————————————————————————————————————————————
    cv::Rect overlay_rect { overlap_rect_in_new_img.x,
                            overlap_rect_in_new_img.y,
                            new_img.cols - overlap_rect_in_new_img.x,
                            new_img.rows - overlap_rect_in_new_img.y };
    cv::Rect overlay_rect_in_merged_image = overlay_rect;
    overlay_rect_in_merged_image.x = m_last_support_unit_x;

    // ————————————————————————————————————————————————————————————————
    // merge images
    // ————————————————————————————————————————————————————————————————
    cv::Mat merged_image = cv::Mat { m_image.rows, m_image.cols + offset, m_image.type(), cv::Scalar(0) };
    m_image.copyTo(merged_image(cv::Rect { 0, 0, m_image.cols, m_image.rows }));
    new_img(overlay_rect).copyTo(merged_image(overlay_rect_in_merged_image));

    set_image(merged_image);
    set_last_support_unit_x(last_support_unit_x_in_new_img + rel_x);

    return offset;
}

asst::Matcher::ResultOpt
    asst::SupportListAnalyzer::match_support_unit(const cv::Mat& image, const cv::Mat& support_unit_templ)
{
    LogTraceFunction;

    const MatchTaskPtr support_unit_match_task = Task.get<MatchTaskInfo>("SupportListAnalyzer-SupportUnit");

    Matcher support_unit_matcher(image);
    support_unit_matcher.set_task_info(support_unit_match_task);
    support_unit_matcher.set_templ(support_unit_templ);

    Rect support_unit_match_roi = support_unit_match_task->roi;
    support_unit_match_roi.width = support_unit_match_roi.width + (image.cols - WindowWidthDefault);
    support_unit_matcher.set_roi(support_unit_match_roi);

    return support_unit_matcher.analyze();
}

int asst::SupportListAnalyzer::get_last_support_unit_x(const cv::Mat& image)
{
    LogTraceFunction;

    const MultiMatcher::ResultsVecOpt support_unit_analyze_ret = SupportUnitAnalyzer::match_flags(image);
    if (!support_unit_analyze_ret) {
        Log.error("get_last_support_unit_x | Fail to recognise any support unit");
        save_img(image);
        return UNDEFINED;
    }
    return support_unit_analyze_ret.value().back().rect.x;
}

void asst::SupportListAnalyzer::set_last_support_unit_x(const int last_support_unit_x)
{
    m_last_support_unit_x = last_support_unit_x;
    Log.info("SupportListAnalyzer | m_last_support_unit_x set to", last_support_unit_x);
}

bool asst::SupportListAnalyzer::save_img(const cv::Mat& image, const std::string_view description)
{
    return utils::save_debug_image(image, utils::path("debug") / "supportListAnalyzer", true, description);
}
