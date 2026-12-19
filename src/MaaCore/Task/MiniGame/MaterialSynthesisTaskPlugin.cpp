#include "MaterialSynthesisTaskPlugin.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <unordered_set>

#include "MaaUtils/NoWarningCV.hpp"

#include "Config/Miscellaneous/ItemConfig.h"
#include "Config/TaskData.h"
#include "Config/TemplResource.h"
#include "Controller/Controller.h"
#include "Task/Infrast/InfrastProcessingTask.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/Miscellaneous/MaterialSynthesisImageAnalyzer.h"
#include "Vision/RegionOCRer.h"

namespace
{
constexpr int MaxMaterialDepth = 8;
constexpr int MaxMaterialOperations = 64;
constexpr int MaxMaterialBatch = 24;
constexpr int MaxMoodProbeIncreaseClicks = 11;
constexpr int MaxMaintainListPages = 16;
// 材料列表页的图标比 items/<id>.png 模板大（实测 1280x720 空间下约 1.33 倍）
constexpr double MaintainListItemScale = 1.33;
}

bool asst::MaterialSynthesisTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    const std::string& task = details.get("details", "task", "");
    return task == "MiniGame@MaterialSynthesis@Begin" || task == "MiniGame@MaterialSynthesis@Maintain@Begin";
}

void asst::MaterialSynthesisTaskPlugin::set_maintain_target(std::string material_id, int count)
{
    m_maintain_material_id = std::move(material_id);
    m_maintain_count = count;
}

void asst::MaterialSynthesisTaskPlugin::set_preferred_operator(std::string operator_id)
{
    m_preferred_operator_id = std::move(operator_id);
}

bool asst::MaterialSynthesisTaskPlugin::_run()
{
    LogTraceFunction;
    if (need_exit()) {
        return false;
    }
    report_status("MaterialSynthesisStart");

    if (!m_maintain_material_id.empty()) {
        return run_maintain();
    }

    if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
        if (need_exit()) {
            return false;
        }
        Log.error("MaterialSynthesis | start from the material synthesis page");
        save_img(utils::path("debug") / utils::path("material_synthesis"), false);
        report_result(Result::NavigationFailed);
        return false;
    }

    // 使用独立任务实例，避免材料合成缓存和页面操作进入常规基建任务对象。
    InfrastProcessingTask processing_task(m_callback, m_inst, m_task_chain);
    processing_task.set_task_id(m_task_id);
    std::unordered_set<std::string> material_stack;
    int operation_budget = MaxMaterialOperations;
    bool operator_selection_initialized = false;
    const Result result = synthesize_material(
        0, material_stack, operation_budget, processing_task, operator_selection_initialized, std::nullopt);
    Log.info("MaterialSynthesis | finished", result_name(result), "remaining operations", operation_budget);
    if (result != Result::Cancelled && !need_exit()) {
        if (result != Result::Completed) {
            save_img(utils::path("debug") / utils::path("material_synthesis"), false);
        }
        report_result(result);
    }
    return result == Result::Completed;
}

asst::MaterialSynthesisTaskPlugin::Result asst::MaterialSynthesisTaskPlugin::synthesize_material(
    int depth,
    std::unordered_set<std::string>& material_stack,
    int& operation_budget,
    InfrastProcessingTask& processing_task,
    bool& operator_selection_initialized,
    std::optional<int> target_count)
{
    if (need_exit()) {
        return Result::Cancelled;
    }
    if (depth >= MaxMaterialDepth || operation_budget <= 0) {
        Log.warn("MaterialSynthesis | recursion limit reached", depth, operation_budget);
        return Result::InsufficientResources;
    }
    if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
        return Result::NavigationFailed;
    }

    const auto first_material_id = recognize_material();
    if (!first_material_id) {
        return Result::Unsupported;
    }
    const std::string& material_id = *first_material_id;
    const std::string& first_material_name = ItemData.get_item_name(material_id);
    const auto material_rarity = ItemData.get_item_rarity(material_id);
    if (!material_rarity) {
        Log.warn("MaterialSynthesis | material rarity is not in item config", material_id);
        return Result::Unsupported;
    }
    if (!material_stack.emplace(material_id).second) {
        Log.warn("MaterialSynthesis | recipe cycle detected", material_id);
        return Result::InsufficientResources;
    }

    // 维护模式：按调用方给定的数量合成（页面上的 RequiredCount 是干员培养跳转预填的缺口，维护模式不可用）
    const bool maintain = target_count.has_value();
    int remaining = target_count.value_or(0);

    // 根配方由用户手动打开；递归进入的材料必然有父配方，只在完成时识别并点击返回。
    const bool has_parent = depth > 0;
    Result result = Result::Completed;
    while (!need_exit()) {
        if (maintain) {
            if (remaining <= 0) {
                break;
            }
        }
        else if (detect_task("MiniGame@MaterialSynthesis@Satisfied")) {
            break;
        }
        if (operation_budget <= 0) {
            result = Result::InsufficientResources;
            break;
        }
        --operation_budget;
        if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
            result = Result::NavigationFailed;
            break;
        }

        const auto current_material_id = recognize_material();
        if (!current_material_id || *current_material_id != material_id) {
            result = Result::Unsupported;
            break;
        }
        int target = 0;
        if (maintain) {
            target = remaining;
        }
        else {
            const auto count = read_number("MiniGame@MaterialSynthesis@RequiredCount");
            if (!count || *count <= 0) {
                result = Result::Unsupported;
                break;
            }
            target = *count;
        }
        if (target <= 0) {
            result = Result::Unsupported;
            break;
        }
        report_status(
            "MaterialSynthesisMaterial",
            json::object {
                { "material", first_material_name },
                { "material_id", material_id },
                { "rarity", *material_rarity },
                { "depth", depth },
                { "count", target },
            });

        const int batch_count = std::min(target, MaxMaterialBatch);

        // 三个下级材料都需要独立检查并补足，再加工当前配方。
        for (int ingredient = 1; ingredient <= 3; ++ingredient) {
            const std::string prefix = "MiniGame@MaterialSynthesis@Ingredient" + std::to_string(ingredient);
            // Available 任务在识别成功后直接点击对应的下级材料。
            if (run_task(prefix + "Available", 0)) {
                report_status(
                    "MaterialSynthesisIngredient",
                    json::object {
                        { "material", first_material_name },
                        { "material_id", material_id },
                        { "depth", depth },
                        { "ingredient", ingredient },
                    });
                std::optional<int> child_target;
                if (maintain) {
                    const auto child_id = recognize_material();
                    const auto& formula = ItemData.get_formula(material_id);
                    if (!child_id || !formula.contains(*child_id)) {
                        LogInfo << "MaterialSynthesis | maintain child formula missing" << material_id;
                        result = Result::Unsupported;
                        break;
                    }
                    child_target = formula.at(*child_id) * batch_count;
                }
                result = synthesize_material(
                    depth + 1,
                    material_stack,
                    operation_budget,
                    processing_task,
                    operator_selection_initialized,
                    child_target);
                if (result != Result::Completed) {
                    break;
                }
                const auto parent_material_id = recognize_material();
                if (!parent_material_id || *parent_material_id != material_id) {
                    result = Result::NavigationFailed;
                    break;
                }
            }
            else if (detect_task(prefix + "Unavailable")) {
                Log.warn("MaterialSynthesis | ingredient unavailable", ingredient, material_id);
                report_status(
                    "MaterialSynthesisIngredientUnavailable",
                    json::object {
                        { "material", first_material_name },
                        { "material_id", material_id },
                        { "depth", depth },
                        { "ingredient", ingredient },
                    });
                result = Result::InsufficientResources;
                break;
            }
        }
        if (result != Result::Completed) {
            break;
        }

        int selected_count = 1;
        for (; selected_count < batch_count; ++selected_count) {
            if (need_exit()) {
                result = Result::Cancelled;
                break;
            }
            if (!run_task("MiniGame@MaterialSynthesis@Increase", 0)) {
                result = Result::NavigationFailed;
                break;
            }
        }
        if (result != Result::Completed) {
            break;
        }

        // 无人进驻任务识别后直接点击空槽；已有干员时仍由独立任务点击相同位置。
        const bool operator_missing = run_task("MiniGame@MaterialSynthesis@NoOperator", 0);
        const bool mood_insufficient = !operator_missing && detect_task("MiniGame@MaterialSynthesis@LowMood");
        bool operator_changed = false;
        if (!operator_selection_initialized || operator_missing || mood_insufficient) {
            report_status(
                "MaterialSynthesisOperator",
                json::object {
                    { "material", first_material_name },
                    { "material_id", material_id },
                    { "reason",
                      operator_missing    ? "missing"
                      : mood_insufficient ? "low_mood"
                                          : "initial" },
                });
            result = select_processing_operator(
                material_id,
                *material_rarity,
                operator_missing,
                operator_changed,
                processing_task);
            if (result != Result::Completed) {
                break;
            }
            operator_selection_initialized = true;

            // 维护模式：合成前检查加工站干员的副产品产出概率提升率；指定干员没有加成时回落到自动选人
            if (maintain && !m_preferred_operator_id.empty()) {
                int bonus = processing_task.read_output_bonus_percent();
                LogInfo << "MaterialSynthesis | preferred operator bonus" << m_preferred_operator_id << bonus;
                if (bonus <= 0) {
                    LogInfo << "MaterialSynthesis | preferred operator gives no bonus, fallback to auto"
                            << m_preferred_operator_id;
                    processing_task.set_preferred_operator("");
                    result = select_processing_operator(
                        material_id,
                        *material_rarity,
                        operator_missing,
                        operator_changed,
                        processing_task);
                    if (result != Result::Completed) {
                        break;
                    }
                    bonus = processing_task.read_output_bonus_percent();
                }
                report_status(
                    "MaterialSynthesisEfficiency",
                    json::object {
                        { "material", first_material_name },
                        { "material_id", material_id },
                        { "bonus", bonus },
                    });
            }
        }

        // 更换加工站干员后数量会重置为 1，需要为新干员重新逐步加量并及时避开心情不足。
        if (operator_changed) {
            selected_count = 1;
            int increase_clicks_without_low_mood = 0;
            while (selected_count < batch_count && !need_exit()) {
                if (!run_task("MiniGame@MaterialSynthesis@Increase", 10)) {
                    result = Result::NavigationFailed;
                    break;
                }
                ++selected_count;
                if (detect_task("MiniGame@MaterialSynthesis@LowMood")) {
                    if (!run_task("MiniGame@MaterialSynthesis@Decrease", 2)) {
                        result = Result::NavigationFailed;
                    }
                    else {
                        --selected_count;
                    }
                    break;
                }
                if (need_exit()) {
                    result = Result::Cancelled;
                    break;
                }

                ++increase_clicks_without_low_mood;
                if (increase_clicks_without_low_mood >= MaxMoodProbeIncreaseClicks && selected_count < batch_count) {
                    Log.info("MaterialSynthesis | mood probe increase limit reached", selected_count, batch_count);
                    break;
                }
            }
        }
        if (result != Result::Completed) {
            break;
        }

        // 没有可替换的满心情干员时，保留当前干员并将单批数量降到其心情可承受的范围。
        while (selected_count > 1 && detect_task("MiniGame@MaterialSynthesis@LowMood") && !need_exit()) {
            if (!run_task("MiniGame@MaterialSynthesis@Decrease", 2)) {
                result = Result::NavigationFailed;
                break;
            }
            --selected_count;
        }
        if (result != Result::Completed) {
            break;
        }
        if (need_exit()) {
            result = Result::Cancelled;
            break;
        }
        if (detect_task("MiniGame@MaterialSynthesis@LowMood")) {
            result = Result::OperatorUnavailable;
            break;
        }

        report_status(
            "MaterialSynthesisCraft",
            json::object {
                { "material", first_material_name },
                { "material_id", material_id },
                { "count", selected_count },
            });
        if (!run_task("MiniGame@MaterialSynthesis@Start") || !detect_task("MiniGame@MaterialSynthesis@Workshop")) {
            result = Result::NavigationFailed;
            break;
        }
        if (maintain) {
            remaining -= selected_count;
            LogInfo << "MaterialSynthesis | maintain batch crafted" << material_id << selected_count << remaining;
            continue;
        }
        if (detect_task("MiniGame@MaterialSynthesis@Satisfied")) {
            break;
        }

        // 单批小于总缺口时继续当前配方，并共享总操作预算。
        Log.info("MaterialSynthesis | continue current recipe", material_id, operation_budget);
    }

    material_stack.erase(material_id);
    if (need_exit()) {
        return Result::Cancelled;
    }
    if (result != Result::Completed) {
        return result;
    }
    if (has_parent) {
        Log.info("MaterialSynthesis | return to parent recipe", depth);
        report_status(
            "MaterialSynthesisReturn",
            json::object {
                { "material", first_material_name },
                { "material_id", material_id },
                { "depth", depth },
            });
        if (!run_task("MiniGame@MaterialSynthesis@HasParent") || !detect_task("MiniGame@MaterialSynthesis@Workshop")) {
            return Result::NavigationFailed;
        }
    }
    return Result::Completed;
}


bool asst::MaterialSynthesisTaskPlugin::run_maintain()
{
    LogTraceFunction;
    if (need_exit()) {
        return false;
    }

    // 使用独立任务实例，避免材料合成缓存和页面操作进入常规基建任务对象。
    InfrastProcessingTask processing_task(m_callback, m_inst, m_task_chain);
    processing_task.set_task_id(m_task_id);
    processing_task.set_preferred_operator(m_preferred_operator_id);

    // 1) 回到基建主界面并进入加工站
    if (!run_task("InfrastBegin", 2) || need_exit()) {
        report_result(Result::NavigationFailed);
        return false;
    }
    if (!processing_task.enter_workshop() || need_exit()) {
        report_result(Result::NavigationFailed);
        return false;
    }
    // 2) 进入配方页（房间页左下角 ｢点击进行加工｣；已在配方页时跳过）
    if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
        if (!run_task("MiniGame@MaterialSynthesis@Maintain@EnterRecipe", 2) ||
            !detect_task("MiniGame@MaterialSynthesis@Workshop") || need_exit()) {
            LogInfo << "MaterialSynthesis | maintain enter recipe page failed";
            save_img(utils::path("debug") / utils::path("material_synthesis"), false);
            report_result(Result::NavigationFailed);
            return false;
        }
    }
    // 3) 当前配方不是目标材料时，打开材料列表并选择目标材料
    const auto current = recognize_material();
    if (!current || *current != m_maintain_material_id) {
        if (!run_task("MiniGame@MaterialSynthesis@Maintain@OpenMaterialList", 1) ||
            !detect_task("MiniGame@MaterialSynthesis@Maintain@RecipeListFlag") ||
            !select_material_from_list(m_maintain_material_id) || need_exit()) {
            LogInfo << "MaterialSynthesis | maintain navigation failed" << m_maintain_material_id;
            save_img(utils::path("debug") / utils::path("material_synthesis"), false);
            report_result(Result::NavigationFailed);
            return false;
        }
    }
    if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
        report_result(Result::NavigationFailed);
        return false;
    }
    const auto selected = recognize_material();
    if (!selected || *selected != m_maintain_material_id) {
        LogInfo << "MaterialSynthesis | maintain material mismatch" << m_maintain_material_id
                << selected.value_or("<none>");
        save_img(utils::path("debug") / utils::path("material_synthesis"), false);
        report_result(Result::NavigationFailed);
        return false;
    }

    std::unordered_set<std::string> material_stack;
    // 目标数量大（含递归补料）时操作预算按目标放大，避免预算先于目标耗尽
    int operation_budget = std::max(MaxMaterialOperations, m_maintain_count * 4);
    bool operator_selection_initialized = false;
    const Result result = synthesize_material(
        0,
        material_stack,
        operation_budget,
        processing_task,
        operator_selection_initialized,
        m_maintain_count);
    LogInfo << "MaterialSynthesis | maintain finished" << result_name(result) << "remaining operations"
            << operation_budget;
    if (result != Result::Cancelled && !need_exit()) {
        if (result != Result::Completed) {
            save_img(utils::path("debug") / utils::path("material_synthesis"), false);
        }
        report_result(result);
    }
    return result == Result::Completed;
}

bool asst::MaterialSynthesisTaskPlugin::select_material_from_list(const std::string& material_id)
{
    LogTraceFunction;
    const auto task_ptr = Task.get<MatchTaskInfo>("MiniGame@MaterialSynthesis@Maintain@ListItem");
    if (!task_ptr) {
        return false;
    }
    const cv::Mat& templ = TemplResource::get_instance().get_templ(material_id);
    if (templ.empty()) {
        LogInfo << "MaterialSynthesis | maintain item template missing" << material_id;
        return false;
    }
    cv::Mat scaled;
    cv::resize(templ, scaled, cv::Size(), MaintainListItemScale, MaintainListItemScale, cv::INTER_LINEAR);

    // 列表按类别分页签，先切到材质所属页签；切换后列表回到顶部
    std::string tab_task = "MiniGame@MaterialSynthesis@Maintain@TabElite";
    if (const auto sort_opt = ItemData.get_item_sort_id(material_id); sort_opt) {
        const int sort_id = *sort_opt;
        if (sort_id >= 80'000 && sort_id < 90'000) {
            tab_task = "MiniGame@MaterialSynthesis@Maintain@TabSkill";
        }
        else if (sort_id >= 40'000 && sort_id < 50'000) {
            tab_task = "MiniGame@MaterialSynthesis@Maintain@TabChip";
        }
        else if (sort_id >= 200'000) {
            tab_task = "MiniGame@MaterialSynthesis@Maintain@TabBasement";
        }
    }
    run_task(tab_task, 1);

    for (int page = 0; page < MaxMaintainListPages && !need_exit(); ++page) {
        if (!detect_task("MiniGame@MaterialSynthesis@Maintain@RecipeListFlag")) {
            return false;
        }
        Matcher matcher(ctrler()->get_image());
        matcher.set_task_info(task_ptr);
        matcher.set_templ(scaled);
        const auto hit = matcher.analyze();
        if (hit) {
            ctrler()->click(hit->rect);
            sleep(1000);
            const auto now = recognize_material();
            if (now && *now == material_id) {
                return true;
            }
            LogInfo << "MaterialSynthesis | maintain list click opened wrong material" << now.value_or("<none>");
            return false;
        }
        LogInfo << "MaterialSynthesis | maintain target not in current list page, swiping" << page;
        if (!run_task("MiniGame@MaterialSynthesis@Maintain@RecipeListSwipe", 1)) {
            return false;
        }
    }
    return false;
}

asst::MaterialSynthesisTaskPlugin::Result asst::MaterialSynthesisTaskPlugin::select_processing_operator(
    const std::string& material_id,
    int material_rarity,
    bool operator_missing,
    bool& operator_changed,
    InfrastProcessingTask& processing_task)
{
    operator_changed = false;
    if (!operator_missing && !run_task("MiniGame@MaterialSynthesis@OpenOperatorList")) {
        return Result::NavigationFailed;
    }
    if (processing_task.select_operator(material_id, material_rarity, operator_changed)) {
        return Result::Completed;
    }
    if (need_exit()) {
        return Result::Cancelled;
    }
    if (!return_to_workshop()) {
        return Result::NavigationFailed;
    }
    return operator_missing ? Result::OperatorUnavailable : Result::Completed;
}

bool asst::MaterialSynthesisTaskPlugin::run_task(const std::string& task_name, int retry_times)
{
    ProcessTask task(*this, { task_name });
    task.set_retry_times(retry_times);
    return task.run();
}

bool asst::MaterialSynthesisTaskPlugin::detect_task(const std::string& task_name)
{
    return run_task(task_name, 5);
}

bool asst::MaterialSynthesisTaskPlugin::return_to_workshop()
{
    for (int attempt = 0; attempt < 3 && !need_exit(); ++attempt) {
        if (detect_task("MiniGame@MaterialSynthesis@Workshop")) {
            return true;
        }
        if (!run_task("MiniGame@MaterialSynthesis@ReturnFromOperatorList", 0)) {
            return false;
        }
    }
    return detect_task("MiniGame@MaterialSynthesis@Workshop");
}

std::optional<int> asst::MaterialSynthesisTaskPlugin::read_number(const std::string& task_name)
{
    RegionOCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info(task_name);
    analyzer.set_use_raw(true);
    if (!analyzer.analyze()) {
        return std::nullopt;
    }

    std::string digits;
    for (const unsigned char character : analyzer.get_result().text) {
        if (std::isdigit(character)) {
            digits.push_back(static_cast<char>(character));
        }
        else if (!digits.empty()) {
            break;
        }
    }
    if (digits.empty()) {
        return std::nullopt;
    }

    int value = 0;
    const auto [ptr, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (error != std::errc {} || ptr != digits.data() + digits.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<std::string> asst::MaterialSynthesisTaskPlugin::recognize_material()
{
    MaterialSynthesisImageAnalyzer analyzer(ctrler()->get_image());
    if (!analyzer.analyze()) {
        return std::nullopt;
    }
    return analyzer.get_result().templ_name;
}

void asst::MaterialSynthesisTaskPlugin::report_status(std::string what, json::value details)
{
    auto info = basic_info_with_what(std::move(what));
    info["details"] = std::move(details);
    callback(AsstMsg::SubTaskExtraInfo, info);
}

void asst::MaterialSynthesisTaskPlugin::report_result(Result result)
{
    if (result == Result::Completed) {
        report_status("MaterialSynthesisCompleted");
        return;
    }
    report_status(
        "MaterialSynthesisFailed",
        json::object {
            { "result", std::string(result_name(result)) },
        });
}

std::string_view asst::MaterialSynthesisTaskPlugin::result_name(Result result)
{
    switch (result) {
    case Result::Completed:
        return "completed";
    case Result::InsufficientResources:
        return "insufficient_resources";
    case Result::OperatorUnavailable:
        return "operator_unavailable";
    case Result::Unsupported:
        return "unsupported";
    case Result::NavigationFailed:
        return "navigation_failed";
    case Result::Cancelled:
        return "cancelled";
    default:
        return "unknown";
    }
}
