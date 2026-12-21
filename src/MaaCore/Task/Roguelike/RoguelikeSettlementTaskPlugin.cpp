#include "RoguelikeSettlementTaskPlugin.h"

#include <chrono>

#include "Config/GeneralConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/ImageIo.h"
#include "Utils/DebugImageHelper.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"
#include "Vision/RegionOCRer.h"

// Android Back is KEYCODE_BACK (4), not KEYCODE_ESCAPE (111).
// Maatouch supports native Android key injection; unknown controllers use the old UI path.
static bool local_blackflow_back(asst::Controller* controller)
{
    using asst::ControllerType;
    using asst::InputEvent;
    if (controller == nullptr) {
        return false;
    }
    const auto type = controller->get_controller_type();
    if (type != ControllerType::Maatouch && type != ControllerType::MaaFwAdb && type != ControllerType::ModAvd) {
        return false;
    }
    InputEvent down;
    down.type = InputEvent::Type::KEY_DOWN;
    down.keycode = 4;
    InputEvent wait;
    wait.type = InputEvent::Type::WAIT_MS;
    wait.milisec = 50;
    InputEvent up;
    up.type = InputEvent::Type::KEY_UP;
    up.keycode = 4;
    InputEvent commit;
    commit.type = InputEvent::Type::COMMIT;
    if (!controller->inject_input_event(down)) {
        return false;
    }
    const bool held = controller->inject_input_event(wait);
    const bool released = controller->inject_input_event(up);
    const bool committed = controller->inject_input_event(commit);
    return held && released && committed;
}

bool asst::RoguelikeSettlementTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    const auto task_name = details.get("details", "task", "");
    const RoguelikeMode mode = m_config->get_mode();
    const bool report_settlement = mode == RoguelikeMode::Exp || mode == RoguelikeMode::BlackFlowBabyAnimal ||
                                   mode == RoguelikeMode::BlackFlowStartRun;
    if (task_name.ends_with("Roguelike@GamePass")) {
        m_game_pass = true;
        return report_settlement;
    }
    else if (task_name.ends_with("Roguelike@MissionFailedFlag2")) {
        m_game_pass = false;
        return report_settlement;
    }
    else {
        return false;
    }
}

bool asst::RoguelikeSettlementTaskPlugin::_run()
{
    LogTraceFunction;
    const auto& task = Task.get("RoguelikeSettlementConfirm");
    auto json_msg = basic_info_with_what("RoguelikeSettlement");
    json_msg["details"]["game_pass"] = m_game_pass;

    const auto fast_marker = Task.get("BlackFlow@Roguelike@StageEncounterJudgeClick2");
    if (!m_game_pass && m_config->get_theme() == RoguelikeTheme::BlackFlow &&
        m_config->get_mode() == RoguelikeMode::BlackFlowStartRun && fast_marker != nullptr &&
        fast_marker->pre_delay == 0 && !need_exit()) {
        const auto entrance_visible = [](const cv::Mat& frame) {
            if (frame.empty()) {
                return false;
            }
            Matcher start(frame);
            start.set_task_info("BlackFlow@Roguelike@StartExplore");
            if (start.analyze()) {
                return true;
            }
            OCRer cd(frame);
            cd.set_task_info("BlackFlow@Roguelike@StartExploreCD");
            return cd.analyze().has_value();
        };
        const auto report_skip = [&] {
            auto cb = basic_info_with_what("BlackFlowSettlementSkipped");
            cb["details"]["reason"] = "returned_to_explore_entry";
            callback(AsstMsg::SubTaskExtraInfo, cb);
            Log.info("BlackFlow settlement fast Back confirmed exploration entry");
        };
        // The exploration review and the numerical settlement share the failure title.
        // Review advances by tapping; only the numerical page gets an Android Back.
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        auto last_action = Clock::time_point::min();
        int taps = 0;
        int backs = 0;
        const auto tap_rect = Task.get("Roguelike@ClickToStartPoint")->specific_rect;
        while (!need_exit() && Clock::now() < deadline) {
            const auto frame = ctrler()->get_image();
            if (entrance_visible(frame)) {
                report_skip();
                return true;
            }
            if (!frame.empty() && (taps + backs == 0 || Clock::now() - last_action >= std::chrono::milliseconds(700))) {
                Matcher title(frame);
                title.set_task_info("BlackFlow@Roguelike@MissionFailedFlag2");
                Matcher confirm(frame);
                confirm.set_task_info("BlackFlow@RoguelikeSettlementConfirm");
                const auto confirm_result = confirm.analyze();
                const bool title_ready = title.analyze().has_value();
                OCRer stats(frame);
                stats.set_task_info("BlackFlow@Roguelike@LocalFastSettlementStats");
                const bool stats_ready = title_ready && stats.analyze().has_value();
                if ((confirm_result || stats_ready) && backs == 0 && !need_exit()) {
                    if (local_blackflow_back(ctrler().get())) {
                        ++backs;
                        last_action = Clock::now();
                        Log.info("BlackFlow settlement Android Back", backs, "statistics_page");
                        continue;
                    }
                }
                if ((title_ready || confirm_result) && taps < 3 && !need_exit()) {
                    if (!ctrler()->click(confirm_result ? confirm_result->rect : tap_rect)) {
                        break;
                    }
                    ++taps;
                    last_action = Clock::now();
                    Log.info(
                        "BlackFlow settlement tap",
                        taps,
                        confirm_result ? "confirm" : (stats_ready ? "statistics_fallback" : "review"));
                }
            }
            if (!sleep(150)) {
                return true;
            }
        }
        if (need_exit()) {
            return true;
        }
        // Do not OCR score/EXP on a page already changed by Back. The original
        // entry/cooldown/click-to-start task list remains the bounded recovery path.
        Log.info("BlackFlow settlement quick entry not yet confirmed; return to native entry recognition", taps, backs);
        return true;
    }

    sleep(task->special_params[0]);
    if (m_game_pass) {
        save_img(ctrler()->get_image(), utils::path("achievement") / utils::path("roguelike"), "Page1");
    }

    const auto& rect = Task.get("Roguelike@ClickToStartPoint")->specific_rect;
    ctrler()->click(rect);
    sleep(task->pre_delay);

    if (!wait_for_whole_page()) {
        Log.error(__FUNCTION__, "wait for whole page failed");
        save_img(ctrler()->get_image(), utils::path("debug") / utils::path("roguelike"), "Page2_Error");
        return true;
    }
    sleep(task->post_delay);
    auto image = ctrler()->get_image();

    if (m_game_pass) {
        save_img(image, utils::path("achievement") / utils::path("roguelike"), "Page2");
    }
    get_settlement_info(json_msg, image);
    callback(AsstMsg::SubTaskExtraInfo, json_msg);
    return true;
}

bool asst::RoguelikeSettlementTaskPlugin::get_settlement_info(json::value& info, const cv::Mat& image)
{
    const auto& number_replace = Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map;
    const auto& append_data = [&](std::string task_name, const std::string& ocr_result) {
        int num = -1;
        if (!utils::chars_to_number(ocr_result, num)) {
            Log.error(__FUNCTION__, "convert str to int failed, task:", task_name, ", string:", ocr_result);
            return;
        }

        utils::tolowers(task_name);
        info["details"][task_name] = num;
    };

    auto analyze_battle_data = [&](const std::string& task_name) {
        RegionOCRer ocr(image);
        ocr.set_task_info("RoguelikeSettlementOcr-" + task_name);
        ocr.set_bin_threshold(0, 160);
        auto merge_map = number_replace;
        merge_map.emplace_back("[^\\d]+", "");
        ocr.set_replace(merge_map);
        if (!ocr.analyze()) {
            Log.error(__FUNCTION__, "analyze battle data failed, task:", task_name);
            return;
        }
        append_data(task_name, ocr.get_result().text);
    };

    auto analyze_text_data = [&](const std::string& task_name, bool is_number) {
        RegionOCRer ocr(image);
        ocr.set_task_info(m_config->get_theme() + "@RoguelikeSettlementOcr-" + task_name);
        ocr.set_bin_threshold(50, 255);
        const auto& task_replace = Task.get<OcrTaskInfo>("RoguelikeSettlementOcr-" + task_name)->replace_map;
        auto merge_map = number_replace;
        std::ranges::copy(task_replace, std::back_inserter(merge_map));
        ocr.set_replace(merge_map);
        if (!ocr.analyze()) {
            Log.error(__FUNCTION__, "analyze battle data failed, task:", task_name);
            return;
        }

        if (is_number) {
            append_data(task_name, ocr.get_result().text);
        }
        else {
            std::string tag = task_name;
            utils::tolowers(tag);
            info["details"][tag] = ocr.get_result().text;
        }
    };

    static const auto& battle_tasks =
        std::vector<std::string> { "Floor", "Step", "Combat", "Recruit", "Collection", "BOSS", "Emergency" };
    static const auto& text_tasks = std::vector<std::pair<std::string, bool>> { { "Difficulty", true },
                                                                                { "Score", true },
                                                                                { "Exp", false },
                                                                                { "Skill", false } };

    std::ranges::for_each(battle_tasks, analyze_battle_data);

    using Theme = RoguelikeTheme;
    for (const auto& [task, is_number] :
         text_tasks | std::views::take(m_config->get_theme() == Theme::Phantom ? 3 : 4)) {
        analyze_text_data(task, is_number);
    }

    return true;
}

bool asst::RoguelikeSettlementTaskPlugin::wait_for_whole_page()
{
    int retry = 0;
    cv::Mat image;
    do {
        image = ctrler()->get_image();
        Matcher matcher(image);
        matcher.set_task_info(m_config->get_theme() + "@RoguelikeSettlementConfirm");
        if (matcher.analyze()) {
            return true;
        }
        Log.error(__FUNCTION__, "RoguelikeSettlementConfirm match failed, retry:", retry);
        ++retry;
        sleep(Config.get_options().task_delay);
    } while (!need_exit() && retry < 20);
    return false;
}

void asst::RoguelikeSettlementTaskPlugin::save_img(
    const cv::Mat& image,
    const std::filesystem::path& relative_dir,
    std::string suffix)
{
    utils::save_debug_image(image, relative_dir, true, "", suffix);
}
