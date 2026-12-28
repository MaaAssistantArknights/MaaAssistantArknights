#include "RoguelikeIterateMonthlySquadPlugin.h"

#include "Config/Roguelike/RoguelikeMonthlySquadConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"

bool asst::RoguelikeIterateMonthlySquadPlugin::load_params([[maybe_unused]] const json::value& params)
{
    m_checkComms = params.find<bool>("monthly_squad_check_comms").value_or(false);

    m_iterateMS = params.find<bool>("monthly_squad_auto_iterate").value_or(false);
    return m_config->get_mode() == RoguelikeMode::Squad;
}

bool asst::RoguelikeIterateMonthlySquadPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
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
    if (task_view == "Roguelike@StartExplore") {
        return true;
    }
    else {
        return false;
    }
}

bool asst::RoguelikeIterateMonthlySquadPlugin::_run()
{
    LogTraceFunction;

    const std::string& theme = m_config->get_theme();
    const int monthly_squad_count = monthlySquadCount[theme];
    if (monthly_squad_count > 0) {
        ProcessTask(*this, { theme + "@Roguelike@MonthlySquad" }).run();
    }

    auto index = recognize_monthly_squad_index();
    if (!m_iterateMS) {
        start_with_monthly_squad_task(RoguelikeMonthlySquad.get_task(theme, index));
        if (is_monthly_squad_reward_completed()) {
            LogInfo << __FUNCTION__ << "current monthly squad reward completed, finishing Roguelike task";
            m_task_ptr->set_enable(false);
        }
        return true;
    }

    for (int i = 0; i < monthly_squad_count; i++) {
        if (m_checkComms) {
            // 奖励标记在小队页上，进通讯页之前先认
            const bool reward_completed = is_monthly_squad_reward_completed();
            ProcessTask(*this, { theme + "@Roguelike@MonthlySquadComms" }).run();
            if (!try_task("@Roguelike@MonthlySquadCommsCompleted")) {
                // 通讯未完成：奖励已领就不带任务；抵达第三层的任务也不带，过了第三层接着打，在同一局解锁后面的通讯
                auto task = RoguelikeMonthlySquad.get_task(theme, index);
                if (reward_completed || (task && task->type == MonthlySquadTaskType::ReachThirdFloor)) {
                    task.reset();
                }
                start_with_monthly_squad_task(std::move(task));
                try_task("@Roguelike@MonthlySquadCommsBackTwice");
                return true;
            }
        }
        if (!switch_to_next_monthly_squad(index)) {
            start_with_monthly_squad_task(RoguelikeMonthlySquad.get_task(theme, index));
            return true;
        }
    }

    callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("MonthlySquadCompleted"));
    m_task_ptr->set_enable(false);
    return true;
}

bool asst::RoguelikeIterateMonthlySquadPlugin::switch_to_next_monthly_squad(std::optional<int>& index)
{
    // 点右箭头后 0.1 秒内切到下一项，原序号随即消失；读到原序号再等 1.5 秒确认，防止游戏卡顿时多切一项
    constexpr unsigned SwitchRecheckDelay = 1500;
    constexpr int SwitchRetryLimit = 3;

    const auto previous_index = index;
    const std::string switch_task = m_config->get_theme() + "@Roguelike@MonthlySquadRewardCompleted";
    for (int retry = 0;; ++retry) {
        // 奖励已领才点右箭头
        if (!ProcessTask(*this, { switch_task }).run()) {
            return false;
        }
        index = recognize_monthly_squad_index();
        if (!previous_index.has_value() || index != previous_index) {
            return true;
        }
        // 箭头多点一下会跳过一项，确认上一下没生效才再点
        sleep(SwitchRecheckDelay);
        index = recognize_monthly_squad_index();
        if (index != previous_index || retry >= SwitchRetryLimit) {
            return true;
        }
        LogWarn << __FUNCTION__ << "monthly squad index unchanged after switching, click again:" << *previous_index;
    }
}

void asst::RoguelikeIterateMonthlySquadPlugin::start_with_monthly_squad_task(std::optional<MonthlySquadTask> task)
{
    m_config->set_monthly_squad_task(std::move(task));

    const std::string strategy_task = m_config->get_theme() + "@Roguelike@StrategyChange";
    const std::string strategy_base =
        strategy_task + (m_config->monthly_squad_reach_third_floor() ? "_ReachThirdFloor" : "_mode6");
    if (Task.get(strategy_base) == nullptr) {
        LogError << __FUNCTION__ << "monthly squad strategy does not exist:" << strategy_base;
        return;
    }

    Task.set_task_base(strategy_task, strategy_base);
}

bool asst::RoguelikeIterateMonthlySquadPlugin::is_monthly_squad_reward_completed() const
{
    Matcher analyzer(ctrler()->get_image());
    analyzer.set_task_info(m_config->get_theme() + "@Roguelike@MonthlySquadRewardCompleted");
    return analyzer.analyze().has_value();
}

std::optional<int> asst::RoguelikeIterateMonthlySquadPlugin::recognize_monthly_squad_index() const
{
    // 傀影、水月的任务不按序号区分，小队页上不读序号
    if (!RoguelikeMonthlySquad.tasks_by_index(m_config->get_theme())) {
        return std::nullopt;
    }

    const std::string task_name = m_config->get_theme() + "@Roguelike@MonthlySquadIndex";
    const auto task_info = Task.get<OcrTaskInfo>(task_name);
    if (task_info == nullptr) {
        return std::nullopt;
    }

    OCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info(task_info);
    const auto results = analyzer.analyze();
    if (!results || results->size() != 1) {
        LogWarn << __FUNCTION__ << "failed to recognize monthly squad index";
        return std::nullopt;
    }

    int index = 0;
    const std::string& text = results->front().text;
    if (!utils::chars_to_number(text, index) || index < 1 || index > monthlySquadCount.at(m_config->get_theme())) {
        LogWarn << __FUNCTION__ << "invalid monthly squad index:" << text;
        return std::nullopt;
    }
    LogInfo << __FUNCTION__ << "monthly squad index:" << index;
    return index;
}

bool asst::RoguelikeIterateMonthlySquadPlugin::try_task(const char* task) const
{
    return ProcessTask(*this, { m_config->get_theme() + task }).set_times_limit("Roguelike@StartExplore", 0).run();
}
