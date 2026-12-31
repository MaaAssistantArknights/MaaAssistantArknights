#include "CopilotTask.h"

#include <algorithm>
#include <format>

#include "Arknights-Tile-Pos/TileCalc2.hpp"

#include "Common/AsstBattleDef.h"
#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/CopilotConfig.h"
#include "Config/Miscellaneous/OperBoxDataConfig.h"
#include "Config/TaskData.h"
#include "Task/Fight/MedicineCounterTaskPlugin.h"
#include "Task/Miscellaneous/BattleFormationTask.h"
#include "Task/Miscellaneous/BattleProcessTask.h"
#include "Task/Miscellaneous/MultiCopilotTaskPlugin.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/Platform.hpp"

asst::CopilotTask::CopilotTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    m_multi_copilot_plugin_ptr(std::make_shared<MultiCopilotTaskPlugin>(callback, inst, TaskType)),
    m_formation_task_ptr(std::make_shared<BattleFormationTask>(callback, inst, TaskType)),
    m_battle_task_ptr(std::make_shared<BattleProcessTask>(callback, inst, TaskType)),
    m_stop_task_ptr(std::make_shared<ProcessTask>(callback, inst, TaskType))
{
    LogTraceFunction;

    m_multi_copilot_plugin_ptr->set_retry_times(0);
    m_multi_copilot_plugin_ptr->set_formation_task_ptr(m_formation_task_ptr);
    m_multi_copilot_plugin_ptr->set_battle_task_ptr(m_battle_task_ptr);
    m_subtasks.emplace_back(m_multi_copilot_plugin_ptr);

    auto start_1_tp = std::make_shared<ProcessTask>(callback, inst, TaskType);
    start_1_tp->set_tasks({ "BattleStartPre" }).set_retry_times(3).set_ignore_error(true);
    m_subtasks.emplace_back(start_1_tp);

    m_medicine_task_ptr = std::make_shared<ProcessTask>(callback, inst, TaskType);
    m_medicine_task_ptr->set_tasks({ "BattleStartPre@UseMedicine", "BattleStartPre@BattleQuickFormation" })
        .set_ignore_error(true);
    m_medicine_task_ptr->register_plugin<MedicineCounterTaskPlugin>()->set_count(999'999);
    m_subtasks.emplace_back(m_medicine_task_ptr);

    m_subtasks.emplace_back(m_formation_task_ptr)->set_retry_times(0);

    m_start_battle_task_ptr = std::make_shared<ProcessTask>(callback, inst, TaskType);
    m_start_battle_task_ptr->set_tasks({ "BattleStartAll" }).set_retry_times(3).set_ignore_error(false);
    m_subtasks.emplace_back(m_start_battle_task_ptr);

    // 跳过“以下干员出战后将被禁用，是否继续？”对话框
    auto start_3_tp = std::make_shared<ProcessTask>(callback, inst, TaskType);
    start_3_tp->set_tasks({ "SkipForbiddenOperConfirm", "Stop" }).set_ignore_error(false);
    m_subtasks.emplace_back(start_3_tp);

    m_subtasks.emplace_back(m_battle_task_ptr)->set_retry_times(0);

    m_stop_task_ptr->set_enable(false);
    m_subtasks.emplace_back(m_stop_task_ptr);
    m_subtasks_per_run = m_subtasks.size();
}

bool asst::CopilotTask::run()
{
    if (!m_auto_restart) {
        return InterfaceTask::run();
    }

    return run_with_auto_restart();
}

bool asst::CopilotTask::set_params(const json::value& params)
{
    LogTraceFunction;

    using SupportUnitUsage = BattleFormationTask::SupportUnitUsage;
    using OperUsageGroups = battle::copilot::OperUsageGroups;

    if (m_has_subtasks_duplicate) {
        Log.error(__FUNCTION__, "CopilotTask set_params failed, already set params");
        return false;
    }

    bool use_sanity_potion = params.get("use_sanity_potion", false);                 // 是否使用理智药
    bool with_formation = params.get("formation", false);                            // 是否使用自动编队
    int formation_index = params.get("formation_index", 0);                          // 选择第几个编队，0为不选择
    bool add_trust = params.get("add_trust", false);                                 // 是否自动补信赖
    bool ignore_requirements = params.get("ignore_requirements", false);             // 跳过未满足的干员属性要求
    bool add_user_additional = params.contains("user_additional");                   // 是否自动补用户自定义干员
    auto support_unit_usage = static_cast<SupportUnitUsage>(
        params.get("support_unit_usage", static_cast<int>(SupportUnitUsage::None))); // 助战干员使用模式
    std::string support_unit_name = params.get("support_unit_name", std::string());
    std::string operbox_data_path = params.get("operbox_data_path", std::string());  // 干员辅助编队数据路径, 为空则禁用
    bool use_operbox = !operbox_data_path.empty();

    if (use_operbox) {
        // 预检失败回调按编队缺干员协议从编队任务对象发出，GUI 侧直接复用 OperatorMissing 分支处理
        OperBoxData.set_task(m_formation_task_ptr.get());
        OperBoxData.set_ignore_requirements(ignore_requirements);
        if (!OperBoxData.load(utils::path(operbox_data_path))) {
            LogError << __FUNCTION__ << "| OperBox data is empty or invalid, cannot perform precheck";
            json::value info = basic_info_with_what("OperboxDataParseFailed");
            callback(AsstMsg::SubTaskError, info);
            return false;
        }
    }

    constexpr int DefaultAutoRestartTimes = 3; // 未传入参数时的默认重开次数
    constexpr int MinAutoRestartTimes = 1;     // 每个作业允许重开的次数下限
    constexpr int MaxAutoRestartTimes = 999;   // 与界面控件保持一致的重开次数上限

    const int normalized_auto_restart_times = std::clamp(
        params.get("auto_restart_times", DefaultAutoRestartTimes),
        MinAutoRestartTimes,
        MaxAutoRestartTimes);                                                  // 将外部参数限制在界面允许的范围内

    m_auto_restart = params.get("auto_restart", false);                        // 漏怪或战斗失败时自动重开当前作业
    m_auto_restart_times = static_cast<size_t>(normalized_auto_restart_times); // 每个作业最大重开次数

    auto filename_opt = params.find<std::string>("filename");
    auto multi_tasks_opt = params.find<json::array>("copilot_list"); // 多任务列表
    if (!filename_opt && !multi_tasks_opt) {
        LogError << __FUNCTION__ << "CopilotTask set_params failed, stage_name or filename not found";
        return false;
    }

    if (filename_opt) {
        m_multi_copilot_plugin_ptr->set_enable(false);
        auto copilot_opt = parse_copilot_filename(*filename_opt);
        if (!copilot_opt) {
            return false;
        }
        if (use_operbox) {
            auto assignment_opt =
                OperBoxData.precheck(Copilot.get_data().groups, support_unit_usage != SupportUnitUsage::None);
            if (!assignment_opt) {
                return false;
            }
            m_formation_task_ptr->set_assigned_groups(std::move(*assignment_opt));
        }
        else {
            m_formation_task_ptr->set_assigned_groups(std::nullopt);
        }
        m_stage_name = Copilot.get_stage_name();
        if (!m_battle_task_ptr->set_stage_name(m_stage_name)) {
            Log.error("Not support stage");
            json::value info = basic_info_with_what("CopilotStageNotSupported");
            info["details"]["stage_name"] = m_stage_name;
            callback(AsstMsg::SubTaskError, info);
            return false;
        }
        const auto map_data = Tile.find(m_stage_name);
        if (m_auto_restart && map_data && map_data->first.levelId.starts_with("obt/campaign/")) {
            // 剿灭作战允许漏怪，也没有星级结算可供判断战果
            LogWarn << __FUNCTION__ << "auto restart is not applicable to annihilation, ignored:" << m_stage_name;
            m_auto_restart = false;
        }
        m_battle_task_ptr->set_wait_until_end(m_auto_restart);
    }
    else if (multi_tasks_opt) {
        m_multi_copilot_plugin_ptr->set_enable(true); // 启用多任务插件, 自动覆盖Copilot中的配置
        m_battle_task_ptr->set_wait_until_end(true);
        auto configs = static_cast<std::vector<MultiCopilotConfig>>(*multi_tasks_opt);
        std::vector<MultiCopilotTaskPlugin::MultiCopilotConfig> configs_cvt;
        std::unordered_map<std::string, std::shared_ptr<OperUsageGroups>> operbox_assignments;
        for (const auto& [id, filename, nav_name, is_raid] : configs) {
            MultiCopilotTaskPlugin::MultiCopilotConfig config_cvt;
            auto copilot_opt = parse_copilot_filename(filename);
            if (!copilot_opt) {
                return false;
            }
            const auto& stage_name = Copilot.get_stage_name();
            const auto& map_data = Tile.find(stage_name);
            if (!map_data || !json::open(map_data->second)) {
                return false;
            }
            if (!nav_name) {
                config_cvt.nav_name = map_data->first.code;
            }
            else {
                LogInfo << __FUNCTION__ << " | navigation name override: " << *nav_name;
                config_cvt.nav_name = *nav_name;
            }
            config_cvt.assigned_groups = nullptr;
            if (use_operbox) {
                if (operbox_assignments.find(filename) != operbox_assignments.end()) {
                    config_cvt.assigned_groups = operbox_assignments[filename];
                }
                else {
                    json::value info = basic_info_with_what("CopilotPrecheckFile");
                    info["details"]["nav_name"] = config_cvt.nav_name;
                    info["details"]["filename"] = filename;
                    callback(AsstMsg::SubTaskExtraInfo, info);
                    auto assignment_opt =
                        OperBoxData.precheck(Copilot.get_data().groups, support_unit_usage != SupportUnitUsage::None);
                    if (!assignment_opt) {
                        return false;
                    }
                    config_cvt.assigned_groups = std::make_shared<OperUsageGroups>(std::move(*assignment_opt));
                    operbox_assignments[filename] = config_cvt.assigned_groups;
                }
            }
            config_cvt.copilot_file = *copilot_opt;
            config_cvt.is_raid = is_raid;
            config_cvt.id = id; // ID 从0开始
            configs_cvt.emplace_back(std::move(config_cvt));
        }

        const size_t count = configs_cvt.size();
        if (count == 0) {
            LogError << __FUNCTION__ << "Copilot list is empty";
            return false;
        }
        m_run_count = count;
        // 追加任务
        const auto original_subtasks = m_subtasks;
        m_subtasks.reserve(original_subtasks.size() * count);
        for (size_t i = 1; i < count; ++i) {
            m_subtasks.insert(m_subtasks.end(), original_subtasks.begin(), original_subtasks.end());
        }
        m_multi_copilot_plugin_ptr->set_multi_copilot_config(std::move(configs_cvt));
        m_has_subtasks_duplicate = true;

        for (const auto& obj : *multi_tasks_opt) {
            if (obj.contains("is_paradox")) {
                Log.error("================  !DEPRECATED!  ================");
                LogError << "`is_paradox` has been deprecated since v6.1.2;";
                LogError << "Please use 'ParadoxCopilotTask' for paradox copilot;";
                Log.error("================  !DEPRECATED!  ================");
                return false;
            }
        }
    }

    m_medicine_task_ptr->set_enable(use_sanity_potion);

    m_formation_task_ptr->set_enable(with_formation);
    m_formation_task_ptr->set_select_formation(formation_index);
    m_formation_task_ptr->set_add_trust(add_trust);
    m_formation_task_ptr->set_ignore_requirements(ignore_requirements);
    m_formation_task_ptr->set_support_unit_usage(support_unit_usage);
    m_formation_task_ptr->set_specific_support_unit(support_unit_name);

    if (auto opt = params.find<json::array>("user_additional"); with_formation && add_user_additional && opt) {
        std::vector<std::pair<std::string, int>> user_additional;
        for (const auto& op : *opt) {
            std::string name = op.get("name", std::string());
            if (name.empty()) {
                continue;
            }
            if (BattleData.is_name_invalid(battle::Role::Unknown, name)) {
                LogError << __FUNCTION__ << "| User additional oper" << name << "is invalid";
                json::value info = basic_info_with_what("UserAdditionalOperInvalid");
                info["details"]["name"] = name;
                callback(AsstMsg::SubTaskError, info);
                return false;
            }
            user_additional.emplace_back(std::pair<std::string, int> { std::move(name), op.get("skill", 0) });
        }
        m_formation_task_ptr->set_user_additional(std::move(user_additional));
    }

    m_battle_task_ptr->set_formation_task_ptr(m_formation_task_ptr->get_opers_in_formation());
    m_battle_task_ptr->set_abort_on_leak(m_auto_restart);

    const size_t loop_times = static_cast<size_t>(std::max(params.get("loop_times", 1), 1));
    m_stop_task_ptr->set_enable(false); // 清除上一次 set_params 留下的结算任务启用状态
    // 单作业只执行一次时没有后续操作，确认三星后即结束，停留在结算页，与不启用自动重开时一致
    const bool stay_on_settlement = m_auto_restart && !m_multi_copilot_plugin_ptr->get_enable() && loop_times == 1;
    m_stop_task_ptr->set_times_limit("Copilot@ClickCornerUntilStartButton", stay_on_settlement ? 0 : INT_MAX);
    if (m_auto_restart) {
        m_stop_task_ptr->set_tasks({ "Copilot@WaitUntilEndOfAction-AutoRestart" });
        m_stop_task_ptr->set_enable(true);
    }
    else if (m_multi_copilot_plugin_ptr->get_enable()) {
        // 如果没三星就中止
        // 悖论模拟不需要强制三星，因为练度等关系有概率不过，反正不消耗理智，走单独的退出逻辑
        // EDIT: UI 上取消勾选需要按顺序，非三星通关会导致取消的内容错误
        /* if (m_paradox_task_ptr->get_enable()) {
             m_stop_task_ptr->set_tasks({ "ClickCornerUntilReturnButton" });
         }
         else {
             m_stop_task_ptr->set_tasks({ "Copilot@WaitUntilEndOfAction" });
         }*/
        m_stop_task_ptr->set_tasks({ "Copilot@WaitUntilEndOfAction" }); // 带三星检查
        m_stop_task_ptr->set_enable(true);
    }
    else if (loop_times > 1) {
        m_stop_task_ptr->set_tasks({ "ClickCornerUntilStartButton" });
        m_stop_task_ptr->set_enable(true);
    }

    if (!m_multi_copilot_plugin_ptr->get_enable()) {
        m_run_count = loop_times;
        if (loop_times > 1) {
            const auto original_subtasks = m_subtasks;
            m_subtasks.reserve(original_subtasks.size() * loop_times);
            for (size_t i = 1; i < loop_times; ++i) {
                m_subtasks.insert(m_subtasks.end(), original_subtasks.begin(), original_subtasks.end());
            }
            m_has_subtasks_duplicate = true;
        }
    }

    return true;
}

bool asst::CopilotTask::run_with_auto_restart()
{
    if (!m_enable) {
        LogInfo << __FUNCTION__ << "Task disabled, pass" << basic_info().to_string();
        return true;
    }
    m_running = true;

    notify_auto_restart(AutoRestartState::Enabled, 0);

    const bool is_multi = m_multi_copilot_plugin_ptr->get_enable();
    if (!is_multi && !check_difficulty()) {
        return false;
    }
    for (size_t run_index = 0; run_index < m_run_count; ++run_index) {
        size_t restart_times = 0;
        bool skip_stage_navigation = false;
        if (run_index > 0 && !is_multi && !return_to_single_stage()) {
            return false;
        }
        while (!need_exit()) {
            const auto result = run_stage_attempt(run_index, skip_stage_navigation);
            if (need_exit()) { // 手动停止时各子任务会提前返回，结果不可信
                return false;
            }
            if (result == StageAttemptResult::Success) {
                if (restart_times > 0) {
                    notify_auto_restart(AutoRestartState::Recovered, run_index, restart_times);
                }
                break;
            }
            if (result == StageAttemptResult::Error) {
                return false;
            }
            if (restart_times >= m_auto_restart_times) {
                notify_auto_restart(AutoRestartState::LimitReached, run_index, restart_times, result);
                return false;
            }

            ++restart_times;
            notify_auto_restart(AutoRestartState::Restarting, run_index, restart_times, result);

            // 先识别编队/关卡页面，再推进结算；每次点击后都重新识别，避免误点编队页右上角。
            ProcessTask recovery(*this, { "Copilot@AutoRestartRecovery" });
            if (!recovery.set_retry_times(20).run()) {
                return false;
            }
            skip_stage_navigation = recovery.get_last_task_name() == "BattleStartPre@BattleQuickFormation";
            if (skip_stage_navigation) {
                // 仍在当前关卡的编队页，直接进入下一轮 BattleStartPre。
                // 多作业保留已加载配置和游标，既不回退也不再次加载/导航。
                continue;
            }
            if (recovery.get_last_task_name() != "Copilot@BattleStartPreFlag" &&
                recovery.get_last_task_name() != "Copilot@BattleStartPreFlag-Return") {
                LogError << __FUNCTION__ << "Failed to recover a stage or formation page";
                return false;
            }

            if (!is_multi) {
                if (!return_to_single_stage()) {
                    return false;
                }
                continue;
            }
            // 多作业每次加载配置时会先推进游标；重试前回退一次，确保仍加载并导航到当前作业。
            if (!m_multi_copilot_plugin_ptr->retry_current_config()) {
                LogError << __FUNCTION__ << "Failed to rewind multi-copilot config for auto restart";
                return false;
            }
        }
        if (need_exit()) {
            return false;
        }
    }
    return true;
}

asst::CopilotTask::StageAttemptResult asst::CopilotTask::run_stage_attempt(size_t run_index, bool skip_stage_navigation)
{
    // m_subtasks 中的重复分组共享任务对象；每次尝试只运行当前执行轮次，避免重试时跳入下一轮。
    const size_t begin = run_index * m_subtasks_per_run;
    const size_t end = begin + m_subtasks_per_run;
    if (end > m_subtasks.size()) {
        LogError << __FUNCTION__ << "Invalid Copilot subtask range:" << begin << end << m_subtasks.size();
        return StageAttemptResult::Error;
    }

    const int task_delay = Config.get_options().task_delay;
    // ProcessTask 在多次尝试间复用并保留执行计数，每次尝试前重置，使资源中的 maxTimes 对单次尝试生效
    m_stop_task_ptr->reset_exec_times("Copilot@FightMissionFailed-AutoRestart")
        .reset_exec_times("Copilot@WaitUntilEndOfAction-AutoRestart");

    for (size_t index = begin; index < end; ++index) {
        if (need_exit()) {
            return StageAttemptResult::Error;
        }

        const auto& task_ptr = m_subtasks.at(index);
        if (!task_ptr->get_enable() || (skip_stage_navigation && task_ptr == m_multi_copilot_plugin_ptr)) {
            continue;
        }

        LogTrace << __FUNCTION__ << "Run subtask" << index - begin + 1 << "/" << m_subtasks_per_run
                 << task_ptr->basic_info().to_string();
        task_ptr->set_task_id(m_task_id);

        const bool succeeded = task_ptr->run();
        if (task_ptr == m_stop_task_ptr) {
            // 失败节点是流程的正常终点，run 同样返回 true，需要看流程停在了哪个节点
            const std::string& last_task = m_stop_task_ptr->get_last_task_name();
            if (last_task == "Copilot@FightMissionFailed-AutoRestart" ||
                last_task == "Copilot@EndOfActionNoStar-AutoRestart") {
                return StageAttemptResult::RetryAfterFailure;
            }
        }
        if (!succeeded) {
            const bool is_battle = task_ptr == m_battle_task_ptr;
            if (is_battle && m_battle_task_ptr->can_retry_after_leak()) {
                return StageAttemptResult::RetryAfterLeak;
            }
            // 漏怪后来不及放弃就已经结束的战斗，由后续结算流程判断战果
            const bool to_settle = is_battle && m_battle_task_ptr->has_ended_after_leak();
            if (!to_settle && !task_ptr->get_ignore_error()) {
                return StageAttemptResult::Error;
            }
        }

        if (task_ptr == m_start_battle_task_ptr) {
            lock_start_battle_task();
        }

        if (index + 1 != end) {
            sleep(task_delay);
        }
    }
    return StageAttemptResult::Success;
}

// 突袭由关卡页上的按钮切换，战斗结束后会恢复为普通难度，因此首次开战前先记下难度，重开时还原。
// 突袭演习与普通演习的编队页完全相同，从该页开始时先返回关卡页确认。险地与磨难由游戏保持，不需要还原。
bool asst::CopilotTask::check_difficulty()
{
    LogTraceFunction;

    const auto map_data = Tile.find(m_stage_name);
    if (!map_data) {
        return true;
    }
    const std::string& stage_id = map_data->first.stageId;
    if (!Tile.find(stage_id.substr(0, stage_id.find('#')) + "#f#")) { // 关卡没有突袭难度
        return true;
    }

    ProcessTask check_task(*this, { "RaidConfirm", "NormalConfirm", "Copilot@AutoRestartDifficultyExercise", "Stop" });
    check_task.run();
    const std::string& last_task = check_task.get_last_task_name();
    if (last_task != "RaidConfirm" && last_task != "NormalConfirm" && last_task != "Stop") {
        LogError << __FUNCTION__ << "Failed to return to the stage page, stopped at" << last_task;
        return false;
    }
    m_is_raid = last_task == "RaidConfirm";
    LogInfo << __FUNCTION__ << last_task;

    if (check_task.get_exec_times("Copilot@AutoRestartDifficultyExercise") > 0) {
        set_start_battle_task("BattleStartExercise");
        return enter_exercise();
    }
    return true; // 停留在关卡页时，由后续流程点击开始行动
}

// 单作业的难度与演习由用户在开始前选定，首次开战后只接受同一种开始按钮，避免重开时以其他方式开战
void asst::CopilotTask::lock_start_battle_task()
{
    if (m_multi_copilot_plugin_ptr->get_enable() || !m_start_battle_task_name.empty()) {
        return;
    }

    for (const std::string& name : Task.get("BattleStartAll")->next) {
        if (m_start_battle_task_ptr->get_exec_times(name) > 0) {
            set_start_battle_task(name);
            m_is_raid |= name == "BattleStartRaid";
            return;
        }
    }
}

void asst::CopilotTask::set_start_battle_task(const std::string& name)
{
    LogInfo << __FUNCTION__ << name;
    m_start_battle_task_name = name;
    m_start_battle_task_ptr->set_tasks({ name });
}

// 演习从单独的按钮进入编队页，关卡页的开始行动会消耗理智
bool asst::CopilotTask::enter_exercise()
{
    return ProcessTask(*this, { "Copilot@AutoRestartExercise" }).run();
}

// 战斗结束后游戏可能收起关卡介绍、回到地图；单作业没有导航步骤，需要重新打开关卡
bool asst::CopilotTask::return_to_single_stage()
{
    LogTraceFunction;

    constexpr int MaxNavigationTimes = 2; // 刚从该关卡返回，正常情况下关卡就在当前画面中

    if (m_start_battle_task_name == "BattleStartOCR") {
        LogError << __FUNCTION__ << "Start button was only recognized by text, unable to tell practice from battle";
        return false;
    }

    const auto map_data = Tile.find(m_stage_name);
    if (!map_data) {
        LogError << __FUNCTION__ << "stage not found:" << m_stage_name;
        return false;
    }
    const std::string& stage_code = map_data->first.code;
    // 单作业的 m_multi_copilot_plugin_ptr 处于禁用状态，由它创建的子任务也会被跳过，因此另建一个用于导航
    MultiCopilotTaskPlugin navigator(m_callback, m_inst, TaskType);
    navigator.set_task_id(m_task_id);
    if (!navigator.open_stage(stage_code, m_is_raid, true, MaxNavigationTimes)) {
        LogError << __FUNCTION__ << "Failed to open stage:" << stage_code;
        return false;
    }

    return m_start_battle_task_name != "BattleStartExercise" || enter_exercise();
}

void asst::CopilotTask::notify_auto_restart(
    AutoRestartState state,
    size_t run_index,
    size_t restart_times,
    StageAttemptResult reason)
{
    const std::string state_name = [state]() {
        switch (state) {
        case AutoRestartState::Enabled:
            return "Enabled";
        case AutoRestartState::Restarting:
            return "Restarting";
        case AutoRestartState::Recovered:
            return "Recovered";
        case AutoRestartState::LimitReached:
            return "LimitReached";
        }
        return "Unknown";
    }();
    const std::string reason_name = reason == StageAttemptResult::RetryAfterLeak      ? "EnemyLeak"
                                    : reason == StageAttemptResult::RetryAfterFailure ? "BattleFailed"
                                                                                      : "None";

    const std::string message = std::format(
        "state: {}, run: {}/{}, restart: {}/{}, reason: {}",
        state_name,
        run_index + 1,
        m_run_count,
        restart_times,
        m_auto_restart_times,
        reason_name);
    switch (state) {
    case AutoRestartState::LimitReached:
        LogError << __FUNCTION__ << message;
        break;
    case AutoRestartState::Restarting:
        LogWarn << __FUNCTION__ << message;
        break;
    default:
        LogInfo << __FUNCTION__ << message;
        break;
    }

    auto info = basic_info_with_what("CopilotAutoRestart");
    info["details"] = json::object {
        { "state", state_name },   { "times", restart_times },     { "max_times", m_auto_restart_times },
        { "reason", reason_name }, { "run_index", run_index + 1 }, { "run_count", m_run_count },
    };
    callback(AsstMsg::SubTaskExtraInfo, info);
}

std::optional<std::filesystem::path> asst::CopilotTask::parse_copilot_filename(const std::string& name)
{
    auto path = utils::path(name);
    if (!Copilot.load(path)) {
        Log.error("CopilotConfig parse failed");
        // 发结构化错误让 GUI 报准确原因，避免落到通用启动失败兜底
        json::value info = basic_info_with_what("CopilotFileReadError");
        callback(AsstMsg::SubTaskError, info);
        return std::nullopt;
    }
    return path;
}
