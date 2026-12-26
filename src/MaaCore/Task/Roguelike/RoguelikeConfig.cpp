#include "RoguelikeConfig.h"

#include <algorithm>
#include <array>
#include <utility>

#include "Config/TaskData.h"
#include "Utils/Logger.hpp"

bool asst::RoguelikeConfig::verify_and_load_params(const json::value& params)
{
    // 全部参数先在局部变量中解析并校验，任一校验失败时不修改配置对象与全局任务表
    // ------------------ 肉鸽主题设置 ------------------
    std::string theme = params.get("theme", std::string(RoguelikeTheme::Phantom));
    if (!RoguelikeConfig::is_valid_theme(theme)) {
        Log.error("Unknown roguelike theme", theme);
        return false;
    }

    auto mode = static_cast<RoguelikeMode>(params.get("mode", 0));
    if (!RoguelikeConfig::is_valid_mode(mode, theme)) {
        Log.error(__FUNCTION__, "| Unknown mode", static_cast<int>(mode));
        return false;
    }

    std::vector<std::string> blackflow_start_animals;
    int blackflow_start_rewards = 0;
    bool blackflow_start_utopia = false;
    std::vector<int> blackflow_start_reward_priority;
    std::optional<std::string> blackflow_preparation_roles;
    std::optional<std::vector<RoguelikeStartOper>> blackflow_preparation_opers;
    if (mode == RoguelikeMode::BlackFlowStartRun) {
        const auto animals = params.find<json::array>("blackflow_start_animals");
        const auto rewards = params.find<int>("blackflow_start_rewards");
        if (!animals || animals->size() > 2 || !rewards || *rewards < 0 || *rewards > 0xFFF) {
            LogError << "Invalid BlackFlow start-run animals or rewards";
            return false;
        }
        constexpr std::array<std::string_view, 4> allowed { "swaddled_cat",
                                                            "swaddled_dog",
                                                            "swaddled_cerberus",
                                                            "swaddled_feathered_serpent" };
        for (const auto& animal : *animals) {
            if (!animal.is_string() || std::ranges::find(allowed, animal.as_string()) == allowed.end()) {
                LogError << "Invalid BlackFlow start-run animal";
                return false;
            }
            blackflow_start_animals.emplace_back(animal.as_string());
        }
        const auto serpents = std::ranges::count(blackflow_start_animals, "swaddled_feathered_serpent");
        if (serpents > 1) {
            LogError << "BlackFlow start-run permits at most one feathered serpent";
            return false;
        }
        blackflow_start_rewards = serpents == 0 ? *rewards & 0x3F : *rewards;
        if ((blackflow_start_rewards & ~0x3F) != 0 &&
            Task.get<OcrTaskInfo>("BlackFlow@Roguelike@StartRunSerpentRewardNames") == nullptr) {
            LogError << "Missing BlackFlow start-run reward recognition resource:"
                     << "BlackFlow@Roguelike@StartRunSerpentRewardNames";
            return false;
        }

        blackflow_start_utopia = params.get("blackflow_start_utopia", false);
        if (blackflow_start_utopia) {
            // 下标与 blackflow_start_rewards 的位一致。顺序和开局动物无关：准备局没要求羽蛇也可能带上，
            // 目标局照样会出蓝色奖励
            constexpr std::array<std::string_view, 12> reward_ids {
                "unnumbered_item", "survey_advance",  "space_lease", "regression_compensation",
                "forest_ride",     "nest_parasitism", "pegasus",     "hippogriff",
                "dragon",          "hydra",           "bai_ze",      "golden_crow",
            };
            const auto priority = params.find<json::array>("blackflow_start_reward_priority");
            if (!priority) {
                LogError << "Missing BlackFlow start-run reward priority";
                return false;
            }
            for (const auto& reward : *priority) {
                const auto found =
                    reward.is_string() ? std::ranges::find(reward_ids, reward.as_string()) : reward_ids.end();
                const int index = static_cast<int>(std::distance(reward_ids.begin(), found));
                if (found == reward_ids.end() || std::ranges::count(blackflow_start_reward_priority, index) != 0) {
                    LogError << "Invalid BlackFlow start-run reward priority";
                    return false;
                }
                blackflow_start_reward_priority.emplace_back(index);
            }
            if (blackflow_start_reward_priority.empty()) {
                LogError << "BlackFlow start-run reward priority is empty";
                return false;
            }
        }

        // 准备局另配的职业组和开局干员（准备局快速飞三层），只在准备局生效
        if (params.contains("collectible_mode_roles")) {
            blackflow_preparation_roles = params.get("collectible_mode_roles", std::string());
        }
        if (const auto list = params.find<json::array>("collectible_mode_core_char_list")) {
            blackflow_preparation_opers = parse_start_oper_list(*list);
        }
    }

    const bool start_with_elite_two = params.get("start_with_elite_two", false);
    const bool only_start_with_elite_two = params.get("only_start_with_elite_two", false);
    if (mode != RoguelikeMode::Collectible && (start_with_elite_two || only_start_with_elite_two)) {
        Log.error(__FUNCTION__, "| Invalid mode for start_with_elite_two", static_cast<int>(mode));
        return false;
    }
    if (!start_with_elite_two && only_start_with_elite_two) {
        Log.error(__FUNCTION__, "| only_start_with_elite_two can only be used together with start_with_elite_two");
        return false;
    }

    bool investment_with_more_score = false;
    if (mode == RoguelikeMode::Investment) {
        investment_with_more_score = params.get("investment_with_more_score", false);
        if (params.contains("investment_enter_second_floor")) {
            Log.warn("================  DEPRECATED  ================");
            LogWarn << "`investment_enter_second_floor` has been deprecated since v5.2.1; Please use "
                       "'investment_with_more_score'";
            Log.warn("================  DEPRECATED  ================");
            return false;
        }
    }

    int find_playTime_target = 0;
    if (mode == RoguelikeMode::FindPlaytime) {
        find_playTime_target = params.get("find_playTime_target", 0);
        if (find_playTime_target < 1 || find_playTime_target > 3) {
            Log.error(__FUNCTION__, "| Invalid find_playTime_target", find_playTime_target);
            return false;
        }
    }

    if (theme == RoguelikeTheme::Sami) {
        if (auto opt = params.find<json::array>("start_foldartal_list"); opt) {
            bool has_valid_foldartal = false;
            for (const auto& name : *opt) {
                if (!name.is_string()) {
                    LogError << __FUNCTION__ << "| Invalid start_foldartal_list item";
                    return false;
                }
                if (!name.as_string().empty()) {
                    has_valid_foldartal = true;
                }
            }
            // 插件 load_params 返回值仅决定自身是否启用，此处提前校验空列表
            if (!has_valid_foldartal) {
                LogError << __FUNCTION__ << "| Empty start_foldartal_list";
                return false;
            }
        }
    }

    // ------------------ 全部校验通过，统一提交状态 ------------------
    m_blackflow_start_animals = std::move(blackflow_start_animals);
    m_blackflow_start_rewards = blackflow_start_rewards;
    m_blackflow_start_utopia = blackflow_start_utopia;
    m_blackflow_start_reward_priority = std::move(blackflow_start_reward_priority);
    m_blackflow_preparation_roles = std::move(blackflow_preparation_roles);
    m_blackflow_preparation_opers = std::move(blackflow_preparation_opers);

    // 此时 m_mode 仍是上一次设参的模式：同一个未开始的任务从刷开局改设为其他模式时，
    // 清掉刷开局留下的准备局标记，免得难度插件继续按准备局难度选择
    if (m_mode == RoguelikeMode::BlackFlowStartRun) {
        m_run_for_collectible = false;
    }
    m_theme = std::move(theme);
    m_mode = mode;
    m_difficulty = params.get("difficulty", -1);
    m_monthly_squad_task.reset();

    Log.info("Roguelike theme", m_theme, "| mode", static_cast<int>(m_mode), "| difficulty", m_difficulty);

    if (mode == RoguelikeMode::Collectible) {
        m_collectible_mode_shopping = params.get("collectible_mode_shopping", false);

        if (m_theme == RoguelikeTheme::Sami) {
            m_first_floor_foldartal = !params.get("first_floor_foldartal", "").empty();
        }
    }

    m_start_with_elite_two = start_with_elite_two;
    m_only_start_with_elite_two = only_start_with_elite_two;

    // 设置层数选点策略，相关逻辑在 RoguelikeStrategyChangeTaskPlugin
    {
        Task.set_task_base(m_theme + "@Roguelike@Stages", m_theme + "@Roguelike@Stages_default");
        std::string strategy_task = m_theme + "@Roguelike@StrategyChange";
        std::string strategy_task_with_mode = strategy_task + "_mode" + std::to_string(static_cast<int>(mode));
        if (Task.get(strategy_task_with_mode) == nullptr) {
            strategy_task_with_mode = "#none"; // 没有对应的层数选点策略，使用默认策略（避战）
            Log.warn(__FUNCTION__, "No strategy for mode", static_cast<int>(mode));
        }
        Task.set_task_base(strategy_task, strategy_task_with_mode);

        // 萨卡兹点刺成锭分队特殊策略
        if (m_theme == "Sarkaz") {
            if (m_mode == RoguelikeMode::Investment && params.get("squad", "") == "点刺成锭分队") {
                // 启用特殊策略，联动 RoguelikeRoutingTaskPlugin
                Task.set_task_base(strategy_task, "Sarkaz@Roguelike@StrategyChange-FastInvestment");
                // 禁用前 2 层的 <思维负荷干员编队> 功能
                Task.set_task_base(
                    "Sarkaz@Roguelike@StageBurdenOperation",
                    "Sarkaz@Roguelike@StageBurdenOperation-None");
            }
            else {
                // 启用前 2 层的 <思维负荷干员编队> 功能
                Task.set_task_base(
                    "Sarkaz@Roguelike@StageBurdenOperation",
                    "Sarkaz@Roguelike@StageBurdenOperation-Start");
            }
        }
        // 界园指挥分队特殊策略
        if (m_theme == "JieGarden") {
            if (m_mode == RoguelikeMode::Investment && params.get("squad", "") == "指挥分队" && m_difficulty >= 3) {
                // 启用特殊策略，联动 RoguelikeRoutingTaskPlugin
                Task.set_task_base(strategy_task, "JieGarden@Roguelike@StrategyChange_mode1-FastPass");
            }
            if (m_mode == RoguelikeMode::Collectible &&
                params.get("collectible_mode_squad", params.get("squad", "")) == "指挥分队" && m_difficulty >= 3) {
                // 启用特殊策略，联动 RoguelikeRoutingTaskPlugin
                Task.set_task_base(strategy_task, "JieGarden@Roguelike@StrategyChange_mode4-FastPass");
            }
            if (m_mode == RoguelikeMode::FindPlaytime) {
                // 刷常乐：第一层正常打，找不到思维边界就重开；
                // 进洞后由 RoguelikeBoskyPassageRoutingTaskPlugin 接管，反复找常乐节点
                Task.set_task_base(strategy_task, "JieGarden@Roguelike@StrategyChange_mode20001");
            }
            if (m_mode == RoguelikeMode::CoppersRecast) {
                // 游客倒转是在玩家已经推进过的那一局里刷钱，任何一层都要接着打；
                // 这里绝不能沿用刷常乐的 mode20001（它把非第一层映射成 _restart，等于放弃本局）
                Task.set_task_base(strategy_task, "JieGarden@Roguelike@StrategyChange_mode20002");
            }
        }
    }

    if (m_mode == RoguelikeMode::Investment) {
        m_invest_with_more_score = investment_with_more_score;
    }

    if (m_mode == RoguelikeMode::BlackFlowStartRun) {
        m_run_for_collectible = true;
    }
    if (m_mode == RoguelikeMode::Collectible && !m_only_start_with_elite_two) {
        m_run_for_collectible = true; // 烧开水模式下，如果不是只凹直升，第一轮游戏先烧水
    }

    if (m_mode == RoguelikeMode::FindPlaytime) {
        m_find_playTime_target = find_playTime_target;
    }

    if (m_mode == RoguelikeMode::CoppersRecast) {
        m_coppers_recast_count = params.get("coppers_recast_count", 1);
        m_coppers_recast_relic_count = params.get("coppers_recast_relic_count", 0);
        // 0 是合法的：只换藏品、不刷钱。以前下限是 1，导致「只想拿藏品」的配置
        // 必然先跑一轮衡如常，玩家看到的就是「该投厉如锋却在点衡如常」。
        if (m_coppers_recast_count < 0 || m_coppers_recast_count > 999) {
            LogError << __FUNCTION__ << "| Invalid coppers_recast_count:" << m_coppers_recast_count;
            return false;
        }
        if (m_coppers_recast_relic_count < 0 || m_coppers_recast_relic_count > 999) {
            LogError << __FUNCTION__ << "| Invalid coppers_recast_relic_count:" << m_coppers_recast_relic_count;
            return false;
        }
        LogInfo << __FUNCTION__ << "| CoppersRecast count:" << m_coppers_recast_count << "| relic:"
                << m_coppers_recast_relic_count;
    }

    return true;
}

bool asst::RoguelikeConfig::monthly_squad_reach_third_floor() const
{
    return m_monthly_squad_task && m_monthly_squad_task->type == MonthlySquadTaskType::ReachThirdFloor;
}

std::optional<asst::MonthlySquadTask> asst::RoguelikeConfig::monthly_squad_deploy_task() const
{
    if (!m_monthly_squad_task) {
        return std::nullopt;
    }
    const auto type = m_monthly_squad_task->type;
    return type == MonthlySquadTaskType::DeployOperator || type == MonthlySquadTaskType::DeployOperatorSummon
               ? m_monthly_squad_task
               : std::nullopt;
}

bool asst::RoguelikeConfig::monthly_squad_target_elite_two() const
{
    if (!m_monthly_squad_task) {
        return false;
    }
    const auto iter = m_status.opers.find(m_monthly_squad_task->oper_name);
    return iter != m_status.opers.cend() && iter->second.elite >= 2;
}

std::optional<std::string> asst::RoguelikeConfig::monthly_squad_promotion_target() const
{
    if (!m_monthly_squad_task || m_monthly_squad_task->type != MonthlySquadTaskType::UseOperatorSkill ||
        m_monthly_squad_task->skill != 3 || monthly_squad_target_elite_two()) {
        return std::nullopt;
    }
    return m_monthly_squad_task->oper_name;
}

std::optional<asst::MonthlySquadTask>
    asst::RoguelikeConfig::monthly_squad_skill_task(const std::string& oper_name) const
{
    if (!m_monthly_squad_task || m_monthly_squad_task->type != MonthlySquadTaskType::UseOperatorSkill ||
        m_monthly_squad_task->oper_name != oper_name) {
        return std::nullopt;
    }
    // 三技能要等招募记录确认精二，之前按原配置选技能和释放。
    if (m_monthly_squad_task->skill == 3 && !monthly_squad_target_elite_two()) {
        return std::nullopt;
    }
    return m_monthly_squad_task;
}

void asst::RoguelikeConfig::clear()
{
    m_status = RoguelikeStatus();
    m_status.opers.reserve(m_status.formation_upper_limit);

    // ------------------ 通用参数 ------------------
    m_squad = std::string();
}

std::vector<asst::RoguelikeStartOper> asst::RoguelikeConfig::parse_start_opers(const json::value& params)
{
    if (auto list_opt = params.find<json::array>("core_char_list")) {
        // 字段存在即以本字段为准：空列表表示无自选干员，不回落旧参数
        return parse_start_oper_list(list_opt.value());
    }
    std::vector<RoguelikeStartOper> opers;
    // 旧版单干员参数，等价于第 1 顺位
    std::string core_char = params.get("core_char", std::string {});
    if (!core_char.empty()) {
        opers.push_back({ .name = std::move(core_char), .use_support = params.get("use_support", false) });
    }
    return opers;
}

std::vector<asst::RoguelikeStartOper> asst::RoguelikeConfig::parse_start_oper_list(const json::array& list)
{
    std::vector<RoguelikeStartOper> opers;
    for (const auto& item : list) {
        RoguelikeStartOper oper;
        oper.name = item.get("name", std::string {});
        oper.use_support = item.get("use_support", false);
        if (!oper.name.empty()) {
            opers.emplace_back(std::move(oper));
        }
    }
    return opers;
}
