#include "InfrastFacilityRotationTaskPlugin.h"

#include <algorithm>
#include <array>
#include <ranges>
#include <unordered_map>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/MultiMatcher.h"
#include "Vision/OCRer.h"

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
    const auto icon_facilities = RotationIconFacilities | std::views::values;
    for (const auto& name : facilities) {
        if (std::ranges::find(RotationLevelFacilities, name) != RotationLevelFacilities.end() ||
            std::ranges::find(icon_facilities, name) != icon_facilities.end()) {
            m_facilities.emplace(name);
        }
    }
}

std::string InfrastFacilityRotationTaskPlugin::identify_facility(const cv::Mat& image, int center_y)
{
    const auto level = Task.get<MatchTaskInfo>("InfrastRotationLevel");
    const auto facility = Task.get<MatchTaskInfo>("InfrastRotationFacility");
    if (!level || !facility || facility->special_params.empty() ||
        level->color_scales.size() != RotationLevelFacilities.size() || level->special_params.empty() ||
        level->special_params.front() <= 0) {
        LogError << __FUNCTION__ << "invalid facility recognition parameters";
        return {};
    }

    // 等级标记紧跟设施名，只看完整的名称行，避开下方产物文字
    const Rect bounds(0, 0, image.cols, image.rows);
    const auto label = Rect(level->roi.x, center_y, 0, 0).move(level->rect_move);
    if (!level->roi.include(label) || !bounds.include(label) || label.width <= 0 || label.height <= 0) {
        return {};
    }
    cv::Mat hsv;
    cv::cvtColor(image(make_rect<cv::Rect>(label)), hsv, cv::COLOR_BGR2HSV);
    for (size_t i = 0; i < RotationLevelFacilities.size(); ++i) {
        const auto* range = std::get_if<MatchTaskInfo::ColorRange>(&level->color_scales[i]);
        if (!range) {
            LogError << __FUNCTION__ << "invalid facility color range";
            return {};
        }
        const auto& [lower, upper] = *range;
        cv::Mat mask;
        cv::inRange(hsv, cv::Scalar(lower[0], lower[1], lower[2]), cv::Scalar(upper[0], upper[1], upper[2]), mask);
        if (cv::countNonZero(mask) >= level->special_params.front()) {
            return RotationLevelFacilities[i];
        }
    }

    // 白色等级标记无法区分设施，取名称和编辑队列按钮之间的背景图标
    auto roi = facility->roi;
    roi.y += center_y + facility->special_params.front();
    if (!bounds.include(roi) || roi.width <= 0 || roi.height <= 0) {
        return {};
    }
    Matcher icon(image);
    icon.set_task_info(facility);
    icon.set_roi(roi);
    if (auto match = icon.analyze()) {
        if (auto it = RotationIconFacilities.find(match->templ_name); it != RotationIconFacilities.end()) {
            return it->second;
        }
        LogWarn << __FUNCTION__ << "unmapped rotation template" << match->templ_name;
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
    if (before.empty() || before.type() != CV_8UC3 || after.type() != before.type() || before.size() != after.size() ||
        !Rect(0, 0, before.cols, before.rows).include(area) || !area.include(strip) || strip.width != area.width ||
        strip.width <= 0 || strip.height <= 0) {
        return std::nullopt;
    }

    // 相邻同类房间底色和布局几乎一样，取水平梯度突出名称和编号
    const auto edges = [&](const cv::Mat& image) {
        cv::Mat gray, gradient;
        cv::cvtColor(image(make_rect<cv::Rect>(area)), gray, cv::COLOR_BGR2GRAY);
        cv::Sobel(gray, gradient, CV_32F, 1, 0);
        return gradient;
    };
    const auto previous = edges(before);
    cv::Mat scores;
    cv::matchTemplate(edges(after), previous(make_rect<cv::Rect>(task.rect_move)), scores, cv::TM_CCOEFF_NORMED);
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
    if (!first || !overlap || overlap->templ_thresholds.empty() || overlap->special_params.size() < 2 ||
        overlap->special_params[0] < 0 || overlap->special_params[1] <= 0 || overlap->max_times <= 0 || !arrow ||
        arrow->special_params.empty() || arrow->special_params.front() < 0 || !swipe ||
        swipe->special_params.size() < 4) {
        LogError << __FUNCTION__ << "invalid rotation parameters";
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
                LogWarn << __FUNCTION__ << "no rotation arrows on page" << page;
                return false;
            }
            std::ranges::sort(*buttons, {}, [](const auto& button) { return button.rect.y; });
            bool clicked = false;
            for (const auto& button : *buttons) {
                const auto& rect = button.rect;
                const int y = rect.y + rect.height / 2;
                if (y <= last_clicked_y + row_tolerance) {
                    continue;
                }
                const auto facility = identify_facility(image, y);
                if (facility.empty()) {
                    LogWarn << __FUNCTION__ << "failed to identify rotation facility at" << rect << "page" << page;
                    continue;
                }
                if (!m_facilities.contains(facility)) {
                    LogDebug << __FUNCTION__ << "skip unselected facility" << facility << "at" << rect << "page"
                             << page;
                    continue;
                }
                LogInfo << __FUNCTION__ << "rotate" << facility << "at" << rect << "page" << page;
                last_clicked_y = y;
                const Point target(rect.x + rect.width / 2 + arrow->rect_move.x, y + arrow->rect_move.y);
                if (need_exit() || !ctrler()->click(target) || !sleep(arrow->post_delay)) {
                    return false;
                }
                clicked = true;
                break;
            }
            if (!clicked) {
                break;
            }
            auto updated = wait_for_rotation();
            const auto shift = measure_shift(image, updated, *overlap);
            if (!shift || std::abs(*shift) > tolerance) {
                LogWarn << __FUNCTION__ << "work area changed after rotation";
                return false;
            }
            image = std::move(updated);
        }

        const auto& params = swipe->special_params;
        if (need_exit() || page == swipe->max_times ||
            !ctrler()->swipe(
                swipe->specific_rect,
                swipe->rect_move,
                params[0],
                to_swipe_extra_direction(params[1]),
                params[2] / 10.0,
                params[3] / 10.0,
                false,
                swipe->high_resolution_swipe_fix) ||
            !sleep(swipe->post_delay)) {
            return false;
        }

        // 两次测得的位移一致后，才把上页最后点击的行映射到当前页
        auto shift = measure_shift(image, ctrler()->get_image(), *overlap);
        bool settled = false;
        for (int retry = 0; retry < overlap->max_times && !need_exit(); ++retry) {
            if (!sleep(swipe->post_delay)) {
                return false;
            }
            auto next = ctrler()->get_image();
            auto current = measure_shift(image, next, *overlap);
            if (shift && current && std::abs(*current - *shift) <= tolerance) {
                shift = current;
                image = std::move(next);
                settled = true;
                break;
            }
            shift = current;
        }
        if (!settled || !shift || *shift < -tolerance) {
            LogWarn << __FUNCTION__ << "cannot confirm work area scroll";
            return false;
        }
        if (std::abs(*shift) <= tolerance) {
            if (++stationary >= overlap->special_params[1]) {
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
