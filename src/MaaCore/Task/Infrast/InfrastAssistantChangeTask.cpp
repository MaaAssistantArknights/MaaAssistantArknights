#include "InfrastAssistantChangeTask.h"

#include "Task/ProcessTask.h"

bool asst::InfrastAssistantChangeTask::_run()
{
    constexpr int ProcessRetryTimes = 20;

    swipe_to_the_left_of_main_ui();
    if (!enter_facility(0, false)) {
        swipe_to_right_of_main_ui();
        if (!enter_facility()) {
            return false;
        }
    }

    if (!ProcessTask(*this, { "InfrastAssistantChangeTask" }).set_retry_times(ProcessRetryTimes).run()) {
        return false;
    }

    bool pin_unchecked = true;
    for (int i = 1; i <= 5; ++i) {
        const std::string entry_task = "InfrastAssistantChangeEntry" + std::to_string(i);
        const bool entry_result = ProcessTask(*this, { entry_task }).set_retry_times(ProcessRetryTimes).run();
        if (need_exit() || !entry_result) {
            break;
        }

        if (pin_unchecked) {
            pin_unchecked = false;
            ProcessTask(
                *this,
                { "BattleQuickFormationFilter-PinActivated", "BattleQuickFormationFilter-PinUnactivated" })
                .set_retry_times(3)
                .run();
        }

        if (!ProcessTask(*this, { "InfrastAssistantChangeOperator7" }).set_retry_times(ProcessRetryTimes).run() ||
            !ProcessTask(*this, { entry_task }).set_retry_times(ProcessRetryTimes).run() ||
            !ProcessTask(*this, { "InfrastAssistantChangeOperator" + std::to_string(i + 1) })
                 .set_retry_times(ProcessRetryTimes)
                 .run()) {
            return false;
        }
    }

    if (!ProcessTask(*this, { "InfrastAssistantFlag" }).set_retry_times(ProcessRetryTimes).run()) {
        return false;
    }

    callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("InfrastConfirmButton"));
    click_return_button();
    return true;
}
