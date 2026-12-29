#include "RoguelikeDeepExplorationConfig.h"

#include <algorithm>
#include <utility>

#include "Utils/Logger.hpp"

const asst::RoguelikeDeepExplorationConfig::Tasks&
    asst::RoguelikeDeepExplorationConfig::get_tasks(const std::string& theme) const
{
    static const Tasks EmptyTasks;
    const auto it = m_tasks.find(theme);
    return it == m_tasks.end() ? EmptyTasks : it->second;
}

bool asst::RoguelikeDeepExplorationConfig::parse(const json::value& json)
{
    const auto theme = m_path.parent_path().filename().string();
    if (!json.is_object() || json.as_object().empty()) {
        LogError << __FUNCTION__ << "missing deep exploration tasks for" << theme;
        return false;
    }

    Tasks tasks;
    for (const auto& [name, entry] : json.as_object()) {
        if (name.empty() || !entry.is_object()) {
            LogError << __FUNCTION__ << "invalid deep exploration task" << theme << name;
            return false;
        }
        auto& task = tasks[name];
        for (const auto& [key, value] : entry.as_object()) {
            if (key == "squads" && value.is_array() && !value.as_array().empty()) {
                for (const auto& squad : value.as_array()) {
                    if (!squad.is_string() || squad.as_string().empty() ||
                        std::ranges::find(task.squads, squad.as_string()) != task.squads.end()) {
                        LogError << __FUNCTION__ << "invalid deep exploration squad" << theme << name;
                        return false;
                    }
                    task.squads.push_back(squad.as_string());
                }
            }
            else if (key == "roles" && value.is_string()) {
                task.roles = value.as_string();
            }
            else {
                LogError << __FUNCTION__ << "invalid deep exploration field" << theme << name << key;
                return false;
            }
        }
    }
    m_tasks.insert_or_assign(theme, std::move(tasks));
    return true;
}
