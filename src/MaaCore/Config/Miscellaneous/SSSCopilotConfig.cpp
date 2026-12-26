#include "SSSCopilotConfig.h"

#include <algorithm>
#include <initializer_list>
#include <meojson/json.hpp>

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/CopilotConfig.h"
#include "Config/Miscellaneous/TilePack.h"
#include "Utils/Logger.hpp"

using namespace asst::battle;
using namespace asst::battle::sss;

static std::optional<int> parse_non_negative_int(const json::value& value)
{
    if (!value.is<int>()) {
        return std::nullopt;
    }
    const int number = value.as_integer();
    if (number < 0) {
        return std::nullopt;
    }
    return number;
}

static std::optional<std::unordered_map<Role, ToolMenCount>> parse_sss_tool_men(const json::value& value)
{
    if (!value.is_object()) {
        LogError << __FUNCTION__ << "| tool_men is not an object";
        return std::nullopt;
    }

    std::unordered_map<Role, ToolMenCount> result;
    for (const auto& [role_name, count_json] : value.as_object()) {
        const Role role = get_role_type(role_name);
        if (role == Role::Unknown || role == Role::Drone) {
            LogError << __FUNCTION__ << "| Unknown or unsupported role name in tool_men:" << role_name;
            return std::nullopt;
        }
        ToolMenCount count;
        if (count_json.is_number()) {
            const auto number = parse_non_negative_int(count_json);
            if (!number) {
                LogError << __FUNCTION__ << "| Invalid tool_men count for role:" << role_name;
                return std::nullopt;
            }
            if (get_role_usual_location(role) == LocationType::Ranged) {
                count.high = *number;
            }
            else {
                count.ground = *number;
            }
        }
        else if (count_json.is_object()) {
            auto match_key = [](const std::string& key, std::initializer_list<const char*> names) {
                return std::ranges::any_of(names, [&key](const char* name) { return key == name; });
            };
            for (const auto& [slot_key, slot_val] : count_json.as_object()) {
                const auto number = parse_non_negative_int(slot_val);
                if (!number) {
                    LogError << __FUNCTION__ << "| Invalid tool_men slot value for role:" << role_name
                             << "key:" << slot_key;
                    return std::nullopt;
                }
                if (match_key(slot_key, { "ground", "Ground", "GROUND", "地面" })) {
                    count.ground = *number;
                }
                else if (match_key(slot_key, { "high", "High", "HIGH", "高台" })) {
                    count.high = *number;
                }
                else if (match_key(slot_key, { "any", "Any", "ANY", "任意" })) {
                    count.any = *number;
                }
                else {
                    LogError << __FUNCTION__ << "| Unknown tool_men slot key for role:" << role_name
                             << "key:" << slot_key;
                    return std::nullopt;
                }
            }
        }
        else {
            LogError << __FUNCTION__ << "| Invalid tool_men value for role:" << role_name;
            return std::nullopt;
        }
        if (count.ground > 0 && !asst::BattleData.role_supports_deploy_location(role, LocationType::Melee)) {
            LogError << __FUNCTION__ << "| Role" << role_name
                     << "has no ground-deployable operators, cannot satisfy ground count:" << count.ground;
            return std::nullopt;
        }
        if (count.high > 0 && !asst::BattleData.role_supports_deploy_location(role, LocationType::Ranged)) {
            LogError << __FUNCTION__ << "| Role" << role_name
                     << "has no high-ground-deployable operators, cannot satisfy high count:" << count.high;
            return std::nullopt;
        }
        if (count.total() <= 0) {
            continue;
        }
        result[role] = count;
    }
    return result;
}

void asst::SSSCopilotConfig::clear()
{
    m_data = decltype(m_data)();
}

bool asst::SSSCopilotConfig::parse(const json::value& json)
{
    LogTraceFunction;

    clear();

    m_data.info = CopilotConfig::parse_basic_info(json);
    if (auto groups = CopilotConfig::parse_groups(json)) {
        m_data.groups = *groups;
    }
    else {
        return false;
    }

    m_data.buff = json.get("buff", std::string());
    m_data.strategy = json.get("strategy", std::string());
    const auto tool_men_opt = json.find("tool_men");
    if (!tool_men_opt) {
        LogError << __FUNCTION__ << "| tool_men is missing";
        return false;
    }
    auto parsed_tool_men = parse_sss_tool_men(*tool_men_opt);
    if (!parsed_tool_men) {
        return false;
    }
    m_data.tool_men = std::move(*parsed_tool_men);

    if (auto priority_opt = json.find<json::object>("tool_men_priority")) {
        auto parse_priority_opers = [](const json::value& value,
                                       bool strict) -> std::optional<std::vector<ToolMenPriority>> {
            std::vector<ToolMenPriority> opers;
            if (!value.is_array()) {
                LogError << __FUNCTION__ << "| tool men combo oper list is not an array";
                return strict ? std::nullopt : std::make_optional(std::move(opers));
            }
            for (const auto& oper_info : value.as_array()) {
                if (!oper_info.is_object()) {
                    LogError << __FUNCTION__ << "| Invalid tool men combo oper entry";
                    if (strict) {
                        return std::nullopt;
                    }
                    continue;
                }
                ToolMenPriority oper;
                oper.name = oper_info.get("name", std::string());
                oper.skill = oper_info.get("skill", 0);
                if (oper.name.empty()) {
                    LogWarn << __FUNCTION__ << "| Empty tool men combo oper name";
                    if (strict) {
                        return std::nullopt;
                    }
                    continue;
                }
                opers.emplace_back(std::move(oper));
            }
            return opers;
        };

        if (auto combos_opt = priority_opt->find<json::array>("combos")) {
            for (const auto& combo_info : combos_opt.value()) {
                if (!combo_info.is_object()) {
                    LogError << __FUNCTION__ << "| Invalid tool_men_priority combo entry";
                    continue;
                }
                ToolMenCombo combo;
                combo.name = combo_info.get("name", std::string());
                combo.count = combo_info.get("count", 0);
                if (auto ordered_opt = combo_info.find("ordered")) {
                    if (ordered_opt->is_boolean()) {
                        combo.ordered = ordered_opt->as_boolean();
                    }
                    else {
                        LogWarn << __FUNCTION__ << "| Invalid ordered flag in tool_men_priority combo" << combo.name
                                << ", fallback to false";
                    }
                }
                if (auto required_opt = combo_info.find("required")) {
                    auto parsed_required = parse_priority_opers(*required_opt, true);
                    if (!parsed_required) {
                        LogWarn << __FUNCTION__ << "| Invalid required opers in tool_men_priority combo" << combo.name
                                << ", skip combo";
                        continue;
                    }
                    combo.required = std::move(*parsed_required);
                }
                if (auto optional_opt = combo_info.find("optional")) {
                    combo.optional =
                        parse_priority_opers(*optional_opt, false).value_or(std::vector<ToolMenPriority> {});
                }
                if (combo.required.empty() && combo.optional.empty()) {
                    LogWarn << __FUNCTION__ << "| Empty tool_men_priority combo" << combo.name;
                    continue;
                }
                if (combo.count <= 0) {
                    LogWarn << __FUNCTION__ << "| Invalid tool_men_priority combo count of" << combo.name
                            << ", skip combo";
                    continue;
                }
                if (static_cast<int>(combo.required.size()) > combo.count) {
                    LogWarn << __FUNCTION__ << "| tool_men_priority combo" << combo.name
                            << "has more required opers than count, skip combo";
                    continue;
                }
                if (combo.name.empty()) {
                    combo.name = combo.required.empty() ? combo.optional.front().name : combo.required.front().name;
                }
                m_data.tool_men_combos.emplace_back(std::move(combo));
            }
        }

        for (const auto& [role_name, priority_list] : priority_opt.value()) {
            if (role_name == "combos") {
                continue;
            }
            const Role role = get_role_type(role_name);
            if (role == Role::Unknown || role == Role::Drone) {
                LogError << __FUNCTION__ << "| Invalid role in tool_men_priority:" << role_name;
                continue;
            }
            if (!priority_list.is_array()) {
                LogError << __FUNCTION__ << "| tool_men_priority of" << role_name << "is not an array";
                continue;
            }
            auto& priorities = m_data.tool_men_priority[role];
            for (const auto& priority_info : priority_list.as_array()) {
                if (!priority_info.is_object()) {
                    LogError << __FUNCTION__ << "| Invalid tool_men_priority entry of" << role_name;
                    continue;
                }
                ToolMenPriority priority;
                priority.name = priority_info.get("name", std::string());
                priority.skill = priority_info.get("skill", 0);
                if (priority.name.empty()) {
                    LogWarn << __FUNCTION__ << "| Empty tool_men_priority name of" << role_name;
                    continue;
                }
                priorities.emplace_back(std::move(priority));
            }
        }
    }

    if (auto equipment_opt = json.find<json::array>("equipment")) {
        static const std::unordered_map<std::string, EquipmentType> Equipment {
            { "A", EquipmentType::A },
            { "a", EquipmentType::A },
            { "B", EquipmentType::B },
            { "b", EquipmentType::B },
        };
        for (const auto& equipment_info : equipment_opt.value()) {
            m_data.equipment.emplace_back(Equipment.at(equipment_info.as_string()));
        }
        if (m_data.equipment.size() != 8) {
            Log.warn("SSS CopilotConfig: equipment size is not 8");
        }
    }

    if (auto drops_opt = json.find<json::array>("drops")) {
        m_data.order_of_drops.reserve(drops_opt->size());
        for (const auto& drop : *drops_opt) {
            m_data.order_of_drops.emplace_back(drop.as_string());
        }
    }
    if (auto blacklist_opt = json.find<json::array>("blacklist")) {
        m_data.blacklist.reserve(blacklist_opt->size());
        for (const auto& black : *blacklist_opt) {
            m_data.blacklist.emplace(black.as_string());
        }
    }

    for (const auto& stage : json.at("stages").as_array()) {
        CombatData stage_data;
        stage_data.info = CopilotConfig::parse_basic_info(stage);
        stage_data.draw_as_possible = stage.at("draw_as_possible").as_boolean();
        if (auto ranged_opt = stage.find("ranged_on_ground")) {
            if (ranged_opt->is_boolean()) {
                stage_data.ranged_on_ground = ranged_opt->as_boolean();
            }
            else {
                LogWarn << __FUNCTION__ << "| Invalid ranged_on_ground value in stage" << stage_data.info.stage_name
                        << ", treat as unspecified";
            }
        }

        if (auto actions = CopilotConfig::parse_actions(stage)) {
            stage_data.actions = std::move(*actions);
        }
        else {
            return false;
        }
        stage_data.groups = m_data.groups;
        stage_data.order_of_drops = m_data.order_of_drops;
        stage_data.retry_times = stage.get("retry_times", 0);

        for (const auto& strategy_info : stage.at("strategies").as_array()) {
            Strategy strategy;
            auto core = strategy_info.get("core", "");
            strategy.core = core.empty() ? std::nullopt : std::make_optional(std::move(core));
            strategy.tool_men = CopilotConfig::parse_role_counts(strategy_info.at("tool_men"));
            strategy.location.x = strategy_info.at("location").at(0).as_integer();
            strategy.location.y = strategy_info.at("location").at(1).as_integer();
            strategy.direction = CopilotConfig::string_to_direction(strategy_info.get("direction", "Right"));
            stage_data.strategies.emplace_back(std::move(strategy));
        }
        std::string ocr_code;
        if (auto map_info = Tile.find(stage_data.info.stage_name); map_info) {
            ocr_code = map_info->first.code;
        }
        m_data.stages_data.emplace(std::move(ocr_code), std::move(stage_data));
    }

    return true;
}

bool asst::SSSCopilotConfig::is_blacklisted(battle::Role role, const std::string& name) const
{
    if (m_data.blacklist.empty()) {
        return false;
    }
    if (!name.empty() && m_data.blacklist.contains(name)) {
        return true;
    }
    if (role != Role::Unknown && std::ranges::any_of(m_data.blacklist, [role](const std::string& black) {
            return get_role_type(black) == role;
        })) {
        return true;
    }
    if (name.empty()) {
        return false;
    }

    auto props = BattleData.find_opers(role, name);
    if (role == Role::Unknown) {
        // 装置/召唤物可能与干员同名，按未知职业查黑名单时排除 Drone 条目以免误匹配
        std::erase_if(props, [](const auto& prop) { return prop == nullptr || prop->role == Role::Drone; });
    }
    if (props.empty()) {
        return false;
    }

    for (const std::string& black : m_data.blacklist) {
        if (const Role black_role = get_role_type(black); black_role != Role::Unknown) {
            if (std::ranges::any_of(props, [black_role](const auto& prop) {
                    return prop && prop->role == black_role;
                })) {
                return true;
            }
        }
        const std::string black_sub_profession = BattleData.find_sub_profession_id(black);
        if (!black_sub_profession.empty()) {
            if (std::ranges::any_of(props, [&black_sub_profession](const auto& prop) {
                    return prop && prop->sub_profession_id == black_sub_profession;
                })) {
                return true;
            }
        }
    }
    return false;
}
