#include "InfrastPresetSyncTask.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"

asst::InfrastPresetSyncTask::InfrastPresetSyncTask(
    const AsstCallback& callback,
    Assistant* inst,
    std::string_view task_chain) :
    InfrastAbstractTask(callback, inst, task_chain)
{
    // 沿用基类 TaskRetryTimes (3) 供内部及基类选人 ProcessTask 继承；外层重试由 on_run_fails 返回 false 禁止
}

asst::InfrastPresetSyncTask&
    asst::InfrastPresetSyncTask::set_targets(std::vector<infrast::CustomPresetQueueSyncTarget> targets) noexcept
{
    m_targets = std::move(targets);
    return *this;
}

bool asst::InfrastPresetSyncTask::_run()
{
    LogTraceFunction;

    if (m_targets.empty()) {
        return true;
    }

    if (!infrast_preset::enter_preset_dialog(*this, /* allow_add_queue = */ true)) {
        LogError << __FUNCTION__ << "failed to enter preset queue dialog";
        return false;
    }
    sleep(300);

    // 按房间归组并按队列号升序处理，确保创建队列与滚动方向保持自然顺序
    std::map<std::pair<std::string, int>, std::map<int, std::vector<std::string>>> remaining;
    for (const auto& target : m_targets) {
        remaining[{ target.facility, target.index }][target.preset_queue] = target.operators;
    }

    std::unordered_map<std::string, int> seen_facility_counts;
    std::set<int> visited_room_nums;

    std::optional<infrast_preset::DialogPage> current_page = infrast_preset::read_dialog_page_with_retry(*this);
    if (!current_page) {
        LogError << __FUNCTION__ << "failed to recognize initial preset dialog page";
        return false;
    }
    // 非首房切入弹窗时先翻回第 1 间，确保多房间设施在序号漏读回退时按固定顺序计号
    if (current_page->room_num != 1 && !infrast_preset::rewind_to_first_room(*this, *current_page)) {
        LogError << __FUNCTION__ << "failed to rewind preset dialog to room 1";
        return false;
    }

    for (int step = 0; step < infrast_preset::MaxRoomTotalGuard && !remaining.empty(); ++step) {
        if (need_exit()) {
            return false;
        }

        if (!current_page) {
            LogError << __FUNCTION__ << "failed to recognize preset dialog page at step" << step;
            return false;
        }
        infrast_preset::DialogPage page = *current_page;

        if (visited_room_nums.contains(page.room_num)) {
            LogInfo << __FUNCTION__ << "wrapped around to visited room" << page.room_num;
            break;
        }
        visited_room_nums.insert(page.room_num);

        if (page.facility.empty()) {
            LogInfo << __FUNCTION__ << "skip unknown facility at room" << page.room_num << "/" << page.room_total
                    << page.raw_title;
        }
        else {
            int room_index = 0;
            if (!infrast_preset::is_single_room_facility(page.facility)) {
                const int sequential_index = seen_facility_counts[page.facility];
                room_index = page.explicit_index.value_or(sequential_index);
                seen_facility_counts[page.facility] = std::max(sequential_index + 1, room_index + 1);
            }

            LogInfo << __FUNCTION__ << "room" << page.room_num << "/" << page.room_total << page.facility << room_index
                    << "queues" << page.queue_count;

            const auto key = std::make_pair(page.facility, room_index);
            if (auto iter = remaining.find(key); iter != remaining.end()) {
                m_current_facility = page.facility;
                m_current_capacity = static_cast<size_t>(infrast_preset::facility_slot_capacity(page.facility));

                for (const auto& [target_queue, operators] : iter->second) {
                    if (need_exit()) {
                        return false;
                    }
                    if (!sync_room_preset_queue(page, room_index, target_queue, operators)) {
                        return false;
                    }
                }

                remaining.erase(iter);
                if (remaining.empty()) {
                    break;
                }
            }
        }

        if (static_cast<int>(visited_room_nums.size()) >= page.room_total) {
            break;
        }

        current_page = infrast_preset::advance_to_next_room(*this, page.room_num);
        if (!current_page) {
            if (need_exit()) {
                return false;
            }
            LogWarn << __FUNCTION__ << "failed to advance past room" << page.room_num;
            for (const auto& [key, queues] : remaining) {
                for (const auto& [target_queue, _] : queues) {
                    notify_sync_result(key.first, key.second, target_queue, "write_failed");
                }
            }
            return false;
        }
    }

    if (need_exit()) {
        return false;
    }

    for (const auto& [key, queues] : remaining) {
        for (const auto& [target_queue, _] : queues) {
            LogWarn << __FUNCTION__ << "preset sync target room not found:" << key.first << key.second << "queue"
                    << target_queue;
            notify_sync_result(key.first, key.second, target_queue, "room_not_found");
        }
    }

    if (!ProcessTask(*this, { "InfrastPresetCloseDialog" }).set_retry_times(3).run()) {
        LogWarn << __FUNCTION__ << "close preset dialog chain failed, fallback recovery";
        on_run_fails();
    }

    return true;
}

bool asst::InfrastPresetSyncTask::on_run_fails()
{
    LogTraceFunction;

    reset_current_room_opers();
    discard_pending_selection();

    // 若中断在干员编辑页，退回弹窗而不点确认，避免写入残缺名单
    if (ProcessTask(*this, { "InfrastPresetEditorConfirmFlag" }).set_retry_times(0).set_ignore_error(true).run()) {
        ProcessTask(*this, { "InfrastPresetEditorBack" }).set_retry_times(2).set_ignore_error(true).run();
    }

    if (ProcessTask(*this, { "InfrastPresetDialogFlag" }).set_retry_times(0).set_ignore_error(true).run()) {
        // InfrastPresetCloseDialog 链末尾已执行 InfrastRotationReturn 返回基建主界面，成功后不可重复点返回
        if (ProcessTask(*this, { "InfrastPresetCloseDialog" }).set_retry_times(2).set_ignore_error(true).run()) {
            return false;
        }
    }

    // 兜底走 InfrastBegin：已在基建主界面直接命中 InfrastEnteredFlag 不误点返回，仍在子页则安全退回基建
    ProcessTask recover(*this, { "InfrastBegin" });
    recover.set_retry_times(3);
    recover.set_ignore_error(true);
    recover.run();

    // 返回 false 禁止框架重跑整轮写入，避免重复写入与重试放大
    return false;
}

bool asst::InfrastPresetSyncTask::ensure_queue_exists(infrast_preset::DialogPage& page, int target_queue)
{
    LogTraceFunction;

    for (int attempt = 0; attempt < 4; ++attempt) {
        if (need_exit()) {
            return false;
        }
        if (page.queue_count >= target_queue) {
            return true;
        }

        bool added = false;
        for (int swipe = 0; swipe < 4; ++swipe) {
            if (need_exit()) {
                return false;
            }
            if (ProcessTask(*this, { "InfrastPresetAddQueue" }).set_retry_times(0).run()) {
                auto after = infrast_preset::read_dialog_page_with_retry(*this);
                if (after && after->room_num == page.room_num && after->queue_count > page.queue_count) {
                    if (after->facility.empty()) {
                        after->facility = page.facility;
                    }
                    page = *after;
                    added = true;
                    break;
                }
                LogWarn << __FUNCTION__ << "queue count did not increase after clicking add queue";
                return false;
            }
            ProcessTask(*this, { "InfrastPresetScrollDown" }).run();
        }
        if (!added) {
            LogWarn << __FUNCTION__ << "failed to locate add preset queue button";
            return false;
        }
    }

    return page.queue_count >= target_queue;
}

bool asst::InfrastPresetSyncTask::open_queue_editor(int target_queue)
{
    LogTraceFunction;

    cv::Mat image;
    const auto button_opt =
        infrast_preset::locate_queue_button(*this, target_queue, image, /* allow_scroll_up = */ true);
    if (!button_opt || image.empty()) {
        LogWarn << __FUNCTION__ << "failed to locate preset queue card for queue" << target_queue;
        return false;
    }

    // 仅点击第 1 个干员槽（单人房间后续槽位锁定，且避开当前进驻行、删除按钮与切换按钮）
    const int slot_top = button_opt->y - infrast_preset::ButtonToSlotTopOffsetY;
    const int visible_top = std::max(slot_top, 350);
    const int visible_bottom = std::min(slot_top + infrast_preset::SlotHeight, 640);
    if (visible_bottom - visible_top < 30) {
        LogWarn << __FUNCTION__ << "first operator slot not sufficiently visible, slot_top:" << slot_top;
        return false;
    }

    const int pad_y = std::min(15, (visible_bottom - visible_top) / 4);
    const Rect slot_click_rect(
        infrast_preset::SlotLeftX[0] + 15,
        visible_top + pad_y,
        infrast_preset::SlotWidth - 30,
        visible_bottom - visible_top - pad_y * 2);

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (need_exit()) {
            return false;
        }
        LogInfo << __FUNCTION__ << "click first operator slot:" << slot_click_rect << "for queue" << target_queue;
        ctrler()->click(slot_click_rect);
        sleep(800);

        const bool editor_opened = ProcessTask(*this, { "InfrastPresetEditorConfirmFlag" }).set_retry_times(2).run();
        if (need_exit()) {
            return false;
        }
        if (editor_opened) {
            return true;
        }
    }

    LogWarn << __FUNCTION__ << "failed to enter preset operator editor for queue" << target_queue;
    return false;
}

bool asst::InfrastPresetSyncTask::exit_editor_without_save(infrast_preset::DialogPage& page)
{
    LogTraceFunction;

    if (!ProcessTask(*this, { "InfrastPresetEditorBack" }).set_retry_times(2).run()) {
        LogWarn << __FUNCTION__ << "failed to return from preset operator editor";
        return false;
    }
    if (auto refreshed = infrast_preset::read_dialog_page_with_retry(*this);
        refreshed && refreshed->room_num == page.room_num) {
        if (refreshed->facility.empty()) {
            refreshed->facility = page.facility;
        }
        page = *refreshed;
    }
    return true;
}

bool asst::InfrastPresetSyncTask::sync_room_preset_queue(
    infrast_preset::DialogPage& page,
    int room_index,
    int target_queue,
    const std::vector<std::string>& operators)
{
    LogTraceFunction;

    if (!ensure_queue_exists(page, target_queue)) {
        if (need_exit()) {
            return false;
        }
        LogWarn << __FUNCTION__ << "failed to ensure queue exists:" << page.facility << room_index << "queue"
                << target_queue;
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return true;
    }

    if (!open_queue_editor(target_queue)) {
        if (need_exit()) {
            return false;
        }
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return true;
    }

    if (!ensure_notstationed_filter_off()) {
        if (need_exit()) {
            return false;
        }
        LogWarn << __FUNCTION__ << "failed to reset notstationed filter in preset editor";
        const bool returned = exit_editor_without_save(page);
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return returned;
    }

    if (verify_selected_operators(operators, /* check_order = */ true, /* ensure_work_status_sort = */ true)) {
        if (need_exit()) {
            return false;
        }
        LogInfo << __FUNCTION__ << "preset queue already matches target roster:" << page.facility << room_index
                << "queue" << target_queue;
        const bool returned = exit_editor_without_save(page);
        notify_sync_result(page.facility, room_index, target_queue, "already_matched");
        return returned;
    }

    bool selection_verified = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (need_exit()) {
            return false;
        }
        close_quick_formation_expand_role();

        infrast::CustomRoomConfig room_config;
        room_config.names = operators;
        room_config.sort = true;
        set_custom_config({ std::move(room_config) });
        m_cur_facility_index = 0;

        // 传入 is_assistant_select = true 抑制普通换班的选人日志回调，strict_order_badge = true 严格校验 1-5 顺序徽章；
        // 多人名单由 select_opers_review 同步完成人员与顺序复核，单人名单补做一次人数防多余核对
        if (swipe_and_select_custom_opers(false, true, nullptr, true) && !need_exit() &&
            (operators.size() > 1 || verify_selected_operators(operators, false, false))) {
            selection_verified = true;
            break;
        }
        if (need_exit()) {
            return false;
        }
        LogWarn << __FUNCTION__ << "preset selection attempt failed:" << attempt << page.facility << room_index
                << "queue" << target_queue;
        if (attempt == 0) {
            swipe_to_the_left_of_operlist();
        }
    }

    if (!selection_verified) {
        if (need_exit()) {
            return false;
        }
        LogWarn << __FUNCTION__ << "preset selection verification failed, discard changes:" << page.facility
                << room_index << "queue" << target_queue;
        const bool returned = exit_editor_without_save(page);
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return returned;
    }

    // ProcessTask 在 need_exit() 中断时返回 true，须额外判 need_exit() 防误报 written
    const bool confirmed = ProcessTask(*this, { "InfrastPresetEditorConfirm" }).set_retry_times(4).run();
    if (need_exit()) {
        return false;
    }
    if (confirmed) {
        const std::string facility = page.facility;
        if (auto refreshed = infrast_preset::read_dialog_page_with_retry(*this);
            refreshed && refreshed->room_num == page.room_num) {
            if (refreshed->facility.empty()) {
                refreshed->facility = facility;
            }
            page = *refreshed;
        }
        LogInfo << __FUNCTION__ << "preset queue written:" << facility << room_index << "queue" << target_queue;
        notify_sync_result(facility, room_index, target_queue, "written");
        return true;
    }

    LogWarn << __FUNCTION__ << "failed to confirm preset queue edit:" << page.facility << room_index << "queue"
            << target_queue;
    // 若弱网保存刚在超时后完成并已回到预设弹窗，刷新页状态继续后续房间，避免盲点返回误离弹窗
    const bool already_in_dialog = ProcessTask(*this, { "InfrastPresetDialogFlag" }).set_retry_times(0).run();
    if (need_exit()) {
        return false;
    }
    if (already_in_dialog) {
        const std::string facility = page.facility;
        if (auto refreshed = infrast_preset::read_dialog_page_with_retry(*this);
            refreshed && refreshed->room_num == page.room_num) {
            if (refreshed->facility.empty()) {
                refreshed->facility = facility;
            }
            page = *refreshed;
        }
        notify_sync_result(facility, room_index, target_queue, "write_failed");
        return true;
    }
    const bool returned = exit_editor_without_save(page);
    notify_sync_result(page.facility, room_index, target_queue, "write_failed");
    return returned;
}

void asst::InfrastPresetSyncTask::notify_sync_result(
    std::string_view facility,
    int index,
    int preset_queue,
    std::string_view status)
{
    json::value info = basic_info_with_what("CustomInfrastPresetQueueSync");
    auto& details = info["details"];
    details["facility"] = std::string(facility);
    details["index"] = index;
    details["preset_queue"] = preset_queue;
    details["status"] = std::string(status);
    callback(AsstMsg::SubTaskExtraInfo, info);
}
