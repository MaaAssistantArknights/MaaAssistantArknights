#include "InfrastFacilityRotationTaskPlugin.h"

#include <algorithm>
#include <array>
#include <unordered_map>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/MultiMatcher.h"
#include "Vision/OCRer.h"
#include "Vision/VisionHelper.h"

using namespace asst;

// 顺序与 InfrastRotationLevel 的 colorScales 一致：制造站，贸易站，发电站
static constexpr std::array RotationLevelFacilities { "Mfg", "Trade", "Power" };
// 无法通过等级颜色标识判断的其他设施
static const std::unordered_map<std::string, std::string> RotationIconFacilities {
    { "InfrastRotationControl.png", "Control" },
    { "InfrastRotationReception.png", "Reception" },
    { "InfrastRotationOffice.png", "Office" },
    { "InfrastRotationRecycle.png", "Recycle" },
};

bool InfrastFacilityRotationTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    return msg == AsstMsg::SubTaskCompleted &&
           details.get("details", "task", std::string()) == "InfrastEnterFacilityRotation";
}

void InfrastFacilityRotationTaskPlugin::set_facilities(const std::vector<std::string>& facilities)
{
    m_facilities.clear();
    for (const auto& name : facilities) {
        if (std::ranges::find(RotationLevelFacilities, name) != RotationLevelFacilities.end() ||
            std::ranges::any_of(RotationIconFacilities, [&name](const auto& icon) { return icon.second == name; })) {
            m_facilities.emplace(name);
        }
    }
}

std::string InfrastFacilityRotationTaskPlugin::identify_facility(
    const cv::Mat& image,
    int center_y,
    const MatchTaskInfo& level,
    const MatchTaskPtr& icon_task)
{
    // 等级标记紧跟设施名，只看完整的名称行，避开下方产物文字
    const Rect bounds(0, 0, image.cols, image.rows);
    const auto label = Rect(level.roi.x, center_y, 0, 0).move(level.rect_move);
    // 滑动后顶部可能只露出双箭头，名称行不完整时跳过，避免误报
    if (!level.roi.include(label) || !bounds.include(label)) {
        LogDebug << __FUNCTION__ << "skip incomplete rotation label at" << center_y;
        return {};
    }
    cv::Mat hsv, mask;
    cv::cvtColor(make_roi(image, label), hsv, cv::COLOR_BGR2HSV);
    for (size_t i = 0; i < RotationLevelFacilities.size(); ++i) {
        const auto& range = std::get<MatchTaskInfo::ColorRange>(level.color_scales[i]);
        cv::inRange(hsv, range.first, range.second, mask);
        if (cv::countNonZero(mask) >= level.special_params.front()) {
            return RotationLevelFacilities[i];
        }
    }

    // 白色等级标记无法区分设施，取名称和编辑队列按钮之间的背景图标
    auto roi = icon_task->roi;
    roi.y += center_y + icon_task->special_params.front();
    if (!bounds.include(roi)) {
        LogDebug << __FUNCTION__ << "skip incomplete rotation icon at" << center_y;
        return {};
    }
    Matcher icon(image);
    icon.set_task_info(icon_task);
    icon.set_roi(roi);
    if (auto match = icon.analyze()) {
        if (auto it = RotationIconFacilities.find(match->templ_name); it != RotationIconFacilities.end()) {
            return it->second;
        }
        LogWarn << __FUNCTION__ << "unmapped rotation template" << match->templ_name << "at" << center_y;
    }
    else {
        LogWarn << __FUNCTION__ << "failed to identify rotation facility at" << center_y;
    }
    return {};
}

std::optional<int> InfrastFacilityRotationTaskPlugin::measure_shift(
    const cv::Mat& before,
    const cv::Mat& after,
    const MatchTaskInfo& task)
{
    const auto& area = task.roi;
    const auto strip = area.move(task.rect_move);
    if (strip.width <= 0 || strip.height <= 0 || !area.include(strip) ||
        !Rect(0, 0, before.cols, before.rows).include(area) || !Rect(0, 0, after.cols, after.rows).include(area)) {
        return std::nullopt;
    }

    // 相邻同类房间底色和布局几乎一样，取水平梯度突出名称和编号
    const auto edges = [&](const cv::Mat& image) {
        cv::Mat gray, gradient;
        cv::cvtColor(make_roi(image, area), gray, cv::COLOR_BGR2GRAY);
        cv::Sobel(gray, gradient, CV_32F, 1, 0);
        return gradient;
    };
    cv::Mat scores;
    cv::matchTemplate(edges(after), make_roi(edges(before), task.rect_move), scores, cv::TM_CCOEFF_NORMED);
    double score = 0;
    cv::Point match;
    cv::minMaxLoc(scores, nullptr, &score, nullptr, &match);
    if (score < task.templ_thresholds.front()) {
        LogWarn << __FUNCTION__ << "unconfirmed work area overlap" << score;
        return std::nullopt;
    }
    return task.rect_move.y - match.y;
}

cv::Mat InfrastFacilityRotationTaskPlugin::wait_for_rotation() const
{
    for (int i = 0; i < RetryTimesDefault && !need_exit(); ++i) {
        auto image = ctrler()->get_image();
        if (image.empty()) {
            return {};
        }
        OCRer loading(image);
        loading.set_task_info("LoadingText");
        if (!loading.analyze()) {
            return image;
        }
        sleep(100);
    }
    LogWarn << __FUNCTION__ << "rotation result unavailable";
    return {};
}

void InfrastFacilityRotationTaskPlugin::report_rotation(std::string& pending_facility)
{
    if (pending_facility.empty()) {
        return;
    }
    auto info = basic_info_with_what("InfrastFacilityRotated");
    info["details"]["facility"] = pending_facility;
    callback(AsstMsg::SubTaskExtraInfo, info);
    pending_facility.clear();
}

bool InfrastFacilityRotationTaskPlugin::_run()
{
    LogTraceFunction;
    if (m_facilities.empty()) {
        return true;
    }

    const auto first = Task.get<MatchTaskInfo>("InfrastRotationFirstRow");
    const auto overlap = Task.get<MatchTaskInfo>("InfrastRotationOverlap");
    const auto arrow = Task.get<MatchTaskInfo>("InfrastRotationArrow");
    const auto swipe = Task.get("InfrastRotationSwipe");
    const auto level = Task.get<MatchTaskInfo>("InfrastRotationLevel");
    const auto icon_task = Task.get<MatchTaskInfo>("InfrastRotationFacility");
    if (!first || !overlap || !arrow || !swipe || !level || !icon_task) {
        LogError << __FUNCTION__ << "missing rotation task";
        return false;
    }
    if (level->rect_move.width <= 0 || level->rect_move.height <= 0 || level->special_params.empty() ||
        level->special_params.front() <= 0 || level->color_scales.size() != RotationLevelFacilities.size() ||
        !std::ranges::all_of(level->color_scales, [](const auto& range) {
            return std::holds_alternative<MatchTaskInfo::ColorRange>(range);
        })) {
        LogError << __FUNCTION__ << "invalid InfrastRotationLevel";
        return false;
    }
    if (icon_task->roi.width <= 0 || icon_task->roi.height <= 0 || icon_task->special_params.empty()) {
        LogError << __FUNCTION__ << "invalid InfrastRotationFacility";
        return false;
    }
    if (overlap->special_params.size() < 2 || overlap->special_params[0] < 0 || overlap->special_params[1] <= 0 ||
        arrow->special_params.empty() || arrow->special_params.front() < 0) {
        LogError << __FUNCTION__ << "invalid rotation scroll parameters";
        return false;
    }

    auto image = ctrler()->get_image();
    if (image.empty()) {
        return false;
    }
    // 控制中枢无需勾选或有轮换按钮
    Matcher first_row(image);
    first_row.set_task_info(first);
    if (!first_row.analyze()) {
        LogWarn << __FUNCTION__ << "cannot confirm work area first row";
        return false;
    }

    // 总览中同类房间连续排列，换页后可能还有同类房间，因此跨页保留待报告的设施类型。
    std::string pending_facility;

    const int tolerance = overlap->special_params[0];
    const int row_tolerance = arrow->special_params.front();
    int last_clicked_y = -row_tolerance;
    int stationary = 0;
    for (int page = 0; page <= swipe->max_times && !need_exit(); ++page) {
        // 按从上到下的顺序处理，点击后重新截图，排除跨页重叠的同一行
        while (!need_exit()) {
            MultiMatcher arrows(image);
            arrows.set_task_info(arrow);
            auto buttons = arrows.analyze();
            if (!buttons) {
                // 本页可能没有可轮换的队列，继续滑动检查后面的设施
                break;
            }
            std::ranges::sort(*buttons, {}, [](const auto& button) { return button.rect.y; });
            bool clicked = false;
            for (const auto& button : *buttons) {
                const auto& rect = button.rect;
                const Point center(rect.x + rect.width / 2, rect.y + rect.height / 2);
                if (center.y <= last_clicked_y + row_tolerance) {
                    continue;
                }
                const auto facility = identify_facility(image, center.y, *level, icon_task);
                if (facility.empty()) {
                    continue;
                }
                // 即使下一类设施未勾选，也能据此确定上一类已处理完，需在筛选前报告
                if (facility != pending_facility) {
                    report_rotation(pending_facility);
                }
                if (!m_facilities.contains(facility)) {
                    LogDebug << __FUNCTION__ << "skip unselected facility" << facility << "at" << rect << "page"
                             << page;
                    continue;
                }
                LogInfo << __FUNCTION__ << "rotate" << facility << "at" << rect << "page" << page;
                last_clicked_y = center.y;
                if (need_exit() || !ctrler()->click(center + Point(arrow->rect_move.x, arrow->rect_move.y)) ||
                    !sleep(arrow->post_delay)) {
                    return false;
                }
                pending_facility = facility;
                clicked = true;
                break;
            }
            if (!clicked) {
                break;
            }
            auto updated = wait_for_rotation();
            if (const auto shift = measure_shift(image, updated, *overlap); !shift || std::abs(*shift) > tolerance) {
                LogWarn << __FUNCTION__ << "work area changed after rotation";
                return false;
            }
            image = std::move(updated);
            // 只有制造站，贸易站和发电站可能有多个房间，其他设施在画面稳定后即可报告
            if (std::ranges::find(RotationLevelFacilities, pending_facility) == RotationLevelFacilities.end()) {
                report_rotation(pending_facility);
            }
        }

        const auto& params = swipe->special_params;
        if (need_exit() || page == swipe->max_times ||
            !ctrler()->swipe(
                swipe->specific_rect,
                swipe->rect_move,
                params.empty() ? 0 : params[0],
                params.size() < 2 ? SwipeExtraDirection::None : to_swipe_extra_direction(params[1]),
                params.size() < 3 ? 1 : params[2] / 10.0,
                params.size() < 4 ? 1 : params[3] / 10.0,
                false,
                swipe->high_resolution_swipe_fix) ||
            !sleep(swipe->post_delay)) {
            return false;
        }

        // 两次测得的位移一致后，才把上页最后点击的行映射到当前页
        auto previous = measure_shift(image, ctrler()->get_image(), *overlap);
        std::optional<int> shift;
        for (int retry = 0; retry < overlap->max_times && !need_exit(); ++retry) {
            if (!sleep(swipe->post_delay)) {
                return false;
            }
            auto next = ctrler()->get_image();
            auto current = measure_shift(image, next, *overlap);
            if (previous && current && std::abs(*current - *previous) <= tolerance) {
                shift = current;
                image = std::move(next);
                break;
            }
            previous = current;
        }
        if (!shift || *shift < -tolerance) {
            LogWarn << __FUNCTION__ << "cannot confirm work area scroll";
            return false;
        }
        if (std::abs(*shift) <= tolerance) {
            if (++stationary >= overlap->special_params[1]) {
                // 后续房间可能都没有可用的双箭头，确认到底后再报告最后一类设施
                report_rotation(pending_facility);
                return true;
            }
        }
        else {
            stationary = 0;
            last_clicked_y -= *shift;
        }
    }
    return false;
}
