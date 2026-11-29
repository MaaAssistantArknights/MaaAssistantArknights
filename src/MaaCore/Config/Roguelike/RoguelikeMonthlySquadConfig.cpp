#include "RoguelikeMonthlySquadConfig.h"

#include <unordered_set>
#include <utility>

#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

bool asst::RoguelikeMonthlySquadConfig::tasks_by_index(const std::string& theme) const
{
    const auto theme_iter = m_tasks.find(theme);
    return theme_iter != m_tasks.cend() && !theme_iter->second.by_index.empty();
}

std::optional<asst::MonthlySquadTask> asst::RoguelikeMonthlySquadConfig::get_task(
    const std::string& theme,
    const std::optional<int>& squad_index) const
{
    const auto theme_iter = m_tasks.find(theme);
    if (theme_iter == m_tasks.cend()) {
        return std::nullopt;
    }

    const auto& tasks = theme_iter->second;
    if (squad_index.has_value()) {
        const auto task_iter = tasks.by_index.find(*squad_index);
        if (task_iter != tasks.by_index.cend()) {
            return task_iter->second;
        }
    }
    return tasks.default_task;
}

bool asst::RoguelikeMonthlySquadConfig::parse(const json::value& json)
{
    LogTraceFunction;

    if (!json.is_object()) {
        LogError << __FUNCTION__ << "monthly squad config must be an object";
        return false;
    }

    const std::string theme = m_path.parent_path().filename().string();
    static const std::unordered_set<std::string> MonthlySquadThemes = {
        "Phantom",
        "Mizuki",
        "Sami",
        "Sarkaz",
        "JieGarden",
    };
    if (!MonthlySquadThemes.contains(theme)) {
        LogError << __FUNCTION__ << "invalid monthly squad theme:" << theme;
        return false;
    }

    ThemeTasks tasks;
    for (const auto& [squad_key, task_json] : json.as_object()) {
        if (!task_json.is_object()) {
            LogError << __FUNCTION__ << "monthly squad task must be an object, theme:" << theme
                     << "squad:" << squad_key;
            return false;
        }

        const bool is_default = squad_key == "default";
        int squad_index = 0;
        if (!is_default && (!utils::chars_to_number(squad_key, squad_index) || squad_index < 1 || squad_index > 8)) {
            LogError << __FUNCTION__ << "invalid monthly squad key, theme:" << theme << "squad:" << squad_key;
            return false;
        }
        const auto add_task = [&](MonthlySquadTask&& task) {
            if (is_default) {
                tasks.default_task = std::move(task);
            }
            else {
                tasks.by_index.insert_or_assign(squad_index, std::move(task));
            }
        };

        MonthlySquadTask task;
        const std::string type = task_json.get("type", "");
        if (type == "ReachThirdFloor") {
            task.type = MonthlySquadTaskType::ReachThirdFloor;
        }
        else if (type == "DeployOperator") {
            task.type = MonthlySquadTaskType::DeployOperator;
        }
        else if (type == "DeployOperatorSummon") {
            task.type = MonthlySquadTaskType::DeployOperatorSummon;
        }
        else if (type == "UseOperatorSkill") {
            task.type = MonthlySquadTaskType::UseOperatorSkill;
        }
        else {
            LogError << __FUNCTION__ << "invalid monthly squad task type:" << type << "theme:" << theme
                     << "squad:" << squad_key;
            return false;
        }

        if (task.type == MonthlySquadTaskType::ReachThirdFloor) {
            add_task(std::move(task));
            continue;
        }

        task.oper_name = task_json.get("operator", "");
        task.required_count = task_json.get("count", 0);
        if (task.oper_name.empty() || task.required_count <= 0) {
            LogError << __FUNCTION__ << "monthly squad task requires a valid operator and count, theme:" << theme
                     << "squad:" << squad_key;
            return false;
        }

        if (task.type == MonthlySquadTaskType::UseOperatorSkill) {
            const auto skill_opt = task_json.find<int>("skill");
            if (!skill_opt.has_value()) {
                LogError << __FUNCTION__ << "monthly squad skill is required, theme:" << theme
                         << "squad:" << squad_key;
                return false;
            }
            if (*skill_opt < 1 || *skill_opt > 3) {
                LogError << __FUNCTION__ << "monthly squad skill must be 1, 2, or 3, theme:" << theme
                         << "squad:" << squad_key;
                return false;
            }
            task.skill = *skill_opt;
        }

        add_task(std::move(task));
    }

    m_tasks.insert_or_assign(theme, std::move(tasks));
    return true;
}
