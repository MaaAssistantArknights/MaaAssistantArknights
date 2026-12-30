#include "InfrastMfgTask.h"

#include "Controller/Controller.h"
#include "Vision/Matcher.h"

bool asst::InfrastMfgTask::_run()
{
    m_all_available_opers.clear();

    // rooms 数组为空时整设施保持原样；
    // skip 与空意图不在设施入口判定，分别留在循环内 Pre 无人机后与产物处理后按时序消费
    if (is_facility_config_empty() && check_room_shift_intent() == RoomShiftIntent::KeepUnchanged) {
        return true;
    }

    int index = m_cur_retry > 0 ? m_cur_facility_index : 0;
    if (m_mfg_mode == MfgMode::DronesOnly) {
        if (!m_task_data || m_task_data->gold_station_indices.empty() || m_drones_usage_from_params == "_Used") {
            return true;
        }
        index = std::ranges::min(m_task_data->gold_station_indices);
    }
    swipe_to_the_left_of_main_ui();
    // 断点续跑：任务重试轮从失败的房间接着跑（m_cur_facility_index 停在失败间），
    // 已成功房间不再重走，编组可用集的消耗状态因此天然正确；首轮从第 0 间开始。
    // 直达失败间的入口点击失败时整轮重跑，避免在错误界面继续白跑
    if (!enter_facility(index)) {
        return false;
    }
    click_bottom_left_tab();

    if (!shift_facility_list()) {
        return false;
    }

    return true;
}
