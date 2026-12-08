#include "FightTimesTaskPlugin.h"

#include "Config/GeneralConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/ImageIo.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Utils/DebugImageHelper.hpp"
#include "Vision/Matcher.h"
#include "Vision/MultiMatcher.h"
#include "Vision/RegionOCRer.h"

bool asst::FightTimesTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    const std::string task = details.get("details", "task", "");
    if (/* task.ends_with("MedicineConfirm") 走插件调用 */ task.ends_with("StoneConfirm")) {
        m_has_used_medicine = true;
    }
    else if (task.ends_with("StartButton2")) {
        m_has_used_medicine = false;
    }
    else if (task.ends_with("CloseStonePage")) {
        m_is_medicine_exhausted = true;
    }
    else if (task.ends_with("EndOfAction") || task.ends_with("EndOfActionAnnihilation")) {
        m_fight_times += m_series_current;
    }
    else if (task.ends_with("StartButton1")) {
        return true;
    }
    else if (task.ends_with("Stop") && details.get("pre_task", "").ends_with("StartButton1")) {
        // 次数达限, 由其他插件触发
        return true;
    }
    return false;
}

bool asst::FightTimesTaskPlugin::run()
{
    const bool ok = AbstractTaskPlugin::run();
    if (!ok && ctrler()->get_scale_size().first > WindowWidthDefault) {
        // ProcessTask invokes plugins for their side effects. A failed run alone
        // does not cancel the pending StartButton1 click.
        LogError << "Stopping before battle: could not verify repeat count on a wide window";
        m_task_ptr->set_enable(false);
    }
    return ok;
}

bool asst::FightTimesTaskPlugin::_run()
{
    LogTraceFunction;
    json::value sanity_info = basic_info_with_what("SanityBeforeStage");
    json::value fight = basic_info_with_what("FightTimes");
    sanity_info["details"]["report_time"] = MAA_NS::format_now();
    // {"sanity_current": 100, "sanity_max": 135, "report_time": "2023-09-01 09:31:53.527"}
    auto image = ctrler()->get_image();
    auto sanity = analyze_sanity_remain(image);
    if (!sanity) {
        Log.error(__FUNCTION__, "unable to analyze sanity");
        callback(AsstMsg::SubTaskExtraInfo, sanity_info);
        callback(AsstMsg::SubTaskExtraInfo, fight);
        return false;
    }
    sanity_info["details"]["current_sanity"] = sanity->current;
    sanity_info["details"]["max_sanity"] = sanity->max;
    callback(AsstMsg::SubTaskExtraInfo, sanity_info);

    fight["details"]["times_finished"] = m_fight_times;
    if (m_fight_times >= m_fight_times_max) {
        m_task_ptr->set_enable(false); // 战斗次数已达上限
        Log.info(__FUNCTION__, "fight times reached max");
        fight["details"]["finished"] = true;
        callback(AsstMsg::SubTaskExtraInfo, fight);
        return true;
    }

    auto sanity_cost = analyze_sanity_cost(image);
    auto series = analyze_stage_series(image);
    if (sanity_cost.value_or(-1) < 0 || (series && (*series < 1 || *series > 10))) [[unlikely]] {
        Log.error(__FUNCTION__, "unable to analyze sanity cost or series");
        callback(AsstMsg::SubTaskExtraInfo, fight);
        return false;
    }
    if (!series && image.cols > WindowWidthDefault) {
        LogError << "Cannot verify current repeat count";
        return false;
    }
    if (!series) { // 默认代理倍率为1, 部分关卡不支持代理倍率
        m_series_current = 1;
        fight["details"]["series"] = 1;
        fight["details"]["sanity_cost"] = *sanity_cost;
        Log.info(__FUNCTION__, "series not support");
        callback(AsstMsg::SubTaskExtraInfo, fight);
        return true;
    }

    const auto& flag_task = Task.get("FightSeries-OldMethodFlag");
    bool is_new_series_list = flag_task == nullptr;

    if (m_series == -1) { // 禁用切换
    }
    else if (m_series == 0) {
        const bool wide_window = image.cols > WindowWidthDefault;
        const auto selected = is_new_series_list ? change_series_new(sanity->current, *sanity_cost, *series)
                                                 : change_series(sanity->current, *sanity_cost, *series);
        if (!selected && wide_window) {
            LogError << "Cannot select automatic repeat count";
            return false;
        }
        if (selected) {
            // 调整完代理倍率后，获取当前的理智消耗及代理倍率
            image = ctrler()->get_image();
            sanity_cost = analyze_sanity_cost(image);
            series = analyze_stage_series(image);
            if (sanity_cost.value_or(-1) < 0 || !series || *series < 1 || *series > 10) [[unlikely]] {
                Log.error(__FUNCTION__, "unable to analyze sanity cost or series");
                callback(AsstMsg::SubTaskExtraInfo, fight);
                return false;
            }
            if (wide_window && series != selected) {
                LogError << "Automatic repeat count did not match selection" << *selected << *series;
                return false;
            }
        }
    }
    else if (m_series > 0 && m_series < 11 && *series != m_series) {
        auto ret = is_new_series_list ? select_series_new(m_series) : select_series(m_series);
        if (ret) {
            image = ctrler()->get_image();
            sanity_cost = analyze_sanity_cost(image);
            series = analyze_stage_series(image);
            if (sanity_cost.value_or(-1) < 0 || !series || *series < 1 || *series > 10) [[unlikely]] {
                Log.error(__FUNCTION__, "unable to analyze sanity cost or series");
                callback(AsstMsg::SubTaskExtraInfo, fight);
                return false;
            }
        }
    }

    if (image.cols > WindowWidthDefault && m_series > 0 && *series != m_series) {
        LogError << "Requested repeat count was not selected" << m_series << *series;
        return false;
    }

    // 连续战斗次数+当前战斗次数 <= 最大战斗次数
    m_series_current = *series;
    fight["details"]["series"] = *series;
    fight["details"]["sanity_cost"] = *sanity_cost;

    if (m_fight_times + *series > m_fight_times_max) {
        m_task_ptr->set_enable(false); // 战斗次数超过上限
        Log.info(__FUNCTION__, "fight times reached max");
        fight["details"]["finished"] = true;
    }
    callback(AsstMsg::SubTaskExtraInfo, fight);
    return true;
}

bool asst::FightTimesTaskPlugin::open_series_list(const cv::Mat& image)
{
    if (!ProcessTask(*this, { "FightSeries-Opened", "FightSeries-Open" })
             .set_reusable_image(image)
             .set_retry_times(10)
             .run()) {
        Log.error(__FUNCTION__, "unable to open series list");
        const auto relative_dir = utils::path("debug") / utils::path("fightSeries");
        utils::save_debug_image(image, relative_dir, true, "reusable image");
        utils::save_debug_image(ctrler()->get_image(), relative_dir, true, "current screenshot");

        return false;
    }

    return true;
}

void asst::FightTimesTaskPlugin::close_series_list(const cv::Mat& image)
{
    ProcessTask(*this, { "FightSeries-CloseList" }).set_reusable_image(image).run();
}

std::optional<int> asst::FightTimesTaskPlugin::change_series(int sanity_current, int sanity_cost, int series)
{
    int fight_times_remain = std::min(m_fight_times_max - m_fight_times, 6);
    if (!m_has_used_medicine && !m_is_medicine_exhausted) {
        if (fight_times_remain != series) {
            return select_series(false); // 调整到剩余次数
        }
        return series;
    }

    if (m_has_used_medicine) {               // 用过药品, 认为已选择最大可用次数
        if (sanity_cost <= sanity_current) { // 吃药前一般选择最大可用次数, 吃完药已经够理智了
            return series;
        }
        // 吃药后理智超限, 减少了吃药量, 选择剩余次数
    }

    auto ret = select_series(true);
    if (!ret && m_is_medicine_exhausted) { // 药品用完, 且没有次数可用, 理智作战结束
        m_task_ptr->set_enable(false);
    }
    else if (!ret) {
        ret = select_series(1) ? 1 : std::optional<int>();
    }
    return ret;
}

std::optional<int> asst::FightTimesTaskPlugin::change_series_new(int sanity_current, int sanity_cost, int series)
{
    int fight_times_remain = std::min(m_fight_times_max - m_fight_times, m_series_max);
    if (!m_has_used_medicine && !m_is_medicine_exhausted) {
        if (fight_times_remain != series) { // 调整到剩余次数
            return select_series_new(fight_times_remain) ? std::make_optional(fight_times_remain) : std::nullopt;
        }
        return series;
    }

    if (m_has_used_medicine) {               // 用过药品, 认为已选择最大可用次数
        if (sanity_cost <= sanity_current) { // 吃药前一般选择最大可用次数, 吃完药已经够理智了
            return series;
        }
        // 吃药后理智超限, 减少了吃药量, 选择剩余次数
    }
    int cost = sanity_cost / series;
    if (cost <= 0) { // OCR 误识别导致单次理智消耗为 0，避免后续 target_times 除零
        LogWarn << __FUNCTION__ << "invalid sanity cost per time, skip change_series_new";
        // 未做任何调整，返回 nullopt 让调用方沿用当前倍率继续战斗
        return std::nullopt;
    }
    auto target_times = std::clamp(sanity_current / cost, 1, fight_times_remain);
    LogInfo << __FUNCTION__ << "sanity_current:" << sanity_current << ", sanity_cost:" << sanity_cost
            << ", series:" << series << ", stage sanity cost per time:" << cost << ", target_times:" << target_times;
    if (target_times == series) {
        return series;
    }
    std::optional<int> ret = select_series_new(target_times) ? target_times : std::optional<int>();
    if (!ret && m_is_medicine_exhausted) { // 药品用完, 且没有次数可用, 理智作战结束
        m_task_ptr->set_enable(false);
    }
    else if (!ret) {
        ret = select_series_new(1) ? 1 : std::optional<int>();
    }
    return ret;
}

std::optional<int> asst::FightTimesTaskPlugin::select_series(bool available_only)
{
    if (!open_series_list()) {
        return std::nullopt;
    }
    int fight_times_remain = std::min(m_fight_times_max - m_fight_times, 6);
    auto image = ctrler()->get_image();
    auto list = analyze_series_list(image);
    if (list.empty()) {
        close_series_list();
        Log.error(__FUNCTION__, "unable to analyze series list");
        return std::nullopt;
    }
    for (const auto& item : list) {
        if (item.times > fight_times_remain) {
            continue;
        }

        if (!available_only || item.status == asst::FightSeriesListItem::Status::Available) {
            ctrler()->click(item.rect);
            sleep(Config.get_options().task_delay);
            return item.times;
        }
    }
    close_series_list();
    LogInfo << __FUNCTION__ << "no available series found";
    return std::nullopt;
}

std::optional<int> asst::FightTimesTaskPlugin::select_series_new(bool available_only)
{
    if (!open_series_list()) {
        return std::nullopt;
    }
    int fight_times_remain = std::min(m_fight_times_max - m_fight_times, 10);
    auto image = ctrler()->get_image();
    auto list = analyze_series_list_new(image);
    if (list.empty()) {
        close_series_list();
        Log.error(__FUNCTION__, "unable to analyze series list");
        return std::nullopt;
    }
    for (const auto& item : list) {
        if (item.times > fight_times_remain) {
            continue;
        }

        if (!available_only || item.status == asst::FightSeriesListItem::Status::Available) {
            ctrler()->click(item.rect);
            sleep(Config.get_options().task_delay);
            return item.times;
        }
    }
    close_series_list();
    LogInfo << __FUNCTION__ << "no available series found";
    return std::nullopt;
}

bool asst::FightTimesTaskPlugin::select_series(int times)
{
    if (!open_series_list()) {
        return false;
    }

    auto image = ctrler()->get_image();
    auto list = analyze_series_list(image);
    if (list.empty()) {
        close_series_list();
        Log.error(__FUNCTION__, "unable to analyze series list");
        return false;
    }
    for (const auto& item : list) {
        if (item.times == times) {
            ctrler()->click(item.rect);
            sleep(Config.get_options().task_delay);
            return true;
        }
    }
    close_series_list();
    Log.error(__FUNCTION__, "no available series found");
    return false;
}

bool asst::FightTimesTaskPlugin::select_series_new(int times)
{
    if (!open_series_list()) {
        return false;
    }

    auto image = ctrler()->get_image();
    auto list = analyze_series_list_new(image);
    if (list.empty()) {
        close_series_list();
        Log.error(__FUNCTION__, "unable to analyze series list");
        return false;
    }
    const auto reanalyze = [&]() {
        image = ctrler()->get_image();
        list = analyze_series_list_new(image);
        if (list.empty()) {
            close_series_list();
            Log.error(__FUNCTION__, "unable to analyze series list");
            return false;
        }
        return true;
    };
    static auto range_out = [](int value, int min, int max) {
        if (value < min) {
            return value - min;
        }
        if (value > max) {
            return value - max;
        }
        return 0;
    };

    // The repeat-count menu is attached to the right edge of the stage panel.
    const auto swipe_list = [&](const auto& task) {
        Rect from = task->specific_rect;
        Rect to = task->rect_move;
        const int offset = image.cols - WindowWidthDefault;
        from.x += offset;
        to.x += offset;
        ctrler()->swipe(from, to, 300, SwipeExtraDirection::None, 3.7, 0.1);
    };
    const int retry_times = 5;
    const int quick_dist = 4; // 快速滑动的阈值, 超过这个阈值就滑动, 否则点击

    for (int i = 0; i < retry_times && !need_exit(); i++) {
        int dis = range_out(times, list.back().times, list.front().times);
        if (std::abs(dis) > quick_dist) {
            if (dis > 0) {
                const auto& task = Task.get("FightSeries-List-SlideUp");
                swipe_list(task);
                sleep(task->post_delay);
                if (!reanalyze()) {
                    return false;
                }
            }
            else if (dis < 0) {
                const auto& task = Task.get("FightSeries-List-SlideDown");
                swipe_list(task);
                sleep(task->post_delay);
                if (!reanalyze()) {
                    return false;
                }
            }
        }
        else if (times > list.front().times) {
            // 最大次数仍小
            ctrler()->click(list.front().rect);
            sleep(500);
            if (!reanalyze()) {
                return false;
            }
        }
        else if (times < list.back().times) {
            // 最小次数仍大
            ctrler()->click(list.back().rect);
            sleep(500);
            if (!reanalyze()) {
                return false;
            }
        }
        for (const auto& item : list) {
            if (item.times == times) {
                ctrler()->click(item.rect);
                sleep(Config.get_options().task_delay);
                close_series_list();
                return true;
            }
        }
    }
    close_series_list();
    Log.error(__FUNCTION__, "no available series found");
    return false;
}

std::vector<asst::FightSeriesListItem> asst::FightTimesTaskPlugin::analyze_series_list(const cv::Mat& image)
{
    std::vector<asst::FightSeriesListItem> list;
    const auto& task = Task.get("FightSeries-List-Multiply");
    MultiMatcher flag_Match(image);
    flag_Match.set_task_info(task);
    if (!flag_Match.analyze()) {
        Log.error(__FUNCTION__, "unable to analyze series list");
        return list;
    }
    auto result = flag_Match.get_result();
    if (result.size() != 6) {
        Log.error(__FUNCTION__, "no series found");
        return list;
    }
    sort_by_vertical_(result);

    double min_val = 0.0, max_val = 0.0;
    cv::Mat number_img, number_img_gray;
    cv::Point min_loc, max_loc;
    int index = 7;
    for (const auto& item : result) {
        --index;
        auto rect = item.rect.move(task->specific_rect);
        number_img = make_roi(image, item.rect.move(task->rect_move));
        cv::cvtColor(number_img, number_img_gray, cv::COLOR_BGR2GRAY);
        cv::minMaxLoc(number_img_gray, &min_val, &max_val, &min_loc, &max_loc);
        if (max_val < task->special_params[0]) {
            list.emplace_back(
                asst::FightSeriesListItem { .times = index,
                                            .rect = rect,
                                            .status = asst::FightSeriesListItem::Status::NeedStone });
            continue;
        }

        Matcher match(image);
        match.set_task_info("FightSeries-List-Exceeded");
        match.set_roi(rect);
        list.emplace_back(
            asst::FightSeriesListItem { .times = index,
                                        .rect = rect,
                                        .status = match.analyze() ? asst::FightSeriesListItem::Status::NeedMedicine
                                                                  : asst::FightSeriesListItem::Status::Available });
        /* 假设 代理倍率列表 为6-1
        RegionOCRer analyzer(image);
        analyzer.set_roi(item.rect.move(task->rect_move));
        analyzer.set_replace(Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map);
        analyzer.set_use_char_model(true);
        analyzer.set_bin_threshold(0);
        if (!analyzer.analyze()) {
            Log.error(__FUNCTION__, "unable to analyze series");
        }
        else {
            int times = 0;
            if (!utils::chars_to_number(analyzer.get_result().text, times)) [[unlikely]] {
                LogWarn << __FUNCTION__ << "Series ocr result could not convert to int:" << analyzer.get_result().text
                        << "has analyzed:" << list.size();
            }
        }*/
    }
    // std::ranges::reverse(list);
    return list;
}

std::vector<asst::FightSeriesListItem> asst::FightTimesTaskPlugin::analyze_series_list_new(const cv::Mat& image)
{
    using Item = asst::FightSeriesListItem;
    std::vector<Item> list;
    const auto& task = Task.get("FightSeries-List-Multiply");
    MultiMatcher flag_Match(image);
    flag_Match.set_task_info(task);
    if (!flag_Match.analyze()) {
        Log.error(__FUNCTION__, "unable to analyze series list");
    }
    auto result = flag_Match.get_result();
    sort_by_vertical_(result);

    double min_val = 0.0, max_val = 0.0;
    cv::Mat number_img, number_img_gray;
    cv::Point min_loc, max_loc;
    for (const auto& item : result) {
        int times = -1;
        RegionOCRer analyzer(image);
        analyzer.set_roi(item.rect.move(task->rect_move));
        analyzer.set_replace(Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map);
        analyzer.set_use_char_model(true);
        analyzer.set_bin_threshold(0);
        if (!analyzer.analyze()) {
            Log.error(__FUNCTION__, "unable to analyze series");
        }
        else {
            if (!utils::chars_to_number(analyzer.get_result().text, times)) [[unlikely]] {
                LogWarn << __FUNCTION__ << "Series ocr result could not convert to int:" << analyzer.get_result().text
                        << "has analyzed:" << list.size();
            }
        }

        auto rect = item.rect.move(task->specific_rect);
        number_img = make_roi(image, item.rect.move(task->rect_move));
        cv::cvtColor(number_img, number_img_gray, cv::COLOR_BGR2GRAY);
        cv::minMaxLoc(number_img_gray, &min_val, &max_val, &min_loc, &max_loc);
        if (max_val < task->special_params[0]) {
            list.emplace_back(Item { .times = times, .rect = rect, .status = Item::Status::NeedStone });
            continue;
        }

        Matcher match(image);
        match.set_task_info("FightSeries-List-Exceeded");
        match.set_roi(rect);
        bool need_medicine = match.analyze().has_value();
        list.emplace_back(
            Item { .times = times,
                   .rect = rect,
                   .status = need_medicine ? Item::Status::NeedMedicine : Item::Status::Available });
    }
    return list;
}

std::optional<asst::SanityResult> asst::FightTimesTaskPlugin::analyze_sanity_remain(const cv::Mat& image)
{
    RegionOCRer analyzer(image);
    analyzer.set_task_info("SanityMatch");
    auto res_opt = analyzer.analyze();

    if (!res_opt) [[unlikely]] {
        Log.warn(__FUNCTION__, "Sanity ocr failed");
        analyzer.save_img(utils::path("debug") / utils::path("sanity"));
        return std::nullopt;
    }

    std::string_view text = res_opt->text;
    auto slash_pos = text.find('/');
    if (slash_pos == std::string_view::npos) [[unlikely]] {
        Log.warn(__FUNCTION__, "Sanity ocr result without '/':", text);
        analyzer.save_img(utils::path("debug") / utils::path("sanity"));
        return std::nullopt;
    }

    int sanity_cur = 0, sanity_max = 0;
    if (!utils::chars_to_number(text.substr(0, slash_pos), sanity_cur) ||
        !utils::chars_to_number(text.substr(slash_pos + 1), sanity_max)) [[unlikely]] {
        Log.warn(__FUNCTION__, "Sanity ocr result could not convert to int:", text);
        analyzer.save_img(utils::path("debug") / utils::path("sanity"));
        return std::nullopt;
    }

    Log.info(__FUNCTION__, "Current Sanity:", sanity_cur, ", Max Sanity:", sanity_max);
    if (sanity_cur < 0 || sanity_max > 210 || sanity_max < 82) [[unlikely]] {
        // 理智上限[82,135] 2024.11.01 上限增加45点 [127, 180] 2026.05.01 上限增加30点 -> 210
        Log.warn(__FUNCTION__, "Sanity out of limit");
        analyzer.save_img(utils::path("debug") / utils::path("sanity"));
        return std::nullopt;
    }

    return asst::SanityResult { .current = sanity_cur, .max = sanity_max };
}

std::optional<int> asst::FightTimesTaskPlugin::analyze_stage_series(const cv::Mat& image)
{
    LogTraceFunction;
    const auto& task = Task.get("FightSeries-Icon");

    cv::normalize(image, image, 0, 255, cv::NORM_MINMAX);
    Matcher match(image);
    match.set_task_info(task);
    if (!match.analyze()) {
        Log.error(__FUNCTION__, "unable to match series icon");
        return std::nullopt;
    }

    RegionOCRer analyzer(image);
    analyzer.set_roi(match.get_result().rect.move(task->rect_move));
    analyzer.set_replace(Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map);
    analyzer.set_bin_threshold(0, 255);
    analyzer.set_use_char_model(true);
    if (!analyzer.analyze()) {
        Log.error(__FUNCTION__, "unable to analyze series");
        return std::nullopt;
    }

    int times = 0;
    if (!utils::chars_to_number(analyzer.get_result().text, times)) [[unlikely]] {
        Log.warn(__FUNCTION__, "Series ocr result could not convert to int:", analyzer.get_result().text);
        analyzer.save_img(utils::path("debug") / utils::path("times"));
        return std::nullopt;
    }

    return times;
}

std::optional<int> asst::FightTimesTaskPlugin::analyze_sanity_cost(const cv::Mat& image)
{
    LogTraceFunction;

    const auto& ocr_task = Task.get<OcrTaskInfo>("StageSanityCostOcr");
    const auto& number_replace = Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map;
    auto task_replace = ocr_task->replace_map;
    auto merge_map = std::vector(number_replace);
    std::ranges::copy(task_replace, std::back_inserter(merge_map));

    Matcher match(image);
    match.set_task_info("StageSanityCost");
    if (!match.analyze()) {
        Log.warn(__FUNCTION__, "Sanity cost ocr failed");
        return std::nullopt;
    }

    RegionOCRer analyzer(image);
    analyzer.set_task_info(ocr_task);
    analyzer.set_roi(match.get_result().rect.move(ocr_task->roi));
    analyzer.set_replace(merge_map);

    if (!analyzer.analyze()) [[unlikely]] {
        Log.warn(__FUNCTION__, "Sanity cost ocr failed");
        analyzer.save_img(utils::path("debug") / utils::path("sanity"));
        return std::nullopt;
    }

    int sanity = 0;
    if (!utils::chars_to_number(analyzer.get_result().text, sanity)) [[unlikely]] {
        Log.warn(__FUNCTION__, "Sanity ocr result could not convert to int:", analyzer.get_result().text);
        analyzer.save_img(utils::path("debug") / utils::path("sanity"));
        return std::nullopt;
    }

    return sanity;
}
