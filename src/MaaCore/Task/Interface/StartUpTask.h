#pragma once
#include "Task/InterfaceTask.h"

namespace asst
{
class StartGameTaskPlugin;
class ProcessTask;
class AccountSwitchTask;

class StartUpTask final : public InterfaceTask
{
public:
    inline static constexpr std::string_view TaskType = "StartUp";

    StartUpTask(const AsstCallback& callback, Assistant* inst);
    virtual ~StartUpTask() override = default;

    virtual bool run() override;
    bool set_params(const json::value& params) override;

private:
    bool run_start_up();

    std::shared_ptr<StartGameTaskPlugin> m_start_game_task_ptr = nullptr;
    std::shared_ptr<ProcessTask> m_start_up_task_ptr = nullptr;
    std::shared_ptr<AccountSwitchTask> m_account_switch_task_ptr = nullptr;

    bool m_start_game = false;
    bool m_ui_config_guard = false; // 到达主界面后记下界面配置并关闭随机轮换
    json::value m_ui_config_guard_params;
    static constexpr int MaxRestartAttempts = 5;
};
}
