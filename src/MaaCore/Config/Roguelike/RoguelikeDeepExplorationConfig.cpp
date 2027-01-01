#include "RoguelikeDeepExplorationConfig.h"

#include <algorithm>
#include <utility>

#include "Config/TaskData.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

const asst::RoguelikeDeepExplorationConfig::Tasks&
    asst::RoguelikeDeepExplorationConfig::get_tasks(const std::string& theme) const
{
    static const Tasks EmptyTasks;
    const auto it = m_tasks.find(theme);
    return it == m_tasks.end() ? EmptyTasks : it->second;
}

std::optional<asst::DeepExplorationRecruit>
    asst::RoguelikeDeepExplorationConfig::parse_recruit(const json::value& value)
{
    if (!value.is_object()) {
        return std::nullopt;
    }
    DeepExplorationRecruit recruit;
    for (const auto& [key, item] : value.as_object()) {
        if (key == "roles" && item.is_array() && !item.as_array().empty()) {
            for (const auto& name : item.as_array()) {
                const auto role = name.is_string() ? battle::get_role_type(name.as_string()) : battle::Role::Unknown;
                if (role == battle::Role::Unknown || role == battle::Role::Drone ||
                    std::ranges::find(recruit.roles, role) != recruit.roles.end()) {
                    return std::nullopt;
                }
                recruit.roles.push_back(role);
            }
        }
        else if (key == "count" && item.is_number()) {
            if (!utils::chars_to_number<int, true>(item.to_string(), recruit.count)) {
                return std::nullopt;
            }
        }
        else if (key == "min_rarity" && item.is_number()) {
            if (!utils::chars_to_number<int, true>(item.to_string(), recruit.min_rarity) || recruit.min_rarity < 1 ||
                recruit.min_rarity > 6) {
                return std::nullopt;
            }
        }
        else {
            return std::nullopt;
        }
    }
    if (recruit.count <= 0) {
        return std::nullopt;
    }
    return recruit;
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
            else if (key == "strategy" && value.is_string()) {
                const auto& strategy = value.as_string();
                // 仅允许普通选点策略和主题专用调查策略，不能跳转到退出、重开等流程。
                if ((strategy != "default" && strategy != "pragmatic" && strategy != "aggressive" &&
                     !strategy.starts_with("deep")) ||
                    !Task.has(theme + "@Roguelike@Stages_" + strategy)) {
                    LogError << __FUNCTION__ << "invalid deep exploration strategy" << theme << name << strategy;
                    return false;
                }
                task.strategy = strategy;
            }
            else if (key == "recruit") {
                task.recruit = parse_recruit(value);
                if (!task.recruit) {
                    LogError << __FUNCTION__ << "invalid deep exploration recruitment" << theme << name;
                    return false;
                }
            }
            else if (key == "spend_gold" && value.is_boolean()) {
                task.spend_gold = value.as_boolean();
            }
            else if (key == "use_dice" && theme == "Mizuki" && value.is_boolean()) {
                task.use_dice = value.as_boolean();
            }
            else if (key == "use_foldartal" && theme == "Sami" && value.is_boolean()) {
                task.use_foldartal = value.as_boolean();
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
