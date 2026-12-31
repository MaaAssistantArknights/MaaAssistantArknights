#pragma once

#include <optional>
#include <queue>
#include <stack>

#include "AbstractRoguelikeTaskPlugin.h"
#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/TilePack.h"
#include "MaaUtils/NoWarningCVMat.hpp"
#include "Task/BattleHelper.h"

namespace asst
{
class RoguelikeBattleTaskPlugin : public AbstractRoguelikeTaskPlugin, private BattleHelper
{
    using Time_Point = std::chrono::time_point<std::chrono::system_clock>;

    inline static const std::unordered_set<std::string> DiceSet = { "骰子", "8面骰子", "12面骰子" };
    // 风雪之眼只能部署在其他干员所在的地块，通用部署选的都是空地块，放不上去
    inline static const std::unordered_set<std::string> NoGenericDeploySet = { "风雪之眼" };

public:
    RoguelikeBattleTaskPlugin(
        const AsstCallback& callback,
        Assistant* inst,
        std::string_view task_chain,
        const std::shared_ptr<RoguelikeConfig>& roguelike_config_ptr,
        const std::shared_ptr<RoguelikeControlTaskPlugin>& control);
    virtual ~RoguelikeBattleTaskPlugin() override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;

protected:
    virtual bool _run() override;

    virtual AbstractTask& this_task() override { return *this; }

    virtual void clear() override;
    bool do_once(const cv::Mat& image, const cv::Mat& image_prev);

    struct DeployPlanInfo
    {
        // int oper_priority;                         // 干员招募优先级
        battle::Role role = battle::Role::Unknown;    // 干员职业
        std::string oper_name;                        // 干员名称
        int oper_order_in_group {};                   // 干员在干员组中排名
        int rank {};                                  // 干员组在部署指令扁平化后的排名
        Point placed;                                 // 指令坐标
        battle::DeployDirection direction {};         // 部署朝向

        bool operator<(const DeployPlanInfo& x) const // 重载小于号,同rank时先部署组内排名靠前的
        {
            return (rank < x.rank) || (rank == x.rank && oper_order_in_group < x.oper_order_in_group);
        }
    };

    bool do_best_deploy();
    bool try_use_exploration_dice();
    enum class MonthlySquadStep
    {
        None,       // 交给普通部署
        Wait,       // 等目标或召唤物，不放其他干员
        BattleOver, // 已放弃战斗
    };
    MonthlySquadStep run_monthly_squad_battle_task();
    bool monthly_squad_should_abandon(const MonthlySquadTask& task) const;
    bool deploy_monthly_squad_target(const MonthlySquadTask& task);
    void deploy_monthly_squad_summon(const MonthlySquadTask& task);
    void configure_skill_usage(const battle::OperNameTag& oper_tag, battle::SkillUsage usage, int times);
    bool calc_stage_info();

    void all_melee_retreat();

    std::optional<size_t> check_urgent(
        const std::unordered_set<std::string>& pre_cooling,
        const std::unordered_set<std::string>& cur_cooling,
        const std::map<battle::OperNameTag, Point>& pre_battlefield);
    std::optional<battle::DeploymentOper> calc_best_oper() const;

    struct DeployInfo
    {
        Point placed;
        battle::DeployDirection direction;
    };

    std::optional<DeployInfo> calc_best_loc(const battle::DeploymentOper& oper) const;
    battle::AttackRange get_attack_range(
        const battle::DeploymentOper& oper,
        battle::DeployDirection direction = battle::DeployDirection::Right) const;

    struct DirectionAndScore
    {
        battle::DeployDirection direction;
        int score = 0;
    };

    DirectionAndScore calc_best_direction_and_score(
        Point loc,
        const battle::DeploymentOper& oper,
        battle::DeployDirection recommended_direction) const;

    void postproc_of_deployment_conditions(
        const battle::DeploymentOper& oper,
        const Point& placed_loc,
        battle::DeployDirection direction);

    void check_drone_tiles();
    void wait_until_start_button_clicked();

    std::vector<Point> available_locations(const battle::DeploymentOper& oper) const;
    std::vector<Point> available_locations(battle::LocationType type) const;
    bool get_position_full(const battle::DeploymentOper& oper) const;
    bool get_position_full(battle::LocationType loc_type) const;
    void set_position_full(const battle::DeploymentOper& oper, bool full);
    void set_position_full(battle::LocationType loc_type, bool full);
    void set_position_full(const Point& loc, bool full);
    battle::OperPosition get_role_position(const battle::Role& role) const;

    /* from config */

    std::vector<battle::roguelike::ReplacementHome> m_homes;
    bool m_allow_to_use_dice = true;
    std::unordered_set<Point> m_blacklist_location;
    std::array<battle::Role, 9> m_role_order {};
    std::unordered_map<Point, battle::roguelike::ForceDeployDirection> m_force_deploy_direction;

    struct AirDefenseData
    {
        /* from config */
        int stop_blocking_deploy_num = INT_MAX;
        int deploy_air_defense_num = 0;
        bool ban_medic = false;
        /* real time */
        int has_deployed_blocking_num = 0;
        int has_deployed_air_defense_num = 0;
        bool has_finished_deploy_air_defense = false;
    };

    AirDefenseData m_force_air_defense;

    /* real time */

    size_t m_cur_home_index = 0;
    bool m_first_deploy = true;
    bool m_tried_exploration_dice = false;

    struct MonthlySquadBattleState
    {
        bool target_deployed = false;          // 目标（召唤物任务里是召唤者）本场已部署
        std::vector<std::string> summon_names; // 召唤者的召唤物名，召唤者放下时查一次
        int summon_count = 0;                  // 本场部署的召唤物数
        std::optional<std::chrono::steady_clock::time_point> no_summon_card_since;
    };

    MonthlySquadBattleState m_monthly_squad;
    bool m_melee_full = false;
    bool m_ranged_full = false;

    struct HomeInfo
    {
        bool wait_blocking = true;
        bool wait_medic = true;
        Point blocking_pos;
    };

    std::vector<HomeInfo> m_homes_status;
    std::unordered_map<Point, size_t> m_blocking_for_home_index;
    std::unordered_map<Point, std::vector<size_t>> m_medic_for_home_index;
    std::deque<size_t> m_urgent_home_index;

    struct DroneTile
    {
        Time_Point placed_time;
        Point placed_loc;

        DroneTile(Time_Point placed_time, Point placed_loc)
        {
            this->placed_time = placed_time;
            this->placed_loc = placed_loc;
        }

        bool operator<(const DroneTile& x) const { return x.placed_time < placed_time; }
    };

    std::priority_queue<DroneTile> m_need_clear_tiles;
    std::unordered_map<std::string, std::vector<battle::roguelike::DeployInfoWithRank>> m_deploy_plan;
    std::vector<battle::roguelike::DeployInfoWithRank> m_retreat_plan;
    std::unordered_map<battle::OperNameTag, std::chrono::steady_clock::time_point> m_deployed_time;

    // 缓存干员精英
    std::unordered_map<std::string, int64_t> m_oper_elite;
    // 缓存干员精英情况
    void cache_oper_elite_status();
};
} // namespace asst
