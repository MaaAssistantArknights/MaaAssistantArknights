#include "StageNavigationTask.h"

#include <algorithm>
#include <boost/regex.hpp>
#include <cctype>
#include <optional>

#include "Config/TaskData.h"
#include "Task/Fight/SideStoryStageNavigator.h"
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

int get_resource_stage_max_level(std::string_view prefix)
{
    if (prefix == "CE" || prefix == "LS") {
        return 6;
    }
    if (prefix == "CA" || prefix == "AP" || prefix == "SK") {
        return 5;
    }
    return 0;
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

    // 资源关单屏导航：无编号（CE/LS/CA/AP/SK）自动从最高关往下寻找开放且可代理的关卡，
    // 带编号（CE-1..6、LS-1..6、CA-1..5、AP-1..5、SK-1..5）精确进入指定关卡
    static const boost::regex resource_stage_regex(R"(^(CE|LS|CA|AP|SK)(?:-(\d{1,2}))?$)", boost::regex::icase);
    boost::smatch resource_sm;
    if (boost::regex_match(stage_name, resource_sm, resource_stage_regex)) {
        std::string upper_prefix = resource_sm[1].str();
        std::ranges::transform(upper_prefix, upper_prefix.begin(), [](const char ch) -> char {
            return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
        });
        const int max_level = get_resource_stage_max_level(upper_prefix);
        const std::string entry_task = "Resource-" + upper_prefix;
        if (!Task.get(entry_task)) {
            LogError << __FUNCTION__ << "| resource entry task not exists:" << entry_task;
            return false;
        }
        if (!resource_sm[2].matched) {
            clear();
            m_is_resource_stage = true;
            m_resource_prefix = upper_prefix;
            m_resource_auto_max_level = max_level;
            m_chapter_task = entry_task;
            // 最高等级写入 m_stage_code，便于上次作战本就是最高关时直接命中 try_last_battle 快路径
            m_stage_code = upper_prefix + "-" + std::to_string(max_level);
            LogInfo << __FUNCTION__ << "| resource auto task:" << m_chapter_task << "max level:" << max_level;
            return true;
        }

        const std::string level_str = resource_sm[2].str();
        if (level_str.size() > 1 && level_str[0] == '0') {
            LogError << __FUNCTION__ << "| resource stage level has leading zero:" << stage_name;
            return false;
        }
        const auto level_opt = parse_chapter_number(level_str);
        if (!level_opt.has_value() || *level_opt < 1 || *level_opt > max_level) {
            LogError << __FUNCTION__ << "| resource stage level out of range:" << stage_name << "max:" << max_level;
            return false;
        }
        clear();
        m_is_resource_stage = true;
        m_resource_prefix = upper_prefix;
        m_resource_auto_max_level = 0;
        m_chapter_task = entry_task;
        m_stage_code = upper_prefix + "-" + std::to_string(*level_opt);
        LogInfo << __FUNCTION__ << "| resource stage task:" << m_chapter_task << "stage code:" << m_stage_code;
        return true;
    }

    // SideStory 第一期普通关通用导航：入口固定为 <XX>-OpenOpt（排除带 CustomStageNavFlag 的特例活动）
    static const boost::regex sidestory_regex(R"(^([A-Za-z]{2})-(\d{1,2})$)");
    boost::smatch sidestory_sm;
    if (boost::regex_match(stage_name, sidestory_sm, sidestory_regex)) {
        std::string upper_prefix = sidestory_sm[1].str();
        std::ranges::transform(upper_prefix, upper_prefix.begin(), [](const char ch) -> char {
            return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
        });
        const std::string index_str = sidestory_sm[2].str();
        if (index_str.size() > 1 && index_str[0] == '0') {
            LogError << __FUNCTION__ << "| sidestory stage index has leading zero:" << stage_name;
            return false;
        }
        const auto index_opt = parse_chapter_number(index_str);
        if (!index_opt.has_value() || *index_opt < 1) {
            LogError << __FUNCTION__ << "| sidestory stage index invalid:" << stage_name;
            return false;
        }
        const std::string open_task = upper_prefix + "-OpenOpt";
        if (!Task.has(upper_prefix + "-CustomStageNavFlag") && Task.get(open_task)) {
            clear();
            m_is_sidestory_stage = true;
            m_sidestory_prefix = upper_prefix;
            m_sidestory_stage_index = *index_opt;
            m_chapter_task = open_task;
            m_stage_code = upper_prefix + "-" + std::to_string(*index_opt);
            LogInfo << __FUNCTION__ << "| sidestory task:" << m_chapter_task << "stage code:" << m_stage_code;
            return true;
        }
        LogError << __FUNCTION__ << "| sidestory generic nav not available for:" << stage_name;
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
        if (m_is_resource_stage && m_resource_auto_max_level > 0) {
            // 点击终端上次作战后先等待资源关详情面板加载并确认关名，再校验代理权限；
            // 仅在明确进入最高关详情页且检测到代理小锁时收起面板向下降级，
            // 若点击被吞导致详情页未出现则回退完整导航
            const auto detail_res = verify_resource_stage_detail(m_stage_code, RetryTimesDefault);
            if (detail_res == ResourceSelectResult::Selected) {
                const auto agent_status = check_resource_stage_can_agent();
                if (agent_status == ResourceAgentStatus::CanAgent) {
                    return true;
                }
                if (agent_status == ResourceAgentStatus::UnableToAgent) {
                    LogInfo << __FUNCTION__
                            << "| highest resource stage from last battle cannot auto-deploy, falling back:"
                            << m_stage_code;
                    if (!close_resource_stage_detail()) {
                        return false;
                    }
                    return find_resource_stage(m_resource_auto_max_level - 1, false);
                }
                return false;
            }
            if (detail_res == ResourceSelectResult::NotUnlocked && !need_exit()) {
                LogWarn << __FUNCTION__
                        << "| last battle shortcut did not open detail page, fallback to full nav:" << m_stage_code;
                return chapter_wayfinding() && find_resource_stage(m_resource_auto_max_level, true);
            }
            if (detail_res == ResourceSelectResult::WrongDetail) {
                LogError << __FUNCTION__ << "| last battle shortcut opened unexpected detail for:" << m_stage_code;
            }
            return false;
        }
        return true;
    }

    if (need_exit()) {
        return false;
    }

    if (m_is_directly) {
        ProcessTask task(*this, { m_directly_task });
        task.set_retry_times(RetryTimesDefault);
        bool ret = task.run();
        if (need_exit()) {
            return false;
        }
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

    if (m_is_resource_stage) {
        return chapter_wayfinding() && find_resource_stage(m_resource_auto_max_level, m_resource_auto_max_level > 0);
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
    return ProcessTask(*this, { "LastBattleStageName" }).set_retry_times(3).run() && !need_exit();
}

void asst::StageNavigationTask::clear() noexcept
{
    m_is_directly = false;
    m_directly_task.clear();
    m_is_resource_stage = false;
    m_resource_prefix.clear();
    m_resource_auto_max_level = 0;
    m_is_sidestory_stage = false;
    m_sidestory_prefix.clear();
    m_sidestory_stage_index = 0;
    m_chapter_task.clear();
    m_difficulty_tasks.clear();
    m_stage_code.clear();
    m_switch_difficulty_after_stage_selection = false;
    m_last_battle_checked = false;
}

bool asst::StageNavigationTask::chapter_wayfinding()
{
    LogTraceFunction;

    auto chapter_task = ProcessTask(*this, { m_chapter_task });
    chapter_task.set_retry_times(RetryTimesDefault);
    if (!chapter_task.run() || need_exit()) {
        return false;
    }

    // 资源本未开放时，入口左滑达到 maxTimes 会以 Runout 返回 true；校验终态避免在入口页白跑选关 OCR
    if (m_is_resource_stage && chapter_task.get_last_task_name() != "Resource@Stage") {
        LogError << __FUNCTION__ << "| resource entry not opened (may be closed today):" << m_chapter_task
                 << "last task:" << chapter_task.get_last_task_name();
        return false;
    }

    if (!m_difficulty_tasks.empty() && !m_switch_difficulty_after_stage_selection) {
        return ProcessTask(*this, m_difficulty_tasks).set_retry_times(RetryTimesDefault).run() && !need_exit();
    }

    return true;
}

bool asst::StageNavigationTask::swipe_and_find_stage()
{
    LogTraceFunction;

    if (m_is_sidestory_stage) {
        SideStoryStageNavigator navigator(m_callback, m_inst, m_task_chain);
        navigator.set_task_id(m_task_id);
        return navigator.select(m_sidestory_prefix, m_sidestory_stage_index, true) ==
               SideStoryStageNavigator::SelectResult::Selected;
    }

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
                   .run() &&
               !need_exit();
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
               .run() &&
           !need_exit();
}

bool asst::StageNavigationTask::switch_difficulty_after_stage_selection()
{
    LogTraceFunction;

    if (m_difficulty_tasks.empty() || !m_switch_difficulty_after_stage_selection) {
        return true;
    }

    return ProcessTask(*this, m_difficulty_tasks).set_retry_times(RetryTimesDefault).run() && !need_exit();
}

bool asst::StageNavigationTask::close_resource_stage_detail()
{
    LogTraceFunction;

    if (need_exit()) {
        return false;
    }
    if (!Task.get("CloseResourceStageDetail")) {
        LogError << __FUNCTION__ << "| task not found: CloseResourceStageDetail";
        return false;
    }
    return ProcessTask(*this, { "CloseResourceStageDetail" }).run() && !need_exit();
}

bool asst::StageNavigationTask::wait_resource_stage_list_ready(int max_level)
{
    LogTraceFunction;

    const std::string ready_task_name = m_resource_prefix + "@ResourceStageListReady";
    auto ready_task = Task.get<OcrTaskInfo>(ready_task_name);
    if (!ready_task) {
        LogError << __FUNCTION__ << "| resource stage ready task not found:" << ready_task_name;
        return false;
    }

    std::vector<std::string> stage_texts;
    stage_texts.reserve(static_cast<size_t>(max_level));
    for (int level = 1; level <= max_level; ++level) {
        stage_texts.emplace_back(m_resource_prefix + "-" + std::to_string(level));
    }
    ready_task->text = std::move(stage_texts);

    // 开放的资源本第 1 关必在屏幕上可见，等待任意该系列关名出现再开始高到低短重试探测，
    // 避免过场动画未结束时误判最高关未解锁并静默降级
    return ProcessTask(*this, { ready_task_name }).set_retry_times(RetryTimesDefault).run() && !need_exit();
}

asst::StageNavigationTask::ResourceSelectResult
    asst::StageNavigationTask::verify_resource_stage_detail(const std::string& stage_code, int open_retry_times)
{
    LogTraceFunction;

    std::string replace_stage_code = stage_code;
    utils::string_replace_all_in_place(replace_stage_code, { { "-", "" } });

    const std::string opened_task_name = stage_code + "@ResourceStageDetailOpened";
    const std::string correct_task_name = stage_code + "@ClickedCorrectStage";
    auto correct_task = Task.get<OcrTaskInfo>(correct_task_name);
    if (!Task.get(opened_task_name) || !correct_task) {
        LogError << __FUNCTION__ << "| resource stage detail task not found for" << stage_code;
        return ResourceSelectResult::Failed;
    }
    correct_task->text = { stage_code, replace_stage_code };

    if (!ProcessTask(*this, { opened_task_name }).set_retry_times(open_retry_times).run()) {
        return need_exit() ? ResourceSelectResult::Failed : ResourceSelectResult::NotUnlocked;
    }
    if (need_exit()) {
        return ResourceSelectResult::Failed;
    }

    // 详情面板弹出并稳定后重试 2 次（最多 3 帧）校验右上角关名，避免窄 ROI 或单帧 OCR 漏字误判
    const bool matched = ProcessTask(*this, { correct_task_name }).set_retry_times(2).run();
    if (need_exit()) {
        return ResourceSelectResult::Failed;
    }
    return matched ? ResourceSelectResult::Selected : ResourceSelectResult::WrongDetail;
}

asst::StageNavigationTask::ResourceSelectResult
    asst::StageNavigationTask::select_resource_stage(const std::string& stage_code, int retry_times)
{
    LogTraceFunction;

    std::string replace_stage_code = stage_code;
    utils::string_replace_all_in_place(replace_stage_code, { { "-", "" } });

    const std::string click_task_name = stage_code + "@ClickResourceStageName";
    const std::string opened_task_name = stage_code + "@ResourceStageDetailOpened";
    const std::string correct_task_name = stage_code + "@ClickedCorrectStage";
    auto click_task = Task.get<OcrTaskInfo>(click_task_name);
    auto correct_task = Task.get<OcrTaskInfo>(correct_task_name);
    if (!click_task || !correct_task || !Task.get(opened_task_name)) {
        LogError << __FUNCTION__ << "| resource stage ocr task not found for" << stage_code;
        return ResourceSelectResult::Failed;
    }
    click_task->text = { stage_code };
    correct_task->text = { stage_code, replace_stage_code };

    auto nav_task = ProcessTask(*this, { click_task_name });
    nav_task.set_retry_times(retry_times);
    const bool ret = nav_task.run();
    if (need_exit()) {
        return ResourceSelectResult::Failed;
    }
    if (!ret || nav_task.get_last_task_name() != opened_task_name) {
        return ResourceSelectResult::NotUnlocked;
    }

    // 详情面板已由 ResourceStageDetailOpened 确认弹出并等待 300ms 稳定，重试 2 次（最多 3 帧）校验右上角关名
    const bool matched = ProcessTask(*this, { correct_task_name }).set_retry_times(2).run();
    if (need_exit()) {
        return ResourceSelectResult::Failed;
    }
    return matched ? ResourceSelectResult::Selected : ResourceSelectResult::WrongDetail;
}

asst::StageNavigationTask::ResourceAgentStatus asst::StageNavigationTask::check_resource_stage_can_agent()
{
    LogTraceFunction;

    if (!Task.get("ResourceStageUnableToAgent") || !Task.get("UsePrtsSuccessCheck")) {
        LogError << __FUNCTION__ << "| resource agent check task not found";
        return ResourceAgentStatus::Unknown;
    }

    // 仅使用五服通用的纯图标模板（UnableToAgent2 灰色小锁与 UsePrtsSuccess 已勾选图标），
    // 不引入 CN/txwy 仅含纯文字的 UsePrts.png，避免带锁按钮被文字模板高分截胡误判可代理；
    // 调用前详情面板已经稳定，重试 2 次（最多 3 帧）内既无锁也未勾选则对应 ｢未勾选但可用｣ 态，交由后续 Fight 流程勾选
    auto prts_check = ProcessTask(*this, { "ResourceStageUnableToAgent", "UsePrtsSuccessCheck" });
    prts_check.set_retry_times(2);
    const bool matched = prts_check.run();
    if (need_exit()) {
        return ResourceAgentStatus::Unknown;
    }
    if (matched && prts_check.get_last_task_name() == "ResourceStageUnableToAgent") {
        return ResourceAgentStatus::UnableToAgent;
    }
    return ResourceAgentStatus::CanAgent;
}

bool asst::StageNavigationTask::find_resource_stage(int start_level, bool wait_list_ready)
{
    LogTraceFunction;

    // 精确编号模式：直接单屏点选指定关卡，不自动降级；若偶发点错详情页允许收起后有限重试
    if (m_resource_auto_max_level <= 0) {
        constexpr int ExactWrongDetailMaxAttempts = 3;
        for (int attempt = 0; attempt < ExactWrongDetailMaxAttempts; ++attempt) {
            const auto res = select_resource_stage(m_stage_code, RetryTimesDefault);
            if (res == ResourceSelectResult::Selected) {
                return true;
            }
            if (res == ResourceSelectResult::WrongDetail && attempt + 1 < ExactWrongDetailMaxAttempts) {
                LogWarn << __FUNCTION__
                        << "| opened wrong resource stage detail, retrying exact stage:" << m_stage_code;
                if (!close_resource_stage_detail()) {
                    return false;
                }
                continue;
            }
            break;
        }
        if (need_exit()) {
            return false;
        }
        LogError << __FUNCTION__ << "| failed to select exact resource stage:" << m_stage_code;
        return false;
    }

    if (wait_list_ready && !wait_resource_stage_list_ready(start_level)) {
        if (need_exit()) {
            return false;
        }
        LogError << __FUNCTION__ << "| resource stage list not ready for" << m_resource_prefix;
        return false;
    }

    // 无编号自动最高可代理关模式：从 start_level 递减探测，跳过未解锁或带代理锁的关卡
    constexpr int AutoProbeRetryTimes = 3;
    for (int level = start_level; level >= 1; --level) {
        if (need_exit()) {
            return false;
        }
        const std::string candidate_code = m_resource_prefix + "-" + std::to_string(level);
        auto res = select_resource_stage(candidate_code, AutoProbeRetryTimes);
        if (res == ResourceSelectResult::WrongDetail) {
            LogWarn << __FUNCTION__ << "| opened wrong resource stage detail, retrying once for:" << candidate_code;
            if (!close_resource_stage_detail()) {
                return false;
            }
            res = select_resource_stage(candidate_code, AutoProbeRetryTimes);
        }
        if (res == ResourceSelectResult::Failed) {
            return false;
        }
        if (res == ResourceSelectResult::NotUnlocked) {
            LogInfo << __FUNCTION__ << "| resource stage not available, trying lower level:" << candidate_code;
            continue;
        }
        if (res == ResourceSelectResult::WrongDetail) {
            LogWarn << __FUNCTION__ << "| still wrong detail after retry, skipping:" << candidate_code;
            if (level > 1 && !close_resource_stage_detail()) {
                return false;
            }
            continue;
        }

        const auto agent_status = check_resource_stage_can_agent();
        if (agent_status == ResourceAgentStatus::CanAgent) {
            m_stage_code = candidate_code;
            LogInfo << __FUNCTION__ << "| selected highest auto-deployable resource stage:" << candidate_code;
            return true;
        }
        if (agent_status == ResourceAgentStatus::Unknown) {
            return false;
        }
        LogInfo << __FUNCTION__ << "| resource stage cannot auto-deploy, trying lower level:" << candidate_code;
        if (level > 1 && !close_resource_stage_detail()) {
            return false;
        }
    }

    if (need_exit()) {
        return false;
    }
    LogError << __FUNCTION__ << "| no auto-deployable resource stage found for" << m_resource_prefix;
    return false;
}
