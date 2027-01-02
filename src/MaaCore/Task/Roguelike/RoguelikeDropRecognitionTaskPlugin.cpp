#include "RoguelikeDropRecognitionTaskPlugin.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Config/Roguelike/RoguelikeCollectionConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Task/Roguelike/RoguelikeRecruitTaskPlugin.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"

namespace asst
{
struct DropTitleGroup
{
    Rect bounds;
    std::string text;
};

static bool should_merge_drop_title_fragments(const Rect& lhs, const Rect& rhs)
{
    const int overlap_left = std::max(lhs.x, rhs.x);
    const int overlap_right = std::min(lhs.x + lhs.width, rhs.x + rhs.width);
    const int overlap_x = overlap_right - overlap_left;
    const int overlap_top = std::max(lhs.y, rhs.y);
    const int overlap_bottom = std::min(lhs.y + lhs.height, rhs.y + rhs.height);
    const int overlap_y = overlap_bottom - overlap_top;

    int gap_x = 0;
    if (lhs.x + lhs.width < rhs.x) {
        gap_x = rhs.x - (lhs.x + lhs.width);
    }
    else if (rhs.x + rhs.width < lhs.x) {
        gap_x = lhs.x - (rhs.x + rhs.width);
    }
    int gap_y = 0;
    if (lhs.y + lhs.height < rhs.y) {
        gap_y = rhs.y - (lhs.y + lhs.height);
    }
    else if (rhs.y + rhs.height < lhs.y) {
        gap_y = lhs.y - (rhs.y + rhs.height);
    }

    const int max_height = std::max(lhs.height, rhs.height);
    const int min_height = std::min(lhs.height, rhs.height);
    if (overlap_y * 2 >= min_height && gap_x <= max_height) {
        return true;
    }
    return overlap_x * 2 >= std::min(lhs.width, rhs.width) && gap_y <= max_height;
}

static std::string join_drop_title_fragments(std::vector<const TextRect*> fragments)
{
    std::ranges::sort(fragments, [](const TextRect* lhs, const TextRect* rhs) { return lhs->rect.y < rhs->rect.y; });

    std::string text;
    while (!fragments.empty()) {
        const TextRect* anchor = fragments.front();
        const int anchor_middle = anchor->rect.y + anchor->rect.height / 2;
        std::vector<const TextRect*> line;
        std::vector<const TextRect*> rest;
        line.reserve(fragments.size());
        rest.reserve(fragments.size());
        for (const TextRect* fragment : fragments) {
            const int middle = fragment->rect.y + fragment->rect.height / 2;
            const int diff = middle >= anchor_middle ? middle - anchor_middle : anchor_middle - middle;
            const int tolerance = std::max(anchor->rect.height, fragment->rect.height) / 2;
            if (diff <= tolerance) {
                line.emplace_back(fragment);
            }
            else {
                rest.emplace_back(fragment);
            }
        }
        std::ranges::sort(line, [](const TextRect* lhs, const TextRect* rhs) { return lhs->rect.x < rhs->rect.x; });
        for (const TextRect* fragment : line) {
            text += fragment->text;
        }
        fragments = std::move(rest);
    }
    return text;
}

static std::vector<DropTitleGroup> group_drop_title_fragments(const OCRer::ResultsVec& results)
{
    std::vector<const TextRect*> fragments;
    fragments.reserve(results.size());
    for (const auto& result : results) {
        if (!result.text.empty() && !result.rect.empty()) {
            fragments.emplace_back(&result);
        }
    }
    if (fragments.empty()) {
        return {};
    }

    std::vector<size_t> parent(fragments.size());
    for (size_t i = 0; i < parent.size(); ++i) {
        parent[i] = i;
    }
    const auto find_root = [&parent](size_t index) {
        while (parent[index] != index) {
            parent[index] = parent[parent[index]];
            index = parent[index];
        }
        return index;
    };
    for (size_t i = 0; i < fragments.size(); ++i) {
        for (size_t j = i + 1; j < fragments.size(); ++j) {
            if (should_merge_drop_title_fragments(fragments[i]->rect, fragments[j]->rect)) {
                parent[find_root(j)] = find_root(i);
            }
        }
    }

    std::vector<std::vector<const TextRect*>> clusters;
    std::vector<size_t> cluster_of_root(fragments.size(), fragments.size());
    for (size_t i = 0; i < fragments.size(); ++i) {
        const size_t root = find_root(i);
        if (cluster_of_root[root] == fragments.size()) {
            cluster_of_root[root] = clusters.size();
            clusters.emplace_back();
        }
        clusters[cluster_of_root[root]].emplace_back(fragments[i]);
    }

    std::vector<DropTitleGroup> groups;
    groups.reserve(clusters.size());
    for (auto& cluster : clusters) {
        std::vector<Rect> rects;
        rects.reserve(cluster.size());
        for (const TextRect* fragment : cluster) {
            rects.emplace_back(fragment->rect);
        }
        DropTitleGroup group {
            .bounds = Rect::bounding_box(rects),
            .text = join_drop_title_fragments(std::move(cluster)),
        };
        if (!group.text.empty()) {
            groups.emplace_back(std::move(group));
        }
    }
    std::ranges::sort(groups, [](const DropTitleGroup& lhs, const DropTitleGroup& rhs) {
        if (lhs.bounds.y != rhs.bounds.y) {
            return lhs.bounds.y < rhs.bounds.y;
        }
        return lhs.bounds.x < rhs.bounds.x;
    });
    return groups;
}

static std::optional<size_t>
    find_clicked_drop_title_group(const std::vector<DropTitleGroup>& groups, const Rect& click_rect)
{
    const int click_center_x = click_rect.x + click_rect.width / 2;
    std::vector<std::pair<size_t, int>> candidates;
    for (size_t i = 0; i < groups.size(); ++i) {
        const Rect& bounds = groups[i].bounds;
        const int tolerance = std::max(60, bounds.height * 2);
        int distance = 0;
        if (click_center_x < bounds.x) {
            distance = bounds.x - click_center_x;
        }
        else if (click_center_x > bounds.x + bounds.width) {
            distance = click_center_x - (bounds.x + bounds.width);
        }
        if (distance <= tolerance) {
            candidates.emplace_back(i, distance);
        }
    }
    if (candidates.empty()) {
        return std::nullopt;
    }
    std::ranges::sort(candidates, [](const auto& lhs, const auto& rhs) { return lhs.second < rhs.second; });
    if (candidates.size() > 1 && candidates[1].second <= candidates[0].second + 16) {
        return std::nullopt;
    }
    return candidates.front().first;
}
} // namespace asst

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

bool asst::RoguelikeDropRecognitionTaskPlugin::is_drop_card_task(std::string_view task_view)
{
    return task_view.ends_with("Roguelike@GetDrop") || task_view.ends_with("Roguelike@GetDrop1") ||
           task_view.ends_with("Roguelike@GetDrop2") || task_view.ends_with("Roguelike@GetDrop3") ||
           task_view.ends_with("Roguelike@GetDrop4") || task_view.ends_with("Roguelike@GetDropRecruit") ||
           task_view.ends_with("Roguelike@GetDropSelectReward") || task_view.ends_with("Roguelike@InitialDrop") ||
           task_view.ends_with("Roguelike@StageEncounterSpecialClose") ||
           task_view.ends_with("Roguelike@CloseCollection") || task_view.ends_with("Roguelike@CloseCollectionClose");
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
        analyzer.set_task_info(is_initial_drop ? "Roguelike@InitialDropTitleOcr" : "Roguelike@CollectionPopupTitleOcr");
        if (const auto result_opt = analyzer.analyze()) {
            for (const auto& group : group_drop_title_fragments(*result_opt)) {
                for (const auto& collection : RoguelikeCollection.find_collections(m_config->get_theme(), group.text)) {
                    record_collection(collection);
                }
            }
        }
        return true;
    }

    const auto hit = process->get_last_hit();
    std::optional<Rect> click_rect;
    if (hit && hit->task_ptr) {
        if (hit->task_ptr->action == ProcessTaskAction::ClickRect) {
            if (!hit->task_ptr->specific_rect.empty()) {
                click_rect = hit->task_ptr->specific_rect;
            }
        }
        else if (hit->task_ptr->action == ProcessTaskAction::ClickSelf) {
            Rect rect = hit->rect;
            if (!hit->task_ptr->rect_move.empty()) {
                rect = rect.move(hit->task_ptr->rect_move);
            }
            if (!rect.empty()) {
                click_rect = rect;
            }
        }
    }
    if (!click_rect.has_value()) {
        LogWarn << __FUNCTION__ << "| Click target unavailable for drop card task:" << task_name;
        return true;
    }
    const int click_center_x = click_rect->x + click_rect->width / 2;

    const auto replace_ptr = Task.get<OcrTaskInfo>("RoguelikeCustom-HijackCoChar");
    const std::array<std::string_view, 2> ocr_tasks = { "Roguelike@DropCardTitleOcr", "Roguelike@DropCardTitleOcrAlt" };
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
        if (!result_opt || result_opt->empty()) {
            continue;
        }

        const auto groups = group_drop_title_fragments(*result_opt);
        const auto group_index = find_clicked_drop_title_group(groups, *click_rect);
        if (!group_index.has_value()) {
            LogInfo << __FUNCTION__ << "| No matching drop card title for click x:" << click_center_x
                    << "task:" << task_name;
            continue;
        }
        const std::string& title = groups[*group_index].text;
        if (const auto collection = RoguelikeCollection.find_collection(m_config->get_theme(), title)) {
            record_collection(*collection);
            return true;
        }
        if (!is_collection_select && m_config->get_use_operbox_recruit() && looks_like_recruit_voucher(title)) {
            const auto hope_opt = RoguelikeRecruitTaskPlugin::detect_current_hope(image);
            m_config->status().pending_recruit_voucher = title;
            m_config->status().pending_recruit_hope = hope_opt;
            LogInfo << __FUNCTION__ << "| Pending recruit voucher:" << title
                    << "hope:" << (hope_opt.has_value() ? std::to_string(*hope_opt) : "unknown")
                    << "task:" << task_name;
            prioritize_recruit_next(*process, task_name);
            return true;
        }
    }
    return true;
}
