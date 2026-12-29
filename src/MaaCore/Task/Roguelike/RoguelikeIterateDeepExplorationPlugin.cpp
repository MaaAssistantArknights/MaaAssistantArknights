#include "RoguelikeIterateDeepExplorationPlugin.h"

#include <unordered_set>

#include "Config/Roguelike/RoguelikeDeepExplorationConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"

bool asst::RoguelikeIterateDeepExplorationPlugin::load_params(const json::value& params)
{
    m_auto_iterate = params.get("deep_exploration_auto_iterate", false);
    return m_config->get_mode() == RoguelikeMode::Exploration;
}

bool asst::RoguelikeIterateDeepExplorationPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", "") != "ProcessTask") {
        return false;
    }

    const auto task = details.get("details", "task", "");
    return task == "Roguelike@StartExplore" || task == m_config->get_theme() + "@Roguelike@StartExplore";
}

bool asst::RoguelikeIterateDeepExplorationPlugin::_run()
{
    LogTraceFunction;

    m_config->status().deep_exploration_task.reset();
    if (!select_task() && !need_exit()) {
        // SubTaskStart 回调不会传递插件的返回值，选关失败时须阻止外层点击开始探索
        LogError << __FUNCTION__ << "failed to select deep exploration task" << m_config->get_theme();
        if (auto* process = dynamic_cast<ProcessTask*>(m_task_ptr)) {
            process->set_failed();
        }
    }
    return true;
}

bool asst::RoguelikeIterateDeepExplorationPlugin::select_task()
{
    const auto& theme = m_config->get_theme();
    const auto& tasks = RoguelikeDeepExploration.get_tasks(theme);
    const auto entry = theme + "@Roguelike@DeepExploration";
    ProcessTask enter(*this, { entry, entry + "NotUnlockedComplain" });
    if (tasks.empty() || !enter.run() || enter.get_last_task_name() != entry) {
        return false;
    }

    std::unordered_set<std::string> claimed;
    std::string previous;
    while (!need_exit()) {
        auto page = recognize_page(previous);
        if (!page || claimed.contains(page->name)) {
            return false;
        }
        LogInfo << __FUNCTION__ << "deep exploration task" << theme << page->name;
        if (page->claimed_image.empty()) {
            const auto& task = tasks.at(page->name);
            // 首次楼层识别失败时也要使用本次调查的策略，不能沿用上一项。
            const auto stages = theme + "@Roguelike@Stages";
            const auto strategy = stages + "_" + (task.strategy.empty() ? "default" : task.strategy);
            if (!Task.get(strategy)) {
                LogError << __FUNCTION__ << "missing deep exploration strategy" << strategy;
                return false;
            }
            Task.set_task_base(stages, strategy);
            m_config->status().deep_exploration_task = task;
            return true;
        }

        // 只统计不同条目，最后一项已领奖时不用再点右箭头
        claimed.insert(page->name);
        if (claimed.size() == tasks.size()) {
            callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("DeepExplorationCompleted"));
            m_task_ptr->set_enable(false);
            return true;
        }
        previous = std::move(page->name);
        // 只在已核对标题的这一帧上执行翻页任务，避免重试时点到下一项
        ProcessTask next(*this, { entry + "RewardMiss" });
        next.set_reusable_image(page->claimed_image).set_check_click_result(true).set_retry_times(0);
        if (!next.run()) {
            return false;
        }
    }
    return false;
}

std::optional<asst::RoguelikeIterateDeepExplorationPlugin::Page>
    asst::RoguelikeIterateDeepExplorationPlugin::recognize_page(const std::string& previous) const
{
    const auto& theme = m_config->get_theme();
    const auto& tasks = RoguelikeDeepExploration.get_tasks(theme);
    const auto title = Task.get<OcrTaskInfo>(theme + "@Roguelike@DeepExplorationName");
    if (!title) {
        return std::nullopt;
    }

    // 翻页动画中可能仍读到上一项，只重新截图，不重复点击
    constexpr int MaxAttempts = 5;
    std::string unclaimed;
    for (int i = 0; i < MaxAttempts && !need_exit(); ++i) {
        if (i > 0 && !sleep(500)) {
            break;
        }
        const auto image = ctrler()->get_image();
        OCRer analyzer(image);
        analyzer.set_task_info(title);
        const auto results = analyzer.analyze();
        if (!results || results->size() != 1) {
            continue;
        }
        const auto& name = results->front().text;
        if (name == previous || !tasks.contains(name)) {
            continue;
        }

        Page page { name };
        if (m_auto_iterate) {
            // 标题和领奖状态必须来自同一帧
            Matcher reward(image);
            reward.set_task_info(theme + "@Roguelike@DeepExplorationRewardMiss");
            if (reward.analyze()) {
                page.claimed_image = image;
            }
            // 标题可能比领奖标记先出现，同一条目再确认一次才开局
            else if (unclaimed != name) {
                unclaimed = name;
                continue;
            }
        }
        return page;
    }

    LogWarn << __FUNCTION__ << "no new deep exploration title found" << theme << previous;
    return std::nullopt;
}
