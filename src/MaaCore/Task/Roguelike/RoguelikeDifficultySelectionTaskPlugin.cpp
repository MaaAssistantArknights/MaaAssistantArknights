#include "RoguelikeDifficultySelectionTaskPlugin.h"

#include "Config/GeneralConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"

namespace
{
// 黑流选难度时，正中一格和下一格的数字是 roi 里唯一又鲜艳又高的一块：花纹暗，箭头、灰色数字和中文说明不鲜艳，
// DIFFICULTY 标签和角上的菱形矮。按色度和高度留下数字，绿、红、紫三种字用同一条规则。
constexpr int BlackFlowDigitMinChroma = 50; // max(B, G, R) - min(B, G, R)
constexpr int BlackFlowDigitMinHeight = 60;

cv::Mat make_blackflow_digit_mask(const cv::Mat& roi)
{
    std::vector<cv::Mat> channels;
    cv::split(roi, channels);
    cv::Mat high, low;
    cv::max(channels[0], channels[1], high);
    cv::max(high, channels[2], high);
    cv::min(channels[0], channels[1], low);
    cv::min(low, channels[2], low);
    const cv::Mat vivid = (high - low) > BlackFlowDigitMinChroma;

    cv::Mat labels, stats, centroids;
    const int count = cv::connectedComponentsWithStats(vivid, labels, stats, centroids, 4);
    cv::Mat digits = cv::Mat::zeros(vivid.size(), CV_8UC1);
    for (int i = 1; i < count; ++i) {
        if (stats.at<int>(i, cv::CC_STAT_HEIGHT) >= BlackFlowDigitMinHeight) {
            digits.setTo(255, labels == i);
        }
    }
    return digits;
}

// 返回识别文本和数字在原图中的外接框，当前格和下一格分别解析文本；掩码里没有数字（如 0 难只有文字）或识别不出时返回空。
std::optional<asst::TextRect> read_blackflow_difficulty(const cv::Mat& image, const std::string& task_name)
{
    const auto task = asst::Task.get<asst::OcrTaskInfo>(task_name);

    const auto roi = asst::make_roi(image, task->roi);
    const auto digits = make_blackflow_digit_mask(roi);
    if (cv::countNonZero(digits) == 0) {
        return std::nullopt;
    }

    asst::OCRer analyzer(image);
    analyzer.set_task_info(task);
    analyzer.set_required({});
    analyzer.set_without_det(true);
    const auto result = analyzer.analyze_masked(digits, task->roi);
    if (!result) {
        return std::nullopt;
    }

    auto rect = asst::make_rect<asst::Rect>(cv::boundingRect(digits));
    rect.x += task->roi.x;
    rect.y += task->roi.y;
    return asst::TextRect { rect, result->front().score, result->front().text };
}
}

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
    select_difficulty(difficulty);

    m_has_changed = true;
    return true;
}

int asst::RoguelikeDifficultySelectionTaskPlugin::detect_current_difficulty() const
{
    LogTraceFunction;

    const cv::Mat image = ctrler()->get_image();
    if (m_config->get_theme() == RoguelikeTheme::BlackFlow) {
        const auto current = read_blackflow_difficulty(image, "Roguelike@ChooseDifficulty_AnalyzeCurrentDifficulty");
        int difficulty;
        if (!current || !utils::chars_to_number(current->text, difficulty)) {
            difficulty = -1;
        }
        LogInfo << __FUNCTION__ << "| BlackFlow current difficulty:" << difficulty
                << "text:" << (current ? current->text : std::string());
        return difficulty;
    }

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
                Log.error("Failed to find Roguelike@StartExplore button. Cannot proceed with difficulty selection.");
                return false;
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
        ProcessTask(*this, { "SwipeToTheDown" }).run();
        ProcessTask(*this, { "SwipeToTheDown" }).run();
        m_current_difficulty = detect_current_difficulty();
    }
    else if (difficulty == 0) {
        ProcessTask(*this, { "SwipeToTheUp" }).run();
        ProcessTask(*this, { "SwipeToTheUp" }).run();
        m_current_difficulty = detect_current_difficulty();
    }
    else {
        m_current_difficulty = detect_current_difficulty();
        Log.info("Target difficulty:", difficulty);
        Log.info("Current difficulty:", m_current_difficulty);
        if (m_current_difficulty != difficulty) {
            if (m_current_difficulty < difficulty) {
                ProcessTask(*this, { "SwipeToTheDown" }).run();
                ProcessTask(*this, { "SwipeToTheDown" }).run();
            }
            if (theme == RoguelikeTheme::BlackFlow) {
                walk_down_blackflow(difficulty);
            }
            else {
                std::vector<std::string> difficulty_list;
                for (int i = 20; i >= difficulty; --i) { // 难度识别内容为 20 ~ difficulty
                    difficulty_list.push_back(std::to_string(i));
                }
                Task.get<OcrTaskInfo>(theme + "@Roguelike@ChooseDifficulty_Specified")->text = difficulty_list;
                ProcessTask(*this, { theme + "@Roguelike@ChooseDifficulty_Specified", "Stop" }).run();
            }
            m_current_difficulty = detect_current_difficulty();
        }
    }

    Log.info("Target difficulty:", difficulty);
    Log.info("Current difficulty:", m_current_difficulty);

    ProcessTask(*this, { theme + "@Roguelike@ChooseDifficultyConfirm" }).run();

    return true;
}

void asst::RoguelikeDifficultySelectionTaskPlugin::walk_down_blackflow(const int difficulty)
{
    LogTraceFunction;

    // 逐格点下一格，直到下一格低于目标难度或没有数字；难度最多 20 档。点后的等待与原先 ProcessTask 的节奏相同
    const std::string task_name = "BlackFlow@Roguelike@ChooseDifficulty_Specified";
    const int post_delay = Task.get(task_name)->post_delay;
    for (int step = 0; step < 20 && !need_exit(); ++step) {
        const auto below = read_blackflow_difficulty(ctrler()->get_image(), task_name);
        int next_difficulty = 0;
        const bool valid = below && utils::chars_to_number<int, true>(below->text, next_difficulty) &&
                           below->text.front() != '0' && next_difficulty >= 1 && next_difficulty <= 20;
        if (!valid || next_difficulty < difficulty) {
            LogInfo << __FUNCTION__ << "| stop, next difficulty:" << (valid ? next_difficulty : -1);
            return;
        }
        if (need_exit()) {
            return;
        }
        LogInfo << __FUNCTION__ << "| click difficulty" << next_difficulty;
        ctrler()->click(below->rect);
        sleep(post_delay);
        sleep(Config.get_options().task_delay);
    }
}
