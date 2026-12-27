#include "SSSCopilotTask.h"

#include <algorithm>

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
    // 允许从战前任一界面进入并推进到阵容确认；若已在阵容确认或开始部署界面则限次 0 直接跳过
    m_begin_task_ptr
        ->set_tasks(
            { prefix + "SSSBegin",
              prefix + "SSSBuffChoose",
              prefix + "SSSDebuffConfirm",
              prefix + "SSSEquipmentConfirm",
              "SSSTeamConfirm",
              "SSSStartFighting" })
        .set_times_limit("SSSTeamConfirm", 0)
        .set_times_limit("SSSStartFighting", 0)
        .set_ignore_error(false);
    m_equipment_plugin_ptr = m_begin_task_ptr->register_plugin<SSSEquipmentTaskPlugin>();
    m_equipment_plugin_ptr->set_retry_times(0);
    m_equipment_plugin_ptr->set_enable(false);

    m_formation_task_ptr->set_data_resource(BattleFormationTask::DataResource::SSSCopilot);
    m_formation_task_ptr->set_retry_times(0);

    m_stage_task_ptr->set_formation_task_ptr(m_formation_task_ptr->get_opers_in_formation());
    m_stage_task_ptr->register_plugin<SSSDropRewardsTaskPlugin>();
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

    constexpr int SssRequiredFormationCount = 20;
    const size_t core_count = static_cast<size_t>(
        std::ranges::count_if(sss_data.groups, [](const auto& group) { return !group.opers.empty(); }));
    int tool_men_total = 0;
    for (const auto& [role, count] : sss_data.tool_men) {
        if (count.total() > 0) {
            tool_men_total += count.total();
        }
    }
    const int configured_total = static_cast<int>(core_count) + tool_men_total;
    if (with_formation && configured_total < SssRequiredFormationCount) {
        const int missing = SssRequiredFormationCount - configured_total;
        LogError << __FUNCTION__ << "| SSS formation operator count insufficient:" << configured_total
                 << "configured (core:" << core_count << ", tool_men:" << tool_men_total << "), requires"
                 << SssRequiredFormationCount << ", missing" << missing;
        json::value info = basic_info_with_what("SSSFormationCountInsufficient");
        info["details"]["required"] = SssRequiredFormationCount;
        info["details"]["configured"] = configured_total;
        info["details"]["missing"] = missing;
        callback(AsstMsg::SubTaskError, info);
        return false;
    }
    if (with_formation && configured_total > SssRequiredFormationCount) {
        const int excess = configured_total - SssRequiredFormationCount;
        LogError << __FUNCTION__ << "| SSS formation operator count exceeded:" << configured_total
                 << "configured (core:" << core_count << ", tool_men:" << tool_men_total << "), max"
                 << SssRequiredFormationCount << ", excess" << excess;
        json::value info = basic_info_with_what("SSSFormationCountExceeded");
        info["details"]["required"] = SssRequiredFormationCount;
        info["details"]["configured"] = configured_total;
        info["details"]["excess"] = excess;
        callback(AsstMsg::SubTaskError, info);
        return false;
    }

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
    m_formation_task_ptr->set_enable(with_formation && (core_count > 0 || tool_men_total > 0));

    // 按循环次数重建子任务链，使每轮确认阵容与进入部署界面各自持有独立的执行次数计数
    const std::string prefix = inst_string() + "@";
    const int raw_loop_times = params.get("loop_times", 1);
    const size_t loop_times = raw_loop_times > 0 ? static_cast<size_t>(raw_loop_times) : 1;
    m_subtasks.clear();
    m_subtasks.reserve(loop_times * 5);
    for (size_t i = 0; i < loop_times; ++i) {
        m_subtasks.emplace_back(m_begin_task_ptr);
        m_subtasks.emplace_back(m_formation_task_ptr);

        // 识别到阵容确认才点击，已在开始部署界面则限次 0 跳过，避免转场空档提前退出
        auto confirm_tp = std::make_shared<ProcessTask>(m_callback, m_inst, TaskType);
        confirm_tp->set_tasks({ prefix + "SSSTeamConfirm", "SSSStartFighting" })
            .set_times_limit("SSSStartFighting", 0)
            .set_ignore_error(false);
        m_subtasks.emplace_back(std::move(confirm_tp));

        // 核验确已进入开始部署界面，防止阵容确认达到点击上限后仍停留在确认页而误入关卡管理循环
        auto wait_deploy_tp = std::make_shared<ProcessTask>(m_callback, m_inst, TaskType);
        wait_deploy_tp->set_tasks({ "SSSStartFighting" })
            .set_times_limit("SSSStartFighting", 0)
            .set_ignore_error(false);
        m_subtasks.emplace_back(std::move(wait_deploy_tp));

        m_subtasks.emplace_back(m_stage_task_ptr);
    }

    return true;
}
