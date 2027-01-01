#include "SSSBattleProcessTask.h"

#include <algorithm>

#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/SSSCopilotConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"

using namespace asst::battle;
using namespace asst::battle::sss;

bool asst::SSSBattleProcessTask::set_stage_name(const std::string& stage_name)
{
    Log.info(__FUNCTION__, stage_name);

    if (!SSSCopilot.contains(stage_name)) {
        Log.error("SSS SSSBattleProcessTask: unknown name", stage_name);
        return false;
    }
    m_warned_deploy_compat.clear();
    m_all_cores.clear();
    m_all_action_opers.clear();
    m_pending_deploy.reset();
    m_sss_combat_data = SSSCopilot.get_data(stage_name);
    std::ranges::transform(
        m_sss_combat_data.strategies |
            std::views::filter([](const auto& strategy) { return strategy.core.has_value(); }),
        std::inserter(m_all_cores, m_all_cores.begin()),
        [](const auto& strategy) { return strategy.core.value(); });
    for (const auto& action : m_sss_combat_data.actions) {
        if (action.type == battle::copilot::ActionType::Deploy) {
            m_all_action_opers.emplace(action.name);
        }
    }

    if (!BattleHelper::set_stage_name(m_sss_combat_data.info.stage_name)) {
        json::value info = basic_info_with_what("UnsupportedLevel");
        auto& details = info["details"];
        details["level"] = m_sss_combat_data.info.stage_name;
        callback(AsstMsg::SubTaskExtraInfo, info);

        return false;
    }
    return true;
}

bool asst::SSSBattleProcessTask::update_deployment_with_skip(const cv::Mat& reusable)
{
    const auto now = std::chrono::steady_clock::now();
    if (now < m_deployment_check_cooldown_until) {
        Log.trace("Skip deployment update during cooldown");
        return false;
    }

    const std::vector<DeploymentOper> old_deployment_opers = m_cur_deployment_opers;
    static auto last_same_time = now;
    static auto last_skip_time = now;
    static auto interval_time = 0;

    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_skip_time).count() < interval_time) {
        Log.trace("Passed without update deployment");
        sleep(interval_time);
        return true;
    }
    last_skip_time = now;

    if (!update_deployment(false, reusable)) {
        return false;
    }

    if (m_pending_deploy.has_value()) {
        const auto& pending = *m_pending_deploy;
        const bool still_in_deployment = std::ranges::any_of(m_cur_deployment_opers, [&](const DeploymentOper& oper) {
            return oper.name == pending.name && (pending.role == Role::Unknown || oper.role == pending.role);
        });
        if (still_in_deployment) {
            LogWarn << __FUNCTION__ << "| Oper" << pending.name
                    << "still in deployment area after cooldown, redeploy at" << pending.location;
            m_pending_deploy.reset();
            deploy_oper_and_update_deployment(pending.role, pending.name, pending.location, pending.direction);
            return false;
        }
        m_pending_deploy.reset();
    }

    if (std::ranges::equal(
            m_cur_deployment_opers,
            old_deployment_opers,
            [](const DeploymentOper& oper1, const DeploymentOper& oper2) { return oper1.name == oper2.name; })) {
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_same_time).count() > 30'000) {
            // 30s 能回 60 费，基本上已经到了挂机的时候，放缓检查的速度
            Log.trace("30s is unchanged and the waiting time is extended to 1s");
            interval_time = 1000;
        }
    }
    else {
        last_same_time = now;
        Log.trace("Changed, the waiting time is reset to 0s");
        interval_time = 0;
    }

    return true;
}

bool asst::SSSBattleProcessTask::do_derived_action(const battle::copilot::Action& action, size_t index)
{
    LogTraceFunction;

    std::ignore = index;

    switch (action.type) {
    case battle::copilot::ActionType::DrawCard:
        return draw_card();
    case battle::copilot::ActionType::CheckIfStartOver:
        return check_if_start_over(action);
    default:
        Log.error("unknown action type", static_cast<int>(action.type));
        return false;
    }
}

bool asst::SSSBattleProcessTask::do_strategic_action(const cv::Mat& reusable)
{
    LogTraceFunction;

    thread_local auto prev_frame_time = std::chrono::steady_clock::time_point {};
    static const auto min_frame_interval = std::chrono::milliseconds(Config.get_options().sss_fight_screencap_interval);

    // prevent our program from consuming too much CPU
    if (const auto now = std::chrono::steady_clock::now(); prev_frame_time > now - min_frame_interval) [[unlikely]] {
        Log.debug("Sleeping for framerate limit");
        std::this_thread::sleep_for(min_frame_interval - (now - prev_frame_time));
    }

    cv::Mat image = reusable.empty() ? ctrler()->get_image() : reusable;
    prev_frame_time = std::chrono::steady_clock::now();

    if (check_and_get_drops(image)) {
        sleep(1000);
        return true;
    }

    if (check_and_do_strategy(image)) {
        image = ctrler()->get_image();
    }

    if (use_all_ready_skill(image)) {
        // image = ctrler()->get_image();
    }

    if (m_sss_combat_data.draw_as_possible && draw_card(false, image)) {
        // image = ctrler()->get_image();
    }

    return true;
}

bool asst::SSSBattleProcessTask::wait_until_start(bool weak)
{
    LogTraceFunction;
    if (!ProcessTask(*this, { "SSSFightStart-PreSelect-Match" }).set_retry_times(300).run()) {
        return false;
    }
    update_deployment(false, cv::Mat(), true);
    ProcessTask(*this, { "SSSFightStart-PreSelect-Clear" }).run();

    int replace_count;     // 替换干员数量，装置不计数
    int replace_limit = 4; // 替换数量限制，最多替换4个
    int cost_limit = 29;   // 费用阈值，低于该费用的干员不替换
    // 暂时写死凑合一下
    if (m_all_action_opers.contains("超重绝缘水泥") || m_all_cores.contains("超重绝缘水泥")) {
        replace_count = 1; // 只换水泥+1个，以防换出水泥
    }
    else {
        replace_count = 4;
        if (std::ranges::count_if(
                m_cur_deployment_opers,
                [](const auto& oper) { return oper.role == Role::Pioneer; }) /* 先锋数量 */
            < 2) {
            cost_limit = 25; // 先锋低于2个时，降低费用阈值，以试图换出先锋
        }
    }
    for (const auto& oper : m_cur_deployment_opers | std::views::reverse) {
        if (replace_limit <= 0 || oper.cost < cost_limit) {
            break;
        }
        if (oper.role == Role::Drone) {
            // 直接抛弃水泥
            ctrler()->click(oper.rect);
            Log.info(__FUNCTION__, "replace Drone, name:", oper.name);
            --replace_limit;
        }
        else if (replace_count > 0 && !m_all_cores.contains(oper.name)) {
            ctrler()->click(oper.rect);
            Log.info(__FUNCTION__, "replace oper, name:", oper.name);
            --replace_count;
            --replace_limit;
        }
    }
    return ProcessTask(*this, { "SSSFightStart-PreSelect", "SSSFightStart-PreSelect-Confirm" }).run() &&
           BattleProcessTask::wait_until_start(weak);
}

bool asst::SSSBattleProcessTask::check_and_do_strategy(const cv::Mat& reusable)
{
    if (m_sss_combat_data.strategies.empty()) {
        return false;
    }

    cv::Mat image = reusable.empty() ? ctrler()->get_image() : reusable;
    if (!update_deployment_with_skip(image)) {
        return false;
    }

    // 判断待部署区干员是否属于 actions 中指定的干员或编组，避免被当作工具人消耗
    auto is_action_oper = [&](const DeploymentOper& oper) -> bool {
        if (m_all_action_opers.contains(oper.name)) {
            return true;
        }
        if (m_formation_ptr != nullptr && !m_formation_ptr->empty()) {
            return std::ranges::any_of(m_oper_in_group, [&](const auto& pair) {
                return m_all_action_opers.contains(pair.first.name) && pair.second.name == oper.name &&
                       (pair.second.role == Role::Unknown || pair.second.role == oper.role);
            });
        }
        return std::ranges::any_of(m_sss_combat_data.groups, [&](const auto& group) {
            if (!m_all_action_opers.contains(group.name)) {
                return false;
            }
            return std::ranges::any_of(group.opers, [&](const auto& usage) {
                return usage.name == oper.name && (usage.role == Role::Unknown || usage.role == oper.role);
            });
        });
    };

    std::unordered_map<std::string, DeploymentOper> exist_core; // 在待部署区的 core
    std::vector<DeploymentOper> tool_men;
    for (const auto& oper : m_cur_deployment_opers) {
        if (m_all_cores.contains(oper.name)) {
            exist_core.emplace(oper.name, oper);
        }
        else if (!is_action_oper(oper)) {
            tool_men.emplace_back(oper);
        }
    }

    auto tool_men_done = [&](const RoleCounts& tool_men) -> bool {
        return std::ranges::all_of(tool_men | std::views::values, [](int counts) { return counts <= 0; });
    };

    auto get_oper_deploy_location = [&](const DeploymentOper& oper) -> LocationType {
        LocationType oper_location = BattleData.get_deploy_location_type(oper.role, oper.name);
        if (oper_location == LocationType::Invalid || oper_location == LocationType::None) {
            oper_location = oper.location_type;
        }
        if (oper_location == LocationType::Invalid || oper_location == LocationType::None) {
            oper_location = get_role_usual_location(oper.role);
        }
        return oper_location;
    };

    // 第一层：严格匹配静态格子（含显式开启 ranged_on_ground）
    auto can_strictly_deploy_at = [&](const DeploymentOper& oper, const Point& loc) -> bool {
        auto tile_it = m_normal_tile_info.find(loc);
        if (tile_it == m_normal_tile_info.end() || tile_it->second.buildable == LocationType::Invalid ||
            tile_it->second.buildable == LocationType::None) {
            return oper.is_usual_location;
        }
        const LocationType oper_location = get_oper_deploy_location(oper);
        const LocationType buildable = tile_it->second.buildable;
        if (buildable == LocationType::Melee && oper_location == LocationType::Ranged &&
            m_sss_combat_data.ranged_on_ground.value_or(false)) {
            return true;
        }
        switch (buildable) {
        case LocationType::All:
            return oper_location == LocationType::Melee || oper_location == LocationType::Ranged ||
                   oper_location == LocationType::All;
        case LocationType::Melee:
            return oper_location == LocationType::Melee || oper_location == LocationType::All;
        case LocationType::Ranged:
            return oper_location == LocationType::Ranged || oper_location == LocationType::All;
        default:
            return false;
        }
    };

    // 第二层：无严格匹配候选时，对常规部署位干员放行跨地形部署以兼容导能元件、特殊地形与旧作业；
    // 非常规部署位干员始终严格拦截，显式禁用或作业已为该职业配置目标地形配额时同样拦截
    auto can_compat_deploy_at = [&](const DeploymentOper& oper, const Point& loc) -> bool {
        auto tile_it = m_normal_tile_info.find(loc);
        if (tile_it == m_normal_tile_info.end()) {
            return false;
        }
        const LocationType buildable = tile_it->second.buildable;
        if (buildable != LocationType::Melee && buildable != LocationType::Ranged) {
            return false;
        }
        const LocationType oper_location = get_oper_deploy_location(oper);
        if (oper_location != get_role_usual_location(oper.role)) {
            return false;
        }
        if (buildable == LocationType::Melee && oper_location == LocationType::Ranged &&
            m_sss_combat_data.ranged_on_ground.has_value() && !*m_sss_combat_data.ranged_on_ground) {
            return false;
        }
        const auto& total_tool_men = SSSCopilot.get_data().tool_men;
        if (auto role_it = total_tool_men.find(oper.role); role_it != total_tool_men.end()) {
            if (buildable == LocationType::Melee && role_it->second.ground > 0) {
                return false;
            }
            if (buildable == LocationType::Ranged && role_it->second.high > 0) {
                return false;
            }
        }
        return true;
    };

    /* 不再检查干员是否暴毙
    auto plain_oper = [&](Role role) -> bool {
        return role != Role::Drone && role != Role::Unknown;
    };
    for (Strategy& strategy :
         m_sss_combat_data.loc_stragegies | std::views::values | std::views::transform([&](const auto& locs) ->
    Strategy& { return m_sss_combat_data.strategies[locs.back()]; // 仅检查同格子最靠后的 strategy 的部署情况
         })) {
        if (strategy.core_deployed &&                          // 当前 strategy 已经完毕
            !strategy.core.empty() &&                          // 存在 core
            exist_core.contains(strategy.core) &&              // core 在待部署区
            plain_oper(exist_core.at(strategy.core).role)) {   // core 是干员
            // 已经部署过的干员 core 出现在待部署区，可能是暴毙，重置当前格子的所有 strategies 信息
            LogWarn << __FUNCTION__ << "| Core" << strategy.core
                    << "is already deployed, reset all strategies in location" << strategy.location;
            for (int x : m_sss_combat_data.loc_stragegies[strategy.location]) {
                auto& strategy_reset = m_sss_combat_data.strategies[x];
                strategy_reset.core_deployed = false;
                strategy_reset.required_tool_men = strategy_reset.origin_tool_men;
            }
        }
    }
    */

    // 同格子是否已经存在顺位靠前但未执行完毕的 strategy
    std::unordered_set<asst::Point> loc_with_strategy;
    for (auto& strategy : m_sss_combat_data.strategies) {
        if (strategy.all_deployed) {
            // 跳过已经执行完毕的 strategy
            continue;
        }
        if (loc_with_strategy.contains(strategy.location)) {
            // 跳过同格子存在未执行完毕的 strategy
            continue;
        }
#ifdef ASST_DEBUG
        LogDebug << __FUNCTION__ << "| Checking strategy at" << strategy.location << "with core"
                 << strategy.core.value_or("(empty)") << "and tool_men"
                 << (strategy.tool_men | std::views::transform([](const auto& rolecounts) {
                         return asst::enum_to_string(rolecounts.first) + ": " + std::to_string(rolecounts.second);
                     }));
#endif
        bool use_the_core =
            strategy.core.has_value() && exist_core.contains(strategy.core.value()) && tool_men_done(strategy.tool_men);
        if (use_the_core) {
            const auto& core = exist_core.at(strategy.core.value());
            if (!core.available) {
                Log.trace(__FUNCTION__, "| Core", core.name, "is not available, waiting");
                // 直接返回，等费用，等下次循环处理部署逻辑
                return false;
            }
            strategy.all_deployed = true;
            strategy.core.reset();
            Log.info(__FUNCTION__, "| Deploy core", core.name, "at", strategy.location);

            // 部署完，画面会发生变化，所以直接返回，后续逻辑交给下次循环处理
            if (auto it = m_all_cores.find(core.name); it != m_all_cores.end()) {
                m_all_cores.erase(it);
            }
            else {
                LogError << __FUNCTION__ << "| Core" << core.name << " in strategy, but not found in all_cores";
            }

            return deploy_oper_and_update_deployment(Role::Unknown, core.name, strategy.location, strategy.direction);
        }

        auto required_roles_view = strategy.tool_men |
                                   std::views::filter([](const auto& tool_man) { return tool_man.second > 0; }) |
                                   std::views::keys;
        auto required_roles = std::unordered_set(required_roles_view.begin(), required_roles_view.end());

        auto is_role_candidate = [&](const DeploymentOper& oper) {
            return required_roles.contains(oper.role) && !m_all_cores.contains(oper.name);
        };

        auto deploy_tool_man = [&](const DeploymentOper& oper) {
            --strategy.tool_men[oper.role];

            if (!strategy.core.has_value() && tool_men_done(strategy.tool_men)) {
                // 如果没有 core，且所有工具人都用完了，就直接算执行完毕
                strategy.all_deployed = true;
            }
            LogInfo << __FUNCTION__ << "| Deploy tool_man" << oper.name << "at" << strategy.location;
            // 工具人的技能一概好了就用
            auto skill_it = m_skill_usage.find({ oper.role, oper.name });
            if (skill_it == m_skill_usage.end()) {
                skill_it = m_skill_usage.find({ battle::Role::Unknown, oper.name });
            }
            if (skill_it != m_skill_usage.end()) {
                skill_it->second = SkillUsage::Possibly;
            }
            else {
                m_skill_usage.try_emplace({ oper.role, oper.name }, SkillUsage::Possibly);
            }

            // 部署完，画面会发生变化，所以直接返回，后续逻辑交给下次循环处理
            return deploy_oper_and_update_deployment(oper.role, oper.name, strategy.location, strategy.direction);
        };

        // 优先部署严格匹配静态格子的可用工具人
        if (auto available_iter = std::ranges::find_if(
                tool_men,
                [&](const DeploymentOper& oper) {
                    return is_role_candidate(oper) && oper.available && can_strictly_deploy_at(oper, strategy.location);
                });
            available_iter != tool_men.end()) {
            return deploy_tool_man(*available_iter);
        }

        if (std::ranges::any_of(tool_men, [&](const auto& oper) {
                return is_role_candidate(oper) && can_strictly_deploy_at(oper, strategy.location);
            })) {
            // 如果待部署区有严格匹配格子的干员，但是费用还没转好，就等待
            return false;
        }

        // 无严格匹配候选时，按兼容规则放行常规部署位干员并打去重告警
        if (auto compat_iter = std::ranges::find_if(
                tool_men,
                [&](const DeploymentOper& oper) {
                    return is_role_candidate(oper) && oper.available && can_compat_deploy_at(oper, strategy.location);
                });
            compat_iter != tool_men.end()) {
            const auto warn_key =
                std::make_tuple(strategy.location.x, strategy.location.y, static_cast<int>(compat_iter->role));
            if (m_warned_deploy_compat.emplace(warn_key).second) {
                const auto tile_it = m_normal_tile_info.find(strategy.location);
                const LocationType buildable =
                    tile_it != m_normal_tile_info.end() ? tile_it->second.buildable : LocationType::Invalid;
                LogWarn << __FUNCTION__ << "| Stage" << m_sss_combat_data.info.stage_name
                        << "allowing usual-location role" << enum_to_string(compat_iter->role) << "("
                        << compat_iter->name << ") on tile" << strategy.location
                        << "with buildable=" << static_cast<int>(buildable) << "for compatibility";
            }
            return deploy_tool_man(*compat_iter);
        }

        if (std::ranges::any_of(tool_men, [&](const auto& oper) {
                return is_role_candidate(oper) && can_compat_deploy_at(oper, strategy.location);
            })) {
            // 如果待部署区有兼容放行的干员，但是费用还没转好，就等待
            return false;
        }

        // 若有 core，则没有执行完毕时忽略同一格后续策略
        if (strategy.core.has_value()) {
            loc_with_strategy.emplace(strategy.location);
        }
        // 若没有 core，则允许在待部署区没有所需工具人时（不论费用是否转好），允许继续检查同一格后续策略
        // else { continue; }

        // 如果在此 strategy 没有部署干员，而且不是在等待 core 部署，就尝试下一个 strategy
        // continue;
    }

    return false;
}

bool asst::SSSBattleProcessTask::check_if_start_over(const battle::copilot::Action& action)
{
    LogTraceFunction;

    update_deployment();

    bool to_abandon = false;

    if (!action.name.empty() &&
        !std::ranges::any_of(m_cur_deployment_opers, [&](const auto& oper) { return oper.name == action.name; }) &&
        !std::ranges::any_of(m_battlefield_opers, [&](const auto& pair) {
            return (action.role == battle::Role::Unknown || pair.first.role == action.role) &&
                   pair.first.name == action.name;
        })) {
        to_abandon = true;
    }
    else if (!action.role_counts.empty()) {
        std::unordered_map<Role, size_t> cur_counts;
        for (const auto& oper : m_cur_deployment_opers) {
            cur_counts[oper.role] += 1;
        }
        for (const auto& [role, number] : action.role_counts) {
            if (cur_counts[role] < static_cast<size_t>(number)) {
                to_abandon = true;
                break;
            }
        }
    }

    if (to_abandon) {
        abandon();
    }

    return true;
}

bool asst::SSSBattleProcessTask::draw_card(bool with_retry, const cv::Mat& reusable)
{
    cv::Mat image = reusable.empty() ? ctrler()->get_image() : reusable;

    // 先识别 ｢调配干员｣ 文字区分进度未满（无文字）；有文字时再由 SSSDrawCard 的颜色匹配区分橙色可点击与灰色不可点击
    ProcessTask task(*this, { "SSSDrawCardText" });
    if (!with_retry) {
        task.set_task_delay(0).set_retry_times(0);
    }
    task.set_reusable_image(image);
    if (!task.run()) {
        return false;
    }

    // 点击后若仍处于有文字且橙色高亮可点击就继续点击，直到进入无文字或文字存在但按钮变灰无法点击，
    while (!need_exit()) {
        const auto deadline = std::chrono::steady_clock::now() + DrawCardConsumeCheckTimeout;
        while (!need_exit()) {
            const cv::Mat current = ctrler()->get_image();
            if (!detect_draw_card_text(current)) {
                LogInfo << __FUNCTION__ << "| draw card finished: points not enough";
                mark_deployment_check_cooldown();
                return true;
            }
            if (!detect_draw_card_active(current)) {
                LogInfo << __FUNCTION__ << "| draw card finished: button disabled or deployment area crowded";
                mark_deployment_check_cooldown();
                return true;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                break;
            }
            if (!sleep(static_cast<unsigned>(DrawCardConsumeCheckInterval.count()))) {
                return true;
            }
        }
        if (need_exit()) {
            return true;
        }

        // 界面刷新后仍可点击，继续抽卡
        LogInfo << __FUNCTION__ << "| draw card still clickable, click again";
        const cv::Mat current = ctrler()->get_image();
        if (!ProcessTask(*this, { "SSSDrawCard" })
                 .set_reusable_image(current)
                 .set_task_delay(0)
                 .set_retry_times(0)
                 .run()) {
            LogWarn << __FUNCTION__ << "| failed to click draw card again, retry";
        }
    }

    return true;
}

bool asst::SSSBattleProcessTask::detect_draw_card_text(const cv::Mat& image) const
{
    OCRer analyzer(image);
    analyzer.set_task_info("SSSDrawCardText");
    return analyzer.analyze().has_value();
}

bool asst::SSSBattleProcessTask::detect_draw_card_active(const cv::Mat& image)
{
    return ProcessTask(*this, { "SSSDrawCardActive" })
        .set_reusable_image(image)
        .set_task_delay(0)
        .set_retry_times(0)
        .run();
}

bool asst::SSSBattleProcessTask::deploy_oper_and_update_deployment(
    Role role,
    const std::string& name,
    const Point& loc,
    DeployDirection direction)
{
    if (!deploy_oper(role, name, loc, direction)) {
        return false;
    }
    if (direction != DeployDirection::None) {
        m_pending_deploy = PendingDeploy { role, name, loc, direction };
        mark_deployment_check_cooldown();
        return true;
    }
    return update_deployment();
}

void asst::SSSBattleProcessTask::mark_deployment_check_cooldown()
{
    m_deployment_check_cooldown_until = std::chrono::steady_clock::now() + DeploymentCheckCooldown;
}

bool asst::SSSBattleProcessTask::check_and_get_drops(const cv::Mat& reusable)
{
    cv::Mat image = reusable.empty() ? ctrler()->get_image() : reusable;
    if (!ProcessTask(*this, { "SSSHalfTimeDropsBegin" })
             .set_reusable_image(image)
             .set_times_limit("SSSHalfTimeDropsBegin", 0)
             .set_task_delay(0)
             .set_retry_times(0)
             .run()) {
        return false;
    }

    auto confirm_selection = [&]() -> bool {
        // 与原 ProcessTask 任务链一致，给选中动画留出任务间隔后再检查确认按钮。
        sleep(Config.get_options().task_delay);
        if (!ProcessTask(*this, { "SSSHalfTimeDropsConfirm" }).set_retry_times(5).run()) {
            LogWarn << __FUNCTION__ << "| failed to confirm drop candidate";
            return false;
        }
        return true;
    };

    auto fallback_click = [&]() -> bool {
        LogInfo << __FUNCTION__ << "| no suitable drop candidate, fallback to first candidate";
        ctrler()->click(Task.get("SSSHalfTimeDropsFallback")->specific_rect);
        return confirm_selection();
    };

    OCRer analyzer(image);
    analyzer.set_task_info("SSSHalfTimeDrops");
    if (!analyzer.analyze()) {
        LogWarn << __FUNCTION__ << "| failed to analyze drop candidates";
        return fallback_click();
    }

    struct Candidate
    {
        TextRect text_rect;
        Role role = Role::Unknown;
        std::string oper_name;
    };

    std::vector<Candidate> candidates;
    candidates.reserve(analyzer.get_result().size());
    for (const auto& result : analyzer.get_result()) {
        if (SSSCopilot.is_blacklisted(Role::Unknown, result.text)) {
            LogInfo << __FUNCTION__ << "| ignore blacklisted drop candidate" << result.text;
            continue;
        }
        const auto oper = BattleData.find_first_oper(Role::Unknown, result.text, true);
        if (oper == nullptr || oper->role == Role::Unknown) {
            LogDebug << __FUNCTION__ << "| ignore unrecognized drop candidate" << result.text;
            continue;
        }
        candidates.emplace_back(
            Candidate {
                .text_rect = result,
                .role = oper->role,
                .oper_name = oper->name,
            });
    }
    std::ranges::sort(candidates, [](const Candidate& lhs, const Candidate& rhs) {
        return lhs.text_rect.rect.x < rhs.text_rect.rect.x;
    });

    std::unordered_map<Role, size_t> all_needed_tools;
    std::unordered_map<Role, size_t> waiting_core_needed_tools;
    std::unordered_map<std::string, size_t> core_priority;
    const auto& strategies = m_sss_combat_data.strategies;
    for (size_t i = 0; i < strategies.size(); ++i) {
        const auto& strategy = strategies.at(i);
        if (strategy.all_deployed) {
            continue;
        }
        for (const auto& [role, count] : strategy.tool_men) {
            if (count > 0) {
                all_needed_tools.try_emplace(role, i);
            }
        }
        if (!strategy.core.has_value()) {
            continue;
        }

        core_priority.try_emplace(strategy.core.value(), i);
        const bool core_is_waiting = std::ranges::any_of(m_cur_deployment_opers, [&](const DeploymentOper& oper) {
            return oper.name == strategy.core.value();
        });
        if (!core_is_waiting) {
            continue;
        }
        for (const auto& [role, count] : strategy.tool_men) {
            if (count > 0) {
                waiting_core_needed_tools.try_emplace(role, i);
            }
        }
    }

    std::optional<size_t> best_index;
    int best_group = 4;
    size_t best_priority = 0;
    for (size_t i = 0; i < candidates.size(); ++i) {
        const auto& candidate = candidates.at(i);
        // 组 0：待部署区的核心还缺它的工具人；组 1：核心；组 2：其他需要的工具人；组 3：兜底。
        int group = 3;
        size_t priority = i;

        if (const auto waiting_iter = waiting_core_needed_tools.find(candidate.role);
            waiting_iter != waiting_core_needed_tools.end()) {
            group = 0;
            priority = waiting_iter->second;
        }
        else {
            std::optional<size_t> core_index;
            if (const auto text_iter = core_priority.find(candidate.text_rect.text); text_iter != core_priority.end()) {
                core_index = text_iter->second;
            }
            else if (!candidate.oper_name.empty()) {
                if (const auto oper_iter = core_priority.find(candidate.oper_name); oper_iter != core_priority.end()) {
                    core_index = oper_iter->second;
                }
            }

            if (core_index.has_value()) {
                group = 1;
                priority = core_index.value();
            }
            else if (
                const auto tool_iter = all_needed_tools.find(candidate.role); tool_iter != all_needed_tools.end()) {
                group = 2;
                priority = tool_iter->second;
            }
        }

        if (!best_index.has_value() || group < best_group || (group == best_group && priority < best_priority)) {
            best_index = i;
            best_group = group;
            best_priority = priority;
        }
    }

    if (!best_index.has_value()) {
        return fallback_click();
    }

    const Candidate& selected = candidates.at(best_index.value());
    LogInfo << __FUNCTION__ << "| choose drop candidate" << selected.text_rect.text << "priority group" << best_group;
    ctrler()->click(selected.text_rect.rect);
    return confirm_selection();
}
