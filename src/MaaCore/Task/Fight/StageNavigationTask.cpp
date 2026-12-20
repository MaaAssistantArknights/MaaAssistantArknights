#include "StageNavigationTask.h"

#include <algorithm>
#include <boost/regex.hpp>
#include <cctype>
#include <optional>
#include <queue>
#include <ranges>
#include <unordered_set>

#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/StageDropsConfig.h"
#include "Config/TaskData.h"
#include "Task/ProcessTask.h"
#include "Task/StageNavigationHelper.h"
#include "Utils/Logger.hpp"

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

std::string to_upper(std::string value)
{
    std::ranges::transform(value, value.begin(), [](const char ch) -> char {
        return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
    });
    return value;
}

struct StageCodeParts
{
    std::string prefix;
    std::string series;
    long long number = 0;
};

std::optional<StageCodeParts> parse_stage_code(const std::string& stage_code)
{
    static const boost::regex code_regex(R"(^(.+)-([A-Za-z]*)(\d+)([A-Za-z]?)$)");
    boost::smatch match;
    if (!boost::regex_match(stage_code, match, code_regex)) {
        return std::nullopt;
    }

    StageCodeParts parts;
    parts.prefix = match[1].str();
    parts.series = to_upper(parts.prefix) + "-" + to_upper(match[2].str());
    try {
        parts.number = std::stoll(match[3].str());
    }
    catch (...) {
        return std::nullopt;
    }
    return parts;
}

bool is_stage_available(const std::string& stage_code)
{
    // 参考 stages.json 校验目标关卡是否存在；stages.json 未收录但仓库提供关卡模板的活动关（如 TD）同样视为有效
    return asst::StageDrops.get_all_stage_code().contains(stage_code) ||
           !asst::StageNavigationHelper::get_stage_template_path(stage_code).empty();
}

bool is_stage_code_like(const std::string& name)
{
    static const boost::regex stage_code_regex(R"(^[A-Za-z0-9]+(?:-[A-Za-z0-9]+)*$)");
    return boost::regex_match(name, stage_code_regex);
}

std::optional<std::string> find_stage_code_in_text(const std::string& text)
{
    static const boost::regex token_regex(R"([A-Za-z0-9]+(?:-[A-Za-z0-9]+)*)");
    boost::sregex_iterator it(text.begin(), text.end(), token_regex);
    const boost::sregex_iterator end;
    for (; it != end; ++it) {
        const std::string token = it->str();
        const auto parts = parse_stage_code(token);
        if (!parts) {
            continue;
        }
        const bool has_letter =
            std::ranges::any_of(parts->prefix, [](const unsigned char ch) { return std::isalpha(ch) != 0; });
        if (has_letter) {
            return token;
        }
    }
    return std::nullopt;
}

bool contains_stage_code_ci(const std::string& text, const std::string& stage_code)
{
    const std::string upper_text = to_upper(text);
    const std::string upper_code = to_upper(stage_code);
    size_t pos = 0;
    while ((pos = upper_text.find(upper_code, pos)) != std::string::npos) {
        const bool left_ok = pos == 0 || !std::isalnum(static_cast<unsigned char>(upper_text[pos - 1]));
        const size_t end = pos + upper_code.size();
        const bool right_ok = end >= upper_text.size() || !std::isalnum(static_cast<unsigned char>(upper_text[end]));
        if (left_ok && right_ok) {
            return true;
        }
        pos = end;
    }
    return false;
}

std::string replace_ci(std::string text, const std::string& from, const std::string& to)
{
    const std::string upper_from = to_upper(from);
    const std::string upper_text = to_upper(text);
    size_t pos = 0;
    while ((pos = upper_text.find(upper_from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

std::vector<std::string> build_patched_stage_texts(
    const std::vector<std::string>& old_texts,
    const std::string& reference_code,
    const std::string& target_code)
{
    const std::string upper_reference = to_upper(reference_code);
    std::string zero_reference = upper_reference;
    std::ranges::replace(zero_reference, 'O', '0');
    std::string zero_target = target_code;
    std::ranges::replace(zero_target, 'O', '0');

    std::vector<std::string> result;
    for (const std::string& old_text : old_texts) {
        std::string patched = old_text;
        if (to_upper(patched).find(upper_reference) != std::string::npos) {
            patched = replace_ci(patched, upper_reference, target_code);
        }
        else if (zero_reference != upper_reference && to_upper(patched).find(zero_reference) != std::string::npos) {
            patched = replace_ci(patched, zero_reference, zero_target);
        }
        else {
            continue;
        }
        if (std::ranges::find(result, patched) == result.end()) {
            result.push_back(std::move(patched));
        }
    }
    if (result.empty()) {
        result.push_back(target_code);
    }
    return result;
}

enum class StageFinderKind
{
    Ocr,
    Template,
};

struct StageFinderResult
{
    StageFinderKind kind = StageFinderKind::Ocr;
    std::string task_name;
};

bool should_visit_for_finder(const std::string& name)
{
    if (name.empty() || name.front() == '#') {
        return false;
    }
    return name.find('@') != std::string::npos || is_stage_code_like(name);
}

std::optional<StageFinderResult> find_stage_finder(const std::string& reference_task)
{
    std::queue<std::string> pending;
    std::unordered_set<std::string> visited;
    pending.push(reference_task);
    visited.insert(reference_task);

    while (!pending.empty()) {
        const std::string name = std::move(pending.front());
        pending.pop();

        auto task = asst::Task.get(name);
        if (!task) {
            continue;
        }

        bool is_other_stage_finder = false;
        if (task->algorithm == asst::AlgorithmType::OcrDetect) {
            if (auto ocr = std::dynamic_pointer_cast<asst::OcrTaskInfo>(task)) {
                for (const std::string& text : ocr->text) {
                    if (contains_stage_code_ci(text, reference_task)) {
                        return StageFinderResult { StageFinderKind::Ocr, name };
                    }
                    if (!is_other_stage_finder && find_stage_code_in_text(text)) {
                        is_other_stage_finder = true;
                    }
                }
            }
        }
        else if (task->algorithm == asst::AlgorithmType::MatchTemplate) {
            if (auto match = std::dynamic_pointer_cast<asst::MatchTaskInfo>(task)) {
                for (const std::string& templ : match->templ_names) {
                    if (contains_stage_code_ci(templ, reference_task)) {
                        return StageFinderResult { StageFinderKind::Template, name };
                    }
                    if (!is_other_stage_finder && find_stage_code_in_text(templ)) {
                        is_other_stage_finder = true;
                    }
                }
            }
        }

        // 已到达其他关卡的选关任务，其 next 是选关后的后续处理，不再继续向下寻找
        if (is_other_stage_finder) {
            continue;
        }

        auto enqueue = [&](const std::vector<std::string>& task_list) {
            for (const std::string& next : task_list) {
                if (!should_visit_for_finder(next)) {
                    continue;
                }
                if (visited.insert(next).second) {
                    pending.push(next);
                }
            }
        };
        enqueue(task->sub);
        enqueue(task->next);
        enqueue(task->exceeded_next);
    }
    return std::nullopt;
}
}

bool asst::StageNavigationTask::init_fallback_navigation(const std::string& stage_name)
{
    LogTraceFunction;

    const std::string target_code = to_upper(stage_name);
    const auto target_parts = parse_stage_code(target_code);
    if (!target_parts) {
        return false;
    }

    // 参考 stages.json 校验目标关卡是否存在
    if (!is_stage_available(target_code)) {
        LogWarn << __FUNCTION__ << "| stage not found in stage data" << stage_name;
        return false;
    }

    struct Candidate
    {
        std::string name;
        long long distance = 0;
    };

    std::vector<Candidate> candidates;
    for (const std::string& name : Task.get_all_task_names()) {
        if (!is_stage_code_like(name) || to_upper(name) == target_code) {
            continue;
        }
        const auto parts = parse_stage_code(to_upper(name));
        if (!parts || parts->series != target_parts->series) {
            continue;
        }
        long long distance = parts->number - target_parts->number;
        if (distance < 0) {
            distance = -distance;
        }
        candidates.push_back(Candidate { name, distance });
    }
    std::ranges::sort(candidates, [](const Candidate& lhs, const Candidate& rhs) {
        if (lhs.distance != rhs.distance) {
            return lhs.distance < rhs.distance;
        }
        return lhs.name < rhs.name;
    });

    // 目标关卡存在模板资源时，无论参考关卡用模板还是 OCR 找关，都优先走通用导航 + 目标模板匹配
    const bool target_has_template = !StageNavigationHelper::get_stage_template_path(target_code).empty();

    for (const Candidate& candidate : candidates) {
        auto finder = find_stage_finder(candidate.name);
        if (!finder) {
            continue;
        }

        m_is_fallback = true;
        m_stage_code = target_code;
        m_fallback_reference_task = candidate.name;
        if (finder->kind == StageFinderKind::Ocr && !target_has_template) {
            m_fallback_use_generic_navigation = false;
            m_fallback_finder_task = finder->task_name;
        }
        else {
            m_fallback_use_generic_navigation = true;
            m_fallback_wayfinding_tasks.clear();
            if (auto reference_task = Task.get(candidate.name)) {
                for (const std::string& sub : reference_task->sub) {
                    if (sub == finder->task_name || sub.empty() || sub.front() == '#') {
                        continue;
                    }
                    m_fallback_wayfinding_tasks.push_back(sub);
                }
            }
        }
        LogInfo << __FUNCTION__ << "| using fallback navigation for" << target_code << "with reference"
                << candidate.name << "finder" << finder->task_name << "generic" << m_fallback_use_generic_navigation;
        return true;
    }

    LogWarn << __FUNCTION__ << "| no supported stage found for prefix" << target_parts->prefix << "stage" << stage_name;
    return false;
}

bool asst::StageNavigationTask::set_stage_name(const std::string& stage_name)
{
    LogTraceFunction;

    clear();

    // 已有关卡优先使用 tasks.json 中的逻辑
    auto direct_task = Task.get(stage_name);
    std::string direct_task_name = stage_name;
    if (!direct_task) {
        const std::string upper_name = to_upper(stage_name);
        if (upper_name != stage_name) {
            direct_task = Task.get(upper_name);
            if (direct_task) {
                direct_task_name = upper_name;
            }
        }
    }
    if (direct_task) {
        m_is_directly = true;
        m_directly_task = direct_task_name;
        m_stage_code = direct_task_name;
        Log.info("directly task", m_directly_task);
        return true;
    }
    m_is_directly = false;

    static const boost::regex stage_regex(R"(^([A-Za-z]{0,3})(\d{1,2})-(\d{1,2})(?:-?(\w+))*$)");
    boost::smatch stage_sm;
    if (!boost::regex_match(stage_name, stage_sm, stage_regex)) {
        if (init_fallback_navigation(stage_name)) {
            return true;
        }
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
    m_chapter_task = episode_task_prefix + chapter;
    Log.info("chapter task", m_chapter_task);
    if (!Task.get(m_chapter_task)) {
        if (init_fallback_navigation(stage_name)) {
            return true;
        }
        Log.error("chapter task not exists", m_chapter_task);
        return false;
    }

    if (!difficulty.empty()) {
        std::string upper_difficulty = difficulty;
        upper_difficulty[0] = static_cast<char>(::toupper(upper_difficulty[0]));
        for (size_t i = 1; i < upper_difficulty.size(); ++i) {
            upper_difficulty[i] = static_cast<char>(::tolower(upper_difficulty[i]));
        }

        const auto chapter_num = parse_chapter_number(chapter);
        if (!chapter_num.has_value()) {
            Log.error("chapter is invalid", chapter);
            return false;
        }

        const auto mode = get_chapter_difficulty_mode(*chapter_num);
        m_switch_difficulty_after_stage_selection = mode == ChapterDifficultyMode::PostStageNormalHard;
        if (mode == ChapterDifficultyMode::PreStageNormalHard) {
            if (upper_difficulty != "Hard" && upper_difficulty != "Normal") {
                Log.error("only Normal/Hard is supported for chapter 10-14", upper_difficulty);
                return false;
            }
            static const std::string difficulty_task_prefix = "ChapterDifficulty";
            m_difficulty_tasks = { difficulty_task_prefix + upper_difficulty };
        }
        else if (mode == ChapterDifficultyMode::PostStageNormalHard) {
            if (upper_difficulty == "Hard") {
                m_difficulty_tasks = { "ChangeToRaidDifficulty", "RaidConfirm" };
            }
            else if (upper_difficulty == "Normal") {
                m_difficulty_tasks = { "ChangeToNormalDifficulty", "NormalConfirm" };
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

        for (const auto& difficulty_task : m_difficulty_tasks) {
            Log.info("difficulty task", difficulty_task);
            if (!Task.get(difficulty_task)) {
                Log.error("difficulty task not exists", difficulty_task);
                return false;
            }
        }
    }

    std::string upper_prefix = stage_prefix;
    std::ranges::transform(upper_prefix, upper_prefix.begin(), [](const char ch) -> char {
        return static_cast<char>(::toupper(ch));
    });
    m_stage_code = upper_prefix + chapter + "-" + stage_index;
    Log.info("stage code", m_stage_code);

    // 参考 stages.json 校验目标关卡是否存在，不存在的关卡（如剧情关）按不支持处理
    if (!is_stage_available(m_stage_code)) {
        LogWarn << __FUNCTION__ << "| stage not found in stage data" << stage_name;
        return false;
    }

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

    if (m_is_fallback) {
        if (m_fallback_use_generic_navigation) {
            if (!m_fallback_wayfinding_tasks.empty()) {
                const bool wayfinding_ok =
                    ProcessTask(*this, m_fallback_wayfinding_tasks).set_retry_times(RetryTimesDefault).run();
                if (!wayfinding_ok) {
                    return false;
                }
            }
            // 与正常流程一致：目标关卡存在模板资源时优先模板匹配，否则退回 OCR 找关
            return swipe_and_find_stage();
        }

        const Rect full_screen_roi { 0, 0, WindowWidthDefault, WindowHeightDefault };
        auto finder = Task.get<OcrTaskInfo>(m_fallback_finder_task);
        if (!finder) {
            LogError << __FUNCTION__ << "| fallback finder task not found" << m_fallback_finder_task;
            return false;
        }
        const std::vector<std::string> old_text = finder->text;
        const Rect old_roi = finder->roi;
        finder->text = build_patched_stage_texts(old_text, m_fallback_reference_task, m_stage_code);
        // 参考关卡的 ROI 只覆盖该关节点，目标关节点可能位于屏幕其他位置，临时扩大到全屏
        finder->roi = full_screen_roi;
        const bool ret = ProcessTask(*this, { m_fallback_reference_task }).set_retry_times(RetryTimesDefault).run();
        finder->roi = old_roi;
        finder->text = old_text;
        return ret;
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

    Task.get<OcrTaskInfo>("LastBattleStageName")->text = { m_stage_code };
    Log.info("Try last battle shortcut for", m_stage_code);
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
    m_is_fallback = false;
    m_fallback_use_generic_navigation = false;
    m_fallback_reference_task.clear();
    m_fallback_finder_task.clear();
    m_fallback_wayfinding_tasks.clear();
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

    // 优先检查是否存在对应活动关卡名的模板资源，如果存在则走模板匹配
    std::string templ_path = StageNavigationHelper::get_stage_template_path(m_stage_code);
    if (!templ_path.empty()) {
        Log.info("Stage template found, using template matching for", m_stage_code, ", templ:", templ_path);
        Task.get<MatchTaskInfo>(m_stage_code + "@ClickStageByTemplate")->templ_names = { templ_path + ".png" };
        Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStageByTemplateOrSwipe")->text = { m_stage_code };
        return ProcessTask(*this, { m_stage_code + "@StageNavigationByTemplateMatchBegin" })
            .set_retry_times(RetryTimesDefault)
            .run();
    }

    // 无模板，使用 OCR 匹配
    Task.get<OcrTaskInfo>(m_stage_code + "@ClickStageName")->text = { m_stage_code };
    std::string replace_m_stage_code = m_stage_code;
    utils::string_replace_all_in_place(replace_m_stage_code, { { "-", "" } });
    Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStage")->text = { m_stage_code, replace_m_stage_code };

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
