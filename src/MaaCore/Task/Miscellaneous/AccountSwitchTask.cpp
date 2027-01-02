#include "AccountSwitchTask.h"

#include <algorithm>
#include <array>
#include <tuple>
#include <meojson/json.hpp>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"

bool asst::AccountSwitchTask::ListBounds::is_excluded(int x, int y) const noexcept
{
    if (!excluded_rect.has_value()) {
        return false;
    }
    return x >= excluded_rect->x && x < excluded_rect->x + excluded_rect->width && y >= excluded_rect->y &&
           y < excluded_rect->y + excluded_rect->height;
}

asst::AccountSwitchTask::ListBounds asst::AccountSwitchTask::compute_list_bounds(
    const Rect& current_roi,
    const Rect& list_roi,
    const std::optional<Rect>& trash_roi)
{
    constexpr int HorizontalLeftPadding = 60;
    const int min_x = std::max(0, std::min(current_roi.x, list_roi.x) - HorizontalLeftPadding);
    int max_x = std::max(current_roi.x + current_roi.width, list_roi.x + list_roi.width);
    if (trash_roi.has_value()) {
        max_x = std::max(max_x, trash_roi->x + trash_roi->width);
    }

    const int current_bottom = current_roi.y + current_roi.height;
    int min_y = current_bottom;
    std::optional<int> clip_bottom;
    if (trash_roi.has_value()) {
        if (trash_roi->y < current_bottom) {
            min_y = std::min(current_roi.y, trash_roi->y);
        }
        clip_bottom = trash_roi->y + trash_roi->height;
    }

    return ListBounds { min_x, max_x, min_y, clip_bottom, trash_roi };
}

bool asst::AccountSwitchTask::_run()
{
    LogTraceFunction;

    if (need_exit()) {
        return false;
    }

    if (m_account.empty()) {
        LogError << __FUNCTION__ << "account is empty";
        return false;
    }

    if (std::ranges::find(SupportedClientType, m_client_type) == SupportedClientType.end()) {
        LogError << __FUNCTION__ << "unsupported client" << m_client_type;
        return false;
    }

    // 退出到选择账号界面
    if (!navigate_to_start_page()) {
        return false;
    }

    LogInfo << __FUNCTION__ << "client" << m_client_type;
    const bool bili = m_client_type == "Bilibili";
    const char* current_task = bili ? "AccountCurrentOCRBili" : "AccountCurrentOCR";
    const char* login_task = bili ? "AccountManagerLoginButtonBili" : "AccountManagerLoginButton";
    const char* list_task = bili ? "AccountManagerListAccountBili" : "AccountManagerListAccount";
    const char* trash_task =
        m_client_type == "YoStarKR" ? nullptr : (bili ? "AccountManagerTrashButtonBili" : "AccountManagerTrashButton");

    const auto current_info = Task.get<OcrTaskInfo>(current_task);
    const auto list_info = Task.get(list_task);
    if (!current_info || !list_info) {
        LogError << __FUNCTION__ << "Missing account switch task config for client" << m_client_type;
        return false;
    }

    std::optional<Rect> trash_roi;
    if (trash_task != nullptr) {
        if (const auto trash_info = Task.get<MatchTaskInfo>(trash_task); trash_info && !trash_info->roi.empty()) {
            trash_roi = trash_info->roi;
        }
    }
    const ListBounds bounds = compute_list_bounds(current_info->roi, list_info->roi, trash_roi);

    auto [login_visible, target_matched] = inspect_current_account(current_task, login_task);
    if (!login_visible && !need_exit() && sleep(300)) {
        std::tie(login_visible, target_matched) = inspect_current_account(current_task, login_task);
    }
    if (target_matched) {
        return click_manager_login_button();
    }

    constexpr int MaxSelectionAttempts = 3;
    constexpr std::array<int, 3> PostClickPollDelaysMs = { 500, 300, 300 };
    for (int attempt = 1; attempt <= MaxSelectionAttempts && !need_exit(); ++attempt) {
        if (login_visible && !show_account_list()) {
            LogWarn << __FUNCTION__ << "Failed to open account list, attempt" << attempt << "/" << MaxSelectionAttempts;
            continue;
        }

        SelectResult res = swipe_and_select(bounds, login_task, false);
        if (res == SelectResult::NotFound && !need_exit()) {
            res = swipe_and_select(bounds, login_task, true);
        }
        if (need_exit()) {
            return false;
        }
        if (res == SelectResult::ListClosed) {
            LogWarn << __FUNCTION__ << "Account list closed during selection, attempt" << attempt << "/"
                    << MaxSelectionAttempts;
            login_visible = true;
            continue;
        }
        if (res == SelectResult::Ambiguous) {
            LogWarn << __FUNCTION__ << "Ambiguous account candidates in list, aborting";
            return false;
        }
        if (res != SelectResult::Selected) {
            return false;
        }

        for (const int delay_ms : PostClickPollDelaysMs) {
            if (!sleep(delay_ms)) {
                return false;
            }
            std::tie(login_visible, target_matched) = inspect_current_account(current_task, login_task);
            if (target_matched) {
                break;
            }
        }
        if (!target_matched) {
            LogWarn << __FUNCTION__ << "Selected account not verified, skipping login, attempt" << attempt << "/"
                    << MaxSelectionAttempts;
            continue;
        }

        if (!click_manager_login_button()) {
            return false;
        }

        json::value info = basic_info_with_what("AccountSwitch");
        info["details"]["account_name"] = m_account;
        callback(AsstMsg::SubTaskExtraInfo, info);
        return true;
    }

    return false;
}

bool asst::AccountSwitchTask::navigate_to_start_page()
{
    auto task = ProcessTask(*this, { "SwitchAccount@StartUpBegin" });
    task.set_retry_times(30);
    task.run();
    if (need_exit()) {
        return false;
    }
    const std::string last_name = task.get_last_task_name();
    return last_name == "LoginOther" || last_name == "AccountManagerOfficial" || last_name == "AccountManagerBili" ||
           last_name == "AccountManagerTxwy" || last_name == "AccountManagerYostar";
}

std::pair<bool, bool>
    asst::AccountSwitchTask::inspect_current_account(const char* current_task, const char* login_task) const
{
    const auto image = ctrler()->get_image();
    if (image.empty()) {
        return { false, false };
    }

    // 列表展开时会遮挡登录按钮；同帧确认登录按钮可见再校验当前账号，避免把列表项误判为已选中账号。
    OCRer login_ocr(image);
    login_ocr.set_task_info(login_task);
    if (!login_ocr.analyze()) {
        return { false, false };
    }

    OCRer account_ocr(image);
    account_ocr.set_task_info(current_task);
    account_ocr.set_required({ m_account });
    return { true, account_ocr.analyze().has_value() };
}

bool asst::AccountSwitchTask::click_manager_login_button()
{
    const bool success =
        ProcessTask(*this, { "AccountManagerLoginButton", "AccountManagerLoginButtonBili" }).set_retry_times(3).run();
    return success && !need_exit();
}

bool asst::AccountSwitchTask::show_account_list()
{
    return ProcessTask(*this, { "AccountManagerListAccount", "AccountManagerListAccountBili" }).run();
}

asst::AccountSwitchTask::SelectResult
    asst::AccountSwitchTask::swipe_and_select(const ListBounds& bounds, const char* login_task, bool to_top)
{
    int repeat = 0;
    while (!need_exit()) {
        const SelectResult res = select_account(bounds, login_task);
        if (res != SelectResult::NotFound) {
            return res;
        }
        if (need_exit() || repeat++ >= 20) {
            return SelectResult::NotFound;
        }
        swipe_account_list(to_top);
    }
    return SelectResult::NotFound;
}

void asst::AccountSwitchTask::swipe_account_list(bool to_top)
{
    ProcessTask(*this, { to_top ? "AccountListSwipeToTop" : "AccountListSwipe" }).run();
}

asst::AccountSwitchTask::SelectResult
    asst::AccountSwitchTask::select_account(const ListBounds& bounds, const char* login_task)
{
    LogTraceFunction;

    if (!sleep(200) || need_exit()) {
        return SelectResult::NotFound;
    }

    const auto image = ctrler()->get_image();
    if (image.empty()) {
        return SelectResult::NotFound;
    }

    OCRer login_ocr(image);
    login_ocr.set_task_info(login_task);
    if (login_ocr.analyze()) {
        return SelectResult::ListClosed;
    }

    OCRer ocr(image);
    ocr.set_use_char_model(m_client_type != "Bilibili");
    ocr.set_required({ m_account });
    const auto results = ocr.analyze();
    if (!results || need_exit()) {
        return SelectResult::NotFound;
    }

    constexpr int MinClickableSize = 5;
    std::optional<Point> selected_point;
    for (const auto& candidate : *results) {
        const auto& roi = candidate.rect;
        if (roi.width < MinClickableSize || roi.height < MinClickableSize) {
            continue;
        }
        const int center_x = roi.x + roi.width / 2;
        const int raw_center_y = roi.y + roi.height / 2;
        if (center_x < bounds.min_x || center_x >= bounds.max_x || raw_center_y < bounds.min_y ||
            bounds.is_excluded(center_x, raw_center_y)) {
            continue;
        }

        const int visible_top = std::max(roi.y, bounds.min_y);
        int visible_bottom = roi.y + roi.height;
        if (bounds.clip_bottom.has_value()) {
            visible_bottom = std::min(visible_bottom, *bounds.clip_bottom);
        }
        const int visible_height = visible_bottom - visible_top;
        if (visible_height < MinClickableSize) {
            continue;
        }

        const Point point { center_x, visible_top + visible_height / 2 };
        if (bounds.is_excluded(point.x, point.y)) {
            continue;
        }
        if (selected_point.has_value()) {
            return SelectResult::Ambiguous;
        }
        selected_point = point;
    }

    if (!selected_point.has_value() || need_exit()) {
        return SelectResult::NotFound;
    }
    if (!ctrler()->click(*selected_point)) {
        LogWarn << __FUNCTION__ << "Account click failed, verifying current account";
    }
    return SelectResult::Selected;
}
