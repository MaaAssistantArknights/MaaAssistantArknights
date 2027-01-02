#include "RoguelikeDropRecognitionTaskPlugin.h"

#include <algorithm>
#include <array>
#include <utility>

#include "Config/Roguelike/RoguelikeCollectionConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Task/Roguelike/RoguelikeRecruitTaskPlugin.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"

bool asst::RoguelikeDropRecognitionTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }
    if (msg != AsstMsg::SubTaskStart) {
        return false;
    }
    if (!RoguelikeConfig::is_valid_theme(m_config->get_theme())) {
        LogError << __FUNCTION__ << "| Roguelike name doesn't exist";
        return false;
    }

    const std::string roguelike_name = m_config->get_theme() + "@";
    const std::string& task = details.get("details", "task", "");
    std::string_view task_view = task;
    if (task_view.starts_with(roguelike_name)) {
        task_view.remove_prefix(roguelike_name.length());
    }
    return is_drop_card_task(task_view);
}

bool asst::RoguelikeDropRecognitionTaskPlugin::load_params(const json::value& params)
{
    m_use_operbox_recruit = params.get("use_operbox_recruit", false);
    return true;
}

bool asst::RoguelikeDropRecognitionTaskPlugin::is_drop_card_task(std::string_view task_view)
{
    return task_view.ends_with("Roguelike@GetDrop") || task_view.ends_with("Roguelike@GetDrop1") ||
           task_view.ends_with("Roguelike@GetDrop2") || task_view.ends_with("Roguelike@GetDrop3") ||
           task_view.ends_with("Roguelike@GetDrop4") || task_view.ends_with("Roguelike@GetDropRecruit") ||
           task_view.ends_with("Roguelike@GetDropSelectReward") || task_view.ends_with("Roguelike@InitialDrop") ||
           task_view.ends_with("Roguelike@StageEncounterSpecialClose") ||
           task_view.ends_with("Roguelike@CloseCollection") ||
           task_view.ends_with("Roguelike@CloseCollectionClose");
}

bool asst::RoguelikeDropRecognitionTaskPlugin::looks_like_recruit_voucher(std::string_view text)
{
    const std::string clean = RoguelikeCollectionConfig::normalize(text);
    if (clean.empty()) {
        return false;
    }
    return clean.find("招募券") != std::string::npos || clean.find("调度函") != std::string::npos ||
           clean.find("配给券") != std::string::npos || clean.find("随机直升") != std::string::npos ||
           clean.find("高级资深干员") != std::string::npos;
}

void asst::RoguelikeDropRecognitionTaskPlugin::record_collection(const std::string& name)
{
    auto& collections = m_config->status().collections;
    if (std::ranges::find(collections, name) != collections.end()) {
        LogTrace << __FUNCTION__ << "| Collection already recorded:" << name;
        return;
    }
    collections.emplace_back(name);
    LogInfo << __FUNCTION__ << "| Recorded collection:" << name;

    json::value info = basic_info_with_what("RoguelikeDropCollection");
    info["details"]["collection"] = name;
    callback(AsstMsg::SubTaskExtraInfo, info);
}

void asst::RoguelikeDropRecognitionTaskPlugin::prioritize_recruit_next(
    ProcessTask& process,
    const std::string& task_name) const
{
    const std::string prefix = m_config->get_theme() + "@";
    TaskList next;
    auto append_unique = [&](const std::string& name) {
        if (Task.get(name) == nullptr) {
            return;
        }
        if (std::ranges::find(next, name) == next.end()) {
            next.emplace_back(name);
        }
    };

    append_unique(prefix + "Roguelike@ChooseOperFlag");
    if (const auto task = Task.get(task_name); task != nullptr) {
        for (const auto& name : task->next) {
            append_unique(name);
        }
    }
    append_unique(prefix + "Roguelike@GetDropCompleted");
    append_unique(prefix + "Roguelike@GetDropLeave");

    if (next.empty()) {
        LogWarn << __FUNCTION__ << "| No next task available for voucher task:" << task_name;
        return;
    }
    if (!process.override_next(task_name, std::move(next))) {
        LogWarn << __FUNCTION__ << "| Failed to override next for voucher task:" << task_name;
        return;
    }
    LogInfo << __FUNCTION__ << "| Override next for voucher task:" << task_name;
}

bool asst::RoguelikeDropRecognitionTaskPlugin::_run()
{
    LogTraceFunction;

    auto* process = dynamic_cast<ProcessTask*>(m_task_ptr);
    if (process == nullptr) {
        LogError << __FUNCTION__ << "| m_task_ptr is not ProcessTask";
        return true;
    }
    const std::string task_name = process->get_last_task_name();
    const bool is_initial_drop = task_name.ends_with("Roguelike@InitialDrop");
    const bool is_collection_popup = task_name.ends_with("Roguelike@StageEncounterSpecialClose") ||
                                     task_name.ends_with("Roguelike@CloseCollection") ||
                                     task_name.ends_with("Roguelike@CloseCollectionClose");
    const bool is_collection_select = task_name.ends_with("Roguelike@GetDropSelectReward");
    const auto image_ptr = get_hit_image();
    const cv::Mat image = (image_ptr != nullptr && !image_ptr->empty()) ? *image_ptr : ctrler()->get_image();
    if (image.empty()) {
        return true;
    }

    if (is_initial_drop || is_collection_popup) {
        OCRer analyzer(image);
        analyzer.set_task_info(
            is_initial_drop ? "Roguelike@InitialDropTitleOcr" : "Roguelike@CollectionPopupTitleOcr");
        if (const auto result_opt = analyzer.analyze()) {
            std::string joined;
            for (const auto& res : *result_opt) {
                joined += res.text;
                for (const auto& collection :
                     RoguelikeCollection.find_collections(m_config->get_theme(), res.text)) {
                    record_collection(collection);
                }
            }
            for (const auto& collection : RoguelikeCollection.find_collections(m_config->get_theme(), joined)) {
                record_collection(collection);
            }
        }
        return true;
    }

    const auto replace_ptr = Task.get<OcrTaskInfo>("RoguelikeCustom-HijackCoChar");
    const std::array<std::string_view, 2> ocr_tasks = { "Roguelike@DropCardTitleOcr",
                                                       "Roguelike@DropCardTitleOcrAlt" };
    for (const std::string_view ocr_task : ocr_tasks) {
        const std::string ocr_task_name(ocr_task);
        if (Task.get(ocr_task_name) == nullptr) {
            continue;
        }
        OCRer analyzer(image);
        analyzer.set_task_info(ocr_task_name);
        if (replace_ptr) {
            analyzer.set_replace(replace_ptr->replace_map, replace_ptr->replace_full);
        }
        const auto result_opt = analyzer.analyze();
        if (!result_opt) {
            continue;
        }

        std::string joined;
        for (const auto& res : *result_opt) {
            joined += res.text;
            if (const auto collection = RoguelikeCollection.find_collection(m_config->get_theme(), res.text)) {
                record_collection(*collection);
                return true;
            }
            if (!is_collection_select && m_use_operbox_recruit && looks_like_recruit_voucher(res.text)) {
                const auto hope_opt = RoguelikeRecruitTaskPlugin::detect_current_hope(image);
                m_config->status().pending_recruit_voucher = res.text;
                m_config->status().pending_recruit_hope = hope_opt;
                LogInfo << __FUNCTION__ << "| Pending recruit voucher:" << res.text
                        << "hope:" << (hope_opt.has_value() ? std::to_string(*hope_opt) : "unknown")
                        << "task:" << task_name;
                prioritize_recruit_next(*process, task_name);
                return true;
            }
        }
        if (result_opt->size() > 1) {
            if (const auto collection = RoguelikeCollection.find_collection(m_config->get_theme(), joined)) {
                record_collection(*collection);
                return true;
            }
        }
    }
    return true;
}
