#pragma once
#include "Config/AbstractConfig.h"

#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"

namespace asst
{
class BattleDataConfig final : public MAA_NS::SingletonHolder<BattleDataConfig>, public AbstractConfig
{
public:
    virtual ~BattleDataConfig() override = default;

    // 按名取第一个命中条目的 id，找不到返回 nullopt。
    // role 为 Unknown 时全表按名找，指定 role 时只在对应职业桶内找；同名多条时命中哪条取决于哈希序，
    // 不含业务序含义，需要全部同名条目用 get_ids。
    // oper_only 为 true 时跳过 Drone 装置/召唤物条目（装置可能与干员同名），仅影响 Unknown 查找
    std::optional<std::string> get_first_id(battle::Role role, const std::string& name, bool oper_only = false) const
    {
        const auto& oper = find_first_oper(role, name, oper_only);
        if (!oper) {
            return std::nullopt;
        }
        return oper->id;
    }

    // 按名取全部同名条目的 id。含 Drone 装置/召唤物条目（装置可能与干员同名），调用方按需过滤；
    // role 为 Unknown 时搜全表，指定时只搜对应职业桶
    std::vector<std::string> get_ids(battle::Role role, const std::string& name) const
    {
        std::vector<std::string> ids;
        const auto& opers = lookup_opers(role, name);
        ids.reserve(opers.size());
        for (const auto& props : opers) {
            ids.emplace_back(props->id);
        }
        return ids;
    }

    // 按名取第一个命中条目的属性，找不到返回 nullptr。
    // role 为 Unknown 时全表按名找，指定 role 时只在对应职业桶内找；同名多条时命中哪条取决于哈希序，
    // 不含业务序含义，需要全部同名条目用 find_opers。
    // oper_only 为 true 时跳过 Drone 装置/召唤物条目（装置可能与干员同名），仅影响 Unknown 查找
    std::shared_ptr<battle::OperProps>
        find_first_oper(battle::Role role, const std::string& name, bool oper_only = false) const
    {
        for (const auto& props : lookup_opers(role, name)) {
            if (!oper_only || role != battle::Role::Unknown || props->role != battle::Role::Drone) {
                return props;
            }
        }
        return nullptr;
    }

    // 按名取全部同名条目的属性。含 Drone 装置/召唤物条目，调用方按需过滤；
    // role 为 Unknown 时搜全表，指定时只搜对应职业桶
    std::vector<std::shared_ptr<battle::OperProps>> find_opers(battle::Role role, const std::string& name) const
    {
        return lookup_opers(role, name);
    }

    std::shared_ptr<battle::OperProps> find_oper_by_id(const std::string& id) const
    {
        if (id.empty()) {
            return nullptr;
        }

        auto it = m_chars.find(id);
        if (it != m_chars.cend()) {
            return it->second;
        }
        return nullptr;
    }

    std::shared_ptr<battle::OperProps> find_oper_by_handbook_stage_id(const std::string& stage_id) const
    {
        if (stage_id.empty()) {
            return nullptr;
        }
        const auto it =
            std::ranges::find_if(m_chars, [&](const auto& pair) { return pair.second->handbook_stage_id == stage_id; });
        return it != m_chars.cend() ? it->second : nullptr;
    }

    battle::Role get_first_role(const std::string& name) const
    {
        if (name.empty()) {
            return battle::Role::Unknown;
        }

        // compatible with old logic: if multiple roles have the same name, return the first one found in m_chars.
        const auto& oper_it = find_first_oper(battle::Role::Unknown, name);
        if (oper_it) {
            return oper_it->role;
        }
        return battle::Role::Unknown;
    }

    std::unordered_set<battle::Role> get_roles(const std::string& name, bool oper_only = false) const
    {
        std::unordered_set<battle::Role> roles;
        for (const auto& props : lookup_opers(battle::Role::Unknown, name)) {
            if (!oper_only || (props->role != battle::Role::Drone && props->role != battle::Role::Unknown)) {
                roles.emplace(props->role);
            }
        }
        return roles;
    }

    int get_rarity(battle::Role role, const std::string& name) const
    {
        if (const auto& oper = find_first_oper(role, name); oper != nullptr) {
            return oper->rarity;
        }
        return 0;
    }

    battle::LocationType get_location_type(battle::Role role, const std::string& name) const
    {
        if (const auto& props = find_first_oper(role, name); props != nullptr) {
            return props->location_type;
        }
        return battle::LocationType::Invalid;
    }

    // 优先按子职业推导实际可部署位置，未覆盖或非干员条目回退到 battle_data.json 中的 position
    battle::LocationType get_deploy_location_type(battle::Role role, const std::string& name) const
    {
        if (const auto& props = find_first_oper(role, name, true); props != nullptr) {
            if (const auto sub_loc = battle::get_subrole_deploy_location(props->sub_role);
                sub_loc != battle::LocationType::Invalid) {
                return sub_loc;
            }
            return props->location_type;
        }
        return battle::LocationType::Invalid;
    }

    // 动态判定某职业在已加载干员数据中是否存在可部署于指定地形（Melee/Ranged）的干员；数据未加载时保守返回 true
    bool role_supports_deploy_location(battle::Role role, battle::LocationType tile_type) const
    {
        if (m_chars.empty() || role == battle::Role::Unknown || role == battle::Role::Drone) {
            return true;
        }
        if (tile_type != battle::LocationType::Melee && tile_type != battle::LocationType::Ranged) {
            return true;
        }
        for (const auto& [id, props] : m_chars) {
            if (!props || props->role != role) {
                continue;
            }
            battle::LocationType loc = battle::get_subrole_deploy_location(props->sub_role);
            if (loc == battle::LocationType::Invalid || loc == battle::LocationType::None) {
                loc = props->location_type;
            }
            if (loc == battle::LocationType::All || loc == tile_type) {
                return true;
            }
        }
        return false;
    }

    static inline const battle::AttackRange& EmptyRange { { 0, 0 } };

    const battle::AttackRange& get_range(battle::Role role, const std::string& name, size_t index) const
    {
        const auto& props = find_first_oper(role, name);
        if (props == nullptr) {
            return EmptyRange;
        }
        const auto& ranges = props->ranges;
        if (index >= ranges.size()) {
            if (ranges.empty()) {
                return EmptyRange;
            }
            index = 0;
        }

        const std::string& range_name = ranges.at(index);
        auto range_iter = m_ranges.find(range_name);
        if (range_iter == m_ranges.cend()) {
            return EmptyRange;
        }
        return range_iter->second;
    }

    // Legacy wrapper (name-only). If name is ambiguous across roles, returns EmptyRange.
    const battle::AttackRange& get_range(const std::string& name, size_t index) const
    {
        return get_range(get_first_role(name), name, index);
    }

    const std::vector<std::string>& get_tokens(battle::Role role, const std::string& name) const
    {
        if (const auto& props = find_first_oper(role, name); props != nullptr) {
            return props->tokens;
        }
        static const std::vector<std::string> Empty;
        return Empty;
    }

    std::vector<std::string> get_related_tokens(battle::Role role, const std::string& name) const;

    bool is_name_invalid(battle::Role role, const std::string& name) const
    {
        return name.empty() || find_first_oper(role, name) == nullptr;
    }

    const std::unordered_set<std::string>& get_all_oper_names() const noexcept { return m_opers; }

    const std::unordered_map<std::string, std::shared_ptr<battle::OperProps>>& get_all_chars() const noexcept
    {
        return m_chars;
    }

    const std::unordered_set<std::string>& get_drones_confusing() const noexcept { return m_drones_confusing; }

    // 按 subProfessionId（英文，大小写不敏感）或资源 battle_data.json 中 subProfessions 提供的各语言子职业名查询
    // SubRole，找不到返回 Unknown
    battle::SubRole get_subrole_type(const std::string& subrole_name) const;

    // 解析子职业名称（subProfessionId 或 subProfessions 中的各语言名称）为标准 subProfessionId，找不到返回空串
    std::string find_sub_profession_id(const std::string& name_or_id) const;

protected:
    virtual bool parse(const json::value& json) override;

private:
    using OperList = std::vector<std::shared_ptr<battle::OperProps>>;

    const OperList& lookup_opers(battle::Role role, const std::string& name) const
    {
        static const OperList Empty;
        const auto bucket = m_chars_by_name.find(role);
        if (bucket == m_chars_by_name.end()) {
            return Empty;
        }
        const auto it = bucket->second.find(name);
        return it == bucket->second.end() ? Empty : it->second;
    }

    std::unordered_map<std::string, std::shared_ptr<battle::OperProps>> m_chars;                 // id -> oper
    std::unordered_map<battle::Role, std::unordered_map<std::string, OperList>> m_chars_by_name; // Unknown 包含全部职业

    std::unordered_map<std::string, battle::AttackRange> m_ranges;
    std::unordered_set<std::string> m_opers;
    std::unordered_set<std::string> m_drones_confusing; // confused summons: multiple summons of same oper
    std::unordered_map<std::string, std::string> m_sub_profession_aliases; // 小写子职业名 -> subProfessionId

    // 子职业 id (battle_data.json subProfessionId) -> SubRole 枚举
    inline static const std::unordered_map<std::string, battle::SubRole> SubRoleNameToSubRole = {
        { "pioneer", battle::SubRole::Pioneer_Pioneer },
        { "charger", battle::SubRole::Pioneer_Charger },
        { "tactician", battle::SubRole::Pioneer_Tactician },
        { "bearer", battle::SubRole::Pioneer_Bearer },
        { "agent", battle::SubRole::Pioneer_Agent },
        { "counsellor", battle::SubRole::Pioneer_Counsellor },

        { "centurion", battle::SubRole::Warrior_Centurion },
        { "fighter", battle::SubRole::Warrior_Fighter },
        { "artsfghter", battle::SubRole::Warrior_ArtsFighter },
        { "instructor", battle::SubRole::Warrior_Instructor },
        { "lord", battle::SubRole::Warrior_Lord },
        { "sword", battle::SubRole::Warrior_Sword },
        { "musha", battle::SubRole::Warrior_Musha },
        { "fearless", battle::SubRole::Warrior_Fearless },
        { "reaper", battle::SubRole::Warrior_Reaper },
        { "librator", battle::SubRole::Warrior_Liberator },
        { "crusher", battle::SubRole::Warrior_Crusher },
        { "hammer", battle::SubRole::Warrior_Hammer },
        { "primguard", battle::SubRole::Warrior_Primguard },
        { "mercenary", battle::SubRole::Warrior_Mercenary },

        { "protector", battle::SubRole::Tank_Protector },
        { "guardian", battle::SubRole::Tank_Guardian },
        { "unyield", battle::SubRole::Tank_Unyield },
        { "artsprotector", battle::SubRole::Tank_ArtsProtector },
        { "duelist", battle::SubRole::Tank_Duelist },
        { "fortress", battle::SubRole::Tank_Fortress },
        { "shotprotector", battle::SubRole::Tank_ShotProtector },
        { "primprotector", battle::SubRole::Tank_PrimProtector },

        { "fastshot", battle::SubRole::Sniper_FastShot },
        { "closerange", battle::SubRole::Sniper_CloseRange },
        { "aoesniper", battle::SubRole::Sniper_AoeSniper },
        { "longrange", battle::SubRole::Sniper_LongRange },
        { "reaperrange", battle::SubRole::Sniper_ReaperRange },
        { "siegesniper", battle::SubRole::Sniper_SiegeSniper },
        { "bombarder", battle::SubRole::Sniper_Bombarder },
        { "hunter", battle::SubRole::Sniper_Hunter },
        { "loopshooter", battle::SubRole::Sniper_LoopShooter },
        { "skybreaker", battle::SubRole::Sniper_SkyBreaker },
        { "mechanizedrifleman", battle::SubRole::Sniper_MechRifleman },

        { "corecaster", battle::SubRole::Caster_CoreCaster },
        { "splashcaster", battle::SubRole::Caster_SplashCaster },
        { "funnel", battle::SubRole::Caster_Funnel },
        { "phalanx", battle::SubRole::Caster_Phalanx },
        { "mystic", battle::SubRole::Caster_Mystic },
        { "chain", battle::SubRole::Caster_Chain },
        { "blastcaster", battle::SubRole::Caster_BlastCaster },
        { "primcaster", battle::SubRole::Caster_PrimCaster },
        { "soulcaster", battle::SubRole::Caster_SoulCaster },

        { "physician", battle::SubRole::Medic_Physician },
        { "ringhealer", battle::SubRole::Medic_RingHealer },
        { "healer", battle::SubRole::Medic_Healer },
        { "wandermedic", battle::SubRole::Medic_WanderMedic },
        { "incantationmedic", battle::SubRole::Medic_IncantationMedic },
        { "chainhealer", battle::SubRole::Medic_ChainHealer },
        { "watchman", battle::SubRole::Medic_Watchman },

        { "slower", battle::SubRole::Support_Slower },
        { "underminer", battle::SubRole::Support_Underminer },
        { "bard", battle::SubRole::Support_Bard },
        { "blessing", battle::SubRole::Support_Blessing },
        { "summoner", battle::SubRole::Support_Summoner },
        { "craftsman", battle::SubRole::Support_Craftsman },
        { "ritualist", battle::SubRole::Support_Ritualist },
        { "supportiveranger", battle::SubRole::Support_SupportiveRanger },

        { "executor", battle::SubRole::Special_Executor },
        { "pusher", battle::SubRole::Special_Pusher },
        { "stalker", battle::SubRole::Special_Stalker },
        { "hookmaster", battle::SubRole::Special_HookMaster },
        { "geek", battle::SubRole::Special_Geek },
        { "merchant", battle::SubRole::Special_Merchant },
        { "traper", battle::SubRole::Special_Traper },
        { "dollkeeper", battle::SubRole::Special_DollKeeper },
        { "alchemist", battle::SubRole::Special_Alchemist },
        { "skywalker", battle::SubRole::Special_SkyWalker },
        { "dispatcher", battle::SubRole::Special_Dispatcher },
        // clang-format on
    };
};

inline static auto& BattleData = BattleDataConfig::get_instance();
} // namespace asst
