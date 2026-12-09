#include "RoguelikeDifficultySelectionTaskPlugin.h"

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"

bool asst::RoguelikeDifficultySelectionTaskPlugin::load_params([[maybe_unused]] const json::value& params)
{
    const RoguelikeMode mode = m_config->get_mode();

    // 深入调查和月度小队模式不需要选择难度
    if (mode == RoguelikeMode::Exploration || mode == RoguelikeMode::Squad) {
        return false;
    }

    // 为刷开局模式设置专用难度
    if (mode == RoguelikeMode::Collectible || mode == RoguelikeMode::BlackFlowStartRun) {
        if (m_config->get_difficulty() == -1) {
            m_collectible_difficulty = -1; // 当前难度只能用当前难度烧水
        }
        else {
            const std::string& theme = m_config->get_theme();
            const std::string& squad = params.get("squad", "");
            const std::string& collectible_mode_squad = params.get("collectible_mode_squad", squad);
            if (theme == RoguelikeTheme::JieGarden && collectible_mode_squad == "指挥分队" &&
                // 界园指挥分队可用 3 难快速烧水
                m_config->get_difficulty() >= 3) {
                m_collectible_difficulty = 3;
            }
            else {
                m_collectible_difficulty = 0;
            }
        }
    }

    /*auto opt = params.find<int>("difficulty");
    return opt && *opt != -1;*/
    return true;
}

bool asst::RoguelikeDifficultySelectionTaskPlugin::verify(AsstMsg msg, const json::value& details) const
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
    if (task_view.ends_with("Roguelike@GamePass")) {
        m_has_changed = false;
    }
    if (task_view == "Roguelike@StartExplore") { // 烧水时候调来调去的干脆不走
        return m_config->get_mode() == RoguelikeMode::Collectible ||
               m_config->get_mode() == RoguelikeMode::BlackFlowStartRun || !m_has_changed;
    }
    else {
        return false;
    }
}

bool asst::RoguelikeDifficultySelectionTaskPlugin::_run()
{
    LogTraceFunction;

    if (m_config->get_run_for_collectible()) {
        Log.info(__FUNCTION__, "| Running for collectible");
    }

    const int difficulty = m_config->get_run_for_collectible() ? m_collectible_difficulty : m_config->get_difficulty();
    Log.info(__FUNCTION__, "| current_difficulty:", m_current_difficulty, "next difficulty:", difficulty);

    // 仅在插件记录的当前难度与目标难度不一致时重新选择难度
    if (!select_difficulty(difficulty)) {
        // 没能确认切到目标难度时停在难度面板，不点 ｢选择｣，避免以错误难度开局后任务仍报成功
        if (!need_exit()) {
            report_not_reached(difficulty);
        }
        m_task_ptr->set_enable(false);
        return true;
    }

    m_has_changed = true;
    return true;
}

int asst::RoguelikeDifficultySelectionTaskPlugin::detect_current_difficulty() const
{
    LogTraceFunction;

    const cv::Mat image = ctrler()->get_image();
    OCRer analyzer(image);
    analyzer.set_task_info("Roguelike@ChooseDifficulty_AnalyzeCurrentDifficulty");
    if (analyzer.analyze()) {
        const std::string text = analyzer.get_result().front().text;
        Log.info("Detected difficulty text:", text);
        int difficulty;
        if (!utils::chars_to_number(text, difficulty)) {
            Log.error("Failed to convert difficulty text to number. Text =", text);
            return -1;
        }
        return difficulty;
    }
    else {
        Log.error("OCR failed. Cannot detect difficulty.");
        return -1;
    }
}

void asst::RoguelikeDifficultySelectionTaskPlugin::swipe_to_top() const
{
    ProcessTask(*this, { "SwipeToTheDown" }).run();
    ProcessTask(*this, { "SwipeToTheDown" }).run();
}

bool asst::RoguelikeDifficultySelectionTaskPlugin::walk_down_to(const int difficulty) const
{
    LogTraceFunction;

    const std::string& theme = m_config->get_theme();

    // 难度列表从当前难度往下逐个点，点到目标难度后，下方一格应为 目标难度 - 1，读到它才算到位。
    // 读数碎裂或停在滚动动画的脏帧时两个任务都不命中，由 ProcessTask 重新截图重试，
    // 不能像原来那样直接 Stop，否则会停在目标难度之上
    std::vector<std::string> clickable;
    for (int i = 20; i >= difficulty; --i) {
        clickable.emplace_back(std::to_string(i));
    }
    Task.get<OcrTaskInfo>(theme + "@Roguelike@ChooseDifficulty_Specified")->text = std::move(clickable);
    Task.get<OcrTaskInfo>(theme + "@Roguelike@ChooseDifficulty_Reached")->text = { std::to_string(difficulty - 1) };

    return ProcessTask(
               *this,
               { theme + "@Roguelike@ChooseDifficulty_Specified", theme + "@Roguelike@ChooseDifficulty_Reached" })
        .run();
}

void asst::RoguelikeDifficultySelectionTaskPlugin::report_not_reached(const int difficulty)
{
    LogError << __FUNCTION__ << "failed to switch to the target difficulty, stop in place" << difficulty;

    auto info = basic_info_with_what("RoguelikeDifficultyNotReached");
    info["details"]["difficulty"] = difficulty;
    callback(AsstMsg::SubTaskExtraInfo, info);
}

bool asst::RoguelikeDifficultySelectionTaskPlugin::select_difficulty(const int difficulty)
{
    LogTraceFunction;

    const std::string& theme = m_config->get_theme();
    static std::unordered_set<std::string> initialized_themes;

    if (!initialized_themes.contains(theme)) {
        ProcessTask(*this, { theme + "@Roguelike@ChooseDifficultyEnter" }).run();

        // 第一次运行肉鸽或者重装游戏后没有难度按钮，先判断下有没有 Confirm，没有就点一下 StartExplore
        OCRer confirm_matcher(ctrler()->get_image());
        confirm_matcher.set_task_info(theme + "@Roguelike@ChooseDifficultyConfirm");
        if (!confirm_matcher.analyze()) {
            Log.warn("Failed to find difficulty selection UI. Try to click Roguelike@StartExplore.");
            Matcher start_explore_matcher(ctrler()->get_image());
            start_explore_matcher.set_task_info(theme + "@Roguelike@StartExplore");
            if (start_explore_matcher.analyze()) {
                ctrler()->click(start_explore_matcher.get_result().rect);
            }
            else {
                // 找不到难度界面时沿用原有处理：不选难度，交给后续 StartExplore 流程
                Log.error("Failed to find Roguelike@StartExplore button. Cannot proceed with difficulty selection.");
                return true;
            }
        }

        if (difficulty == m_current_difficulty) {
            Log.info("Current difficulty is already set to the target difficulty:", difficulty);
            ProcessTask(*this, { theme + "@Roguelike@ChooseDifficultyConfirm" }).run();
            initialized_themes.insert(theme);
            return true;
        }
        initialized_themes.insert(theme);
    }
    else {
        if (difficulty == m_current_difficulty) {
            Log.info("Current difficulty is already set to the target difficulty:", difficulty);
            return true;
        }
        ProcessTask(*this, { theme + "@Roguelike@ChooseDifficultyEnter" }).run();
    }

    if (difficulty == INT_MAX) {
        swipe_to_top();
        m_current_difficulty = detect_current_difficulty();
    }
    else if (difficulty == 0) {
        ProcessTask(*this, { "SwipeToTheUp" }).run();
        ProcessTask(*this, { "SwipeToTheUp" }).run();
        // 划到底就是 0 难度。部分主题的面板上当前难度读数不可靠（如黑流会读到 DIFFICULTY 标签），
        // 不用它覆盖已知结果，否则下一局会凭错误的记录跳过难度面板
        m_current_difficulty = 0;
    }
    else {
        const int detected = detect_current_difficulty();
        Log.info("Target difficulty:", difficulty);
        Log.info("Detected difficulty:", detected);

        // 读数不可靠，即使读数等于目标也走一遍逐级点击：已在目标难度时第一帧就会读到 目标难度 - 1
        if (detected < difficulty) {
            swipe_to_top();
        }
        bool reached = walk_down_to(difficulty);
        if (!reached && !need_exit()) {
            // 起点读错（实际低于目标）时往下点不到目标，从最高难度重新往下点一次
            LogWarn << __FUNCTION__ << "target difficulty not reached, retry from the highest one" << difficulty;
            swipe_to_top();
            reached = walk_down_to(difficulty);
        }
        // 中途停止时 ProcessTask 也返回 true，不能当作已到位
        if (!reached || need_exit()) {
            m_current_difficulty = -1;
            return false;
        }
        m_current_difficulty = difficulty;
    }

    Log.info("Target difficulty:", difficulty);
    Log.info("Current difficulty:", m_current_difficulty);

    ProcessTask(*this, { theme + "@Roguelike@ChooseDifficultyConfirm" }).run();

    return true;
}
