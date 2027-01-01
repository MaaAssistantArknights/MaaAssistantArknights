#include "BattleDataConfig.h"

#include <algorithm>
#include <map>
#include <string_view>

#include "Utils/Logger.hpp"
#include <meojson/json.hpp>

bool asst::BattleDataConfig::parse(const json::value& json)
{
    std::map<battle::Role, decltype(m_chars)> chars_by_role;
    m_chars.clear();
    m_chars_by_name.clear();
    m_ranges.clear();
    m_opers.clear();
    m_drones_confusing.clear();
    m_sub_profession_aliases.clear();

    const auto normalize_ascii_lower = [](std::string str) {
        for (char& ch : str) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return str;
    };
    if (auto sub_profs_opt = json.find<json::object>("subProfessions")) {
        static constexpr const char* NameKeys[] = {
            "name", "name_en", "name_jp", "name_kr", "name_tw",
        };
        for (const auto& [id, names_json] : *sub_profs_opt) {
            m_sub_profession_aliases.emplace(normalize_ascii_lower(id), id);
            for (const char* key : NameKeys) {
                std::string localized = names_json.get(key, std::string());
                if (!localized.empty()) {
                    m_sub_profession_aliases.emplace(normalize_ascii_lower(std::move(localized)), id);
                }
            }
        }
    }

    for (const auto& [id, char_data_json] : json.at("chars").as_object()) {
        std::shared_ptr<battle::OperProps> data_ptr = std::make_shared<battle::OperProps>();
        data_ptr->id = id;
        std::string name = char_data_json.get("name", "");
        std::string name_en = char_data_json.get("name_en", "");
        std::string name_jp = char_data_json.get("name_jp", "");
        std::string name_kr = char_data_json.get("name_kr", "");
        std::string name_tw = char_data_json.get("name_tw", "");

        data_ptr->name = name;
        data_ptr->name_en = name_en;
        data_ptr->name_jp = name_jp;
        data_ptr->name_kr = name_kr;
        data_ptr->name_tw = name_tw;
        static const std::unordered_map<std::string, battle::Role> RoleMap = {
            { "CASTER", battle::Role::Caster },   { "MEDIC", battle::Role::Medic },
            { "PIONEER", battle::Role::Pioneer }, { "SNIPER", battle::Role::Sniper },
            { "SPECIAL", battle::Role::Special }, { "SUPPORT", battle::Role::Support },
            { "TANK", battle::Role::Tank },       { "WARRIOR", battle::Role::Warrior },
        };

        auto role_str = char_data_json.get("profession", "");
        data_ptr->role = battle::parse_role_type(role_str, battle::Role::Drone);
        if (data_ptr->role != battle::Role::Drone) {
            m_opers.emplace(name); // 所有干员名
        };

        data_ptr->sub_profession_id = char_data_json.get("subProfessionId", "");
        data_ptr->sub_role = get_subrole_type(data_ptr->sub_profession_id);
        if (data_ptr->role != battle::Role::Drone && data_ptr->sub_role == battle::SubRole::Unknown) {
            LogError << "Unknown subProfessionId:" << data_ptr->sub_profession_id << "for oper:" << name;
        }
        const auto& ranges_json = char_data_json.at("rangeId").as_array();
        for (size_t i = 0; i != data_ptr->ranges.size(); ++i) {
            data_ptr->ranges.at(i) = ranges_json.at(i).as_string();
        }

        static const std::unordered_map<std::string, battle::LocationType> PositionMap = {
            { "NONE", battle::LocationType::All }, // 这种很多都是道具之类的，一般哪都能放
            { "MELEE", battle::LocationType::Melee },
            { "RANGED", battle::LocationType::Ranged },
            { "ALL", battle::LocationType::All },
        };
        if (auto iter = PositionMap.find(char_data_json.get("position", "")); iter == PositionMap.cend()) {
            Log.warn("Unknown position", char_data_json.get("position", ""));
            data_ptr->location_type = battle::LocationType::Invalid;
        }
        else {
            data_ptr->location_type = iter->second;
        }

        const auto& rarity = char_data_json.at("rarity").as_integer();
        data_ptr->rarity = rarity;
        // sortIndex 是唯一值，缺失时给 -1（0 是合法值，保留）
        data_ptr->sort_index = char_data_json.get("sortIndex", -1);
        if (auto tokens_opt = char_data_json.find<json::array>("tokens")) {
            for (const auto& token : *tokens_opt) {
                data_ptr->tokens.emplace_back(token.as_string());
                if (tokens_opt->size() > 1) {
                    m_drones_confusing.emplace(token.as_string());
                }
            }
        }
        data_ptr->handbook_stage_id = char_data_json.get("handbookStageId", "");

        chars_by_role[data_ptr->role].emplace(data_ptr->id, data_ptr);
        m_chars.emplace(data_ptr->id, std::move(data_ptr));
    }

    // 同名干员的首个命中会影响稀有度等查询，分别保留旧全表和职业桶的哈希遍历顺序。
    auto index_names = [this](battle::Role role, const auto& chars) {
        auto& names = m_chars_by_name[role];
        names.reserve(chars.size());
        for (const auto& [id, props] : chars) {
            if (!props->name.empty()) {
                names[props->name].emplace_back(props);
            }
        }
    };
    index_names(battle::Role::Unknown, m_chars);
    for (const auto& [role, chars] : chars_by_role) {
        index_names(role, chars);
    }

    for (const auto& [id, points_json] : json.at("ranges").as_object()) {
        battle::AttackRange points;
        for (const auto& point : points_json.as_array()) {
            points.emplace_back(point[0].as_integer(), point[1].as_integer());
        }
        m_ranges.emplace(id, std::move(points));
    }

    return true;
}

std::vector<std::string> asst::BattleDataConfig::get_related_tokens(battle::Role role, const std::string& name) const
{
    const auto& configured_tokens = get_tokens(role, name);
    if (!configured_tokens.empty()) {
        return configured_tokens;
    }

    const auto oper_id = get_first_id(role, name);
    if (!oper_id.has_value()) {
        return {};
    }
    const size_t separator = oper_id->rfind('_');
    if (separator == std::string::npos) {
        return {};
    }
    const std::string oper_code = "_" + oper_id->substr(separator + 1) + "_";

    std::vector<std::string> result;
    for (const auto& [id, props] : m_chars) {
        if (id.starts_with("token_") && id.find(oper_code) != std::string::npos && props->role == battle::Role::Drone &&
            std::ranges::find(result, props->name) == result.cend()) {
            result.emplace_back(props->name);
        }
    }
    return result;
}

std::string asst::BattleDataConfig::find_sub_profession_id(const std::string& name_or_id) const
{
    if (name_or_id.empty()) {
        return {};
    }
    std::string normalized = name_or_id;
    for (char& ch : normalized) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    if (const auto iter = m_sub_profession_aliases.find(normalized); iter != m_sub_profession_aliases.end()) {
        return iter->second;
    }
    if (SubRoleNameToSubRole.contains(normalized)) {
        return normalized;
    }
    return {};
}

asst::battle::SubRole asst::BattleDataConfig::get_subrole_type(const std::string& subrole_name) const
{
    const std::string id = find_sub_profession_id(subrole_name);
    if (id.empty()) {
        return battle::SubRole::Unknown;
    }
    if (const auto iter = SubRoleNameToSubRole.find(id); iter != SubRoleNameToSubRole.end()) {
        return iter->second;
    }
    return battle::SubRole::Unknown;
}

std::shared_ptr<asst::battle::OperProps>
    asst::BattleDataConfig::find_oper_by_handbook_stage_id(const std::string& stage_id) const
{
    if (stage_id.empty()) {
        return nullptr;
    }

    const auto it =
        std::ranges::find_if(m_chars, [&](const auto& pair) { return pair.second->handbook_stage_id == stage_id; });
    if (it != m_chars.cend()) {
        return it->second;
    }

    // 兼容不含 handbookStageId 的旧版 battle_data.json，按 mem_<codename>_<N> 精确匹配 char_<num>_<codename>
    constexpr std::string_view kMemPrefix = "mem_";
    constexpr std::string_view kCharPrefix = "char_";
    if (!stage_id.starts_with(kMemPrefix)) {
        return nullptr;
    }
    const auto last_sep = stage_id.rfind('_');
    if (last_sep == std::string::npos || last_sep <= kMemPrefix.size()) {
        return nullptr;
    }

    const std::string_view codename(stage_id.data() + kMemPrefix.size(), last_sep - kMemPrefix.size());
    const auto fallback_it = std::ranges::find_if(m_chars, [&](const auto& pair) {
        if (!pair.first.starts_with(kCharPrefix)) {
            return false;
        }
        const auto pos = pair.first.find('_', kCharPrefix.size());
        return pos != std::string::npos && std::string_view(pair.first).substr(pos + 1) == codename;
    });
    if (fallback_it != m_chars.cend()) {
        LogWarn << __FUNCTION__ << "handbookStageId missing, fallback to codename match:" << stage_id << "->"
                << fallback_it->first;
        return fallback_it->second;
    }

    return nullptr;
}
