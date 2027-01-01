#include "CopilotTask.h"

#include "Arknights-Tile-Pos/TileCalc2.hpp"

#include "Common/AsstBattleDef.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/CopilotConfig.h"
#include "Config/Miscellaneous/OperBoxDataConfig.h"
#include "Config/TaskData.h"
#include "Task/Miscellaneous/BattleFormationTask.h"
#include "Task/Miscellaneous/BattleProcessTask.h"
#include "Task/Miscellaneous/MultiCopilotTaskPlugin.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/Platform.hpp"

asst::CopilotTask::CopilotTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    m_multi_copilot_plugin_ptr(std::make_shared<MultiCopilotTaskPlugin>(callback, inst, TaskType))
{
    LogTraceFunction;

    m_multi_copilot_plugin_ptr->set_retry_times(0);
    m_subtasks.emplace_back(m_multi_copilot_plugin_ptr);
}

bool asst::CopilotTask::set_params(const json::value& params)
{
    LogTraceFunction;
    if (m_running) {
        LogError << __FUNCTION__ << "CopilotTask is running, cannot set params";
        return false;
    }

    using SupportUnitUsage = BattleFormationTask::SupportUnitUsage;
    using OperUsageGroups = battle::copilot::OperUsageGroups;

    bool use_sanity_potion = params.get("use_sanity_potion", false);                 // 是否使用理智药
    bool with_formation = params.get("formation", false);                            // 是否使用自动编队
    int formation_index = params.get("formation_index", 0);                          // 选择第几个编队，0为不选择
    bool add_trust = params.get("add_trust", false);                                 // 是否自动补信赖
    bool ignore_requirements = params.get("ignore_requirements", false);             // 跳过未满足的干员属性要求
    bool add_user_additional = params.contains("user_additional");                   // 是否自动补用户自定义干员
    auto support_unit_usage = static_cast<SupportUnitUsage>(
        params.get("support_unit_usage", static_cast<int>(SupportUnitUsage::None))); // 助战干员使用模式
    std::string support_unit_name = params.get("support_unit_name", std::string());

    m_multi_copilot_plugin_ptr->set_with_formation(with_formation);
    m_multi_copilot_plugin_ptr->set_formation_index(formation_index);
    m_multi_copilot_plugin_ptr->set_add_trust(add_trust);
    m_multi_copilot_plugin_ptr->set_ignore_requirements(ignore_requirements);
    m_multi_copilot_plugin_ptr->set_support_unit_usage(support_unit_usage);
    m_multi_copilot_plugin_ptr->set_support_unit_name(support_unit_name);
    m_multi_copilot_plugin_ptr->set_use_sanity_potion(use_sanity_potion);

    auto operbox_data_path_opt = params.find<std::string>("operbox_data_path"); // 干员辅助编队数据路径, 为空则禁用

    if (operbox_data_path_opt) {
        if (operbox_data_path_opt->empty() || !std::filesystem::exists(*operbox_data_path_opt)) {
            LogError << __FUNCTION__ << "| operbox_data_path is empty or does not exist";
            return false;
        }
        // 预检失败回调需要task指针，提前注入
        OperBoxData.set_task(this);
        OperBoxData.set_ignore_requirements(ignore_requirements);
        if (!OperBoxData.load(utils::path(*operbox_data_path_opt))) {
            LogError << __FUNCTION__ << "| OperBox data is empty or invalid, cannot perform precheck";
            json::value info = basic_info_with_what("OperboxDataParseFailed");
            callback(AsstMsg::SubTaskError, info);
            return false;
        }
    }

    auto filename_opt = params.find<std::string>("filename");
    auto multi_tasks_opt = params.find<json::array>("copilot_list"); // 多任务列表
    if (!filename_opt && !multi_tasks_opt) {
        LogError << __FUNCTION__ << "CopilotTask set_params failed, stage_name or filename not found";
        return false;
    }

    if (filename_opt) {
        m_multi_copilot_plugin_ptr->set_mode(MultiCopilotTaskPlugin::Mode::Single);

        auto copilot_opt = parse_copilot_filename(*filename_opt);
        if (!copilot_opt) {
            return false;
        }

        m_stage_name = Copilot.get_stage_name();
        MultiCopilotTaskPlugin::CopilotJob copilot_job;
        if (operbox_data_path_opt) {
            auto assignment_opt =
                OperBoxData.precheck(Copilot.get_data().groups, support_unit_usage != SupportUnitUsage::None);
            if (!assignment_opt) {
                return false;
            }
            copilot_job.assigned_groups = std::make_shared<OperUsageGroups>(std::move(*assignment_opt));
        }
        copilot_job.copilot_file = *copilot_opt;

        int loop_times = params.get("loop_times", 1);
        if (loop_times == 1) {
            m_multi_copilot_plugin_ptr->set_mode(MultiCopilotTaskPlugin::Mode::Single);
            m_multi_copilot_plugin_ptr->set_multi_copilot_config({ copilot_job });
        }
        else if (loop_times > 1) {
            m_multi_copilot_plugin_ptr->set_mode(MultiCopilotTaskPlugin::Mode::Repeat);
            m_multi_copilot_plugin_ptr->set_multi_copilot_config({ copilot_job });
            m_multi_copilot_plugin_ptr->set_repeat_times(loop_times);
        }
        else {
            LogError << __FUNCTION__ << "loop_times must be greater than 0";
            return false;
        }
    }
    else if (multi_tasks_opt) {
        m_multi_copilot_plugin_ptr->set_mode(MultiCopilotTaskPlugin::Mode::List);

        auto configs = static_cast<std::vector<MultiCopilotConfig>>(*multi_tasks_opt);
        std::vector<MultiCopilotTaskPlugin::CopilotJob> job_list;
        std::unordered_map<std::string, std::shared_ptr<OperUsageGroups>> operbox_assignments;
        for (const auto& [id, filename, nav_name, is_raid] : configs) {
            MultiCopilotTaskPlugin::CopilotJob copilot_job;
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
                copilot_job.nav_name = map_data->first.code;
            }
            else {
                LogInfo << __FUNCTION__ << " | navigation name override: " << *nav_name;
                copilot_job.nav_name = *nav_name;
            }
            copilot_job.assigned_groups = nullptr;
            if (operbox_data_path_opt) {
                if (operbox_assignments.find(filename) != operbox_assignments.end()) {
                    copilot_job.assigned_groups = operbox_assignments[filename];
                }
                else {
                    json::value info = basic_info_with_what("CopilotPrecheckFile");
                    info["details"]["nav_name"] = copilot_job.nav_name;
                    info["details"]["filename"] = filename;
                    callback(AsstMsg::SubTaskExtraInfo, info);
                    auto assignment_opt =
                        OperBoxData.precheck(Copilot.get_data().groups, support_unit_usage != SupportUnitUsage::None);
                    if (!assignment_opt) {
                        return false;
                    }
                    copilot_job.assigned_groups = std::make_shared<OperUsageGroups>(std::move(*assignment_opt));
                    operbox_assignments[filename] = copilot_job.assigned_groups;
                }
            }
            copilot_job.copilot_file = *copilot_opt;
            copilot_job.is_raid = is_raid;
            copilot_job.id = id; // ID 从0开始
            job_list.emplace_back(std::move(copilot_job));
        }

        m_multi_copilot_plugin_ptr->set_multi_copilot_config(std::move(job_list));
    }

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
        m_multi_copilot_plugin_ptr->set_user_additional(std::move(user_additional));
    }

    return true;
}

std::optional<std::filesystem::path> asst::CopilotTask::parse_copilot_filename(const std::string& name)
{
    auto path = utils::path(name);
    if (!Copilot.load(path)) {
        LogError << __FUNCTION__ << "CopilotConfig parse failed";
        json::value info = basic_info_with_what("CopilotFileReadError");
        callback(AsstMsg::SubTaskError, info);
        return std::nullopt;
    }
    return path;
}
