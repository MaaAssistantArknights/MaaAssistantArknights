#include "WorkshopSynthesisTask.h"

#include <algorithm>
#include <limits>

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

namespace
{
constexpr int MaxRecipeScrollPages = 10;
constexpr int ScrollToTopSwipes = 3;
constexpr double RecipeGridBottomSimilarityThreshold = 0.992;

bool images_nearly_identical(const cv::Mat& a, const cv::Mat& b)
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
    return similarity >= RecipeGridBottomSimilarityThreshold;
}
} // namespace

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
    m_operator = op.empty() ? std::string("年") : std::move(op);
    m_use_fiammetta = params.get("use_fiammetta", true);

    m_items.clear();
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
            TargetItem item;
            item.id = std::move(id);
            item.initial_count = count;
            item.remaining_count = count;
            item.rarity = ItemData.get_item_rarity(item.id).value_or(3);
            m_items.emplace_back(std::move(item));
        }
    }

    return true;
}

bool asst::WorkshopSynthesisTask::run()
{
    LogTraceFunction;

    if (!m_enable) {
        Log.info("WorkshopSynthesis | task disabled, pass");
        return true;
    }

    if (m_items.empty()) {
        Log.info("WorkshopSynthesis | no items to craft, skip");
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
            { "operator", m_operator },
            { "total_targets", static_cast<int>(m_items.size()) },
        });

    status()->set_str(Status::InfrastAvailableOpersForGroup, json::array().dumps());

    if (!ProcessTask(*this, { "InfrastBegin" }).run()) {
        Log.error("WorkshopSynthesis | failed to enter base");
        return false;
    }

    auto task_data = std::make_shared<infrast::TaskData>();
    bool fiammetta_used = false;
    int total_crafted = 0;
    std::string finish_reason = "completed";

    for (int round = 0; round < 2 && !need_exit(); ++round) {
        if (!enter_workshop_and_station_operator(task_data)) {
            Log.error("WorkshopSynthesis | failed to enter workshop with operator", m_operator);
            return false;
        }

        if (!detect_task("MiniGame@MaterialSynthesis@Workshop", 5)) {
            Log.error("WorkshopSynthesis | workshop page flag not detected");
            return false;
        }

        bool any_mood_exhausted = false;
        int min_exhausted_rarity = std::numeric_limits<int>::max();

        for (auto& item : m_items) {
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
            Log.info(
                "WorkshopSynthesis | processing target",
                item.id,
                item_name,
                "remaining:",
                item.remaining_count,
                "rarity:",
                item.rarity);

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
                if (!detect_task("MiniGame@MaterialSynthesis@Workshop", 5)) {
                    Log.error("WorkshopSynthesis | left workshop unexpectedly");
                    return false;
                }

                // 原料不足时不递归合成低级材料，避免浪费年加工高稀有度材料的副产物心情
                if (has_missing_ingredients()) {
                    Log.info("WorkshopSynthesis | insufficient sub-ingredients, skipping", item.id, item_name);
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

                // 单次合成即出现「超负荷加工」表示干员心情已不足以继续加工该稀有度及更高稀有度材料
                if (detect_task("MiniGame@MaterialSynthesis@LowMood", 0)) {
                    Log.info("WorkshopSynthesis | operator mood exhausted for", item.id, item_name, "rarity:", item.rarity);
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
                if (!run_task("MiniGame@MaterialSynthesis@Start", 3) ||
                    !detect_task("MiniGame@MaterialSynthesis@Workshop", 5)) {
                    if (need_exit()) {
                        return false;
                    }
                    Log.warn("WorkshopSynthesis | start button failed or ingredients depleted", item.id, item_name);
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
            }

            if (any_mood_exhausted) {
                const bool has_lower_rarity_target =
                    std::ranges::any_of(m_items, [min_exhausted_rarity](const TargetItem& candidate) {
                        return candidate.remaining_count > 0 && !candidate.ingredients_insufficient &&
                               !candidate.recipe_not_found && candidate.rarity > 0 &&
                               candidate.rarity < min_exhausted_rarity;
                    });
                if (!has_lower_rarity_target) {
                    Log.info(
                        "WorkshopSynthesis | mood exhausted for min rarity",
                        min_exhausted_rarity,
                        "and no lower-rarity targets remain, stopping current round");
                    break;
                }
            }
        }

        const bool has_remaining_craftable = std::ranges::any_of(m_items, [](const TargetItem& item) {
            return item.remaining_count > 0 && !item.ingredients_insufficient && !item.recipe_not_found;
        });

        if (!has_remaining_craftable) {
            finish_reason = "completed";
            break;
        }

        if (any_mood_exhausted) {
            if (m_use_fiammetta && !fiammetta_used) {
                fiammetta_used = true;
                report_status(
                    "WorkshopSynthesisFiammetta",
                    json::object {
                        { "target", m_operator },
                        { "status", "started" },
                    });
                if (!exit_workshop_to_base()) {
                    report_status(
                        "WorkshopSynthesisFiammetta",
                        json::object {
                            { "target", m_operator },
                            { "status", "failed" },
                        });
                    finish_reason = "mood_exhausted";
                    break;
                }
                const bool recovered = run_fiammetta_recovery(task_data);
                report_status(
                    "WorkshopSynthesisFiammetta",
                    json::object {
                        { "target", m_operator },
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

    exit_workshop_to_base();

    report_status(
        "WorkshopSynthesisCompleted",
        json::object {
            { "crafted_total", total_crafted },
            { "reason", finish_reason },
        });
    Log.info("WorkshopSynthesis | finished, crafted:", total_crafted, "reason:", finish_reason);
    return true;
}

bool asst::WorkshopSynthesisTask::detect_task(const std::string& task_name, int retry_times)
{
    ProcessTask task(*this, { task_name });
    task.set_retry_times(retry_times);
    return task.run();
}

bool asst::WorkshopSynthesisTask::run_task(const std::string& task_name, int retry_times)
{
    ProcessTask task(*this, { task_name });
    task.set_retry_times(retry_times);
    return task.run();
}

bool asst::WorkshopSynthesisTask::enter_workshop_and_station_operator(
    const std::shared_ptr<infrast::TaskData>& task_data)
{
    InfrastProcessingTask proc_task(m_callback, m_inst, TaskType);
    proc_task.set_task_id(m_task_id);
    proc_task.set_task_data(task_data);
    return proc_task.enter_workshop_with_operator(m_operator);
}

bool asst::WorkshopSynthesisTask::exit_workshop_to_base()
{
    for (int i = 0; i < 3 && !need_exit(); ++i) {
        if (!detect_task("MiniGame@MaterialSynthesis@Workshop", 0)) {
            break;
        }
        run_task("Return", 1);
    }
    return ProcessTask(*this, { "InfrastBegin" }).run();
}

bool asst::WorkshopSynthesisTask::run_fiammetta_recovery(const std::shared_ptr<infrast::TaskData>& task_data)
{
    LogTraceFunction;

    static const std::string FiaName = "菲亚梅塔";

    // 与 InfrastTask 一致：先单放目标干员到 1 号宿舍，再按 [目标, 菲亚梅塔] 换位以可靠触发肥鸭技能
    infrast::CustomFacilityConfig pre_cfg(1);
    pre_cfg.front().names = { m_operator };
    InfrastDormTask pre_task(m_callback, m_inst, TaskType);
    pre_task.set_task_id(m_task_id);
    pre_task.set_task_data(task_data);
    pre_task.set_custom_config(std::move(pre_cfg));
    pre_task.set_suppress_unconfigured_notice(true);
    if (!pre_task.run()) {
        Log.warn("WorkshopSynthesis | Fiammetta pre-dorm step failed");
        return false;
    }

    infrast::CustomFacilityConfig fia_cfg(1);
    auto& room = fia_cfg.front();
    room.names = { m_operator, FiaName };
    room.sort = true;
    InfrastDormTask fia_task(m_callback, m_inst, TaskType);
    fia_task.set_task_id(m_task_id);
    fia_task.set_task_data(task_data);
    fia_task.set_custom_config(std::move(fia_cfg));
    fia_task.set_suppress_unconfigured_notice(true);
    if (!fia_task.run()) {
        Log.warn("WorkshopSynthesis | Fiammetta dorm swap step failed");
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

    if (!run_task("WorkshopSynthesis@OpenRecipeList", 2)) {
        run_task("WorkshopSynthesis@OpenRecipeListFallback", 1);
    }

    // 切到「精英材料」分类，只浏览紫/金等精英材料
    run_task("WorkshopSynthesis@EliteMaterialTab", 3);

    if (try_select_material_on_page(item_id, item_name)) {
        return detect_task("MiniGame@MaterialSynthesis@Workshop", 5);
    }

    // 回到配方列表顶部，再逐页向下扫描
    for (int i = 0; i < ScrollToTopSwipes && !need_exit(); ++i) {
        run_task("WorkshopSynthesis@ScrollRecipeTop", 0);
    }

    cv::Mat prev_image;
    for (int page = 0; page < MaxRecipeScrollPages && !need_exit(); ++page) {
        if (try_select_material_on_page(item_id, item_name)) {
            return detect_task("MiniGame@MaterialSynthesis@Workshop", 5);
        }

        const cv::Mat cur_image = ctrler()->get_image();
        if (!prev_image.empty() && images_nearly_identical(prev_image, cur_image)) {
            Log.info("WorkshopSynthesis | reached bottom of recipe list for", item_id, item_name);
            break;
        }
        prev_image = cur_image;

        run_task("WorkshopSynthesis@ScrollRecipeDown", 0);
    }

    run_task("WorkshopSynthesis@CloseRecipeList", 1);
    return false;
}

bool asst::WorkshopSynthesisTask::try_select_material_on_page(
    const std::string& item_id,
    const std::string& item_name)
{
    if (!item_name.empty()) {
        Task.get<OcrTaskInfo>("WorkshopSynthesis@SelectMaterialByOcr")->text = { item_name };
        if (ProcessTask(*this, { "WorkshopSynthesis@SelectMaterialByOcr" }).set_retry_times(0).run()) {
            Log.info("WorkshopSynthesis | selected material by OCR:", item_id, item_name);
            return true;
        }
    }

    // OCR 未命中时（如混合字母数字名称），尝试用材料图标模板在网格中定位点击
    const cv::Mat& item_templ = TemplResource::get_instance().get_templ(item_id);
    if (!item_templ.empty()) {
        const auto task_ptr = Task.get<MatchTaskInfo>("WorkshopSynthesis@RecipeGridMatch");
        Matcher matcher(ctrler()->get_image());
        matcher.set_task_info(task_ptr);
        for (const double scale : { 0.85, 1.0, 1.15 }) {
            cv::Mat scaled;
            cv::resize(item_templ, scaled, cv::Size(), scale, scale, cv::INTER_LINEAR);
            matcher.set_templ(std::move(scaled));
            if (const auto res = matcher.analyze()) {
                Log.info(
                    "WorkshopSynthesis | selected material by template:",
                    item_id,
                    item_name,
                    "score:",
                    res->score);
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
