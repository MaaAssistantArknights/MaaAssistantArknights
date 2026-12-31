#include "RoguelikeStrategyChangeTaskPlugin.h"

#include <algorithm>
#include <iterator>

#include "Config/TaskData.h"
#include "Utils/Logger.hpp"

bool asst::RoguelikeStrategyChangeTaskPlugin::verify(AsstMsg msg, const json::value& details) const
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

    // NextLevel 的 OCR 文本就是当前区域名，text 列表按层数顺序排列，用于记录当前层数
    if (msg == AsstMsg::SubTaskCompleted && task_view == "Roguelike@NextLevel") {
        m_result = details.get("details", "result", json::object());
        m_pending_next_level = true;
        return true;
    }

    if (msg != AsstMsg::SubTaskStart || task_view != "Roguelike@StrategyChange") {
        return false;
    }
    m_result = details.get("details", "result", json::object());
    m_pending_next_level = false;
    return true;
}

bool asst::RoguelikeStrategyChangeTaskPlugin::_run()
{
    LogTraceFunction;

    const std::string theme = m_config->get_theme();
    if (m_pending_next_level) {
        m_pending_next_level = false;
        const std::string area_name = m_result.get("text", "");
        const auto task = Task.get<OcrTaskInfo>(theme + "@Roguelike@NextLevel");
        if (task != nullptr && !area_name.empty()) {
            const auto& floor_names = task->text;
            const auto matched = std::ranges::find(floor_names, area_name);
            if (matched != floor_names.end()) {
                const int floor = static_cast<int>(std::distance(floor_names.begin(), matched)) + 1;
                m_config->status().floor = floor;
                LogInfo << __FUNCTION__ << "current floor recognized" << floor << area_name;
            }
            else {
                LogWarn << __FUNCTION__ << "NextLevel area name not configured" << area_name;
            }
        }
        return true;
    }

    const std::string stages_task_name = theme + "@Roguelike@Stages";
    const std::string current_strategy = m_result.get("text", "");
    if (current_strategy.empty() || current_strategy.find("_SKIP_") != std::string::npos) {
        Log.info("Skip strategy change, current strategy is", current_strategy);
        return true;
    }
    const std::string strategy_task_name = stages_task_name + current_strategy;

    if (Task.get(strategy_task_name) == nullptr) [[unlikely]] {
        Log.error("Strategy task", strategy_task_name, "doesn't exist!");
        return false;
    }

    Task.set_task_base(stages_task_name, strategy_task_name);

    return true;
}
