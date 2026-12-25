#include "SideStoryStageNavigator.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <string_view>

#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Task/StageNavigationHelper.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"

static std::string to_upper_ascii(std::string_view text)
{
    std::string out(text);
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return out;
}

static std::optional<int> parse_sidestory_stage_index(std::string_view upper_text, std::string_view upper_prefix)
{
    if (upper_text.size() < upper_prefix.size() + 2 || upper_text.size() > upper_prefix.size() + 3) {
        return std::nullopt;
    }

    if (!upper_text.starts_with(upper_prefix) || upper_text[upper_prefix.size()] != '-') {
        return std::nullopt;
    }

    const std::string_view num_part = upper_text.substr(upper_prefix.size() + 1);
    if (num_part.empty() || num_part.size() > 2 || num_part[0] == '0') {
        return std::nullopt;
    }

    int idx = 0;
    for (const char ch : num_part) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
        idx = idx * 10 + (ch - '0');
    }

    constexpr int MaxPlausibleStageIndex = 30;
    if (idx < 1 || idx > MaxPlausibleStageIndex) {
        return std::nullopt;
    }
    return idx;
}

static std::string format_visible_indices(const auto& visible_stages)
{
    std::string s = "[";
    for (size_t i = 0; i < visible_stages.size(); ++i) {
        if (i > 0) {
            s += ", ";
        }
        s += std::to_string(visible_stages[i].index);
    }
    s += "]";
    return s;
}

static bool is_view_stagnant(const auto& prev_stages, const auto& cur_stages)
{
    if (prev_stages.empty() || prev_stages.size() != cur_stages.size()) {
        return false;
    }

    constexpr int MaxCenterDriftPx = 25;
    for (size_t i = 0; i < prev_stages.size(); ++i) {
        if (prev_stages[i].index != cur_stages[i].index) {
            return false;
        }
        const int prev_cx = prev_stages[i].rect.x + prev_stages[i].rect.width / 2;
        const int prev_cy = prev_stages[i].rect.y + prev_stages[i].rect.height / 2;
        const int cur_cx = cur_stages[i].rect.x + cur_stages[i].rect.width / 2;
        const int cur_cy = cur_stages[i].rect.y + cur_stages[i].rect.height / 2;
        if (std::abs(cur_cx - prev_cx) > MaxCenterDriftPx || std::abs(cur_cy - prev_cy) > MaxCenterDriftPx) {
            return false;
        }
    }
    return true;
}

asst::SideStoryStageNavigator::FrameProbeResult asst::SideStoryStageNavigator::probe_frame(
    const cv::Mat& image,
    const std::string& prefix,
    int target_index,
    const std::string& stage_code,
    const std::shared_ptr<OcrTaskInfo>& ocr_task,
    const std::shared_ptr<MatchTaskInfo>& match_task,
    const std::string& target_templ_path,
    const std::vector<std::pair<int, std::string>>& stage_templates,
    bool collect_direction_hints)
{
    FrameProbeResult probe;
    if (image.empty() || need_exit()) {
        return probe;
    }

    auto upsert_visible = [&](int idx, const Rect& rect, double score) {
        auto it = std::ranges::lower_bound(probe.visible_stages, idx, {}, &VisibleStage::index);
        if (it == probe.visible_stages.end() || it->index != idx) {
            probe.visible_stages.insert(it, VisibleStage { .index = idx, .rect = rect, .score = score });
        }
        else if (score > it->score) {
            it->rect = rect;
            it->score = score;
        }
    };

    if (!target_templ_path.empty()) {
        // 模板模式：先查目标关，命中即短路；全扫兜底模式不扫描其余模板
        const std::string target_templ_name = target_templ_path + ".png";
        Matcher target_matcher(image);
        target_matcher.set_task_info(match_task);
        target_matcher.set_templ(target_templ_name);
        if (auto res_opt = target_matcher.analyze()) {
            probe.target_rect = res_opt->rect;
            upsert_visible(target_index, res_opt->rect, res_opt->score);
            return probe;
        }

        if (!collect_direction_hints) {
            return probe;
        }

        for (const auto& [idx, templ_name] : stage_templates) {
            if (need_exit()) {
                return {};
            }
            if (idx == target_index) {
                continue;
            }
            Matcher probe_matcher(image);
            probe_matcher.set_task_info(match_task);
            probe_matcher.set_templ(templ_name);
            if (auto res_opt = probe_matcher.analyze()) {
                upsert_visible(idx, res_opt->rect, res_opt->score);
            }
        }
        return probe;
    }

    // OCR 模式：单帧复用 ClickStageName 配置（清空 required 过滤）同时识别目标关与同前缀关号
    OCRer ocr(image);
    ocr.set_task_info(ocr_task);
    ocr.set_required({});
    auto ocr_res_opt = ocr.analyze();
    if (!ocr_res_opt.has_value()) {
        return probe;
    }

    const auto& ocr_config = OcrConfig::get_instance();
    const std::string target_upper_equ = to_upper_ascii(ocr_config.process_equivalence_class(stage_code));
    double best_target_score = -1.0;

    constexpr double MinDirectionOcrScore = 0.6;
    for (const auto& r : ocr_res_opt.value()) {
        const std::string upper_equ = to_upper_ascii(ocr_config.process_equivalence_class(r.text));
        const bool is_target = ocr_task->full_match ? (upper_equ == target_upper_equ)
                                                    : (upper_equ.find(target_upper_equ) != std::string::npos);
        if (is_target && r.score > best_target_score) {
            best_target_score = r.score;
            probe.target_rect = r.rect;
            upsert_visible(target_index, r.rect, r.score);
        }

        if (collect_direction_hints && r.score >= MinDirectionOcrScore) {
            if (auto idx_opt = parse_sidestory_stage_index(upper_equ, prefix)) {
                upsert_visible(*idx_opt, r.rect, r.score);
                if (*idx_opt == target_index && r.score > best_target_score) {
                    best_target_score = r.score;
                    probe.target_rect = r.rect;
                }
            }
        }
    }
    return probe;
}

bool asst::SideStoryStageNavigator::close_stage_detail(const std::string& prefix)
{
    LogTraceFunction;

    if (need_exit()) {
        return false;
    }
    const std::string task_name = prefix.empty() ? "CloseStageDetail" : (to_upper_ascii(prefix) + "@CloseStageDetail");
    if (!Task.get(task_name)) {
        LogError << __FUNCTION__ << "| task not found:" << task_name;
        return false;
    }
    return ProcessTask(*this, { task_name }).run() && !need_exit();
}

asst::SideStoryStageNavigator::ClickVerifyResult asst::SideStoryStageNavigator::click_and_verify(
    const std::string& prefix,
    const Rect& raw_rect,
    const Rect& rect_move,
    const std::string& stage_code,
    const std::shared_ptr<OcrTaskInfo>& clicked_correct_task)
{
    LogTraceFunction;

    if (need_exit()) {
        return ClickVerifyResult::Failed;
    }

    Rect click_rect = raw_rect;
    if (!rect_move.empty()) {
        click_rect = click_rect.move(rect_move);
    }
    if (!ctrler()->click(click_rect)) {
        LogError << __FUNCTION__ << "| failed to click stage rect for:" << stage_code;
        return ClickVerifyResult::Failed;
    }

    constexpr int DetailOpenRetryTimes = 3;
    if (!ProcessTask(*this, { "StageDetailOpened" }).set_retry_times(DetailOpenRetryTimes).run()) {
        return need_exit() ? ClickVerifyResult::Failed : ClickVerifyResult::NotOpened;
    }
    if (need_exit()) {
        return ClickVerifyResult::Failed;
    }

    std::string replace_stage_code = stage_code;
    utils::string_replace_all_in_place(replace_stage_code, { { "-", "" } });
    clicked_correct_task->text = { stage_code, replace_stage_code };

    const bool matched = ProcessTask(*this, { stage_code + "@ClickedCorrectStage" }).set_retry_times(2).run();
    if (need_exit()) {
        return ClickVerifyResult::Failed;
    }
    if (matched) {
        return ClickVerifyResult::Selected;
    }

    LogWarn << __FUNCTION__ << "| opened wrong stage detail while selecting:" << stage_code;
    if (!close_stage_detail(prefix)) {
        return ClickVerifyResult::Failed;
    }
    return ClickVerifyResult::WrongDetail;
}

bool asst::SideStoryStageNavigator::exec_semantic_swipe(const TaskConstPtr& swipe_task, bool half_step, bool fast_mode)
{
    if (need_exit() || !swipe_task) {
        return false;
    }

    Rect r1 = swipe_task->specific_rect;
    Rect r2 = swipe_task->rect_move;
    if (half_step) {
        r2.x = r1.x + (r2.x - r1.x) / 2;
        r2.y = r1.y + (r2.y - r1.y) / 2;
    }

    const size_t param_size = swipe_task->special_params.size();
    const int duration = fast_mode ? 150 : ((param_size > 0) ? swipe_task->special_params.at(0) : 0);
    const SwipeExtraDirection extra_swipe =
        fast_mode ? SwipeExtraDirection::None
                  : ((param_size > 1) ? to_swipe_extra_direction(swipe_task->special_params.at(1))
                                      : SwipeExtraDirection::None);
    const double slope_in = fast_mode ? 0.0 : ((param_size > 2) ? swipe_task->special_params.at(2) / 10.0 : 1.0);
    const double slope_out = fast_mode ? 1.0 : ((param_size > 3) ? swipe_task->special_params.at(3) / 10.0 : 1.0);

    if (!ctrler()->swipe(
            r1,
            r2,
            duration,
            extra_swipe,
            slope_in,
            slope_out,
            false,
            swipe_task->high_resolution_swipe_fix)) {
        return false;
    }
    return sleep(swipe_task->post_delay) && !need_exit();
}

asst::SideStoryStageNavigator::SelectResult asst::SideStoryStageNavigator::fallback_full_scan(
    const std::string& prefix,
    int target_index,
    const std::string& stage_code,
    const TaskConstPtr& prev_swipe_task,
    const TaskConstPtr& next_swipe_task,
    const std::shared_ptr<OcrTaskInfo>& ocr_task,
    const std::shared_ptr<MatchTaskInfo>& match_task,
    const std::string& target_templ_path,
    const std::vector<std::pair<int, std::string>>& stage_templates,
    const Rect& click_rect_move,
    const std::shared_ptr<OcrTaskInfo>& clicked_correct_task)
{
    LogInfo << __FUNCTION__ << "| falling back to semantic full scan for:" << stage_code;

    constexpr int SwipeToEndTimes = 10;
    for (int i = 0; i < SwipeToEndTimes; ++i) {
        if (!exec_semantic_swipe(next_swipe_task, false, true)) {
            return SelectResult::Failed;
        }
    }
    // 连续快滑触壁后等待一帧任务延时让画面回弹稳定，避免首帧漏识
    if (!sleep(Config.get_options().task_delay)) {
        return SelectResult::Failed;
    }

    constexpr int MaxSweepSteps = 20;
    constexpr int MaxStepClickRetries = 2;
    constexpr int MaxTotalClickRetries = 6;
    int step_click_retries = 0;
    int total_click_retries = 0;
    for (int step = 0; step <= MaxSweepSteps; ++step) {
        if (need_exit()) {
            return SelectResult::Failed;
        }
        auto image = ctrler()->get_image();
        auto probe = probe_frame(
            image,
            prefix,
            target_index,
            stage_code,
            ocr_task,
            match_task,
            target_templ_path,
            stage_templates,
            false);
        if (need_exit()) {
            return SelectResult::Failed;
        }

        if (probe.target_rect.has_value()) {
            const auto click_res =
                click_and_verify(prefix, *probe.target_rect, click_rect_move, stage_code, clicked_correct_task);
            if (click_res == ClickVerifyResult::Selected) {
                return SelectResult::Selected;
            }
            if (click_res == ClickVerifyResult::Failed) {
                return SelectResult::Failed;
            }
            ++step_click_retries;
            ++total_click_retries;
            if (step_click_retries < MaxStepClickRetries && total_click_retries < MaxTotalClickRetries) {
                if (!sleep(Config.get_options().task_delay)) {
                    return SelectResult::Failed;
                }
                --step;
                continue;
            }
        }

        step_click_retries = 0;
        if (step < MaxSweepSteps) {
            if (!exec_semantic_swipe(prev_swipe_task, false, false)) {
                return SelectResult::Failed;
            }
            if (!sleep(Config.get_options().task_delay)) {
                return SelectResult::Failed;
            }
        }
    }

    return need_exit() ? SelectResult::Failed : SelectResult::NotFound;
}

asst::SideStoryStageNavigator::SelectResult
    asst::SideStoryStageNavigator::select(const std::string& prefix, int target_index, bool fallback_on_boundary_absent)
{
    LogTraceFunction;

    if ((prefix.size() != 2 && !(prefix.size() == 5 && prefix.ends_with("-EX"))) || target_index < 1) {
        LogError << __FUNCTION__ << "| invalid sidestory target:" << prefix << target_index;
        return SelectResult::Failed;
    }

    const std::string upper_prefix = to_upper_ascii(prefix);
    const std::string stage_code = upper_prefix + "-" + std::to_string(target_index);

    const auto prev_swipe_task = Task.get(upper_prefix + "@StageNavigationSwipeToPrev");
    const auto next_swipe_task = Task.get(upper_prefix + "@StageNavigationSwipeToNext");
    const auto clicked_correct_task = Task.get<OcrTaskInfo>(stage_code + "@ClickedCorrectStage");
    if (!prev_swipe_task || !next_swipe_task || !clicked_correct_task || !Task.get("StageDetailOpened") ||
        !Task.get(upper_prefix + "@CloseStageDetail")) {
        LogError << __FUNCTION__ << "| required directional stage navigation task not found for:" << stage_code;
        return SelectResult::Failed;
    }

    const std::string target_templ_path = StageNavigationHelper::get_stage_template_path(stage_code);
    std::shared_ptr<OcrTaskInfo> ocr_task;
    std::shared_ptr<MatchTaskInfo> match_task;
    std::vector<std::pair<int, std::string>> stage_templates;
    Rect click_rect_move;

    if (!target_templ_path.empty()) {
        match_task = Task.get<MatchTaskInfo>(stage_code + "@ClickStageByTemplate");
        if (!match_task) {
            LogError << __FUNCTION__ << "| template stage task not found for:" << stage_code;
            return SelectResult::Failed;
        }
        click_rect_move = match_task->rect_move;
        stage_templates = StageNavigationHelper::list_sidestory_stage_templates(upper_prefix);
        LogInfo << __FUNCTION__ << "| directional template navigation for" << stage_code
                << "templates:" << stage_templates.size();
    }
    else {
        ocr_task = Task.get<OcrTaskInfo>(stage_code + "@ClickStageName");
        if (!ocr_task) {
            LogError << __FUNCTION__ << "| ocr stage task not found for:" << stage_code;
            return SelectResult::Failed;
        }
        click_rect_move = ocr_task->rect_move;
        LogInfo << __FUNCTION__ << "| directional ocr navigation for" << stage_code;
    }

    constexpr int MaxDirectionalSteps = 25;
    constexpr int MaxInitialEmptyFrames = 5;
    constexpr int MaxConsecutiveEmptySwipes = 3;
    constexpr int MaxTargetClickRetries = 3;
    constexpr int MaxReversals = 3;
    constexpr int MaxBracketNudges = 2;
    constexpr int MaxBracketSpan = 4;
    constexpr int BoundaryStagnantThreshold = 2;

    int initial_empty_frames = 0;
    int consecutive_empty_swipes = 0;
    int click_retry_count = 0;
    int reversals = 0;
    int bracket_retries = 0;
    int bracket_nudges = 0;
    int stagnant_steps = 0;
    bool has_swiped = false;
    bool last_was_full_step = false;
    bool confirmed_boundary_absent = false;
    SwipeDirection last_direction = SwipeDirection::None;
    std::vector<VisibleStage> prev_visible_stages;

    for (int step = 0; step < MaxDirectionalSteps; ++step) {
        if (need_exit()) {
            return SelectResult::Failed;
        }

        auto image = ctrler()->get_image();
        auto probe = probe_frame(
            image,
            upper_prefix,
            target_index,
            stage_code,
            ocr_task,
            match_task,
            target_templ_path,
            stage_templates,
            true);
        if (need_exit()) {
            return SelectResult::Failed;
        }

        if (probe.target_rect.has_value()) {
            const auto click_res =
                click_and_verify(upper_prefix, *probe.target_rect, click_rect_move, stage_code, clicked_correct_task);
            if (click_res == ClickVerifyResult::Selected) {
                return SelectResult::Selected;
            }
            if (click_res == ClickVerifyResult::Failed) {
                return SelectResult::Failed;
            }
            last_was_full_step = false;
            stagnant_steps = 0;
            prev_visible_stages.clear();
            if (++click_retry_count >= MaxTargetClickRetries) {
                LogWarn << __FUNCTION__ << "| target click retries exhausted for:" << stage_code;
                break;
            }
            if (!sleep(Config.get_options().task_delay)) {
                return SelectResult::Failed;
            }
            continue;
        }

        if (probe.visible_stages.empty()) {
            if (!has_swiped && initial_empty_frames < MaxInitialEmptyFrames) {
                ++initial_empty_frames;
                if (!sleep(Config.get_options().task_delay)) {
                    return SelectResult::Failed;
                }
                continue;
            }
            if (last_direction != SwipeDirection::None && consecutive_empty_swipes < MaxConsecutiveEmptySwipes) {
                ++consecutive_empty_swipes;
                stagnant_steps = 0;
                prev_visible_stages.clear();
                last_was_full_step = true;
                LogInfo << __FUNCTION__ << "| empty stage frame during swipe, continuing direction for:" << stage_code;
                const auto& swipe_task = (last_direction == SwipeDirection::Prev) ? prev_swipe_task : next_swipe_task;
                if (!exec_semantic_swipe(swipe_task, false, false)) {
                    return SelectResult::Failed;
                }
                if (!sleep(Config.get_options().task_delay)) {
                    return SelectResult::Failed;
                }
                continue;
            }
            LogInfo << __FUNCTION__ << "| no visible stage numbers detected for:" << stage_code;
            break;
        }

        consecutive_empty_swipes = 0;

        // 连续整步同向滑动后可见关号集合与屏幕坐标均停滞，确认已抵地图边界
        if (last_was_full_step && is_view_stagnant(prev_visible_stages, probe.visible_stages)) {
            ++stagnant_steps;
            if (stagnant_steps >= BoundaryStagnantThreshold) {
                const int max_visible = probe.visible_stages.back().index;
                // 活动普通关均从 1 递增，仅在高编号端抵壁且最大可见关小于目标时确认目标在边界之外
                if (last_direction == SwipeDirection::Next && max_visible < target_index) {
                    confirmed_boundary_absent = true;
                }
                LogInfo << __FUNCTION__ << "| reached map boundary for" << stage_code
                        << "visible:" << format_visible_indices(probe.visible_stages)
                        << "confirmed_absent:" << confirmed_boundary_absent;
                break;
            }
        }
        else {
            stagnant_steps = 0;
        }

        int less_count = 0;
        int greater_count = 0;
        int nearest_below = std::numeric_limits<int>::min();
        int nearest_above = std::numeric_limits<int>::max();
        for (const auto& st : probe.visible_stages) {
            if (st.index < target_index) {
                ++less_count;
                nearest_below = std::max(nearest_below, st.index);
            }
            else if (st.index > target_index) {
                ++greater_count;
                nearest_above = std::min(nearest_above, st.index);
            }
        }

        if (less_count == 0 && greater_count == 0) {
            last_was_full_step = false;
            stagnant_steps = 0;
            prev_visible_stages.clear();
            if (++click_retry_count >= MaxTargetClickRetries) {
                LogWarn << __FUNCTION__ << "| ambiguous target-only frame retries exhausted for:" << stage_code;
                break;
            }
            if (!sleep(Config.get_options().task_delay)) {
                return SelectResult::Failed;
            }
            continue;
        }

        SwipeDirection next_dir = SwipeDirection::None;
        bool half_step = false;

        // 仅当跨目标的邻近编号紧邻（或两侧票数相等）时才视为真实夹住；单点离群误识交由多数投票压制
        const bool is_true_bracket =
            (less_count > 0 && greater_count > 0) &&
            ((nearest_above - nearest_below <= MaxBracketSpan) || (less_count == greater_count));

        if (is_true_bracket) {
            if (bracket_retries == 0) {
                ++bracket_retries;
                last_was_full_step = false;
                stagnant_steps = 0;
                prev_visible_stages.clear();
                if (!sleep(Config.get_options().task_delay)) {
                    return SelectResult::Failed;
                }
                continue;
            }
            if (bracket_nudges >= MaxBracketNudges) {
                LogInfo << __FUNCTION__ << "| target bracketed but not recognized after nudges:" << stage_code;
                break;
            }
            if (less_count != greater_count) {
                next_dir = (less_count > greater_count) ? SwipeDirection::Next : SwipeDirection::Prev;
            }
            else {
                next_dir = (bracket_nudges % 2 == 0) ? SwipeDirection::Next : SwipeDirection::Prev;
            }
            half_step = true;
            ++bracket_nudges;
        }
        else {
            next_dir = (less_count > greater_count) ? SwipeDirection::Next : SwipeDirection::Prev;
            if (last_direction != SwipeDirection::None && next_dir != last_direction) {
                if (++reversals > MaxReversals) {
                    LogInfo << __FUNCTION__ << "| direction reversals exceeded limit for:" << stage_code;
                    break;
                }
                half_step = true;
            }
            if (!half_step && last_direction == next_dir) {
                // 仅在同向整步推进离开夹持区后才复位微调状态，避免折返时失去交替微调计数
                bracket_retries = 0;
                bracket_nudges = 0;
            }
        }

        LogInfo << __FUNCTION__ << "| directional swipe for" << stage_code
                << "visible:" << format_visible_indices(probe.visible_stages)
                << "dir:" << (next_dir == SwipeDirection::Next ? "Next" : "Prev") << "half:" << half_step;

        if (!half_step) {
            prev_visible_stages = probe.visible_stages;
        }
        else {
            prev_visible_stages.clear();
            stagnant_steps = 0;
        }
        last_was_full_step = !half_step;
        last_direction = next_dir;
        has_swiped = true;

        const auto& swipe_task = (next_dir == SwipeDirection::Prev) ? prev_swipe_task : next_swipe_task;
        if (!exec_semantic_swipe(swipe_task, half_step, false)) {
            return SelectResult::Failed;
        }
        if (!sleep(Config.get_options().task_delay)) {
            return SelectResult::Failed;
        }
    }

    if (need_exit()) {
        return SelectResult::Failed;
    }

    // Reopen 模式仅在确认已抵边界且目标在边界之外时提前结束；其余异常统一走语义全扫兜底
    if (confirmed_boundary_absent && !fallback_on_boundary_absent) {
        return SelectResult::NotFound;
    }

    return fallback_full_scan(
        upper_prefix,
        target_index,
        stage_code,
        prev_swipe_task,
        next_swipe_task,
        ocr_task,
        match_task,
        target_templ_path,
        stage_templates,
        click_rect_move,
        clicked_correct_task);
}
