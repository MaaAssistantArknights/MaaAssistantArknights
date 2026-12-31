#include "BattleProcessTask.h"

#include <chrono>
#include <future>
#include <ranges>
#include <thread>
#include <utility>

#include "MaaUtils/NoWarningCV.hpp"

#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/CopilotConfig.h"
#include "Config/Miscellaneous/TilePack.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/ImageIo.h"
#include "Task/ProcessTask.h"
#include "Utils/Algorithm.hpp"
#include "Utils/Logger.hpp"
#include "Vision/Battle/BattlefieldMatcher.h"
#include "Vision/Matcher.h"
#include "Vision/RegionOCRer.h"

using namespace asst::battle;
using namespace asst::battle::copilot;

asst::BattleProcessTask::BattleProcessTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain) :
    AbstractTask(callback, inst, task_chain),
    BattleHelper(inst)
{
}

bool asst::BattleProcessTask::_run()
{
    LogTraceFunction;
    clear();

    if (!calc_tiles_info(m_stage_name)) {
        Log.error("get stage info failed");
        return false;
    }

    if (!update_deployment(true)) {
        Log.error("update deployment failed");
        return false;
    }

    to_group();

    size_t action_size = get_combat_data().actions.size();
    for (size_t i = 0; i < action_size && !need_exit() && m_in_battle; ++i) {
        const auto& action = get_combat_data().actions.at(i);
        do_action(action, i);
        if (m_leak_detected) {
            break;
        }
    }

    if (need_to_wait_until_end() && !m_leak_detected) {
        wait_until_end(true, need_strategy_during_wait());
    }

    if (m_leak_detected) {
        m_leak_abandoned = abandon_after_leak();
    }

    return !m_leak_detected;
}

void asst::BattleProcessTask::clear()
{
    BattleHelper::clear();

    m_oper_in_group.clear();
    m_in_bullet_time = false;
    m_in_speedup = false;
    m_leak_detected = false;
    m_leak_abandoned = false;
    m_hp = {};
}

bool asst::BattleProcessTask::check_in_battle(const cv::Mat& reusable, bool weak)
{
    return !m_leak_detected && BattleHelper::check_in_battle(reusable, weak);
}

bool asst::BattleProcessTask::do_strategic_action(const cv::Mat& reusable)
{
    // 等待作业时机期间会反复执行策略动作，逐帧识别漏怪
    const cv::Mat image = reusable.empty() ? ctrler()->get_image() : reusable;
    if (detect_leak(image)) {
        return false;
    }
    return BattleHelper::do_strategic_action(image);
}

bool asst::BattleProcessTask::keep_waiting(const cv::Mat& image)
{
    return !detect_leak(image);
}

bool asst::BattleProcessTask::detect_leak(const cv::Mat& image)
{
    if (!m_abort_on_leak || m_leak_detected) {
        return m_leak_detected;
    }

    BattlefieldMatcher analyzer(image);
    if (analyzer.leak_flag_analyze()) {
        LogWarn << __FUNCTION__ << "leak flag detected";
        m_leak_detected = true;
        return true;
    }

    // 图标变红只持续约半秒，截图间隔较长时会错过；生命点数减少后不会复原，用来兜底。
    // 误判会白白放弃一场战斗，因此同一数值连续出现多次才采信，期间读不出的画面忽略不计。
    // 初始数值在开局数秒内即可采信，早于敌人到达终点
    constexpr auto MinInterval = std::chrono::milliseconds(200);
    constexpr int ConfirmTimes = 3;

    const auto now = std::chrono::steady_clock::now();
    if (now - m_hp.last_time < MinInterval) {
        return false;
    }
    m_hp.last_time = now;

    analyzer.set_object_of_interest({ .flag = false, .hp = true });
    const auto result_opt = analyzer.analyze();
    if (!result_opt) {
        return false;
    }

    const int hp = result_opt->hp.value;
    m_hp.pending_times = hp == m_hp.pending ? m_hp.pending_times + 1 : 1;
    m_hp.pending = hp;
    if (m_hp.pending_times < ConfirmTimes) {
        return false;
    }

    if (hp < m_hp.confirmed) {
        LogWarn << __FUNCTION__ << "life points dropped from" << m_hp.confirmed << "to" << hp;
        m_leak_detected = true;
    }
    m_hp.confirmed = hp;
    return m_leak_detected;
}

bool asst::BattleProcessTask::abandon_after_leak()
{
    LogTraceFunction;

    constexpr int MaxAttempts = 3;
    constexpr int MaxClicksPerStep = 3;

    for (int attempt = 0; !need_exit(); ++attempt) {
        const cv::Mat image = ctrler()->get_image();
        Matcher confirm_analyzer(image);
        confirm_analyzer.set_task_info("NormalBattleAbandon");
        const bool confirming = confirm_analyzer.analyze().has_value();

        m_in_battle = confirming || BattleHelper::check_in_battle(image);
        if (!m_in_battle) {
            LogWarn << __FUNCTION__ << "the battle ended before it could be abandoned";
            return false;
        }
        if (attempt == MaxAttempts) {
            LogError << __FUNCTION__ << "failed to abandon the battle after" << MaxAttempts << "attempts";
            return false;
        }

        if (!confirming) {
            cancel_oper_selection(); // 选中干员时可能识别不到退出按钮
        }
        if (abandon(MaxClicksPerStep)) {
            return true;
        }
        sleep(500);
    }

    return false;
}

bool asst::BattleProcessTask::set_stage_name(const std::string& stage_name)
{
    LogTraceFunction;

    if (!BattleHelper::set_stage_name(stage_name)) {
        json::value info = basic_info_with_what("UnsupportedLevel");
        auto& details = info["details"];
        details["level"] = stage_name;
        callback(AsstMsg::SubTaskExtraInfo, info);

        return false;
    }

    m_combat_data = Copilot.get_data();

    return true;
}

void asst::BattleProcessTask::set_formation_task_ptr(
    std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> value)
{
    m_formation_ptr = value;
}

bool asst::BattleProcessTask::to_group()
{
    std::unordered_map<battle::OperNameTag, std::vector<battle::OperNameTag>> groups;
    // 从编队任务中获取<干员-组名>映射
    if (m_formation_ptr != nullptr) {
        for (const auto& [oper, group] : *m_formation_ptr) {
            groups.emplace(
                battle::OperNameTag { battle::Role::Unknown, group },
                std::vector<battle::OperNameTag> { oper });
        }
    }
    // 补充剩余的干员
    for (const auto& [group_name, _, __, oper_list] : get_combat_data().groups) {
        if (groups.contains(battle::OperNameTag { battle::Role::Unknown, group_name })) {
            continue;
        }
        std::vector<battle::OperNameTag> oper_name_list;
        std::ranges::transform(oper_list, std::back_inserter(oper_name_list), [](const auto& oper) {
            return battle::OperNameTag { oper.role, oper.name };
        });
        groups.emplace(battle::OperNameTag { battle::Role::Unknown, group_name }, std::move(oper_name_list));
    }

    std::unordered_set<battle::OperNameTag> char_set; // 干员集合
    for (const auto& oper : m_cur_deployment_opers) {
        char_set.emplace(battle::OperNameTag { oper.role, oper.name });
    }

    auto allocation_result = algorithm::get_char_allocation_for_each_group(groups, char_set);
    if (allocation_result.has_value()) {
        m_oper_in_group = std::move(allocation_result.allocation);
    }
    else {
        switch (allocation_result.status) {
        case algorithm::CharAllocationStatus::NoSolution:
            Log.info("get_char_allocation_for_each_group has no feasible solution");
            break;
        case algorithm::CharAllocationStatus::Overflow:
            Log.error("get_char_allocation_for_each_group overflowed while building the DLX model");
            break;
        case algorithm::CharAllocationStatus::InternalError:
            Log.error("get_char_allocation_for_each_group failed due to an internal error");
            break;
        case algorithm::CharAllocationStatus::Success:
            break;
        }

        for (const auto& [gp, names] : groups) {
            if (names.empty()) {
                continue;
            }
            m_oper_in_group.emplace(gp, names.front());
        }
    }

    std::unordered_map<battle::OperNameTag, battle::OperNameTag> ungrouped;
    const auto& grouped_view = m_oper_in_group | std::views::values;
    for (const auto& tag : char_set) {
        if (std::ranges::find_if(grouped_view, [&](const battle::OperNameTag& oper) {
                return (oper.role == battle::Role::Unknown || oper.role == tag.role) && oper.name == tag.name;
            }) != grouped_view.end()) {
            continue;
        }
        ungrouped.emplace(tag, tag);
    }
    m_oper_in_group.merge(ungrouped);

    for (const auto& action : m_combat_data.actions) {
        battle::Role role = action.role;
        const std::string& action_name = action.name;
        if (action_name.empty()) {
            continue;
        }
        if (role != battle::Role::Unknown) { // 指定了role, 此时name应为干员名
            auto it = std::ranges::find_if(m_oper_in_group, [&](const auto& pair) {
                return pair.second.role == role && pair.second.name == action_name;
            });
            if (it != m_oper_in_group.end()) {
                continue;
            }
        }
        else {
            // 未指定role, 先作为组名检查
            auto it =
                std::ranges::find_if(m_oper_in_group, [&](const auto& pair) { return pair.first.name == action_name; });
            if (it != m_oper_in_group.end()) {
                continue;
            }
        }

        battle::OperNameTag tag { role, action_name };
        m_oper_in_group.emplace(tag, tag);
    }

    // 对于实际编入战斗的干员, 从作业中读取技能用法并存入m_skill_usage和m_skill_times
    for (const auto& [group_tag, oper_tag] : m_oper_in_group) {
        const auto& group_it = std::ranges::find_if(get_combat_data().groups, [&](const OperUsageGroup& pair) {
            return pair.name == group_tag.name;
        });
        if (group_it == get_combat_data().groups.end()) {
            LogError << __FUNCTION__ << "Group not found in combat data: " << group_tag.name;
            continue;
        }
        const auto& this_group = group_it->opers;
        // there is a build error on macOS
        // https://github.com/MaaAssistantArknights/MaaAssistantArknights/actions/runs/3779762713/jobs/6425284487
        // const std::string& oper_name_for_lambda = oper_tag;
        auto iter = std::ranges::find_if(this_group, [&](const auto& oper) {
            return (oper.role == battle::Role::Unknown || oper.role == oper_tag.role) && oper.name == oper_tag.name;
        });
        if (iter == this_group.end()) {
            continue;
        }
        m_skill_usage.emplace(oper_tag, iter->skill_usage);
        m_skill_times.emplace(oper_tag, iter->skill_times);
    }

    return true;
}

bool asst::BattleProcessTask::do_action(const battle::copilot::Action& action, size_t index)
{
    LogTraceFunction;

    // 连续执行无需等待的动作时不会经过等待循环，用上一个动作结束时的画面补一次识别
    if (m_abort_on_leak && detect_leak(ctrler()->get_image_cache())) {
        return false;
    }

    notify_action(action);

    thread_local auto prev_frame_time = std::chrono::steady_clock::time_point {};
    static const auto min_frame_interval =
        std::chrono::milliseconds(Config.get_options().copilot_fight_screencap_interval);

    // prevent our program from consuming too much CPU
    if (const auto now = std::chrono::steady_clock::now(); prev_frame_time > now - min_frame_interval) [[unlikely]] {
        Log.debug("Sleeping for framerate limit");
        std::this_thread::sleep_for(min_frame_interval - (now - prev_frame_time));
    }

    // 满足条件的那一帧不会经过等待循环中的识别，执行动作前补一次
    if (!wait_condition(action) || (m_abort_on_leak && detect_leak(ctrler()->get_image_cache()))) {
        return false;
    }

    prev_frame_time = std::chrono::steady_clock::now();

    if (action.pre_delay > 0) {
        sleep_and_do_strategy(action.pre_delay);
        if (m_leak_detected) {
            return false;
        }
        if (action.type == ActionType::Deploy) {
            update_deployment(); // 等待之后画面可能会变化, 更新下干员信息, 但若为非部署动作, 则无需更新
        }
    }

    bool ret = false;
    const auto& [/*可unknown*/ role, name] = get_name_from_group(action.role, action.name);
    const auto& location = action.location;

    switch (action.type) {
    case ActionType::Deploy:
        // Deploy 语义上必填 location，未填时按 [0, 0] 部署（与历史版本 json 缺失时的行为一致）
        ret = deploy_oper(role, name, location.value_or(Point {}), action.direction);
        if (ret) {
            m_in_bullet_time = false;
        }
        break;

    case ActionType::Retreat:
        ret = m_in_bullet_time ? click_retreat()
                               : (location.has_value() ? retreat_oper(*location) : retreat_oper(role, name));
        if (ret) {
            m_in_bullet_time = false;
        }
        break;

    case ActionType::UseSkill:
        ret = m_in_bullet_time ? click_skill(action.timeout_ms)
                               : (location.has_value() ? use_skill(*location, action.timeout_ms)
                                                       : use_skill(role, name, action.timeout_ms));
        if (ret) {
            m_in_bullet_time = false;
        }
        break;

    case ActionType::SwitchSpeed:
        ret = speed_up();
        if (ret) {
            m_in_speedup = !m_in_speedup;
        }
        break;

    case ActionType::BulletTime:
        ret = enter_bullet_time(role, name, location);
        if (ret) {
            m_in_bullet_time = true;
        }
        break;

    case ActionType::Click: {
        if (!action.rect.empty()) {
            ret = ctrler()->click(action.rect);
        }
        else if (location.has_value()) {
            // Click 为直接点击，画面处于正常战斗视角（无俯角），用 normal 表；
            // side 表对应拖拽部署时倾斜 10° 的相机视角，仅 Deploy 拖拽使用
            // 无识别直接点，空格子也可点击
            auto target_iter = m_normal_tile_info.find(*location);
            if (target_iter == m_normal_tile_info.end()) {
                LogError << "No tile found at" << *location << "for Click action. Skip this step.";
                break;
            }
            ret = ctrler()->click(target_iter->second.pos);
        }
        else {
            LogError << "Click action requires either rect or location. Skip this step.";
            break;
        }
        if (ret) {
            m_in_bullet_time = false;
        }
        break;
    }

    case ActionType::Swipe:
        // slope 为 ×10 整数存储，转为 controller 需要的 double
        ret = ctrler()->swipe(
            action.begin,
            action.end,
            action.duration,
            action.extra_swipe,
            action.slope_in / 10.0,
            action.slope_out / 10.0,
            action.with_pause,
            action.high_resolution_swipe_fix);
        if (ret) {
            m_in_bullet_time = false;
        }
        break;

    case ActionType::SetUnitLocation:
        ret = set_unit_location(role, name, location.value_or(Point {}));
        break;

    case ActionType::SkillUsage: {
        const auto set_usage = [this](const battle::OperNameTag& tag, SkillUsage usage, int times) {
            m_skill_usage[tag] = usage;
            if (usage == SkillUsage::Times) {
                m_skill_times[tag] = times;
            }
        };
        if (location.has_value()) {
            battle::Role _role;
            std::string drone_name;
            if (auto it = m_used_tiles.find(*location); it == m_used_tiles.end()) {
                LogInfo << "Tile hasn't used, register for drone" << *location;
                drone_name = std::format("drone_{}_{}", location->x, location->y);
                _role = Role::Drone;
                register_deployed_oper(_role, drone_name, *location);
            }
            else {
                drone_name = it->second.name;
                _role = it->second.role;
            }
            set_usage({ _role, drone_name }, action.modify_usage, action.modify_times);
        }
        else { // 坐标未填, 指定 oper name
            auto tag_it = std::ranges::find_if(m_skill_usage, [&](const auto& pair) {
                return (role == battle::Role::Unknown || pair.first.role == role) && pair.first.name == name;
            });
            if (tag_it != m_skill_usage.end()) {
                set_usage(tag_it->first, action.modify_usage, action.modify_times);
            }
            else {
                set_usage({ role, name }, action.modify_usage, action.modify_times);
            }
        }
        ret = true;
        break;
    }

    case ActionType::Output:
        // DoNothing
        ret = true;
        break;

    case ActionType::MoveCamera:
        ret = move_camera(action.distance, action.keep_kills);
        if (!action.keep_kills) {
            m_hp = {}; // 转场后生命点数重新计算
        }
        break;

    case ActionType::ResetStopwatch:
        m_stopwatch_start_time = std::chrono::steady_clock::now();
        m_stopwatch_enabled = true;
        break;

    case ActionType::SkillDaemon:
        ret = wait_until_end();
        break;
    default:
        ret = do_derived_action(action, index);
        break;
    }

    sleep_and_do_strategy(action.post_delay);

    return ret;
}

asst::battle::OperNameTag
    asst::BattleProcessTask::get_name_from_group(battle::Role role, const std::string& oper_name_in_action)
{
    if (role == battle::Role::Unknown) {
        // 未指定职业, 先作为组名检查
        auto it = std::ranges::find_if(m_oper_in_group, [&](const auto& pair) {
            return pair.first.name == oper_name_in_action;
        });
        if (it != m_oper_in_group.end()) {
            return it->second;
        }
    }

    auto iter = std::ranges::find_if(m_oper_in_group, [&](const auto& pair) {
        return (role == battle::Role::Unknown || pair.second.role == role) && pair.second.name == oper_name_in_action;
    });
    if (iter != m_oper_in_group.cend()) {
        return iter->second;
    }
    battle::OperNameTag tag { role, oper_name_in_action };
    m_oper_in_group.emplace(tag, tag);
    return m_oper_in_group.at(tag);
}

void asst::BattleProcessTask::notify_action(const battle::copilot::Action& action)
{
    const static std::unordered_map<ActionType, std::string> ActionNames = {
        { ActionType::Deploy, "Deploy" },
        { ActionType::UseSkill, "UseSkill" },
        { ActionType::Retreat, "Retreat" },
        { ActionType::SkillDaemon, "SkillDaemon" },
        { ActionType::SwitchSpeed, "SwitchSpeed" },
        { ActionType::SkillUsage, "SkillUsage" },
        { ActionType::BulletTime, "BulletTime" },
        { ActionType::Output, "Output" },
        { ActionType::MoveCamera, "MoveCamera" },
        { ActionType::DrawCard, "DrawCard" },
        { ActionType::CheckIfStartOver, "CheckIfStartOver" },
        { ActionType::ResetStopwatch, "ResetStopwatch" },
        { ActionType::Click, "Click" },
        { ActionType::Swipe, "Swipe" },
        { ActionType::SetUnitLocation, "SetUnitLocation" },
    };

    json::value info = basic_info_with_what("CopilotAction");
    info["details"] |= json::object { { "action", ActionNames.at(action.type) },
                                      { "target", action.name },
                                      { "doc", action.doc },
                                      { "doc_color", action.doc_color },
                                      { "elapsed_time", elapsed_time() } };
    callback(AsstMsg::SubTaskExtraInfo, info);
}

bool asst::BattleProcessTask::wait_condition(const Action& action)
{
    cv::Mat image, image_prev;
    auto update_image_if_empty = [&]() {
        if (image.empty()) {
            image_prev = cv::Mat();
            image = ctrler()->get_image();
            check_in_battle(image);
        }
    };
    auto do_strategy_and_update_image = [&]() -> bool {
        do_strategic_action(image);
        if (m_leak_detected) {
            return false;
        }
        image_prev = std::move(image);
        image = ctrler()->get_image();
        return true;
    };

    if (action.cost_changes != 0) {
        update_image_if_empty();
        update_cost(image);
        int pre_cost = m_cost;

        while (!need_exit()) {
            update_cost(image, image_prev);
            if (action.cost_changes != 0) {
                if ((pre_cost + action.cost_changes < 0) ? (m_cost <= pre_cost + action.cost_changes)
                                                         : (m_cost >= pre_cost + action.cost_changes)) {
                    break;
                }
            }
            if (!check_in_battle(image)) {
                return false;
            }
            if (!do_strategy_and_update_image()) {
                return false;
            }
        }
    }

    if (m_kills < action.kills) {
        update_image_if_empty();
        while (!need_exit() && m_kills < action.kills) {
            update_kills(image, image_prev);
            if (m_kills >= action.kills) {
                break;
            }
            if (!check_in_battle(image)) {
                return false;
            }
            if (!do_strategy_and_update_image()) {
                return false;
            }
        }
    }

    if (action.costs) {
        update_image_if_empty();
        update_cost(image); // 保证 m_cost 是最新的
        while (!need_exit()) {
            update_cost(image, image_prev);
            if (m_cost >= action.costs) {
                break;
            }
            if (!check_in_battle(image)) {
                return false;
            }
            if (!do_strategy_and_update_image()) {
                return false;
            }
        }
    }

    // 计算有几个干员在cd
    if (action.cooling >= 0) {
        update_image_if_empty();
        while (!need_exit()) {
            if (!update_deployment(false, image)) {
                return false;
            }
            size_t cooling_count =
                std::ranges::count_if(m_cur_deployment_opers, [](const auto& oper) -> bool { return oper.cooling; });
            if (cooling_count == static_cast<size_t>(action.cooling)) {
                break;
            }
            if (!do_strategy_and_update_image()) {
                return false;
            }
        }
    }

    // 等待全局计时器
    if (action.elapsed_time > 0) {
        if (m_stopwatch_enabled) {
            update_image_if_empty();
            while (!need_exit()) {
                if (elapsed_time() >= action.elapsed_time) {
                    break;
                }
                if (!check_in_battle(image)) {
                    return false;
                }
                if (!do_strategy_and_update_image()) {
                    return false;
                }
            }
        }
        else {
            Log.warn(__FUNCTION__, "| Timer not enabled. Reset required before use.");
        }
    }

    // 部署干员还要额外等待费用够或 CD 转好
    if (action.type == ActionType::Deploy) {
        const auto& action_oper = get_name_from_group(action.role, action.name);
        update_image_if_empty();
        while (!need_exit()) {
            if (!update_deployment(false, image)) {
                return false;
            }
            if (auto iter = std::ranges::find_if(
                    m_cur_deployment_opers,
                    [&](const auto& oper) {
                        return (action_oper.role == battle::Role::Unknown || oper.role == action_oper.role) &&
                               oper.name == action_oper.name;
                    });
                iter != m_cur_deployment_opers.end() && iter->available) {
                break;
            }
            if (!do_strategy_and_update_image()) {
                return false;
            }
        }
    }

    return true;
}

bool asst::BattleProcessTask::enter_bullet_time(
    battle::Role role,
    const std::string& name,
    const std::optional<Point>& location)
{
    LogTraceFunction;

    bool ret = location.has_value() ? click_oper_on_battlefield(*location) : click_oper_on_battlefield(role, name);
    if (!ret) {
        ret = click_oper_on_deployment(role, name);
    };

    return ret;
}

void asst::BattleProcessTask::sleep_and_do_strategy(unsigned millisecond)
{
    LogTraceScope(__FUNCTION__ + std::string(" ms: ") + std::to_string(millisecond));

    using namespace std::chrono_literals;
    const auto start = std::chrono::steady_clock::now();
    const auto delay = millisecond * 1ms;

    cv::Mat image = ctrler()->get_image();
    while (!need_exit() && check_in_battle(image) && std::chrono::steady_clock::now() - start < delay) {
        do_strategic_action(image);
        std::this_thread::yield();

        image = ctrler()->get_image();
    }
}
