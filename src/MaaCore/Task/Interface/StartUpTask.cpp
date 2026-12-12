#include "StartUpTask.h"

#include <utility>

#include "Config/GeneralConfig.h"
#include "Task/Interface/UiConfigGuardTask.h"
#include "Task/Miscellaneous/AccountSwitchTask.h"
#include "Task/Miscellaneous/StartGameTaskPlugin.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"

asst::StartUpTask::StartUpTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    m_start_game_task_ptr(std::make_shared<StartGameTaskPlugin>(m_callback, m_inst, TaskType)),
    m_start_up_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    m_account_switch_task_ptr(std::make_shared<AccountSwitchTask>(m_callback, m_inst, TaskType))
{
    LogTraceFunction;

    // 前两项认为用户已手动启动至首页，如果识别到了切换但不认为在首页说明主题不支持
    m_start_up_task_ptr
        ->set_tasks({ "StartAtHome", "StartWithSanity", "SwitchTheme@ToggleSettingsMenu", "StartUpBegin" })
        .set_times_limit("ReturnButton", 0)
        .set_times_limit("StartButton1", 0)
        .set_task_delay(Config.get_options().task_delay * 2)
        .set_retry_times(50);
    m_start_game_task_ptr->set_retry_times(0);
    m_account_switch_task_ptr->set_retry_times(0);
}

bool asst::StartUpTask::run()
{
    LogTraceFunction;

    if (!m_enable) {
        Log.info("task disabled, pass", basic_info().to_string());
        return true;
    }

    if (!run_start_up()) {
        return false;
    }

    if (m_ui_config_guard && !need_exit()) {
        // 此时刚到主界面、还没有任何任务切过日间主题，正是记录原界面配置的时机；失败不影响开始唤醒的结果
        UiConfigGuardTask guard(m_callback, m_inst);
        guard.set_task_id(m_task_id);
        if (guard.set_params(m_ui_config_guard_params)) {
            guard.run();
        }
    }
    return !need_exit();
}

bool asst::StartUpTask::run_start_up()
{
    if (!m_start_game_task_ptr->run()) {
        return false;
    }

    if (need_exit()) {
        return false;
    }

    if (m_account_switch_task_ptr->run()) {
        if (!m_start_up_task_ptr->run()) {
            return false;
        }
        return true;
    }

    if (!m_start_game) {
        LogInfo << __FUNCTION__ << "| StartUpTask failed, start_game is not enabled, don't restart game and just fail";
        return false;
    }

    Log.warn(__FUNCTION__, "| Login failed, entering game-restart loop");
    for (int attempts = 0; attempts < MaxRestartAttempts && !need_exit(); ++attempts) {
        Log.info(__FUNCTION__, "| Restarting game client (attempt", attempts + 1, "/", MaxRestartAttempts, ")");
        if (!m_start_game_task_ptr->restart_game()) {
            Log.warn(__FUNCTION__, "| restart_game failed, retrying");
            sleep(3000);
            continue;
        }

        if (!m_account_switch_task_ptr->run()) {
            Log.warn(__FUNCTION__, "| Account switch failed after restart, retrying game restart");
            continue;
        }

        Log.info(__FUNCTION__, "| Game restarted, retrying login navigation");
        if (m_start_up_task_ptr->run()) {
            return true;
        }
        Log.warn(__FUNCTION__, "| Login navigation failed again, restarting game");
    }

    return false;
}

bool asst::StartUpTask::set_params(const json::value& params)
{
    LogTraceFunction;

    std::string account_name = params.get("account_name", std::string());
    std::string client_type = params.get("client_type", std::string());

    if (!Config.get_package_name(client_type)) {
        return false;
    }

    m_start_game = params.get("start_game_enabled", false);
    m_start_game_task_ptr->set_client_type(client_type).set_enable(m_start_game);
    m_account_switch_task_ptr->set_enable(!account_name.empty());
    m_account_switch_task_ptr->set_account(std::move(account_name));
    m_account_switch_task_ptr->set_client_type(std::move(client_type));

    m_ui_config_guard = params.get("ui_config_guard", false);
    m_ui_config_guard_params = json::object { { "mode", "save" } };
    if (auto theme = params.get("ui_config_guard_theme", std::string()); !theme.empty()) {
        m_ui_config_guard_params["theme"] = theme;
    }
    if (params.contains("ui_config_guard_random")) {
        m_ui_config_guard_params["random"] = params.get("ui_config_guard_random", false);
    }
    return true;
}
