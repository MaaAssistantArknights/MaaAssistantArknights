#include "SSSCopilotTask.h"

#include "Config/Miscellaneous/OperBoxDataConfig.h"
#include "Config/Miscellaneous/SSSCopilotConfig.h"
#include "Config/TaskData.h"
#include "Task/Miscellaneous/BattleFormationTask.h"
#include "Task/ProcessTask.h"
#include "Task/SSS/SSSDropRewardsTaskPlugin.h"
#include "Task/SSS/SSSEquipmentTaskPlugin.h"
#include "Task/SSS/SSSStageManagerTask.h"
#include "Utils/Logger.hpp"
#include "Utils/Platform.hpp"

asst::SSSCopilotTask::SSSCopilotTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    m_begin_task_ptr(std::make_shared<ProcessTask>(callback, inst, TaskType)),
    m_formation_task_ptr(std::make_shared<BattleFormationTask>(callback, inst, TaskType)),
    m_stage_task_ptr(std::make_shared<SSSStageManagerTask>(callback, inst, TaskType))
{
    LogTraceFunction;

    const std::string prefix = inst_string() + "@";
    // 允许从战前任一界面进入并推进到阵容确认；若已在阵容确认或开战界面则限次 0 直接跳过
    m_begin_task_ptr
        ->set_tasks(
            { prefix + "SSSBegin",
              prefix + "SSSBuffChoose",
              prefix + "SSSDebuffConfirm",
              prefix + "SSSBuffChooseConfirm",
              prefix + "SSSEquipmentConfirm",
              "SSSTeamConfirm",
              "SSSStartFighting",
              "SSSStartFighting2" })
        .set_times_limit("SSSTeamConfirm", 0)
        .set_times_limit("SSSStartFighting", 0)
        .set_times_limit("SSSStartFighting2", 0)
        .set_ignore_error(false);
    m_equipment_plugin_ptr = m_begin_task_ptr->register_plugin<SSSEquipmentTaskPlugin>();
    m_equipment_plugin_ptr->set_retry_times(0);
    m_equipment_plugin_ptr->set_enable(false);
    m_subtasks.emplace_back(m_begin_task_ptr);

    m_formation_task_ptr->set_data_resource(BattleFormationTask::DataResource::SSSCopilot);
    m_formation_task_ptr->set_retry_times(0);
    m_subtasks.emplace_back(m_formation_task_ptr);

    // 识别到阵容确认才点击，已在开始部署/开始行动界面则限次 0 跳过，避免转场空档提前退出
    auto start_2_tp = std::make_shared<ProcessTask>(callback, inst, TaskType);
    start_2_tp->set_tasks({ prefix + "SSSTeamConfirm", "SSSStartFighting", "SSSStartFighting2" })
        .set_times_limit("SSSStartFighting", 0)
        .set_times_limit("SSSStartFighting2", 0)
        .set_ignore_error(false);
    m_subtasks.emplace_back(start_2_tp);

    m_stage_task_ptr->set_formation_task_ptr(m_formation_task_ptr->get_opers_in_formation());
    m_stage_task_ptr->register_plugin<SSSDropRewardsTaskPlugin>();
    m_subtasks.emplace_back(m_stage_task_ptr);
}

bool asst::SSSCopilotTask::run()
{
    // 重跑前恢复装备插件状态、起始任务开关与本轮编队标记
    m_equipment_plugin_ptr->reset_failed();
    m_begin_task_ptr->set_enable(true);
    m_formation_task_ptr->reset_sss_formed();
    return InterfaceTask::run();
}

bool asst::SSSCopilotTask::should_stop() const
{
    return m_equipment_plugin_ptr != nullptr && m_equipment_plugin_ptr->failed();
}

bool asst::SSSCopilotTask::set_params(const json::value& params)
{
    LogTraceFunction;

    if (m_running) {
        Log.error("SSSCopilotTask not support set_params when running");
        return false;
    }

    auto filename_opt = params.find<std::string>("filename");
    if (!filename_opt) {
        Log.error("SSSCopilotTask set_params failed, stage_name or filename not found");
        return false;
    }

    if (!SSSCopilot.load(utils::path(*filename_opt))) {
        Log.error("SSSCopilotConfig parse failed");
        return false;
    }

    if (const auto& buff = SSSCopilot.get_data().buff; !buff.empty()) {
        Task.get<OcrTaskInfo>(inst_string() + "@SSSBuffChoose")->text = { buff };
    }

    const auto& sss_data = SSSCopilot.get_data();

    const bool with_formation = params.get("formation", false);
    const bool ignore_requirements = params.get("ignore_requirements", false);
    const std::string operbox_data_path = params.get("operbox_data_path", std::string());
    const bool use_operbox = with_formation && !operbox_data_path.empty();

    // 自动设置装备/策略与自动编队均只在勾选自动编队后执行
    m_equipment_plugin_ptr->set_enable(with_formation);

    if (use_operbox) {
        OperBoxData.set_task(m_formation_task_ptr.get());
        OperBoxData.set_ignore_requirements(ignore_requirements);
        if (!OperBoxData.load(utils::path(operbox_data_path))) {
            LogError << __FUNCTION__ << "| OperBox data is empty or invalid, cannot perform precheck";
            json::value info = basic_info_with_what("OperboxDataParseFailed");
            callback(AsstMsg::SubTaskError, info);
            return false;
        }
        auto assigned_groups = OperBoxData.precheck(sss_data.groups, false);
        if (!assigned_groups) {
            return false;
        }
        m_formation_task_ptr->set_assigned_groups(std::move(*assigned_groups));
    }
    else {
        m_formation_task_ptr->set_assigned_groups(std::nullopt);
    }

    m_formation_task_ptr->set_ignore_requirements(ignore_requirements);
    m_formation_task_ptr->set_use_operbox(use_operbox);

    bool has_tool_men = false;
    for (const auto& [role, count] : sss_data.tool_men) {
        if (count.total() > 0) {
            has_tool_men = true;
            break;
        }
    }
    m_formation_task_ptr->set_enable(with_formation && (!sss_data.groups.empty() || has_tool_men));

    size_t loop_times = params.get("loop_times", 1);
    if (loop_times > 1) {
        m_subtasks.reserve(m_subtasks.size() * loop_times);
        auto raw_end = m_subtasks.end();
        for (size_t i = 1; i < loop_times; ++i) {
            // FIXME: 如果多次调用 set_params，这里复制的会有问题
            m_subtasks.insert(m_subtasks.end(), m_subtasks.begin(), raw_end);
        }
    }

    return true;
}
