#include "DepotRecognitionTask.h"

#include <future>
#include <memory>

#include <meojson/json.hpp>

#include "Config/GeneralConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/Miscellaneous/DepotImageAnalyzer.h"

bool asst::DepotRecognitionTask::_run()
{
    LogTraceFunction;

    m_invalid_templates = false;
    bool ret = swipe_and_analyze();

    // 材料页扫完后，切到 ｢全部｣ 标签页识别基础物品（源石、合成玉、源石碎片、龙门币、赤金、采购凭证）
    if (!m_invalid_templates) {
        ret &= analyze_basic_items();
    }

    if (m_invalid_templates) {
        DepotImageAnalyzer::clear_cached_templates();
        return false;
    }

    callback_analyze_result(true);

    return ret;
}

bool asst::DepotRecognitionTask::analyze_basic_items()
{
    LogTraceFunction;

    // 识别并点击 ｢全部｣ 标签页（此时在材料页， ｢全部｣ 为白色可选状态）
    Matcher all_tab_matcher(ctrler()->get_image());
    all_tab_matcher.set_task_info("DepotAllTab");
    auto all_tab_result = all_tab_matcher.analyze();
    if (!all_tab_result) {
        Log.error(__FUNCTION__, "failed to match DepotAllTab");
        return false;
    }
    ctrler()->click(all_tab_result->rect);
    sleep(500);

    DepotImageAnalyzer analyzer(ctrler()->get_image());
    analyzer.set_item_ids(
        { "4002", "4003", "3141", "4001", "3003", "4006" }); // 源石 合成玉 源石碎片 龙门币 赤金 采购凭证（红票）
    analyzer.set_is_basic(true);
    const bool analyzed = analyzer.analyze();
    if (report_invalid_templates(analyzer) || !analyzed) {
        return false;
    }

    const auto& result = analyzer.get_result();
    for (const auto& [item_id, item_info] : result) {
        m_all_items.emplace(item_id, item_info);
    }

    DepotImageAnalyzer::clear_cached_templates();
    callback_analyze_result(false);
    return true;
}

bool asst::DepotRecognitionTask::swipe_and_analyze()
{
    LogTraceFunction;
    m_all_items.clear();

    size_t pre_pos = 0ULL;
    while (true) {
        DepotImageAnalyzer analyzer(ctrler()->get_image());

        // 在主线程先构造 ProcessTask，避免异步线程与主线程并发读写 *this（如 m_basic_info_cache）
        auto swipe_task = std::make_unique<ProcessTask>(*this, TaskList { "DepotSlowlySwipeToTheRight" });
        auto future = std::async(std::launch::async, [task = std::move(swipe_task)]() { task->run(); });

        // 因为滑动不是完整的一页，有可能上一次识别过的物品，这次仍然在页面中
        // 所以这个 begin pos 不能设置
        // analyzer.set_match_begin_pos(pre_pos);
        const bool analyzed = analyzer.analyze();
        future.wait();
        if (report_invalid_templates(analyzer) || !analyzed) {
            break;
        }
        size_t cur_pos = analyzer.get_match_begin_pos();
        if (cur_pos == pre_pos || cur_pos == DepotImageAnalyzer::NPos) {
            break;
        }
        pre_pos = cur_pos;

        auto cur_result = analyzer.get_result();
        m_all_items.merge(std::move(cur_result));

        callback_analyze_result(false);
    }
    DepotImageAnalyzer::clear_cached_templates();
    return !m_all_items.empty();
}

bool asst::DepotRecognitionTask::report_invalid_templates(const DepotImageAnalyzer& analyzer)
{
    const auto& item_ids = analyzer.get_invalid_template_ids();
    if (item_ids.empty()) {
        return false;
    }

    json::value info = basic_info_with_what("DepotTemplateLoadError");
    info["details"]["item_ids"] = json::array(item_ids);
    callback(AsstMsg::SubTaskError, info);
    m_invalid_templates = true;
    return true;
}

void asst::DepotRecognitionTask::callback_analyze_result(bool done)
{
    LogTraceFunction;

    json::value info = basic_info_with_what("DepotInfo");
    auto& details = info["details"];

    // 简化格式：只保留 done 和 data
    // data 为 {"itemId": count} 格式
    json::object data_obj;
    for (const auto& [item_id, item_info] : m_all_items) {
        data_obj.emplace(item_id, item_info.quantity);
    }

    details["done"] = done;
    details["data"] = data_obj.to_string();

    callback(AsstMsg::SubTaskExtraInfo, info);
}
