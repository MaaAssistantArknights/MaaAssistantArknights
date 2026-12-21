#include "StageNavigationTask.h"

#include <algorithm>
#include <boost/regex.hpp>
#include <cctype>
#include <optional>

#include "Config/TaskData.h"
#include "Task/ProcessTask.h"
#include "Task/StageNavigationHelper.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

namespace
{
enum class ChapterDifficultyMode
{
    Unsupported,
    PreStageNormalHard,
    PostStageNormalHard,
};

std::optional<int> parse_chapter_number(const std::string& chapter)
{
    try {
        return std::stoi(chapter);
    }
    catch (...) {
        return std::nullopt;
    }
}

ChapterDifficultyMode get_chapter_difficulty_mode(int chapter_num)
{
    if (chapter_num >= 10 && chapter_num <= 14) {
        return ChapterDifficultyMode::PreStageNormalHard;
    }
    if (chapter_num >= 15) {
        return ChapterDifficultyMode::PostStageNormalHard;
    }
    return ChapterDifficultyMode::Unsupported;
}
}

bool asst::StageNavigationTask::set_stage_name(const std::string& stage_name)
{
    LogTraceFunction;

    // 校验通过后再一次性写入成员变量，避免无效参数破坏已入队任务的原导航状态

    // 已有关卡优先使用 tasks.json 中的逻辑（全大写兜底）
    std::string direct_task = stage_name;
    if (!Task.get(direct_task)) {
        std::string upper_name = stage_name;
        std::ranges::transform(upper_name, upper_name.begin(), [](const char ch) -> char {
            return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
        });
        if (upper_name != direct_task && Task.get(upper_name)) {
            direct_task = std::move(upper_name);
        }
        else {
            direct_task.clear();
        }
    }
    if (!direct_task.empty()) {
        clear();
        m_is_directly = true;
        m_directly_task = direct_task;
        m_stage_code = std::move(direct_task);
        LogInfo << __FUNCTION__ << "| directly task:" << m_directly_task;
        return true;
    }

    // SideStory 第一期普通关通用导航：入口固定为 <XX>-OpenOpt，进图后复用通用扫图找关
    static const boost::regex sidestory_regex(R"(^([A-Za-z]{2})-(\d{1,2})$)");
    boost::smatch sidestory_sm;
    if (boost::regex_match(stage_name, sidestory_sm, sidestory_regex)) {
        std::string upper_prefix = sidestory_sm[1].str();
        std::ranges::transform(upper_prefix, upper_prefix.begin(), [](const char ch) -> char {
            return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
        });
        const std::string open_task = upper_prefix + "-OpenOpt";
        if (Task.get(open_task)) {
            clear();
            m_chapter_task = open_task;
            m_stage_code = upper_prefix + "-" + sidestory_sm[2].str();
            LogInfo << __FUNCTION__ << "| sidestory task:" << m_chapter_task << "stage code:" << m_stage_code;
            return true;
        }
        LogError << __FUNCTION__ << "| sidestory open task not exists:" << open_task;
        return false;
    }

    static const boost::regex stage_regex(R"(^([A-Za-z]{0,3})(\d{1,2})-(\d{1,2})(?:-?(\w+))*$)");
    boost::smatch stage_sm;
    if (!boost::regex_match(stage_name, stage_sm, stage_regex)) {
        Log.error("The stage name is not in invalid, or is not main line stage", stage_name);
        return false;
    }

    // 10-1 -> [1] "", [2] "10", [3] "1", [4] ""
    // JT8-2 -> [1] "JT", [2] "8", [3] "2", [4] ""
    // H10-1-Hard -> [1] "H", [2] "10", [3] "1", [4] "Hard"
    const std::string& stage_prefix = stage_sm[1].str();
    const std::string& chapter = stage_sm[2].str();
    const std::string& stage_index = stage_sm[3].str();
    const std::string& difficulty = stage_sm[4].str();

    static const std::string episode_task_prefix = "Episode";
    std::string next_chapter_task = episode_task_prefix + chapter;
    Log.info("chapter task", next_chapter_task);
    if (!Task.get(next_chapter_task)) {
        Log.error("chapter task not exists", next_chapter_task);
        return false;
    }

    std::vector<std::string> next_difficulty_tasks;
    bool next_switch_difficulty_after_stage_selection = false;
    if (!difficulty.empty()) {
        std::string upper_difficulty = difficulty;
        upper_difficulty[0] = static_cast<char>(::toupper(static_cast<unsigned char>(upper_difficulty[0])));
        for (size_t i = 1; i < upper_difficulty.size(); ++i) {
            upper_difficulty[i] = static_cast<char>(::tolower(static_cast<unsigned char>(upper_difficulty[i])));
        }

        const auto chapter_num = parse_chapter_number(chapter);
        if (!chapter_num.has_value()) {
            Log.error("chapter is invalid", chapter);
            return false;
        }

        const auto mode = get_chapter_difficulty_mode(*chapter_num);
        next_switch_difficulty_after_stage_selection = mode == ChapterDifficultyMode::PostStageNormalHard;
        if (mode == ChapterDifficultyMode::PreStageNormalHard) {
            if (upper_difficulty != "Hard" && upper_difficulty != "Normal") {
                Log.error("only Normal/Hard is supported for chapter 10-14", upper_difficulty);
                return false;
            }
            static const std::string difficulty_task_prefix = "ChapterDifficulty";
            next_difficulty_tasks = { difficulty_task_prefix + upper_difficulty };
        }
        else if (mode == ChapterDifficultyMode::PostStageNormalHard) {
            if (upper_difficulty == "Hard") {
                next_difficulty_tasks = { "ChangeToRaidDifficulty", "RaidConfirm" };
            }
            else if (upper_difficulty == "Normal") {
                next_difficulty_tasks = { "ChangeToNormalDifficulty", "NormalConfirm" };
            }
            else {
                Log.error("only Normal/Hard is supported for chapter 15+", upper_difficulty);
                return false;
            }
        }
        else {
            Log.error("difficulty suffix is not supported in this chapter", chapter, upper_difficulty);
            return false;
        }

        for (const auto& difficulty_task : next_difficulty_tasks) {
            Log.info("difficulty task", difficulty_task);
            if (!Task.get(difficulty_task)) {
                Log.error("difficulty task not exists", difficulty_task);
                return false;
            }
        }
    }

    std::string upper_prefix = stage_prefix;
    std::ranges::transform(upper_prefix, upper_prefix.begin(), [](const char ch) -> char {
        return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
    });
    clear();
    m_chapter_task = std::move(next_chapter_task);
    m_difficulty_tasks = std::move(next_difficulty_tasks);
    m_switch_difficulty_after_stage_selection = next_switch_difficulty_after_stage_selection;
    m_stage_code = upper_prefix + chapter + "-" + stage_index;
    Log.info("stage code", m_stage_code);

    return true;
}

bool asst::StageNavigationTask::_run()
{
    LogTraceFunction;

    // 上一次作战与目标关一致时直接点击进入（资源关等复刷收益明显）；
    // 内部标识与显示代号不一致的关卡（剿灭 "Annihilation"、SSReopen 的 "-OpenOpt" 后缀等）
    // fullMatch 永不命中，自然回退直接导航
    if (try_last_battle()) {
        return true;
    }

    if (m_is_directly) {
        ProcessTask task(*this, { m_directly_task });
        task.set_retry_times(RetryTimesDefault);
        bool ret = task.run();
        if (!ret && task.get_last_task_name().empty() && m_directly_task.ends_with(AnnihilationSuffix)) {
            // 待办清单里找不到剿灭入口，视为本周已完成而跳过；但也可能是识别失败，需让用户知道跳过了
            LogInfo << __FUNCTION__ << "| annihilation entry not found, skip fight";
            callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("AnnihilationEntryNotFound"));
            m_fight_task_ptr->set_enable(false);
            return true;
        }
        else if (ret && task.get_last_task_name().ends_with("Annihilation@UnableToAgent2")) {
            return false;
        }
        else {
            return ret;
        }
    }

    return chapter_wayfinding() && swipe_and_find_stage() && switch_difficulty_after_stage_selection();
}

bool asst::StageNavigationTask::try_last_battle()
{
    LogTraceFunction;

    if (m_last_battle_checked) {
        return false;
    }
    m_last_battle_checked = true;

    if (m_stage_code.empty()) {
        return false;
    }

    // 关卡代号不含难度且快路径不执行难度切换，指定了难度的导航必须走完整流程
    if (!m_difficulty_tasks.empty()) {
        return false;
    }

    auto last_battle_task = Task.get<OcrTaskInfo>("LastBattleStageName");
    if (!last_battle_task) {
        LogError << __FUNCTION__ << "| task not found: LastBattleStageName";
        return false;
    }
    last_battle_task->text = { m_stage_code };
    LogInfo << __FUNCTION__ << "| try last battle shortcut for" << m_stage_code;
    // 快路径需要快速失败以回退到完整导航，不用默认重试次数
    return ProcessTask(*this, { "LastBattleStageName" }).set_retry_times(3).run();
}

void asst::StageNavigationTask::clear() noexcept
{
    m_is_directly = false;
    m_directly_task.clear();
    m_chapter_task.clear();
    m_difficulty_tasks.clear();
    m_stage_code.clear();
    m_switch_difficulty_after_stage_selection = false;
    m_last_battle_checked = false;
}

bool asst::StageNavigationTask::chapter_wayfinding()
{
    LogTraceFunction;

    if (!ProcessTask(*this, { m_chapter_task }).set_retry_times(RetryTimesDefault).run()) {
        return false;
    }

    if (!m_difficulty_tasks.empty() && !m_switch_difficulty_after_stage_selection) {
        return ProcessTask(*this, m_difficulty_tasks).set_retry_times(RetryTimesDefault).run();
    }

    return true;
}

bool asst::StageNavigationTask::swipe_and_find_stage()
{
    LogTraceFunction;

    std::string replace_m_stage_code = m_stage_code;
    utils::string_replace_all_in_place(replace_m_stage_code, { { "-", "" } });

    // 优先检查是否存在对应活动关卡名的模板资源，如果存在则走模板匹配
    std::string templ_path = StageNavigationHelper::get_stage_template_path(m_stage_code);
    if (!templ_path.empty()) {
        LogInfo << __FUNCTION__ << "| stage template found, using template matching for" << m_stage_code
                << "templ:" << templ_path;
        auto click_by_templ = Task.get<MatchTaskInfo>(m_stage_code + "@ClickStageByTemplate");
        auto clicked_correct = Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStage");
        if (!click_by_templ || !clicked_correct) {
            LogError << __FUNCTION__ << "| stage template navigation task not found for" << m_stage_code;
            return false;
        }
        click_by_templ->templ_names = { templ_path + ".png" };
        clicked_correct->text = { m_stage_code, replace_m_stage_code };
        return ProcessTask(*this, { m_stage_code + "@StageNavigationByTemplateMatchBegin" })
            .set_retry_times(RetryTimesDefault)
            .run();
    }

    // 无模板，使用 OCR 匹配
    auto click_stage_name = Task.get<OcrTaskInfo>(m_stage_code + "@ClickStageName");
    auto clicked_correct = Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStage");
    if (!click_stage_name || !clicked_correct) {
        LogError << __FUNCTION__ << "| stage ocr navigation task not found for" << m_stage_code;
        return false;
    }
    click_stage_name->text = { m_stage_code };
    clicked_correct->text = { m_stage_code, replace_m_stage_code };

    return ProcessTask(*this, { m_stage_code + "@ClickStageName", m_stage_code + "@StageNavigationBegin" })
        .set_retry_times(RetryTimesDefault)
        .run();
}

bool asst::StageNavigationTask::switch_difficulty_after_stage_selection()
{
    LogTraceFunction;

    if (m_difficulty_tasks.empty() || !m_switch_difficulty_after_stage_selection) {
        return true;
    }

    return ProcessTask(*this, m_difficulty_tasks).set_retry_times(RetryTimesDefault).run();
}
