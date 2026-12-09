#include "RoguelikeStageEncounterTaskPlugin.h"

#include <algorithm>
#include <chrono>

#include "Config/Roguelike/RoguelikeStageEncounterConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/ImageIo.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Task/Roguelike/BlackFlow/BlackFlowSession.h"
#include "Task/Roguelike/Map/RoguelikeBoskyPassageMap.h"
#include "Utils/DebugImageHelper.hpp"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/RegionOCRer.h"

namespace
{
// 黑流事件收尾的占位任务，本插件按实际选择改写它的 baseTask。
constexpr std::string_view BlackFlowResultTask = "BlackFlow@Roguelike@StageEncounterResult";
constexpr std::string_view BlackFlowOptionTask = "BlackFlow@Roguelike@StageEncounterOption-Enter";
constexpr std::string_view BlackFlowRecoveryFailedTask = "BlackFlow@Roguelike@RecoveryFailed";
constexpr std::string_view BlackFlowRewardTask = "BlackFlow@Roguelike@StageEncounterReward";
constexpr std::string_view BlackFlowAbandonTask = "BlackFlow@Roguelike@ExitThenAbandon-Enter";
constexpr std::string_view BlackFlowTerminatedTask = "BlackFlow@Roguelike@StrategyTerminated-Enter";
constexpr std::string_view BlackFlowStagesTask = "BlackFlow@Roguelike@Stages_default";
constexpr std::string_view BlackFlowLeaveConfirmCompletedTask =
    "BlackFlow@Roguelike@StageEncounterLeaveConfirmCompleted";
constexpr std::string_view BlackFlowContinueTask = "BlackFlow@Roguelike@StageEncounterContinue";
constexpr std::string_view BlackFlowContinueMapReadyTask = "BlackFlow@Roguelike@StageEncounterContinueMapReady";
constexpr std::string_view BlackFlowContinueOptionsReadyTask = "BlackFlow@Roguelike@StageEncounterContinueOptionsReady";
constexpr std::string_view BlackFlowTitleOcrTask = "BlackFlow@Roguelike@StageEncounterOcr";
constexpr std::string_view EncounterLoadingCompletedTask = "Roguelike@StageEncounterLoadingCompleted";
}

bool asst::RoguelikeStageEncounterTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    // 安全屋，掷骰子之类的带选项的也都是视为不期而遇了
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
    if (task_view == "Roguelike@StageEncounterJudgeOption") {
        return true;
    }
    else {
        return false;
    }
}

bool asst::RoguelikeStageEncounterTaskPlugin::_run()
{
    LogTraceFunction;

    const std::string& theme = m_config->get_theme();
    std::vector<std::string> event_names = RoguelikeStageEncounter.get_event_names(theme);

    if (theme == RoguelikeTheme::BlackFlow) {
        // 标题识别失败时不会进入 handle_single_event，这里先复位收尾占位，避免沿用上一次事件的去向。
        set_blackflow_result(BlackFlowRecoveryFailedTask);
    }

    const std::string themed_ocr_task = theme + "@Roguelike@StageEncounterOcr";
    const auto event_name_task_ptr =
        Task.get(themed_ocr_task) != nullptr ? Task.get(themed_ocr_task) : Task.get("Roguelike@StageEncounterOcr");
    const bool fast =
        theme == RoguelikeTheme::BlackFlow && m_blackflow_session != nullptr && m_blackflow_session->fast_preparation();
    // Try the current page first; only wait when the title is not ready.
    if (!fast) {
        sleep(event_name_task_ptr->pre_delay);
    }
    if (need_exit()) {
        return false;
    }

    auto read_title = [&](const cv::Mat& image) -> std::optional<std::string> {
        OCRer analyzer(image);
        analyzer.set_task_info(event_name_task_ptr);
        analyzer.set_required(event_names);
        if (!analyzer.analyze() || analyzer.get_result().empty()) {
            return std::nullopt;
        }
        return analyzer.get_result().front().text;
    };
    auto title = read_title(ctrler()->get_image());
    if (fast && !title.has_value()) {
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(event_name_task_ptr->pre_delay);
        do {
            if (!sleep(100) || need_exit()) {
                break;
            }
            title = read_title(ctrler()->get_image());
        } while (!title.has_value() && std::chrono::steady_clock::now() < deadline && !need_exit());
    }

    if (!title.has_value()) {
        Log.error("Unknown Event");
        callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("EncounterOcrError"));
        return true;
    }

    std::string current_event_name = *title;
    m_reported_event_name.clear();

    // 处理主事件及其链式 next_event
    while (!current_event_name.empty() && !need_exit()) {
        auto next = handle_single_event(current_event_name);
        if (!next) {
            break;
        }
        current_event_name = next.value();
    }

    return true;
}

std::optional<std::string> asst::RoguelikeStageEncounterTaskPlugin::handle_single_event(const std::string& event_name)
{
    const std::string& theme = m_config->get_theme();
    const RoguelikeMode& mode = m_config->get_mode();
    if (theme == RoguelikeTheme::BlackFlow) {
        set_blackflow_result(BlackFlowRecoveryFailedTask);
    }
    const auto& event_map = RoguelikeStageEncounter.get_events(theme, mode);

    auto it = event_map.find(event_name);
    if (it == event_map.end()) {
        Log.error("Unknown event:", event_name);
        return std::nullopt;
    }

    const auto& event = it->second;

    cv::Mat image = ctrler()->get_image();

    int special_val = 0;
    // 水月的不好识别，先试试萨米能不能用
    if (m_config->get_theme() == RoguelikeTheme::Sami) {
        OCRer analyzer(image);
        analyzer.set_task_info(m_config->get_theme() + "@Roguelike@SpecialValRecognition");
        analyzer.set_replace(Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map);
        analyzer.set_use_char_model(true);
        if (!analyzer.analyze()) {
            // return std::nullopt;
            Log.error("Failed to recognize special value for event:", event.name);
        }
        else {
            utils::chars_to_number(analyzer.get_result().front().text, special_val);
        }
    }

    size_t choose_option = process_task(event, special_val);
    Log.info("Event:", event.name, "special_val", special_val, "choose option", choose_option);

    // 连续单选项事件会按页重复进入本函数，同一事件只向界面报告一次。
    if (m_reported_event_name != event.name) {
        m_reported_event_name = event.name;
        auto info = basic_info_with_what("RoguelikeEvent");
        info["details"]["name"] = event.name;
        info["details"]["default_choose"] = event.default_choose;
        info["details"]["choose_option"] = choose_option;
        callback(AsstMsg::SubTaskExtraInfo, info);
    }

    // 萨卡兹内容拓展 II，#11861
    if (event.name.starts_with("魂灵见闻：")) {
        Matcher matcher(image);
        matcher.set_task_info("Sarkaz@Roguelike@CloseCollectionClose");
        if (matcher.analyze()) {
            Log.trace("Found extra 'Plans', click CloseCollectionClose and StageEncounterJudgeClick");
            ctrler()->click(matcher.get_result().rect);
            ProcessTask(*this, { "Roguelike@StageEncounterJudgeClick" }).run();
            ProcessTask(*this, { "Roguelike@StageEncounterJudgeClick2" }).run();
        }
    }

    // 界园树洞
    if (m_config->get_theme() == RoguelikeTheme::JieGarden) {
        auto& bosky_map = RoguelikeBoskyPassageMap::get_instance();
        if (event.name == "掷地有声") {
            bosky_map.set_node_subtype(bosky_map.get_curr_pos(), RoguelikeBoskySubNodeType::Ling);
        }
        else if (event.name == "种因得果") {
            bosky_map.set_node_subtype(bosky_map.get_curr_pos(), RoguelikeBoskySubNodeType::Shu);
        }
        else if (event.name == "三缺一") {
            bosky_map.set_node_subtype(bosky_map.get_curr_pos(), RoguelikeBoskySubNodeType::Nian);
        }

        if (bosky_map.get_target_subtype() != RoguelikeBoskySubNodeType::Unknown) {
            if (bosky_map.get_node_subtype(bosky_map.get_curr_pos()) == bosky_map.get_target_subtype()) {
                Log.info(__FUNCTION__, "| Found target playtime node, completing task and exiting");

                auto target_info = basic_info_with_what("RoguelikeJieGardenTargetFound");
                target_info["details"]["target_subtype"] = subtype2name(bosky_map.get_target_subtype());
                callback(AsstMsg::SubTaskExtraInfo, target_info);

                // 完成任务，退出
                m_control_ptr->exit_then_stop();
                m_task_ptr->set_enable(false);
                return std::nullopt;
            }
        }
    }

    if (theme == RoguelikeTheme::BlackFlow) {
        return select_blackflow_option(event, choose_option);
    }

    // 界园只操作本次识别的选项，失败后结束当前事件处理。
    if (theme == RoguelikeTheme::JieGarden) {
        reset_option_list_and_view_data();
        if (update_option_list()) {
            if (const auto selected = select_event_option(plan_from_event(event, choose_option), event.name)) {
                report_selected_option(event, *selected, nullptr);
                return next_event(event);
            }
        }
        return std::nullopt;
    }

    const auto click_option_task_name = [&](size_t item, size_t total) {
        if (item > total) {
            Log.warn("Event:", event.name, "Total:", total, "Choice", item, "out of range, switch to choice", total);
            item = total;
        }
        return m_config->get_theme() + "@Roguelike@OptionChoose" + std::to_string(total) + "-" + std::to_string(item);
    };

    for (int j = 0; j < 2; ++j) {
        ProcessTask(*this, { click_option_task_name(choose_option, event.option_num) }).run();
        sleep(300);
    }

    sleep(1500);

    // 判断是否点击成功，成功进入对话后左上角的生命值会消失
    image = ctrler()->get_image();
    bool hp_disappeared = (hp(image) < 0);
    // fallback 可变选项，临时处理，之后还得改成更通用的方式
    if (!hp_disappeared) {
        for (const auto& [total, item] : event.fallback_choices) {
            Log.info("Trying fallback choice", total, "-", item);
            for (int j = 0; j < 2; ++j) {
                ProcessTask(*this, { click_option_task_name(item, total) }).run();
                sleep(300);
            }
            sleep(500);
            image = ctrler()->get_image();
            if (hp(image) < 0) {
                Log.info("Fallback choice success");
                hp_disappeared = true;
                break;
            }
        }
    }

    if (hp_disappeared) {
        return next_event(event);
    }

    // 兜底处理，从 option_num-option_num 点到 1-1
    size_t max_time = event.option_num;
    while (max_time > 0) {
        for (size_t i = max_time; i > 0; --i) {
            bool ret =
                ProcessTask(*this, { "Roguelike@TutorialButton" }).set_reusable_image(image).set_retry_times(3).run();
            if (ret) {
                return std::nullopt;
            }

            for (int j = 0; j < 2; ++j) {
                ProcessTask(*this, { click_option_task_name(i, max_time) }).run();
                sleep(300);
            }

            if (need_exit()) {
                return std::nullopt;
            }

            sleep(500);
            image = ctrler()->get_image();
            if (hp(image) < 0) {
                return std::nullopt;
            }
        }
        --max_time;
    }

    return event.next_event.empty() ? std::nullopt : std::optional { event.next_event };
}

bool asst::RoguelikeStageEncounterTaskPlugin::satisfies_condition(
    const Config::ChoiceRequire& requirement,
    const int special_val)
{
    int value = 0;
    bool ret = utils::chars_to_number(requirement.vision.value, value);
    Log.trace("special_val: ", special_val, "value: ", value);
    switch (requirement.vision.type) {
    case Config::ComparisonType::GreaterThan:
        ret &= special_val > value;
        Log.trace("special_val > value: ", special_val > value ? "true" : "false");
        break;
    case Config::ComparisonType::LessThan:
        ret &= special_val < value;
        Log.trace("special_val < value: ", special_val < value ? "true" : "false");
        break;
    case Config::ComparisonType::Equal:
        ret &= special_val == value;
        Log.trace("special_val == value: ", special_val == value ? "true" : "false");
        break;
    case Config::ComparisonType::None:
        Log.warn("no vision type");
        break;
    case Config::ComparisonType::Unsupported:
        Log.warn("unsupported vision type");
        return false;
    }
    /*
    switch (requirement.hp.type) {
        // ...
    }
    */
    if (!ret) {
        return false;
    }
    return true;
}

size_t asst::RoguelikeStageEncounterTaskPlugin::process_task(const Config::RoguelikeEvent& event, const int special_val)
{
    for (const auto& requirement : event.choice_require) {
        if (requirement.choose == -1) {
            continue;
        }
        if (satisfies_condition(requirement, special_val)) {
            return requirement.choose;
        }
    }
    return event.default_choose;
}

int asst::RoguelikeStageEncounterTaskPlugin::hp(const cv::Mat& image) const
{
    LogTraceFunction;

    if (!ProcessTask(*this, { "Roguelike@HpFlag" }).run()) {
        Log.info("Not found HpFlag");
        return -1;
    }

    auto task = Task.get<OcrTaskInfo>("Roguelike@HpRecognition");
    std::vector<std::pair<std::string, std::string>> merged_map;
    merged_map.insert(merged_map.end(), task->replace_map.begin(), task->replace_map.end());
    merged_map.emplace_back("(.*)/.*", "$1");

    auto roi_image = make_roi(image, task->roi).clone();
    cv::Mat r_channel;
    cv::extractChannel(roi_image, r_channel, 2);
    cv::Mat mask;
    cv::threshold(r_channel, mask, 50, 255, cv::THRESH_BINARY);
    cv::Mat inv_mask;
    cv::bitwise_not(mask, inv_mask);
    roi_image.setTo(cv::Scalar(0, 0, 0), mask);

    RegionOCRer analyzer(roi_image);
    analyzer.set_replace(merged_map);
    analyzer.set_use_char_model(true);
    analyzer.set_bin_threshold(60); // 血量没有红色通道，虽然它看着很明显，但实际上在灰度中只有 2/3

    auto res_vec_opt = analyzer.analyze();
    if (!res_vec_opt) {
        return 0;
    }

    int hp_val;
    return utils::chars_to_number(res_vec_opt->text, hp_val) ? hp_val : 0;
}

bool asst::RoguelikeStageEncounterTaskPlugin::update_option_list()
{
    LogTraceFunction;

    const std::string& theme = m_config->get_theme();

    // 不期而遇默认位置会在选项列表中央, 为了从上到下检视选项列表, 需要先向上滑动
    if (!move_to_option_list_head()) {
        return false;
    }

    cv::Mat image = ctrler()->get_image();
    RoguelikeEncounterOptionAnalyzer analyzer(image);
    analyzer.set_theme(theme);
    for (size_t swipe_times = 0; swipe_times < MAX_SWIPE_TIMES && !need_exit(); ++swipe_times) {
        if (!move_forward()) {
            return false;
        }
        image = ctrler()->get_image();
        const std::optional<int> ret = analyzer.merge_image(image);
        if (!ret) {
            return false;
        }
        if (ret.value() <= 0) {
            break;
        }
    }

    if (need_exit() || !analyzer.analyze()) {
        return false;
    }

    m_option_list = analyzer.get_result();
    report_analyzed_options();

    return update_view(image);
}

asst::RoguelikeStageEncounterTaskPlugin::SelectionPlan
    asst::RoguelikeStageEncounterTaskPlugin::plan_from_event(const Config::RoguelikeEvent& event, size_t choose_option)
{
    return SelectionPlan {
        .option_text = event.option_text,
        .option_num = event.option_num,
        .choose = choose_option,
        .fallback_choices = event.fallback_choices,
        .allow_fallback = true,
        .continue_single_option = event.continue_single_option,
    };
}

asst::RoguelikeStageEncounterTaskPlugin::SelectionPlan
    asst::RoguelikeStageEncounterTaskPlugin::plan_from_rule(const blackflow::EncounterRule& rule)
{
    // 规则命中后只按规则选择，事件默认配置的编号与兜底表不再参与。
    return SelectionPlan {
        .option_text = rule.option_text,
        .option_num = rule.option_num,
        .choose = rule.choose,
        .allow_fallback = rule.allow_fallback,
    };
}

void asst::RoguelikeStageEncounterTaskPlugin::set_blackflow_result(std::string_view base_task)
{
    Task.set_task_base(std::string(BlackFlowResultTask), std::string(base_task));
}

void asst::RoguelikeStageEncounterTaskPlugin::report_selected_option(
    const Config::RoguelikeEvent& event,
    const SelectedOption& selected,
    const blackflow::EncounterRule* rule)
{
    auto info = basic_info_with_what("RoguelikeEventSelected");
    info["details"] = json::object {
        { "name", event.name },
        { "option_num", static_cast<std::int64_t>(m_option_list.size()) },
        { "choose_option", static_cast<std::int64_t>(selected.index + 1) },
        { "option_text", m_option_list[selected.index].text },
        { "rule_id", rule != nullptr ? rule->id : std::string() },
        { "rule_description", rule != nullptr ? rule->description : std::string() },
        { "used_fallback", selected.used_fallback },
    };
    callback(AsstMsg::SubTaskExtraInfo, info);
}

std::optional<std::string> asst::RoguelikeStageEncounterTaskPlugin::select_blackflow_option(
    const Config::RoguelikeEvent& event,
    size_t choose_option)
{
    reset_option_list_and_view_data();
    bool complete_current_view = false;
    bool direct_exit = false;
    std::string direct_text;
    if (event.name == "险路尽头" && choose_option == 1) {
        direct_text = "说服同伴";
    }
    else if (!event.continue_single_option && !event.option_text.empty()) {
        direct_text = event.option_text.front();
    }
    if (m_blackflow_session != nullptr && m_blackflow_session->fast_preparation()) {
        cv::Mat image = get_event_image();
        if (!image.empty()) {
            // Title was already recognized. The left-side narrative is safe to
            // advance, but only do so when the option headers are not ready.
            Matcher header(image);
            header.set_task_info("BlackFlow@RoguelikeEncounterOptionAnalyzer-OptionHeaderBar");
            if (!header.analyze() && !need_exit()) {
                const auto click_task = Task.get("BlackFlow@Roguelike@StageEncounterJudgeClick");
                if (click_task != nullptr && ctrler()->click(click_task->specific_rect)) {
                    Log.info("BlackFlow encounter narrative fast-forward", event.name);
                    for (int attempt = 0; attempt < 6 && !need_exit(); ++attempt) {
                        if (!sleep(100)) {
                            break;
                        }
                        image = get_event_image();
                        if (image.empty()) {
                            break;
                        }
                        Matcher ready(image);
                        ready.set_task_info("BlackFlow@RoguelikeEncounterOptionAnalyzer-OptionHeaderBar");
                        if (ready.analyze()) {
                            break;
                        }
                    }
                }
            }
            if (!image.empty() && !need_exit()) {
                RoguelikeEncounterOptionAnalyzer analyzer(image);
                analyzer.set_theme(m_config->get_theme());
                if (analyzer.analyze()) {
                    const auto& options = analyzer.get_result();
                    const bool all_text =
                        std::ranges::all_of(options, [](const auto& option) { return !option.text.empty(); });
                    const auto exact = std::ranges::find_if(options, [&](const auto& option) {
                        return !direct_text.empty() && option.enabled && option.text == direct_text;
                    });
                    const bool full = event.option_num > 0 && all_text && options.size() == event.option_num;
                    // Text-only defaults need not scan hidden alternatives when the first configured text is visible.
                    // Explicit policy overrides are still resolved against the full list below.
                    direct_exit = !full && exact != options.end();
                    const auto index = static_cast<size_t>(std::distance(options.begin(), exact));
                    if (direct_exit || full) {
                        m_option_list = options;
                        complete_current_view = update_view(image) &&
                                                (direct_exit ? index >= m_view_begin && index < m_view_end &&
                                                                   m_option_y_in_view[index] != UNDEFINED
                                                             : m_view_begin == 0 && m_view_end == m_option_list.size());
                        if (complete_current_view) {
                            report_analyzed_options();
                            Log.info("BlackFlow encounter options visible without scrolling", event.name);
                        }
                    }
                }
            }
        }
    }
    direct_exit = direct_exit && complete_current_view;
    if (!complete_current_view) {
        reset_option_list_and_view_data();
    }
    if (!complete_current_view && !update_option_list()) {
        LogError << "BlackFlow encounter option analysis failed";
        return std::nullopt;
    }
    for (const auto& [text, task] : event.option_tasks) {
        if (Task.get(task) == nullptr) {
            LogError << "Encounter result task is unavailable" << event.name << text << task;
            return std::nullopt;
        }
    }
    if (m_blackflow_session == nullptr) {
        LogError << "BlackFlow encounter session is unavailable";
        return std::nullopt;
    }

    std::vector<std::string> available_options;
    for (const auto& option : m_option_list) {
        if (option.enabled) {
            available_options.emplace_back(option.text);
        }
    }
    std::string error;
    auto context = m_blackflow_session->prepare_encounter(event.name, m_option_list.size(), available_options, &error);
    // Preserve explicit strategy overrides: scan the full list if a rule exists.
    if (direct_exit && context.has_value() && context->rule.has_value()) {
        reset_option_list_and_view_data();
        if (!update_option_list()) {
            return std::nullopt;
        }
        available_options.clear();
        for (const auto& option : m_option_list) {
            if (option.enabled) {
                available_options.emplace_back(option.text);
            }
        }
        context = m_blackflow_session->prepare_encounter(event.name, m_option_list.size(), available_options, &error);
        direct_exit = false;
    }
    if (!context.has_value()) {
        LogError << "BlackFlow encounter decision failed" << error;
        return std::nullopt;
    }
    const blackflow::EncounterRule* rule = context->rule.has_value() ? &*context->rule : nullptr;
    SelectionPlan plan = rule != nullptr ? plan_from_rule(*rule) : plan_from_event(event, choose_option);
    plan.continue_single_option = event.continue_single_option;
    if (direct_exit && rule == nullptr) {
        plan.option_text = { direct_text };
        plan.allow_fallback = false;
        Log.info("BlackFlow preferred text recognized, skip scrolling", event.name, direct_text);
    }

    const auto selected = select_event_option(plan, event.name);
    if (!selected.has_value()) {
        set_blackflow_result(BlackFlowAbandonTask);
        return std::nullopt;
    }
    // Fast preparation has already verified two consecutive post-confirm frames.
    // All other modes retain the original page stabilization delay.
    if (!m_blackflow_session->fast_preparation() &&
        !sleep(Task.get(std::string(BlackFlowLeaveConfirmCompletedTask))->post_delay)) {
        return std::nullopt;
    }
    const std::string& selected_text = m_option_list[selected->index].text;
    blackflow::EncounterSelection selection {
        .event_name = event.name,
        .option_num = m_option_list.size(),
        .choose = selected->index + 1,
        .option_text = selected_text,
        .rule_id = rule != nullptr ? rule->id : std::string(),
        .used_fallback = selected->used_fallback,
    };
    if (!m_blackflow_session->apply_encounter_selection(*context, std::move(selection), &error)) {
        LogError << "BlackFlow encounter result failed" << error;
        return std::nullopt;
    }
    report_selected_option(event, *selected, rule);

    if (m_blackflow_session->terminated()) {
        set_blackflow_result(BlackFlowTerminatedTask);
        return std::nullopt;
    }
    if (event.continue_single_option) {
        return continue_blackflow_event(event);
    }
    if (const auto result_task = event.option_tasks.find(selected_text); result_task != event.option_tasks.end()) {
        // 经独立入口转发，保留目标任务的模板、回调名称和执行次数。
        if (!Task.lazy_parse(
                json::object {
                    { std::string(BlackFlowOptionTask),
                      json::object { { "next", json::array { result_task->second } } } },
                })) {
            LogError << __FUNCTION__ << "Failed to configure encounter option task" << result_task->second;
            return std::nullopt;
        }
        set_blackflow_result(BlackFlowOptionTask);
        return std::nullopt;
    }
    set_blackflow_result(BlackFlowRewardTask);
    return next_event(event);
}

std::optional<asst::RoguelikeStageEncounterTaskPlugin::SelectedOption>
    asst::RoguelikeStageEncounterTaskPlugin::select_event_option(const SelectionPlan& plan, std::string_view event_name)
{
    if (plan.continue_single_option) {
        const auto enabled = [](const OptionAnalyzer::Option& option) {
            return option.enabled;
        };
        if (std::ranges::count_if(m_option_list, enabled) != 1) {
            LogError << "RoguelikeEncounter | Continuous event requires exactly one enabled option" << event_name;
            return std::nullopt;
        }
        const size_t index = std::distance(m_option_list.begin(), std::ranges::find_if(m_option_list, enabled));
        if (select_analyzed_option(index)) {
            return SelectedOption { index, false };
        }
        return std::nullopt;
    }

    size_t choice = 0; // 以 0 作为无效 index。
    bool used_fallback = false;
    if (!plan.option_text.empty()) {
        for (const std::string& target : plan.option_text) {
            const auto option_it = std::ranges::find_if(m_option_list, [&target](const OptionAnalyzer::Option& option) {
                return option.text == target && option.enabled;
            });
            if (option_it != m_option_list.end()) {
                choice = std::distance(m_option_list.begin(), option_it) + 1;
                break;
            }
        }
    }
    else if (plan.option_num == m_option_list.size()) {
        choice = plan.choose;
    }
    else {
        for (const auto& [total, item] : plan.fallback_choices) {
            if (total == m_option_list.size()) {
                choice = item;
                used_fallback = true;
                break;
            }
        }
    }

    if (choice == 0) {
        LogInfo << "RoguelikeEncounter | No configured choice for" << event_name << "with" << m_option_list.size()
                << "option(s)";
    }
    if (choice == 0 || choice > m_option_list.size() || !m_option_list[choice - 1].enabled) {
        if (!plan.allow_fallback) {
            LogError << "RoguelikeEncounter | Target option unavailable and fallback disabled" << event_name;
            return std::nullopt;
        }
        // 点击前确定可用备选，执行失败后不再操作另一条旧选项。
        choice = m_option_list.size();
        while (choice > 0 && !m_option_list[choice - 1].enabled) {
            --choice;
        }
        used_fallback = true;
    }
    if (choice == 0 || !select_analyzed_option(choice - 1)) {
        return std::nullopt;
    }
    return SelectedOption { choice - 1, used_fallback };
}

bool asst::RoguelikeStageEncounterTaskPlugin::select_analyzed_option(size_t index)
{
    LogTraceFunction;

    if (index >= m_option_list.size()) [[unlikely]] {
        LogError << __FUNCTION__ << "Attempt to select option" << index + 1 << "out of" << m_option_list.size();
        return false;
    }
    if (!m_option_list[index].enabled) {
        LogInfo << __FUNCTION__ << "Attempt to select disabled option" << index + 1;
        return false;
    }

    using Clock = std::chrono::steady_clock;
    constexpr auto ClickRetryDelay = std::chrono::seconds(3);
    const bool fast = m_config->get_theme() == RoguelikeTheme::BlackFlow && m_blackflow_session != nullptr &&
                      m_blackflow_session->fast_preparation();
    const unsigned ObservationDelay = fast ? 100 : 500;

    const auto confirm_task = Task.get(m_config->get_theme() + "@Roguelike@StageEncounterLeaveConfirm");
    auto next_click = Clock::time_point {};
    bool option_clicked = false;
    int confirmation_clicks = 0;
    int absent_after_confirm = 0;
    while (!need_exit()) {
        const auto observed_at = Clock::now();
        const cv::Mat image = get_event_image();
        if (image.empty() || need_exit()) {
            return false;
        }

        Matcher::ResultOpt confirmation;
        if (option_clicked) {
            // 点选后每张新图先检查确认，滑动定位期间也能接上晚到的确认。
            Matcher confirm(image);
            confirm.set_task_info(confirm_task->name);
            confirmation = confirm.analyze();
            if (need_exit()) {
                return false;
            }
            if (confirmation_clicks > 0 && !confirmation) {
                if (!fast || ++absent_after_confirm >= 2) {
                    return true;
                }
                if (!sleep(ObservationDelay)) {
                    return false;
                }
                continue;
            }
            absent_after_confirm = 0;
        }

        if (confirmation) {
            if (confirmation_clicks == 0 || observed_at >= next_click) {
                // 最后一次点击也先观察完整一轮，确认提前消失时仍按成功处理。
                if (confirmation_clicks >= confirm_task->max_times) {
                    LogError << __FUNCTION__ << "Confirmation is still visible after" << confirmation_clicks
                             << "click(s)" << m_option_list[index].text;
                    save_img(image, "confirmation still visible");
                    return false;
                }
                LogInfo << __FUNCTION__ << "Confirming option" << index + 1 << m_option_list[index].text;
                if (!ctrler()->click(confirmation->rect)) {
                    return false;
                }
                ++confirmation_clicks;
                next_click = Clock::now() + ClickRetryDelay;
            }
        }
        else if (!option_clicked || observed_at >= next_click) {
            if (!update_view(image)) {
                return false;
            }

            // 每轮只推进一次定位，继续寻找同一目标；滑动和匹配不刷新点击计时。
            if (index < m_view_begin) {
                if (!move_backward()) {
                    return false;
                }
                continue;
            }
            if (index >= m_view_end) {
                if (!move_forward()) {
                    return false;
                }
                continue;
            }
            if (m_option_y_in_view[index] == UNDEFINED) {
                LogError << __FUNCTION__ << "Target option is missing within the visible range" << index + 1;
                continue;
            }
            if (!click_analyzed_option(index)) {
                return false;
            }
            option_clicked = true;
            next_click = Clock::now() + ClickRetryDelay;
        }
        if (!sleep(ObservationDelay)) {
            return false;
        }
    }
    return false;
}

bool asst::RoguelikeStageEncounterTaskPlugin::click_analyzed_option(size_t index)
{
    if (need_exit()) {
        return false;
    }

    LogInfo << __FUNCTION__ << "Clicking option" << index + 1 << m_option_list[index].text;
    if (m_config->get_theme() == RoguelikeTheme::JieGarden) {
        Rect click_rect = Task.get("JieGarden@RoguelikeEncounter-ClickOption")->specific_rect;
        click_rect.y = m_option_y_in_view[index];
        return ctrler()->click(click_rect);
    }

    const Rect& header_rect = m_option_rect_in_view[index];
    if (header_rect.x == UNDEFINED) {
        LogError << __FUNCTION__ << "BlackFlow option header is unavailable";
        return false;
    }
    const Point click_point {
        header_rect.x + header_rect.width / 2 + 100,
        header_rect.y + header_rect.height / 2,
    };
    return ctrler()->click(click_point);
}

cv::Mat asst::RoguelikeStageEncounterTaskPlugin::get_event_image()
{
    while (!need_exit()) {
        cv::Mat image = ctrler()->get_image();
        if (image.empty()) {
            LogError << __FUNCTION__ << "Failed to capture the encounter page";
            return {};
        }

        OCRer loading(image);
        loading.set_task_info("LoadingText");
        if (!loading.analyze()) {
            return image;
        }

        // 加载结束后只返回本次事件，由调用者继续观察确认或下一组选项。
        ProcessTask wait_task(*this, { std::string(EncounterLoadingCompletedTask) + "@LoadingText" });
        wait_task.set_reusable_image(image);
        if (!wait_task.run() || need_exit() || wait_task.get_last_task_name() != EncounterLoadingCompletedTask) {
            return {};
        }
    }
    return {};
}

void asst::RoguelikeStageEncounterTaskPlugin::reset_option_list_and_view_data()
{
    m_option_list.clear();
    reset_view();
}

void asst::RoguelikeStageEncounterTaskPlugin::report_analyzed_options()
{
    std::vector<json::value> options;

    Log.info("Analyzed Options");
    Log.info(std::string(40, '-'));
    Log.info(std::format("{:^9} | {}", "Enabled", "Text"));
    Log.info(std::string(40, '-'));
    for (const auto& [enabled, templ, text, merged_y] : m_option_list) {
        json::value option = json::object {
            { "enabled", enabled },
            { "text", text },
        };
        options.emplace_back(std::move(option));
        Log.info(std::format("{:^9} | {}", enabled ? "Y" : "N", text));
    }
    Log.info(std::string(40, '-'));

    json::value info = basic_info_with_what("RoguelikeEncounterOptions");
    info["details"]["options"] = std::move(options);
    callback(AsstMsg::SubTaskExtraInfo, info);
}

bool asst::RoguelikeStageEncounterTaskPlugin::update_view(const cv::Mat& image)
{
    LogTraceFunction;

    reset_view();
    cv::Mat img = image.empty() ? ctrler()->get_image() : image;
    if (img.empty() || need_exit()) {
        return false;
    }

    if (anchored_view_enabled(m_config->get_theme())) {
        update_anchored_view(img);
    }
    else {
        for (size_t i = 0; i < m_option_list.size() && !need_exit(); ++i) {
            if (const auto option_match = RoguelikeEncounterOptionAnalyzer::match_option(
                    m_config->get_theme(),
                    img,
                    m_option_list[i].templ)) {
                m_view_begin = std::min(m_view_begin, i);
                m_view_end = std::max(m_view_end, i + 1);
                m_option_y_in_view[i] = option_match->rect.y;
                m_option_rect_in_view[i] = option_match->rect;
            }
        }
    }

    LogInfo << __FUNCTION__ << std::format("| Current view is [{}, {}]", m_view_begin + 1, m_view_end);
    return !need_exit();
}

// 滑出画面的选项仍会在相似条带上取得过阈值的分数；只信任得分最高的一项，
// 其余选项按拼接图中的相对位置整体平移，落在搜索范围内才算可见。
void asst::RoguelikeStageEncounterTaskPlugin::update_anchored_view(const cv::Mat& image)
{
    const std::string& theme = m_config->get_theme();

    size_t anchor = m_option_list.size();
    Matcher::Result anchor_match;
    for (size_t i = 0; i < m_option_list.size() && !need_exit(); ++i) {
        const auto option_match = RoguelikeEncounterOptionAnalyzer::match_option(theme, image, m_option_list[i].templ);
        if (option_match && (anchor == m_option_list.size() || option_match->score > anchor_match.score)) {
            anchor = i;
            anchor_match = *option_match;
        }
    }
    if (anchor == m_option_list.size() || need_exit()) {
        return;
    }

    const int offset = anchor_match.rect.y - m_option_list[anchor].merged_y;
    const Rect roi = RoguelikeEncounterOptionAnalyzer::option_roi(theme, image.rows);
    for (size_t i = 0; i < m_option_list.size(); ++i) {
        Rect rect = anchor_match.rect;
        rect.y = m_option_list[i].merged_y + offset;
        if (rect.y < roi.y || rect.y + rect.height > roi.y + roi.height) {
            continue;
        }
        m_view_begin = std::min(m_view_begin, i);
        m_view_end = std::max(m_view_end, i + 1);
        m_option_y_in_view[i] = rect.y;
        m_option_rect_in_view[i] = rect;
    }

    LogInfo << __FUNCTION__ << "| Anchor option" << anchor + 1 << "score" << anchor_match.score << "offset" << offset;
}

void asst::RoguelikeStageEncounterTaskPlugin::reset_view()
{
    m_view_begin = m_option_list.size();
    m_view_end = 0;
    m_option_y_in_view.assign(m_option_list.size(), UNDEFINED);
    m_option_rect_in_view.assign(m_option_list.size(), Rect { UNDEFINED, UNDEFINED, 0, 0 });
}

bool asst::RoguelikeStageEncounterTaskPlugin::move_to_option_list_head()
{
    LogTraceFunction;

    return !need_exit() && ProcessTask(*this, { m_config->get_theme() + "@RoguelikeEncounter-InitialMoveUp" }).run() &&
           !need_exit();
}

bool asst::RoguelikeStageEncounterTaskPlugin::move_forward()
{
    LogTraceFunction;

    return !need_exit() && ProcessTask(*this, { m_config->get_theme() + "@RoguelikeEncounter-MoveDown" }).run() &&
           !need_exit();
}

bool asst::RoguelikeStageEncounterTaskPlugin::move_backward()
{
    LogTraceFunction;

    return !need_exit() && ProcessTask(*this, { m_config->get_theme() + "@RoguelikeEncounter-MoveUp" }).run() &&
           !need_exit();
}

std::optional<std::string>
    asst::RoguelikeStageEncounterTaskPlugin::continue_blackflow_event(const Config::RoguelikeEvent& event)
{
    ProcessTask continuation(*this, { std::string(BlackFlowContinueTask) });
    if (!continuation.run() || need_exit()) {
        return std::nullopt;
    }

    const std::string& last_task = continuation.get_last_task_name();
    if (last_task == BlackFlowContinueMapReadyTask) {
        set_blackflow_result(BlackFlowStagesTask);
        return std::nullopt;
    }
    if (last_task != BlackFlowContinueOptionsReadyTask) {
        LogError << "Continuous encounter did not reach another option page or the map" << event.name << last_task;
        return std::nullopt;
    }

    OCRer title(ctrler()->get_image());
    title.set_task_info(std::string(BlackFlowTitleOcrTask));
    title.set_required({ event.name });
    if (!title.analyze() || title.get_result().empty() || title.get_result().front().text != event.name) {
        LogError << "Continuous encounter title changed or could not be recognized" << event.name;
        return std::nullopt;
    }
    return event.name;
}

std::optional<std::string> asst::RoguelikeStageEncounterTaskPlugin::next_event(const Config::RoguelikeEvent& event)
{
    LogTraceFunction;

    if (event.next_event.empty()) {
        return std::nullopt;
    }
    if (m_config->get_theme() == RoguelikeTheme::JieGarden) {
        return next_jiegarden_event(event);
    }

    const auto& task = Task.get("Roguelike@StageEncounterJudgeClick");
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 2; ++j) {
            ctrler()->click(task->specific_rect);
            sleep(500);
        }
        if (hp(ctrler()->get_image()) >= 0) {
            Log.debug("HP restored, going to next_event:", event.next_event);
            // 多点一次，确保选项恢复
            ctrler()->click(task->specific_rect);
            sleep(500);
            return event.next_event;
        }
    }

    return std::nullopt;
}

std::optional<std::string>
    asst::RoguelikeStageEncounterTaskPlugin::next_jiegarden_event(const Config::RoguelikeEvent& event)
{
    // 保留原有三轮、每轮两次的叙述推进次数，每次点击前检查下一组选项。
    constexpr int MaxAdvanceClicks = 3 * 2;
    const auto click_task = Task.get("Roguelike@StageEncounterJudgeClick");
    for (int clicks = 0; clicks <= MaxAdvanceClicks && !need_exit(); ++clicks) {
        const cv::Mat image = get_event_image();
        if (image.empty() || need_exit()) {
            return std::nullopt;
        }

        Matcher options(image);
        options.set_task_info("JieGarden@RoguelikeEncounterOptionAnalyzer-OptionHeaderBar");
        if (options.analyze()) {
            return event.next_event;
        }
        Matcher map(image);
        map.set_task_info("Roguelike@TutorialButton");
        if (map.analyze() || clicks == MaxAdvanceClicks) {
            return std::nullopt;
        }
        if (need_exit() || !ctrler()->click(click_task->specific_rect) || !sleep(500)) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

bool asst::RoguelikeStageEncounterTaskPlugin::save_img(const cv::Mat& image, const std::string_view description)
{
    return utils::save_debug_image(image, utils::path("debug") / "roguelike" / "encounter", true, description);
}
