#include "BattleDataConfig.h"

#include <algorithm>
#include <map>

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

        data_ptr->sub_role = get_subrole_type(char_data_json.get("subProfessionId", ""));
        if (data_ptr->role != battle::Role::Drone && data_ptr->sub_role == battle::SubRole::Unknown) {
            LogError << "Unknown subProfessionId:" << char_data_json.get("subProfessionId", "") << "for oper:" << name;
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

asst::battle::SubRole asst::BattleDataConfig::get_subrole_type(const std::string& subrole_name) const
{
    if (const auto iter = SubRoleNameToSubRole.find(subrole_name); iter != SubRoleNameToSubRole.end()) {
        return iter->second;
    }
    static const std::unordered_map<std::string, battle::SubRole> ChineseNameToSubRole = {
        { "尖兵", battle::SubRole::Pioneer_Pioneer },        { "冲锋手", battle::SubRole::Pioneer_Charger },
        { "战术家", battle::SubRole::Pioneer_Tactician },    { "执旗手", battle::SubRole::Pioneer_Bearer },
        { "情报官", battle::SubRole::Pioneer_Agent },        { "策士", battle::SubRole::Pioneer_Counsellor },
        { "强攻手", battle::SubRole::Warrior_Centurion },    { "斗士", battle::SubRole::Warrior_Fighter },
        { "术战者", battle::SubRole::Warrior_ArtsFighter },  { "教官", battle::SubRole::Warrior_Instructor },
        { "领主", battle::SubRole::Warrior_Lord },           { "剑豪", battle::SubRole::Warrior_Sword },
        { "武者", battle::SubRole::Warrior_Musha },          { "无畏者", battle::SubRole::Warrior_Fearless },
        { "收割者", battle::SubRole::Warrior_Reaper },       { "解放者", battle::SubRole::Warrior_Liberator },
        { "重剑手", battle::SubRole::Warrior_Crusher },      { "撼地者", battle::SubRole::Warrior_Hammer },
        { "本源近卫", battle::SubRole::Warrior_Primguard },  { "佣兵", battle::SubRole::Warrior_Mercenary },
        { "铁卫", battle::SubRole::Tank_Protector },         { "守护者", battle::SubRole::Tank_Guardian },
        { "不屈者", battle::SubRole::Tank_Unyield },         { "驭法铁卫", battle::SubRole::Tank_ArtsProtector },
        { "决战者", battle::SubRole::Tank_Duelist },         { "要塞", battle::SubRole::Tank_Fortress },
        { "哨戒铁卫", battle::SubRole::Tank_ShotProtector }, { "本源铁卫", battle::SubRole::Tank_PrimProtector },
        { "速射手", battle::SubRole::Sniper_FastShot },      { "重射手", battle::SubRole::Sniper_CloseRange },
        { "炮手", battle::SubRole::Sniper_AoeSniper },       { "神射手", battle::SubRole::Sniper_LongRange },
        { "散射手", battle::SubRole::Sniper_ReaperRange },   { "攻城手", battle::SubRole::Sniper_SiegeSniper },
        { "投掷手", battle::SubRole::Sniper_Bombarder },     { "猎手", battle::SubRole::Sniper_Hunter },
        { "回环射手", battle::SubRole::Sniper_LoopShooter }, { "裂空炮手", battle::SubRole::Sniper_SkyBreaker },
        { "中坚术师", battle::SubRole::Caster_CoreCaster },  { "扩散术师", battle::SubRole::Caster_SplashCaster },
        { "驭械术师", battle::SubRole::Caster_Funnel },      { "阵法术师", battle::SubRole::Caster_Phalanx },
        { "秘术师", battle::SubRole::Caster_Mystic },        { "链术师", battle::SubRole::Caster_Chain },
        { "轰击术师", battle::SubRole::Caster_BlastCaster }, { "本源术师", battle::SubRole::Caster_PrimCaster },
        { "塑灵术师", battle::SubRole::Caster_SoulCaster },  { "医师", battle::SubRole::Medic_Physician },
        { "群愈师", battle::SubRole::Medic_RingHealer },     { "疗养师", battle::SubRole::Medic_Healer },
        { "行医", battle::SubRole::Medic_WanderMedic },      { "咒愈师", battle::SubRole::Medic_IncantationMedic },
        { "链愈师", battle::SubRole::Medic_ChainHealer },    { "守望者", battle::SubRole::Medic_Watchman },
        { "凝滞师", battle::SubRole::Support_Slower },       { "削弱者", battle::SubRole::Support_Underminer },
        { "吟游者", battle::SubRole::Support_Bard },         { "护佑者", battle::SubRole::Support_Blessing },
        { "召唤师", battle::SubRole::Support_Summoner },     { "工匠", battle::SubRole::Support_Craftsman },
        { "巫役", battle::SubRole::Support_Ritualist },      { "游击手", battle::SubRole::Support_SupportiveRanger },
        { "处决者", battle::SubRole::Special_Executor },     { "推击手", battle::SubRole::Special_Pusher },
        { "伏击客", battle::SubRole::Special_Stalker },      { "钩索师", battle::SubRole::Special_HookMaster },
        { "怪杰", battle::SubRole::Special_Geek },           { "行商", battle::SubRole::Special_Merchant },
        { "陷阱师", battle::SubRole::Special_Traper },       { "傀儡师", battle::SubRole::Special_DollKeeper },
        { "炼金师", battle::SubRole::Special_Alchemist },    { "巡空者", battle::SubRole::Special_SkyWalker },
        { "调度者", battle::SubRole::Special_Dispatcher },
    };
    if (const auto iter = ChineseNameToSubRole.find(subrole_name); iter != ChineseNameToSubRole.end()) {
        return iter->second;
    }
    std::string normalized = subrole_name;
    for (char& ch : normalized) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    if (const auto iter = SubRoleNameToSubRole.find(normalized); iter != SubRoleNameToSubRole.end()) {
        return iter->second;
    }
    return battle::SubRole::Unknown;
}
