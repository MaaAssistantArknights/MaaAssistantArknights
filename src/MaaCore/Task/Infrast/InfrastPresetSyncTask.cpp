#include "InfrastPresetSyncTask.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Infrast/InfrastOperImageAnalyzer.h"
#include "Vision/OCRer.h"
#include "Vision/RegionOCRer.h"

asst::InfrastPresetSyncTask::InfrastPresetSyncTask(
    const AsstCallback& callback,
    Assistant* inst,
    std::string_view task_chain) :
    InfrastAbstractTask(callback, inst, task_chain)
{
    m_retry_times = 0;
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

    if (!ProcessTask(*this, { "InfrastPresetDialogFlag", "InfrastPresetOpenEdit", "InfrastPresetEnterOverview" })
             .run()) {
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
                    sync_room_preset_queue(page, room_index, target_queue, operators);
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
            LogWarn << __FUNCTION__ << "failed to advance past room" << page.room_num;
            break;
        }
    }

    for (const auto& [key, queues] : remaining) {
        for (const auto& [target_queue, _] : queues) {
            LogWarn << __FUNCTION__ << "preset sync target room not found:" << key.first << key.second << "queue"
                    << target_queue;
            notify_sync_result(key.first, key.second, target_queue, "room_not_found");
        }
    }

    if (!ProcessTask(*this, { "InfrastPresetCloseDialog" }).run()) {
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
        ProcessTask(*this, { "InfrastPresetCloseDialog" }).set_retry_times(2).set_ignore_error(true).run();
    }

    ProcessTask recover(*this, { "InfrastRotationReturn", "Infrast@ReturnButton" });
    recover.set_retry_times(3);
    recover.set_ignore_error(true);
    recover.run();

    return true;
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
                const auto after = infrast_preset::read_dialog_page_with_retry(*this);
                if (after && after->room_num == page.room_num && after->queue_count > page.queue_count) {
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

        if (ProcessTask(*this, { "InfrastPresetEditorConfirmFlag" }).set_retry_times(2).run()) {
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

bool asst::InfrastPresetSyncTask::verify_selection(const std::vector<std::string>& operators)
{
    LogTraceFunction;

    if (need_exit()) {
        return false;
    }

    // 按工作状态排序会把所有已选干员置顶到第一页且不改变当前选中状态
    if (!ProcessTask(*this, { "InfrastOperListTabWorkStatusUnClicked", "Stop" }).run()) {
        return false;
    }
    swipe_to_the_left_of_operlist();
    sleep(500);

    const cv::Mat image = ctrler()->get_image();
    if (image.empty()) {
        return false;
    }

    InfrastOperImageAnalyzer analyzer(image);
    analyzer.set_to_be_calced(InfrastOperImageAnalyzer::ToBeCalced::Selected);
    if (!analyzer.analyze()) {
        LogWarn << __FUNCTION__ << "no operator detected in preset editor";
        return false;
    }

    const auto ocr_replace = Task.get<OcrTaskInfo>("CharsNameOcrReplace");
    if (!ocr_replace) {
        LogError << __FUNCTION__ << "missing CharsNameOcrReplace task";
        return false;
    }

    std::vector<std::string> selected(operators.size());
    size_t selected_count = 0;

    for (const auto& oper : analyzer.get_result()) {
        if (!oper.selected) {
            continue;
        }
        ++selected_count;
        if (selected_count > operators.size()) {
            LogInfo << __FUNCTION__ << "selected count exceeds expected:" << selected_count << ">" << operators.size();
            return false;
        }

        RegionOCRer name_ocr;
        name_ocr.set_replace(ocr_replace->replace_map, ocr_replace->replace_full);
        name_ocr.set_image(oper.name_img);
        name_ocr.set_bin_expansion(0);
        if (!name_ocr.analyze()) {
            LogWarn << __FUNCTION__ << "failed to recognize selected operator name";
            return false;
        }

        size_t order_idx = 0;
        if (m_current_capacity > 1) {
            // 多人房间读取右上角 1-5 顺序徽章而非卡片排列位置，确保干员顺序与排班一致
            const Rect badge_roi = infrast_preset::clamp_rect(oper.rect.move(Rect(65, 5, 55, 70)), image);
            if (badge_roi.width <= 0 || badge_roi.height <= 0) {
                return false;
            }
            OCRer order_ocr(image, badge_roi);
            const auto results = order_ocr.analyze();
            if (!results || results->size() != 1 || results->front().score < 0.85) {
                LogWarn << __FUNCTION__ << "failed to recognize selection order badge for"
                        << name_ocr.get_result().text;
                return false;
            }
            std::string badge_text = results->front().text;
            std::erase_if(badge_text, [](unsigned char ch) { return std::isspace(ch) != 0; });
            if (badge_text.size() != 1 || badge_text[0] < '1' || badge_text[0] > '5') {
                LogWarn << __FUNCTION__ << "invalid selection order badge:" << badge_text;
                return false;
            }
            order_idx = static_cast<size_t>(badge_text[0] - '1');
        }

        // 单人房间没有顺序徽章；重复徽章或超出期望人数一律判不匹配
        if (order_idx >= selected.size() || !selected[order_idx].empty()) {
            LogWarn << __FUNCTION__ << "duplicate or out-of-range selection order:" << (order_idx + 1);
            return false;
        }
        selected[order_idx] = name_ocr.get_result().text;
    }

    const bool matched = selected_count == operators.size() && selected == operators;
    if (!matched) {
        LogInfo << __FUNCTION__ << "selection mismatch, expected:" << operators << "actual:" << selected
                << "count:" << selected_count;
    }
    return matched;
}

void asst::InfrastPresetSyncTask::sync_room_preset_queue(
    infrast_preset::DialogPage& page,
    int room_index,
    int target_queue,
    const std::vector<std::string>& operators)
{
    LogTraceFunction;

    if (!ensure_queue_exists(page, target_queue)) {
        LogWarn << __FUNCTION__ << "failed to ensure queue exists:" << page.facility << room_index << "queue"
                << target_queue;
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return;
    }

    if (!open_queue_editor(target_queue)) {
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return;
    }

    if (!ensure_notstationed_filter_off()) {
        LogWarn << __FUNCTION__ << "failed to reset notstationed filter in preset editor";
        exit_editor_without_save(page);
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return;
    }

    if (verify_selection(operators)) {
        LogInfo << __FUNCTION__ << "preset queue already matches target roster:" << page.facility << room_index
                << "queue" << target_queue;
        exit_editor_without_save(page);
        notify_sync_result(page.facility, room_index, target_queue, "already_matched");
        return;
    }

    bool selection_verified = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (need_exit()) {
            return;
        }
        close_quick_formation_expand_role();

        infrast::CustomRoomConfig room_config;
        room_config.names = operators;
        room_config.sort = true;
        set_custom_config({ std::move(room_config) });
        m_cur_facility_index = 0;

        // 传入 is_assistant_select = true 抑制普通换班的选人日志回调；
        // 单人编辑页没有清空按钮，点击目标干员直接替换，swipe_and_select_custom_opers 仅在容量 > 1 时清空
        if (swipe_and_select_custom_opers(false, true) && verify_selection(operators)) {
            selection_verified = true;
            break;
        }
        LogWarn << __FUNCTION__ << "preset selection attempt failed:" << attempt << page.facility << room_index
                << "queue" << target_queue;
    }

    if (!selection_verified) {
        LogWarn << __FUNCTION__ << "preset selection verification failed, discard changes:" << page.facility
                << room_index << "queue" << target_queue;
        exit_editor_without_save(page);
        notify_sync_result(page.facility, room_index, target_queue, "write_failed");
        return;
    }

    if (ProcessTask(*this, { "InfrastPresetEditorConfirm" }).set_retry_times(2).run()) {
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
        return;
    }

    LogWarn << __FUNCTION__ << "failed to confirm preset queue edit:" << page.facility << room_index << "queue"
            << target_queue;
    exit_editor_without_save(page);
    notify_sync_result(page.facility, room_index, target_queue, "write_failed");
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
