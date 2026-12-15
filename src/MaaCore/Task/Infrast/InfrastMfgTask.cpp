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

    swipe_to_the_left_of_main_ui();
    return shift_facility_list();
}
