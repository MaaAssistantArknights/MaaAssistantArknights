#include "WorkshopSynthesisTask.h"

#include <algorithm>
#include <limits>
#include <unordered_map>

#include "MaaUtils/NoWarningCV.hpp"

#include "Config/Miscellaneous/ItemConfig.h"
#include "Config/TaskData.h"
#include "Config/TemplResource.h"
#include "Controller/Controller.h"
#include "Status.h"
#include "Task/Infrast/InfrastDormTask.h"
#include "Task/Infrast/InfrastProcessingTask.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/Matcher.h"
#include "Vision/Miscellaneous/MaterialSynthesisImageAnalyzer.h"
#include "Vision/OCRer.h"

static constexpr int kMaxRecipeScrollPages = 10;
static constexpr int kScrollToTopSwipes = 3;
static constexpr double kRecipeGridBottomSimilarityThreshold = 0.992;

static bool workshop_images_nearly_identical(const cv::Mat& a, const cv::Mat& b)
{
    if (a.empty() || b.empty() || a.size() != b.size() || a.type() != b.type()) {
        return false;
    }
    const cv::Rect roi(100, 140, std::min(1160, a.cols - 100), std::min(560, a.rows - 140));
    if (roi.width <= 0 || roi.height <= 0) {
        return false;
    }
    cv::Mat diff;
    cv::absdiff(a(roi), b(roi), diff);
    const cv::Scalar mean_diff = cv::mean(diff);
    const double avg = (mean_diff[0] + mean_diff[1] + mean_diff[2]) / 3.0;
    const double similarity = 1.0 - (avg / 255.0);
    return similarity >= kRecipeGridBottomSimilarityThreshold;
}

asst::WorkshopSynthesisTask::WorkshopSynthesisTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType)
{
    LogTraceFunction;
}

bool asst::WorkshopSynthesisTask::set_params(const json::value& params)
{
    LogTraceFunction;

    std::string op = params.get("operator", std::string("年"));
    utils::string_trim(op);
    if (op.empty()) {
        op = "年";
    }
    const bool use_fiammetta = params.get("use_fiammetta", true);

    std::vector<TargetItem> parsed_items;
    std::unordered_map<std::string, size_t> item_index_map;
    if (auto items_opt = params.find<json::array>("items")) {
        for (const auto& elem : items_opt.value()) {
            if (!elem.is_object()) {
                continue;
            }
            std::string id = elem.get("id", std::string());
            utils::string_trim(id);
            const int count = elem.get("count", 0);
            if (id.empty() || count <= 0) {
                continue;
            }
            if (auto it = item_index_map.find(id); it != item_index_map.end()) {
                auto& existing = parsed_items[it->second];
                existing.initial_count += count;
                existing.remaining_count += count;
                continue;
            }
            item_index_map.emplace(id, parsed_items.size());
            TargetItem item;
            item.id = std::move(id);
            item.initial_count = count;
            item.remaining_count = count;
            item.rarity = ItemData.get_item_rarity(item.id).value_or(3);
            parsed_items.emplace_back(std::move(item));
        }
    }

    std::scoped_lock lock(m_params_mutex);
    m_operator = std::move(op);
    m_use_fiammetta = use_fiammetta;
    m_items = std::move(parsed_items);

    return true;
}

bool asst::WorkshopSynthesisTask::run()
{
    LogTraceFunction;

    if (!m_enable) {
        LogInfo << __FUNCTION__ << "task disabled, pass";
        return true;
    }

    std::string operator_name;
    bool use_fiammetta = true;
    std::vector<TargetItem> items;
    {
        std::scoped_lock lock(m_params_mutex);
        operator_name = m_operator;
        use_fiammetta = m_use_fiammetta;
        items = m_items;
    }

    if (items.empty()) {
        LogInfo << __FUNCTION__ << "no items to craft, skip";
        report_status(
            "WorkshopSynthesisCompleted",
            json::object {
                { "crafted_total", 0 },
                { "reason", "no_craftable_items" },
            });
        return true;
    }

    report_status(
        "WorkshopSynthesisStart",
        json::object {
            { "operator", operator_name },
            { "total_targets", static_cast<int>(items.size()) },
        });

    status()->set_str(Status::InfrastAvailableOpersForGroup, json::array().dumps());

    if (!ProcessTask(*this, { "InfrastBegin" }).run()) {
        LogError << __FUNCTION__ << "failed to enter base";
        return false;
    }

    auto task_data = std::make_shared<infrast::TaskData>();
    bool fiammetta_used = false;
    int total_crafted = 0;
    std::string finish_reason = "completed";

    for (int round = 0; round < 2 && !need_exit(); ++round) {
        if (!enter_workshop_and_station_operator(task_data, operator_name)) {
            LogError << __FUNCTION__ << "failed to enter workshop with operator" << operator_name;
            return false;
        }

        if (!run_process_task("MiniGame@MaterialSynthesis@Workshop", 5)) {
            LogError << __FUNCTION__ << "workshop page flag not detected";
            return false;
        }

        bool any_mood_exhausted = false;
        int min_exhausted_rarity = std::numeric_limits<int>::max();

        for (auto& item : items) {
            if (need_exit()) {
                return false;
            }
            if (item.remaining_count <= 0 || item.ingredients_insufficient || item.recipe_not_found) {
                continue;
            }
            if (item.rarity >= min_exhausted_rarity) {
                continue;
            }

            const std::string item_name = ItemData.get_item_name(item.id);
            LogInfo << __FUNCTION__ << "processing target" << item.id << item_name
                    << "remaining:" << item.remaining_count << "rarity:" << item.rarity;

            if (!is_current_recipe_matching(item.id)) {
                if (!select_recipe(item.id, item_name)) {
                    if (need_exit()) {
                        return false;
                    }
                    item.recipe_not_found = true;
                    report_status(
                        "WorkshopSynthesisSkipped",
                        json::object {
                            { "item_id", item.id },
                            { "item_name", item_name },
                            { "reason", "recipe_not_found" },
                        });
                    continue;
                }
            }

            while (item.remaining_count > 0 && !need_exit()) {
                if (!run_process_task("MiniGame@MaterialSynthesis@Workshop", 5)) {
                    LogError << __FUNCTION__ << "left workshop unexpectedly";
                    return false;
                }

                // 原料不足时不递归合成低级材料，避免浪费干员加工高稀有度材料的副产物心情
                if (has_missing_ingredients()) {
                    LogInfo << __FUNCTION__ << "insufficient sub-ingredients, skipping" << item.id << item_name;
                    item.ingredients_insufficient = true;
                    report_status(
                        "WorkshopSynthesisSkipped",
                        json::object {
                            { "item_id", item.id },
                            { "item_name", item_name },
                            { "reason", "insufficient_ingredients" },
                        });
                    break;
                }

                // 单次合成即出现 ｢超负荷加工｣ 表示干员心情已不足以继续加工该稀有度及更高稀有度材料
                if (run_process_task("MiniGame@MaterialSynthesis@LowMood", 0)) {
                    LogInfo << __FUNCTION__ << "operator mood exhausted for" << item.id << item_name
                            << "rarity:" << item.rarity;
                    any_mood_exhausted = true;
                    min_exhausted_rarity = item.rarity > 0 ? std::min(min_exhausted_rarity, item.rarity) : 0;
                    report_status(
                        "WorkshopSynthesisSkipped",
                        json::object {
                            { "item_id", item.id },
                            { "item_name", item_name },
                            { "reason", "mood_exhausted" },
                        });
                    break;
                }

                // 逐个加工（年满心情最多做 4 紫或 2 金），确保精确感知原料耗尽、心情边界并实时回传进度
                if (!run_process_task("MiniGame@MaterialSynthesis@Start", 3)) {
                    if (need_exit()) {
                        return false;
                    }
                    LogWarn << __FUNCTION__ << "start button failed or ingredients depleted" << item.id << item_name;
                    item.ingredients_insufficient = true;
                    report_status(
                        "WorkshopSynthesisSkipped",
                        json::object {
                            { "item_id", item.id },
                            { "item_name", item_name },
                            { "reason", "insufficient_ingredients" },
                        });
                    break;
                }

                --item.remaining_count;
                ++item.crafted_count;
                ++total_crafted;

                report_status(
                    "WorkshopSynthesisCrafted",
                    json::object {
                        { "item_id", item.id },
                        { "item_name", item_name },
                        { "count", 1 },
                        { "crafted_total", item.crafted_count },
                        { "target_count", item.initial_count },
                    });

                if (!run_process_task("MiniGame@MaterialSynthesis@Workshop", 5)) {
                    if (need_exit()) {
                        return false;
                    }
                    LogError << __FUNCTION__ << "workshop page not restored after crafting" << item.id << item_name;
                    return false;
                }
            }

            if (any_mood_exhausted) {
                const bool has_lower_rarity_target =
                    std::ranges::any_of(items, [min_exhausted_rarity](const TargetItem& candidate) {
                        return candidate.remaining_count > 0 && !candidate.ingredients_insufficient &&
                               !candidate.recipe_not_found && candidate.rarity > 0 &&
                               candidate.rarity < min_exhausted_rarity;
                    });
                if (!has_lower_rarity_target) {
                    LogInfo << __FUNCTION__ << "mood exhausted for min rarity" << min_exhausted_rarity
                            << "and no lower-rarity targets remain, stopping current round";
                    break;
                }
            }
        }

        const bool has_remaining_craftable = std::ranges::any_of(items, [](const TargetItem& item) {
            return item.remaining_count > 0 && !item.ingredients_insufficient && !item.recipe_not_found;
        });

        if (!has_remaining_craftable) {
            finish_reason = "completed";
            break;
        }

        if (any_mood_exhausted) {
            if (use_fiammetta && !fiammetta_used) {
                fiammetta_used = true;
                report_status(
                    "WorkshopSynthesisFiammetta",
                    json::object {
                        { "target", operator_name },
                        { "status", "started" },
                    });
                if (!exit_workshop_to_base()) {
                    report_status(
                        "WorkshopSynthesisFiammetta",
                        json::object {
                            { "target", operator_name },
                            { "status", "failed" },
                        });
                    finish_reason = "mood_exhausted";
                    break;
                }
                const bool recovered = run_fiammetta_recovery(task_data, operator_name);
                report_status(
                    "WorkshopSynthesisFiammetta",
                    json::object {
                        { "target", operator_name },
                        { "status", recovered ? "completed" : "failed" },
                    });
                if (recovered) {
                    continue;
                }
            }
            finish_reason = "mood_exhausted";
            break;
        }

        break;
    }

    if (need_exit()) {
        return false;
    }

    if (!exit_workshop_to_base()) {
        LogError << __FUNCTION__ << "failed to exit workshop back to base";
        return false;
    }

    report_status(
        "WorkshopSynthesisCompleted",
        json::object {
            { "crafted_total", total_crafted },
            { "reason", finish_reason },
        });
    LogInfo << __FUNCTION__ << "finished, crafted:" << total_crafted << "reason:" << finish_reason;
    return true;
}

bool asst::WorkshopSynthesisTask::run_process_task(const std::string& task_name, int retry_times)
{
    ProcessTask task(*this, { task_name });
    task.set_retry_times(retry_times);
    return task.run();
}

bool asst::WorkshopSynthesisTask::enter_workshop_and_station_operator(
    const std::shared_ptr<infrast::TaskData>& task_data,
    const std::string& operator_name)
{
    InfrastProcessingTask proc_task(m_callback, m_inst, TaskType);
    proc_task.set_task_id(m_task_id);
    proc_task.set_task_data(task_data);
    return proc_task.enter_workshop_with_operator(operator_name);
}

bool asst::WorkshopSynthesisTask::exit_workshop_to_base()
{
    for (int i = 0; i < 3 && !need_exit(); ++i) {
        if (!run_process_task("MiniGame@MaterialSynthesis@Workshop", 0)) {
            break;
        }
        run_process_task("Return", 1);
    }
    return ProcessTask(*this, { "InfrastBegin" }).run();
}

bool asst::WorkshopSynthesisTask::run_fiammetta_recovery(
    const std::shared_ptr<infrast::TaskData>& task_data,
    const std::string& operator_name)
{
    LogTraceFunction;

    static const std::string FiaName = "菲亚梅塔";

    // 与 InfrastTask 一致：先单放目标干员到 1 号宿舍，再按 [目标, 菲亚梅塔] 换位以可靠触发菲亚梅塔技能
    infrast::CustomFacilityConfig pre_cfg(1);
    pre_cfg.front().names = { operator_name };
    InfrastDormTask pre_task(m_callback, m_inst, TaskType);
    pre_task.set_task_id(m_task_id);
    pre_task.set_task_data(task_data);
    pre_task.set_custom_config(std::move(pre_cfg));
    pre_task.set_suppress_unconfigured_notice(true);
    if (!pre_task.run()) {
        LogWarn << __FUNCTION__ << "Fiammetta pre-dorm step failed";
        return false;
    }

    infrast::CustomFacilityConfig fia_cfg(1);
    auto& room = fia_cfg.front();
    room.names = { operator_name, FiaName };
    room.sort = true;
    InfrastDormTask fia_task(m_callback, m_inst, TaskType);
    fia_task.set_task_id(m_task_id);
    fia_task.set_task_data(task_data);
    fia_task.set_custom_config(std::move(fia_cfg));
    fia_task.set_suppress_unconfigured_notice(true);
    if (!fia_task.run()) {
        LogWarn << __FUNCTION__ << "Fiammetta dorm swap step failed";
        return false;
    }

    return true;
}

bool asst::WorkshopSynthesisTask::is_current_recipe_matching(const std::string& item_id)
{
    MaterialSynthesisImageAnalyzer analyzer(ctrler()->get_image());
    if (!analyzer.analyze()) {
        return false;
    }
    return analyzer.get_result().templ_name == item_id;
}

bool asst::WorkshopSynthesisTask::select_recipe(const std::string& item_id, const std::string& item_name)
{
    LogTraceFunction;

    // 通过任务链打开配方列表并切换至 ｢精英材料｣ 分类
    ProcessTask(*this, { "WorkshopSynthesis@OpenRecipeList", "WorkshopSynthesis@OpenRecipeListFallback" })
        .set_retry_times(2)
        .run();

    auto confirm_selected_recipe = [&]() -> bool {
        if (!run_process_task("MiniGame@MaterialSynthesis@Workshop", 5)) {
            return false;
        }
        if (!is_current_recipe_matching(item_id)) {
            LogWarn << __FUNCTION__ << "selected recipe mismatch for target" << item_id << item_name;
            return false;
        }
        return true;
    };

    if (try_select_material_on_page(item_id, item_name)) {
        return confirm_selected_recipe();
    }

    // 回到配方列表顶部，再逐页向下扫描
    for (int i = 0; i < kScrollToTopSwipes && !need_exit(); ++i) {
        run_process_task("WorkshopSynthesis@ScrollRecipeTop", 0);
    }

    cv::Mat prev_image;
    for (int page = 0; page < kMaxRecipeScrollPages && !need_exit(); ++page) {
        if (try_select_material_on_page(item_id, item_name)) {
            return confirm_selected_recipe();
        }

        const cv::Mat cur_image = ctrler()->get_image();
        if (!prev_image.empty() && workshop_images_nearly_identical(prev_image, cur_image)) {
            LogInfo << __FUNCTION__ << "reached bottom of recipe list for" << item_id << item_name;
            break;
        }
        prev_image = cur_image;

        run_process_task("WorkshopSynthesis@ScrollRecipeDown", 0);
    }

    run_process_task("WorkshopSynthesis@CloseRecipeList", 1);
    return false;
}

bool asst::WorkshopSynthesisTask::try_select_material_on_page(
    const std::string& item_id,
    const std::string& item_name)
{
    const cv::Mat image = ctrler()->get_image();

    if (!item_name.empty()) {
        OCRer ocr(image);
        ocr.set_task_info("WorkshopSynthesis@SelectMaterialByOcr");
        ocr.set_required({ item_name });
        if (const auto res = ocr.analyze(); res && !res->empty()) {
            LogInfo << __FUNCTION__ << "selected material by OCR:" << item_id << item_name
                    << "score:" << res->front().score;
            ctrler()->click(res->front().rect);
            sleep(1000);
            return true;
        }
    }

    // OCR 未命中时（如混合字母数字名称），尝试用材料图标模板在网格中定位点击
    const cv::Mat& item_templ = TemplResource::get_instance().get_templ(item_id);
    if (!item_templ.empty()) {
        const auto task_ptr = Task.get<MatchTaskInfo>("WorkshopSynthesis@RecipeGridMatch");
        Matcher matcher(image);
        matcher.set_task_info(task_ptr);
        for (const double scale : { 0.85, 1.0, 1.15 }) {
            cv::Mat scaled;
            cv::resize(item_templ, scaled, cv::Size(), scale, scale, cv::INTER_LINEAR);
            matcher.set_templ(std::move(scaled));
            if (const auto res = matcher.analyze()) {
                LogInfo << __FUNCTION__ << "selected material by template:" << item_id << item_name
                        << "score:" << res->score;
                ctrler()->click(res->rect);
                sleep(900);
                return true;
            }
        }
    }

    return false;
}

bool asst::WorkshopSynthesisTask::has_missing_ingredients()
{
    return ProcessTask(
               *this,
               {
                   "WorkshopSynthesis@Ingredient1MissingAvail",
                   "WorkshopSynthesis@Ingredient1MissingUnavail",
                   "WorkshopSynthesis@Ingredient2MissingAvail",
                   "WorkshopSynthesis@Ingredient2MissingUnavail",
                   "WorkshopSynthesis@Ingredient3MissingAvail",
                   "WorkshopSynthesis@Ingredient3MissingUnavail",
               })
        .set_retry_times(0)
        .run();
}

void asst::WorkshopSynthesisTask::report_status(std::string what, json::value details)
{
    json::value info = basic_info_with_what(std::move(what));
    info["details"] = std::move(details);
    callback(AsstMsg::SubTaskExtraInfo, info);
}
