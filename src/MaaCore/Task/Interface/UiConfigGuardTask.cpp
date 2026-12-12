#include "UiConfigGuardTask.h"

#include <algorithm>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Status.h"
#include "Task/Interface/SwitchThemeTask.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/OCRer.h"

asst::UiConfigGuardTask::UiConfigGuardTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType)
{
    LogTraceFunction;
}

bool asst::UiConfigGuardTask::set_params(const json::value& params)
{
    LogTraceFunction;

    const std::string mode = params.get("mode", std::string("save"));
    if (mode == "save") {
        m_mode = Mode::Save;
    }
    else if (mode == "restore") {
        m_mode = Mode::Restore;
    }
    else {
        LogError << __FUNCTION__ << "| unknown mode:" << mode;
        return false;
    }

    m_fallback_theme = params.get("theme", std::string());
    utils::string_trim(m_fallback_theme);
    m_fallback_random.reset();
    if (params.contains("random")) {
        m_fallback_random = params.get("random", false);
    }
    return true;
}

std::optional<std::string> asst::UiConfigGuardTask::get_saved(const std::string& key) const
{
    auto value = status()->get_properties(key);
    if (!value || value->empty()) {
        return std::nullopt;
    }
    return value;
}

bool asst::UiConfigGuardTask::run()
{
    LogTraceFunction;

    if (!m_enable) {
        LogInfo << __FUNCTION__ << "| task disabled, pass";
        return true;
    }

    // 本任务只是保护性的附加步骤，任何一步失败都不应让整个任务队列判失败
    if (m_mode == Mode::Save) {
        save();
    }
    else {
        restore();
    }
    return !need_exit();
}

bool asst::UiConfigGuardTask::save()
{
    LogTraceFunction;

    // 上一轮保存后没来得及恢复（中途停止、崩溃），此时界面上已是被改过的状态，
    // 不能再读一遍覆盖掉，沿用先前记下的值，只确保随机轮换处于关闭
    std::string theme = get_saved(ThemeKey).value_or(m_fallback_theme);
    std::optional<bool> random = m_fallback_random;
    if (auto random_str = get_saved(RandomKey)) {
        random = *random_str == "1";
    }
    const bool reuse_previous = !theme.empty() || random.has_value();
    if (reuse_previous) {
        LogInfo << __FUNCTION__ << "| reuse previous unrestored record, theme:" << theme
                << "random:" << random.value_or(false);
    }

    if (!open_side_panel()) {
        LogWarn << __FUNCTION__ << "| side panel not found, maybe the old outfit panel, skip";
        callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("UiConfigGuardUnsupported"));
        return_home();
        return false;
    }

    if (theme.empty()) {
        theme = read_theme_name();
    }
    if (theme.empty()) {
        // 读不到主题名，结束时就无法切回原主题；此时也不去动随机轮换，本轮放弃保护
        LogWarn << __FUNCTION__ << "| theme name unknown, skip";
        return_home();
        callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("UiConfigGuardSaveFailed"));
        return false;
    }

    std::optional<bool> random_on;
    if (open_config_page()) {
        random_on = is_random_on();
    }
    else {
        LogWarn << __FUNCTION__ << "| config page not found";
    }
    if (!random_on) {
        // 开关状态未知时不点它，也不把未知当成关闭记下来；沿用的旧记录保持不变，下一轮仍可恢复
        LogWarn << __FUNCTION__ << "| random switch state unknown, skip";
        return_home();
        callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("UiConfigGuardSaveFailed"));
        return false;
    }
    if (!random) {
        random = *random_on;
    }

    // 接下来可能会点随机轮换开关，先把记录写下，即使后面失败，恢复时也能把开关打开
    status()->set_properties(ThemeKey, theme);
    status()->set_properties(RandomKey, *random ? "1" : "0");

    bool random_off = !*random_on;
    bool random_turned_off = false;
    if (*random_on) {
        random_turned_off = set_random(false);
        random_off = random_turned_off;
    }
    const bool home_ok = return_home();
    const bool ok = random_off && home_ok;

    LogInfo << __FUNCTION__ << "| saved, theme:" << theme << "random:" << *random << "random off:" << random_off
            << "home:" << home_ok;
    // 失败时也带上记录，GUI 据此持久化，下一轮还能恢复
    json::value info = basic_info_with_what(ok ? "UiConfigGuardSaved" : "UiConfigGuardSaveFailed");
    info["details"]["theme"] = theme;
    info["details"]["random"] = *random;
    info["details"]["random_turned_off"] = random_turned_off;
    callback(AsstMsg::SubTaskExtraInfo, info);
    return ok;
}

bool asst::UiConfigGuardTask::restore()
{
    LogTraceFunction;

    std::string theme = get_saved(ThemeKey).value_or(m_fallback_theme);
    bool random = m_fallback_random.value_or(false);
    if (auto random_str = get_saved(RandomKey)) {
        random = *random_str == "1";
    }

    if (theme.empty() && !random) {
        LogInfo << __FUNCTION__ << "| nothing to restore";
        callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("UiConfigGuardNothingToRestore"));
        return true;
    }

    bool theme_ok = true;
    if (!theme.empty()) {
        // 先看一眼当前主题，没被换掉就不必进主题列表翻找
        std::string current;
        if (open_side_panel()) {
            current = read_theme_name();
        }
        if (current != theme) {
            LogInfo << __FUNCTION__ << "| current theme" << current << "differs from saved" << theme
                    << ", switching back";
            return_home();
            SwitchThemeTask switch_task(m_callback, m_inst);
            switch_task.set_task_id(m_task_id);
            json::value params;
            params["themes"] = json::array { theme };
            theme_ok = switch_task.set_params(params) && switch_task.run();
        }
    }

    if (need_exit()) {
        return false;
    }

    bool random_ok = true;
    if (random) {
        random_ok = open_side_panel() && open_config_page() && set_random(true);
    }
    // 回不到主界面时后续任务会从错误的界面开始，同样按失败处理并保留记录
    const bool home_ok = return_home();

    if (!theme_ok || !random_ok || !home_ok) {
        // 不清除记录，下一轮还能接着恢复
        json::value info = basic_info_with_what("UiConfigGuardRestoreFailed");
        info["details"]["theme"] = theme;
        info["details"]["random"] = random;
        callback(AsstMsg::SubTaskExtraInfo, info);
        return false;
    }

    status()->set_properties(ThemeKey, std::string());
    status()->set_properties(RandomKey, std::string());
    json::value info = basic_info_with_what("UiConfigGuardRestored");
    info["details"]["theme"] = theme;
    info["details"]["random"] = random;
    callback(AsstMsg::SubTaskExtraInfo, info);
    return true;
}

bool asst::UiConfigGuardTask::open_side_panel()
{
    if (!ProcessTask(*this, { "UiConfigGuardBegin" }).run()) {
        return false;
    }
    // Begin 链在旧版面板上点几次切换按钮后也会正常结束，这里再确认一次侧边栏确实展开了
    return ProcessTask(*this, { "UiConfigGuardSidePanel" }).set_retry_times(3).run();
}

std::string asst::UiConfigGuardTask::read_theme_name()
{
    // 不同客户端 / 界面缩放下侧边栏大小不同，主题名位置会上下左右漂移（模拟器上比 PC 端大一圈），
    // 且 PC 端同一行右侧紧挨着 ｢好友｣ 按钮的 Friends 字样，固定小 roi 两边无法兼顾。
    // 因此在较大区域内做带检测的 OCR：丢掉不含中文的（Friends / BREAKING NEWS 等）、低分的和已知按钮文字，
    // 剩下的取最靠右的一条——主题名在缩略图右下角右对齐
    OCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info("UiConfigGuardThemeName");
    const auto results = analyzer.analyze();

    const auto has_non_ascii = [](const std::string& text) {
        return std::ranges::any_of(text, [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
    };
    const OCRer::Result* best = nullptr;
    if (results) {
        for (const auto& res : *results) {
            if (res.score < ThemeNameMinScore || !has_non_ascii(res.text) || res.text == "主题" || res.text == "好友") {
                continue;
            }
            if (!best || res.rect.x + res.rect.width > best->rect.x + best->rect.width) {
                best = &res;
            }
        }
    }
    if (!best) {
        LogWarn << __FUNCTION__ << "| failed to read theme name";
        analyzer.save_img(utils::path("debug") / utils::path("uiConfigGuard"));
        return {};
    }
    std::string name = best->text;
    utils::string_trim(name);
    LogInfo << __FUNCTION__ << "| current theme name:" << name;
    return name;
}

bool asst::UiConfigGuardTask::open_config_page()
{
    if (ProcessTask(*this, { "UiConfigGuardConfigPage" }).set_retry_times(0).run()) {
        return true;
    }
    return ProcessTask(*this, { "UiConfigGuardOpenConfigPage" }).set_retry_times(5).run();
}

std::optional<bool> asst::UiConfigGuardTask::is_random_on()
{
    const cv::Mat image = ctrler()->get_image();
    if (image.empty()) {
        return std::nullopt;
    }
    const Rect roi = Task.get("UiConfigGuardRandomSwitch")->roi;
    const cv::Rect cv_roi = make_rect<cv::Rect>(roi) & cv::Rect(0, 0, image.cols, image.rows);
    if (cv_roi.area() == 0) {
        return std::nullopt;
    }

    cv::Mat hsv;
    cv::cvtColor(image(cv_roi), hsv, cv::COLOR_BGR2HSV);
    cv::Mat mask;
    cv::inRange(
        hsv,
        cv::Scalar(RandomOnHueLow, RandomOnSatLow, RandomOnValLow),
        cv::Scalar(RandomOnHueHigh, 255, 255),
        mask);
    const double ratio = static_cast<double>(cv::countNonZero(mask)) / static_cast<double>(cv_roi.area());
    LogInfo << __FUNCTION__ << "| random switch blue ratio:" << ratio;
    return ratio >= RandomOnRatioThreshold;
}

bool asst::UiConfigGuardTask::set_random(bool on)
{
    // 点击后游戏会弹 ｢正在提交反馈至神经｣ 同步，开关画面可能好几秒才变；
    // 每次点击后先轮询等画面变化，确认没变再点，避免连点两次又把开关切回去
    constexpr int MaxClicks = 2;
    constexpr int PollTimes = 8;
    constexpr int PollIntervalMs = 1000;

    auto state = is_random_on();
    for (int click = 0; click < MaxClicks; ++click) {
        if (!state || need_exit()) {
            return false;
        }
        if (*state == on) {
            LogInfo << __FUNCTION__ << "| random switch is" << (on ? "on" : "off");
            return true;
        }
        ProcessTask(*this, { "UiConfigGuardRandomSwitch" }).run();
        for (int poll = 0; poll < PollTimes; ++poll) {
            state = is_random_on();
            if (!state || *state == on || need_exit()) {
                break;
            }
            sleep(PollIntervalMs);
        }
    }
    return state.value_or(!on) == on;
}

bool asst::UiConfigGuardTask::return_home()
{
    return ProcessTask(*this, { "UiConfigGuardReturnHome" }).run();
}
