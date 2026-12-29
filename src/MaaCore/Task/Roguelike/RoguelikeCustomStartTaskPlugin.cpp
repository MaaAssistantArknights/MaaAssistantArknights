#include "RoguelikeCustomStartTaskPlugin.h"

#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Miscellaneous/PipelineAnalyzer.h"
#include "Vision/OCRer.h"

bool asst::RoguelikeCustomStartTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    if (!RoguelikeConfig::is_valid_theme(m_config->get_theme())) {
        Log.error("Roguelike name doesn't exist!");
        return false;
    }

    const std::string roguelike_name = m_config->get_theme() + "@";
    const std::string& task = details.get("details", "task", "");
    std::string_view task_view = task;
    if (task_view.starts_with(roguelike_name)) {
        task_view.remove_prefix(roguelike_name.length());
    }
    static const std::array<std::tuple<AsstMsg, std::string_view, RoguelikeCustomType>, 5> TaskMap = {
        std::make_tuple(AsstMsg::SubTaskCompleted, "Roguelike@Squad-EnterPoint", RoguelikeCustomType::Squad),
        std::make_tuple(AsstMsg::SubTaskStart, "Roguelike@LastReward-EnterPoint", RoguelikeCustomType::Reward),
        std::make_tuple(AsstMsg::SubTaskCompleted, "Roguelike@RolesDefault", RoguelikeCustomType::Roles),
        std::make_tuple(AsstMsg::SubTaskStart, "Roguelike@RecruitMain", RoguelikeCustomType::CoreChar),
        // 仅开局专用的 RecruitOther 入口；不带 StartExplore 前缀的 Roguelike@RecruitOther 是局内招募，不 hijack
        std::make_tuple(AsstMsg::SubTaskStart, "StartExplore@Roguelike@RecruitOther", RoguelikeCustomType::CoreChar),
    };

    m_waiting_to_run = RoguelikeCustomType::None;
    for (const auto& [t_msg, t_task, t] : TaskMap) {
        if (t_msg == msg && task_view.ends_with(t_task)) {
            m_waiting_to_run = t;
            break;
        }
    }

    if (m_waiting_to_run == RoguelikeCustomType::None) {
        return false;
    }
    if (m_waiting_to_run == RoguelikeCustomType::Reward) {
        // 黑流的支援页按策略顺序选，由黑流生命周期插件处理
        return m_config->get_theme() != RoguelikeTheme::BlackFlow;
    }
    if (m_waiting_to_run == RoguelikeCustomType::Squad) {
        if (m_config->get_run_for_collectible()) { // 烧水分队
        }
        else {                                     // 开局分队
        }
        return true;
    }
    if (m_config->get_mode() == RoguelikeMode::BlackFlowStartRun && !m_config->get_run_for_collectible() &&
        !m_config->get_blackflow_start_utopia()) {
        // 目标局在选择支援页由黑流生命周期插件判断后就结束，不选职业组和开局干员；
        // 凹第一层实托邦时目标局要开局进第一层，照常选。
        return false;
    }
    if (m_waiting_to_run == RoguelikeCustomType::CoreChar) {
        // 点刺投资直接放弃招募，无需按指定干员选择招募券。
        if (m_config->get_theme() == RoguelikeTheme::Sarkaz && m_config->get_mode() == RoguelikeMode::Investment &&
            m_config->get_squad() == "点刺成锭分队") {
            return false;
        }

        // hijack 在招募入口 SubTaskStart 触发，先于招募插件消耗顺位，当前顺位即本次招募的顺位
        return m_config->get_current_start_oper() != nullptr;
    }

    // Roles
    return !m_config->get_start_roles().empty();
}

bool asst::RoguelikeCustomStartTaskPlugin::load_params(const json::value& params)
{
    const auto mode = m_config->get_mode();
    if (mode == RoguelikeMode::Squad) {
        m_squad = "指挥分队";
        m_config->set_start_roles({});
        m_config->set_start_opers({});
        m_config->set_use_nonfriend_support(false);
    }
    else {
        m_squad = params.get("squad", "");
        m_config->set_start_roles(params.get("roles", ""));
        m_config->set_start_opers(RoguelikeConfig::parse_start_opers(params));
        m_config->set_use_nonfriend_support(params.get("use_nonfriend_support", false));
        if (mode == RoguelikeMode::Collectible || mode == RoguelikeMode::BlackFlowStartRun) {
            m_collectible_mode_squad = params.get("collectible_mode_squad", m_squad);
        }
    }

    if (auto select_list = params.find<json::object>("collectible_mode_start_list"); select_list) {
        RoguelikeStartSelect list;
        list.hot_water = select_list->get("hot_water", false);
        list.shield = select_list->get("shield", false);
        list.ingot = select_list->get("ingot", false);
        list.hope = select_list->get("hope", false);
        list.random = select_list->get("random", false);
        if (m_config->get_theme() == RoguelikeTheme::Mizuki) {
            list.key = select_list->get("key", false);
            list.dice = select_list->get("dice", false);
        }
        else if (m_config->get_theme() == RoguelikeTheme::Sarkaz) {
            list.ideas = select_list->get("ideas", false);
        }
        else if (m_config->get_theme() == RoguelikeTheme::JieGarden) {
            list.ticket = select_list->get("ticket", false);
        }
        m_start_select = list;
    }

    return true;
}

bool asst::RoguelikeCustomStartTaskPlugin::_run()
{
    const std::unordered_map<RoguelikeCustomType, std::function<bool(void)>> TypeActuator = {
        { RoguelikeCustomType::Squad, std::bind(&RoguelikeCustomStartTaskPlugin::hijack_squad, this) },
        { RoguelikeCustomType::Reward, std::bind(&RoguelikeCustomStartTaskPlugin::hijack_reward, this) },
        { RoguelikeCustomType::Roles, std::bind(&RoguelikeCustomStartTaskPlugin::hijack_roles, this) },
        { RoguelikeCustomType::CoreChar, std::bind(&RoguelikeCustomStartTaskPlugin::hijack_core_char, this) },
    };

    auto it = TypeActuator.find(m_waiting_to_run);
    if (it == TypeActuator.cend()) {
        return false;
    }

    return it->second();
}

static std::optional<asst::TextRect> find_single_squad(asst::OCRer& analyzer, asst::OCRer::RawCache& cache)
{
    // 复用本帧的识别结果，去掉目标分队过滤，保留各服替换后的实际分队名。
    analyzer.set_required({});
    auto results = analyzer.analyze(&cache);
    const auto name_task = asst::Task.get("Roguelike@Squad-Random");
    if (!results || !name_task) {
        return std::nullopt;
    }

    // 单卡的名称居中，说明文字在下方。名称行有其他文字（包括残缺的卡名）时仍按列表处理。
    const auto& name_row = name_task->roi;
    std::erase_if(*results, [&](const auto& item) {
        const int y = item.rect.y + item.rect.height / 2;
        return y < name_row.y || y >= name_row.y + name_row.height;
    });
    if (results->size() != 1) {
        return std::nullopt;
    }
    const auto& candidate = results->front();
    constexpr int CenterTolerance = 20;
    const int center = candidate.rect.x + candidate.rect.width / 2;
    if (std::abs(center - asst::WindowWidthDefault / 2) > CenterTolerance || candidate.text == "分队" ||
        !candidate.text.ends_with("分队")) {
        return std::nullopt;
    }
    return candidate;
}

bool asst::RoguelikeCustomStartTaskPlugin::hijack_squad()
{
    std::string squad = !m_config->get_run_for_collectible() ? m_squad : m_collectible_mode_squad;
    if (squad.empty()) { // 简单处理，认为指挥分队无需滑屏，没有就随机
        return ProcessTask(
                   *this,
                   { m_config->get_theme() + "@Roguelike@SquadDefault",
                     m_config->get_theme() + "@Roguelike@Squad-Random" })
            .run();
    }

    std::string previous_single_squad;
    constexpr size_t SwipeTimes = 7;
    for (size_t i = 0; i != SwipeTimes; ++i) {
        if (need_exit()) {
            return false;
        }
        auto image = ctrler()->get_image();
        OCRer analyzer(image);
        analyzer.set_task_info("RoguelikeCustom-HijackSquad");
        analyzer.set_required({ squad });

        // 傀影深入调查的 ｢逢生｣、｢经营｣ 固定分队。只比较首次滑动前后，避免在列表末尾误选。
        const bool check_fixed_squad = i < 2 && m_config->get_theme() == RoguelikeTheme::Phantom &&
                                       m_config->get_mode() == RoguelikeMode::Exploration;
        OCRer::RawCache cache;
        if (auto target = analyzer.analyze(check_fixed_squad ? &cache : nullptr)) {
            ctrler()->click(target->front().rect);
            m_config->set_squad(std::move(squad));
            return true;
        }

        if (check_fixed_squad) {
            auto single = find_single_squad(analyzer, cache);
            if (single && single->text == previous_single_squad) {
                LogInfo << "Using fixed squad for deep exploration:" << single->text;
                ctrler()->click(single->rect);
                m_config->set_squad(std::move(single->text));
                return true;
            }
            previous_single_squad = single ? single->text : std::string();
        }
        ProcessTask(*this, { "Roguelike@SquadSlowlySwipeToTheRight" }).run();
        sleep(Task.get("RoguelikeCustom-HijackSquad")->post_delay);
    }
    ProcessTask(*this, { "SwipeToTheLeft" }).run();
    return false;
}

bool asst::RoguelikeCustomStartTaskPlugin::hijack_reward()
{
    const auto& list = get_select_list();
    if (list.empty()) {
        // 执行默认选择顺序
        ProcessTask(*this, { m_config->get_theme() + "@Roguelike@LastReward-Strategy" }).run();
        return true;
    }

    // 处理选择顺序
    PipelineAnalyzer analyzer(ctrler()->get_image());
    analyzer.set_tasks(list);
    if (auto ret = analyzer.analyze(); !ret) {
        // 未获取到期望物品，设置烧水flag，重开
        m_config->set_run_for_collectible(true);
        m_control_ptr->exit_then_stop(true);
    }
    else if (m_config->get_start_with_elite_two() || m_config->get_first_floor_foldartal()) {
        // 之后还要凹开局精二或第一层密文板，不停止任务，继续探索
        ctrler()->click(ret->rect);
        sleep(Config.get_options().task_delay);
    }
    else {
        m_control_ptr->exit_then_stop(false);
        m_task_ptr->set_enable(false);
    }

    return true;
}

bool asst::RoguelikeCustomStartTaskPlugin::hijack_roles()
{
    constexpr size_t SwipeTimes = 7;
    const std::string& required_role = m_config->get_start_roles();

    for (size_t i = 0; i != SwipeTimes; ++i) {
        if (need_exit()) {
            return false;
        }

        auto image = ctrler()->get_image();
        OCRer analyzer(image);
        analyzer.set_task_info("RoguelikeCustom-HijackRoles");
        analyzer.set_required({ required_role });

        if (analyzer.analyze()) {
            const auto& rect = analyzer.get_result().front().rect;
            ctrler()->click(rect);
            return true;
        }

        ProcessTask(*this, { "Roguelike@SquadSlowlySwipeToTheRight" }).run();
        sleep(Task.get("RoguelikeCustom-HijackRoles")->post_delay);
    }

    ProcessTask(*this, { "SwipeToTheLeft" }).run();
    return false;
}

bool asst::RoguelikeCustomStartTaskPlugin::hijack_core_char()
{
    static const std::unordered_map<battle::Role, std::string> RoleOcrNameMap = {
        { battle::Role::Caster, "术师" }, { battle::Role::Medic, "医疗" },   { battle::Role::Pioneer, "先锋" },
        { battle::Role::Sniper, "狙击" }, { battle::Role::Special, "特种" }, { battle::Role::Support, "辅助" },
        { battle::Role::Tank, "重装" },   { battle::Role::Warrior, "近卫" }
    };
    // 开局免费招募的干员职业必定互异，每次招募前按当前顺位干员的职业重新选 tab；
    // 顺位已耗尽或局内招募时不会进入本函数（verify 的启用条件已排除）
    const RoguelikeStartOper* start_oper = m_config->get_current_start_oper();
    const std::string& char_name = start_oper->name;
    const auto& role = BattleData.get_first_role(char_name);
    auto role_iter = RoleOcrNameMap.find(role);
    if (role_iter == RoleOcrNameMap.cend()) {
        Log.error("Unknown role", char_name, static_cast<int>(role));
        return false;
    }
    // select role
    const std::string& role_ocr_name = role_iter->second;
    Log.info("role", role_ocr_name);
    auto image = ctrler()->get_image();
    OCRer analyzer(image);
    analyzer.set_task_info("RoguelikeCustom-HijackCoChar");
    analyzer.set_required({ role_ocr_name });
    if (!analyzer.analyze()) {
        return false;
    }
    for (int retry = 0; retry < 3; ++retry) {
        const auto& role_rect = analyzer.get_result().front().rect;
        ctrler()->click(role_rect);
        sleep(Task.get("RoguelikeCustom-HijackCoChar")->pre_delay);

        ProcessTask check(
            *this,
            { m_config->get_theme() + "@Roguelike@ChooseOperFlag",
              m_config->get_theme() + "@Roguelike@RecruitCloseGuide" });
        check.set_times_limit("Roguelike@ChooseOperFlag", 0);
        check.set_retry_times(0);
        if (check.run()) {
            return true; // 进入选择干员界面
        }
    }
    return false; // 进入选择干员界面失败
}

std::vector<std::string> asst::RoguelikeCustomStartTaskPlugin::get_select_list() const
{
    if (m_config->get_mode() != RoguelikeMode::Collectible ||
        m_config->get_run_for_collectible() /* 正在烧水，使用默认策略 */ ||
        m_config->get_only_start_with_elite_two() /* 只凹精二没有奖励，但第一次开时可能有之前的奖励 */) {
        return {};
    }

    std::vector<std::string> list;
    if (m_start_select.hot_water) {
        list.emplace_back(m_config->get_theme() + "@Roguelike@LastReward"); // 热水壶
    }
    if (m_start_select.shield) {
        list.emplace_back(m_config->get_theme() + "@Roguelike@LastReward2"); // 盾；傀影没盾，是生命
    }
    if (m_start_select.ingot) {
        list.emplace_back(m_config->get_theme() + "@Roguelike@LastReward3"); // 源石锭
    }
    if (m_start_select.hope) {
        list.emplace_back(m_config->get_theme() + "@Roguelike@LastReward4"); // 希望
    }

    if (m_start_select.random) {
        list.emplace_back(m_config->get_theme() + "@Roguelike@LastRewardRand"); // 随机奖励
    }
    if (m_config->get_theme() == RoguelikeTheme::Mizuki) {
        if (m_start_select.key) {
            list.emplace_back("Mizuki@Roguelike@LastReward5"); // 钥匙
        }
        if (m_start_select.dice) {
            list.emplace_back("Mizuki@Roguelike@LastReward6"); // 骰子
        }
    }
    else if (m_config->get_theme() == RoguelikeTheme::Sarkaz && m_start_select.ideas) {
        list.emplace_back("Sarkaz@Roguelike@LastReward5"); // 构想
    }
    else if (m_config->get_theme() == RoguelikeTheme::JieGarden && m_start_select.ticket) {
        list.emplace_back("JieGarden@Roguelike@LastReward5"); // 票券
    }

    return list;
}
