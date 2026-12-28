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
#include "Task/Infrast/InfrastDormTask.h"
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
// 心情优先模式的安全阀：单层最多合成这么多批（正常情况下由干员心情先耗尽）
constexpr int MaxMaintainMoodCrafts = 500;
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

void asst::MaterialSynthesisTaskPlugin::set_maintain_plans(std::vector<MaintainPlan> plans)
{
    m_maintain_plans = std::move(plans);
}

void asst::MaterialSynthesisTaskPlugin::set_operators(std::vector<OperatorSpec> operators)
{
    m_operators = std::move(operators);
}

// 取配置里该干员对该材料要求的最低提升率；干员没配在列表里（不该发生）时返回 0
int asst::MaterialSynthesisTaskPlugin::spec_min_bonus_for(
    const std::string& operator_id,
    const std::string& material_id,
    int material_rarity) const noexcept
{
    // 身份识别有歧义时 operator_id 可能是别人/认不出来：此时按“覆盖该材料的规格里最高要求”判，
    // 宁可严格也不让不达标的干员混过去（用户自己添加干员时已负责其练度达标）。
    int best = 0;
    bool matched = false;
    for (const auto& op : m_operators) {
        const bool material_ok = op.material_ids.empty() || std::ranges::find(op.material_ids, material_id) != op.material_ids.end();
        const bool rarity_ok = op.rarities.empty() || std::ranges::find(op.rarities, material_rarity) != op.rarities.end();
        if (!material_ok || !rarity_ok) {
            continue;
        }
        if (op.operator_id == operator_id) {
            return op.min_bonus;
        }
        best = std::max(best, op.min_bonus);
        matched = true;
    }
    return matched ? best : 0;
}

bool asst::MaterialSynthesisTaskPlugin::spec_rearrange_before(const std::string& operator_id) const noexcept
{
    return std::ranges::any_of(m_operators, [&](const OperatorSpec& op) {
        return op.rearrange_before && op.operator_id == operator_id;
    });
}

void asst::MaterialSynthesisTaskPlugin::set_reserve_by_rarity(std::unordered_map<int, int> reserve)
{
    for (auto& [rarity, count] : reserve) {
        count = std::max(0, count);
    }
    m_reserve_by_rarity = std::move(reserve);
}

void asst::MaterialSynthesisTaskPlugin::set_rearrange_dorm(bool rearrange_dorm) noexcept
{
    m_rearrange_dorm = rearrange_dorm;
}

bool asst::MaterialSynthesisTaskPlugin::_run()
{
    LogTraceFunction;
    if (need_exit()) {
        return false;
    }
    report_status("MaterialSynthesisStart");

    if (!m_maintain_material_id.empty() || !m_maintain_plans.empty()) {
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
        0, material_stack, operation_budget, processing_task, operator_selection_initialized, nullptr);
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
    int* target_count)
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
    // 目标数量 = 库存缺口；干员心情不够就换下一位，全都用完就收尾。
    const bool maintain = target_count != nullptr;
    int remaining = target_count ? *target_count : 0;
    int mood_crafts = 0;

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

        int batch_count = std::min(target, MaxMaterialBatch);
        if (maintain && !m_reserve_by_rarity.empty()) {
            batch_count = clamp_batch_by_reserve(material_id, *material_rarity, batch_count);
            if (batch_count <= 0) {
                const int reserve = m_reserve_by_rarity.contains(*material_rarity - 1)
                                        ? m_reserve_by_rarity.at(*material_rarity - 1)
                                        : 0;
                LogInfo << "MaterialSynthesis | maintain reserve reached" << material_id << reserve;
                report_status(
                    "MaterialSynthesisReserveReached",
                    json::object {
                        { "material", first_material_name },
                        { "material_id", material_id },
                        { "reserve", reserve },
                    });
                result = Result::InsufficientResources;
                break;
            }
        }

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
                int child_target = 0;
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
                    maintain ? &child_target : nullptr);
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
            if (result == Result::OperatorUnavailable && maintain) {
                LogInfo << "MaterialSynthesis | no eligible operator left" << material_id;
                report_status(
                    "MaterialSynthesisOperatorsExhausted",
                    json::object {
                        { "material", first_material_name },
                        { "material_id", material_id },
                        { "crafts", mood_crafts },
                    });
                result = Result::OperatorsExhausted;
                break;
            }
            if (result != Result::Completed) {
                break;
            }
            operator_selection_initialized = true;

            // ｢使用芳汀、白铁前撤下加工站干员并重排宿舍｣：这两位干员的加成取决于宿舍里有多少
            // 心情达标的干员，先用前撤下干员、按基建换班的宿舍轮重排宿舍（把高心情干员编入宿舍），
            // 再回配方页重新选人，之后才读加成。
            if (maintain && !need_exit()) {
                const std::string chosen_id = processing_task.last_selected_operator_id();
                if (spec_rearrange_before(chosen_id) && m_rearranged_operators.emplace(chosen_id).second) {
                    LogInfo << "MaterialSynthesis | rearrange before using operator" << chosen_id << material_id;
                    report_status(
                        "MaterialSynthesisRearrangeBefore",
                        json::object {
                            { "material", first_material_name },
                            { "material_id", material_id },
                            { "operator_id", chosen_id },
                        });
                    if (rearrange_dorm_and_reselect(material_id, *material_rarity, operator_changed, processing_task)) {
                        operator_selection_initialized = true;
                    }
                    else {
                        LogInfo << "MaterialSynthesis | rearrange before failed" << chosen_id << material_id;
                    }
                }
            }

            // 维护模式：合成前检查加工站干员的副产品产出概率提升率。
            // 这是｢省干员心情｣的任务：不达标的干员跳过（记入 rejected，本次任务不再用），
            // 不回落到自动最优干员；全部都不达标就停止。
            while (maintain && !m_operators.empty() && !need_exit()) {
                // 身份识别有歧义时（技能交集多人）operator_id 可能是别人，所以拒绝时按脸记录。
                const std::string current_face = processing_task.last_selected_operator_face();
                if (current_face.empty()) {
                    // 选中了但读不到脸：不能可靠排除（可能只是识别抖动），直接收尾避免死循环
                    LogInfo << "MaterialSynthesis | selected operator face missing" << material_id;
                    result = Result::OperatorsExhausted;
                    break;
                }
                const auto bonus_opt = processing_task.read_output_bonus();
                // 游戏显示的是 ｢基础概率 + 干员加点｣（如 10%+10%）；技能文案里的
                // ｢提升100%｣ 是相对基础概率的百分比，换算回技能百分比再判断。
                const int base = bonus_opt ? bonus_opt->first : 0;
                const int added = bonus_opt ? bonus_opt->second : -1;
                const int skill_percent = (added < 0 || base <= 0) ? -1 : (added * 100 + base / 2) / base;
                const std::string chosen_id = processing_task.last_selected_operator_id();
                // 该材料在配置里要求的提升率（多个干员覆盖同一材料时取最高要求）
                const int required = spec_min_bonus_for(chosen_id, material_id, *material_rarity);
                LogInfo << "MaterialSynthesis | operator bonus check" << chosen_id << material_id << "base"
                        << base << "added" << added << "skill_percent" << skill_percent << "required"
                        << required;
                // 心情为 0 的干员，游戏把副产品概率显示成 ｢0%｣（读不出 ｢x%+y%｣）。
                // 这种是｢心情用完了｣，不能按“效率不达标”处理。
                const bool mood_dead =
                    skill_percent < 0 && detect_task("MiniGame@MaterialSynthesis@LowMood");
                // 效率达标才用：干员的练度/精英化由用户自己负责，程序只认配方页实际显示的概率。
                if (skill_percent >= required && !mood_dead) {
                    report_status(
                        "MaterialSynthesisEfficiency",
                        json::object {
                            { "material", first_material_name },
                            { "material_id", material_id },
                            { "operator_id", chosen_id },
                            { "base", base },
                            { "added", added },
                            { "bonus", skill_percent },
                        });
                    break;
                }
                if (mood_dead) {
                    LogInfo << "MaterialSynthesis | operator mood exhausted" << chosen_id << material_id
                            << "crafts" << mood_crafts;
                    report_status(
                        "MaterialSynthesisOperatorMoodExhausted",
                        json::object {
                            { "material", first_material_name },
                            { "material_id", material_id },
                            { "operator_id", chosen_id },
                            { "crafts", mood_crafts },
                        });
                }
                else {
                    LogInfo << "MaterialSynthesis | operator below requirement, rejecting" << chosen_id
                            << skill_percent << required;
                }
                processing_task.reject_face(current_face);
                report_status(
                    "MaterialSynthesisOperatorRejected",
                    json::object {
                        { "material", first_material_name },
                        { "material_id", material_id },
                        { "operator_id", chosen_id },
                        { "base", base },
                        { "added", added },
                        { "bonus", skill_percent },
                        { "required", required },
                    });
                processing_task.clear_last_selected();
                result = select_processing_operator(
                    material_id,
                    *material_rarity,
                    false,
                    operator_changed,
                    processing_task);
                if (result == Result::OperatorUnavailable) {
                    LogInfo << "MaterialSynthesis | no eligible operator left" << material_id;
                    report_status(
                        "MaterialSynthesisOperatorsExhausted",
                        json::object {
                            { "material", first_material_name },
                            { "material_id", material_id },
                            { "crafts", mood_crafts },
                        });
                    result = Result::OperatorsExhausted;
                    break;
                }
                if (result != Result::Completed) {
                    break;
                }
                const std::string next_face = processing_task.last_selected_operator_face();
                // select_operator 找不到人时会原样留着上一位（已被排除）→ 名单里的干员都用完了
                if (next_face.empty() || next_face == current_face) {
                    LogInfo << "MaterialSynthesis | no eligible operator left" << material_id;
                    report_status(
                        "MaterialSynthesisOperatorsExhausted",
                        json::object {
                            { "material", first_material_name },
                            { "material_id", material_id },
                            { "crafts", mood_crafts },
                        });
                    result = Result::OperatorsExhausted;
                    break;
                }
            }
            if (result != Result::Completed) {
                break;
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
            if (maintain) {
                // 心情用完了（连 1 份都做不了）→ 按脸排除这位，回循环顶部重新选人
                const std::string tired_id = processing_task.last_selected_operator_id();
                const std::string tired_face = processing_task.last_selected_operator_face();
                LogInfo << "MaterialSynthesis | operator mood exhausted" << tired_id << material_id << "crafts"
                        << mood_crafts;
                report_status(
                    "MaterialSynthesisOperatorMoodExhausted",
                    json::object {
                        { "material", first_material_name },
                        { "material_id", material_id },
                        { "operator_id", tired_id },
                        { "crafts", mood_crafts },
                    });
                processing_task.reject_face(tired_face);
                processing_task.clear_last_selected();
                continue;
            }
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
            ++mood_crafts;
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
    // 把剩余缺口写回调用方（根配方用于跨干员接力时统计进度）
    if (target_count) {
        *target_count = remaining;
    }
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



// 读取当前配方第 ingredient 个材料节点的 ｢拥有/需要｣：OCR 取 ｢have/need｣ 两个数字
std::optional<std::pair<int, int>> asst::MaterialSynthesisTaskPlugin::read_ingredient_counts(int ingredient)
{
    const std::string task_name =
        "MiniGame@MaterialSynthesis@Maintain@Ingredient" + std::to_string(ingredient) + "Have";
    RegionOCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info(task_name);
    analyzer.set_use_raw(true);
    if (!analyzer.analyze()) {
        return std::nullopt;
    }
    const std::string& text = analyzer.get_result().text;
    const auto slash = text.find('/');
    if (slash == std::string::npos) {
        return std::nullopt;
    }
    int have = 0;
    int need = 0;
    const auto [ptr1, ec1] = std::from_chars(text.data(), text.data() + slash, have);
    const char* rest = text.c_str() + slash + 1;
    const auto [ptr2, ec2] = std::from_chars(rest, text.c_str() + text.size(), need);
    if (ec1 != std::errc {} || ec2 != std::errc {}) {
        return std::nullopt;
    }
    return std::pair { have, need };
}

// 按｢素材品质｣的保留量收紧本批数量：配料时保证各下级素材在加工后仍不低于该品质的保留量。
// 精英材料的配方里所有下级素材都比目标低一个稀有度，故用目标稀有度 - 1 查表。
int asst::MaterialSynthesisTaskPlugin::clamp_batch_by_reserve(const std::string& material_id, int material_rarity, int batch_count)
{
    const auto& formula = ItemData.get_formula(material_id);
    if (formula.empty()) {
        return batch_count;
    }
    const int ingredient_rarity = material_rarity - 1;
    if (!m_reserve_by_rarity.contains(ingredient_rarity)) {
        return batch_count;
    }
    const int reserve = m_reserve_by_rarity.at(ingredient_rarity);
    if (reserve <= 0) {
        return batch_count;
    }
    int limit = batch_count;
    for (int ingredient = 1; ingredient <= 3; ++ingredient) {
        const auto counts = read_ingredient_counts(ingredient);
        if (!counts || counts->second <= 0) {
            continue;
        }
        const int have = counts->first;
        const int need = counts->second;
        const int allowed = have <= reserve ? 0 : (have - reserve) / need;
        LogInfo << "MaterialSynthesis | maintain reserve check" << material_id << ingredient << have << need
                << "reserve" << reserve << "allowed" << allowed;
        limit = std::min(limit, allowed);
        if (limit <= 0) {
            break;
        }
    }
    return limit;
}


bool asst::MaterialSynthesisTaskPlugin::release_operator_and_rearrange_dorm()
{
    LogTraceFunction;
    if (need_exit()) {
        return false;
    }

    // 1) 撤下加工站干员：打开干员列表 → 取消选中当前干员 → 确认 → 回配方页
    if (!run_task("MiniGame@MaterialSynthesis@OpenOperatorList", 2) || need_exit()) {
        LogInfo << "MaterialSynthesis | release operator: open operator list failed";
        return false;
    }
    {
        InfrastProcessingTask processing_task(m_callback, m_inst, m_task_chain);
        processing_task.set_task_id(m_task_id);
        if (!processing_task.release_operator() || need_exit()) {
            LogInfo << "MaterialSynthesis | release operator: release failed";
            return false;
        }
    }
    report_status("MaterialSynthesisOperatorReleased");

    // 2) 回基建主界面，按 MAA 基建换班的宿舍轮（清空休整位 → 按心情补入低心情干员）重排宿舍
    if (!run_task("InfrastBegin", 2) || need_exit()) {
        LogInfo << "MaterialSynthesis | release operator: return to infrast main failed";
        return false;
    }
    InfrastDormTask dorm_task(m_callback, m_inst, m_task_chain);
    dorm_task.set_task_id(m_task_id);
    dorm_task.set_default_mode(true);
    dorm_task.set_prepare_phase(false);
    dorm_task.set_mood_threshold(0.3);
    dorm_task.set_ignore_error(true);
    if (!dorm_task.run()) {
        LogInfo << "MaterialSynthesis | dorm rearrange failed";
        return false;
    }
    report_status("MaterialSynthesisDormRearranged");
    return true;
}

bool asst::MaterialSynthesisTaskPlugin::rearrange_dorm_and_reselect(
    const std::string& material_id,
    int material_rarity,
    bool& operator_changed,
    InfrastProcessingTask& processing_task)
{
    LogTraceFunction;
    if (!release_operator_and_rearrange_dorm()) {
        return false;
    }
    if (need_exit()) {
        return false;
    }
    // 回基建主界面 → 加工站 → 配方页（与 run_maintain 进入流程一致）
    if (!run_task("InfrastBegin", 2) || need_exit()) {
        LogInfo << "MaterialSynthesis | rearrange before: return to infrast main failed";
        return false;
    }
    if (!processing_task.enter_workshop() || need_exit()) {
        LogInfo << "MaterialSynthesis | rearrange before: enter workshop failed";
        return false;
    }
    if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
        if (!run_task("MiniGame@MaterialSynthesis@Maintain@EnterRecipe", 2) ||
            !detect_task("MiniGame@MaterialSynthesis@Workshop") || need_exit()) {
            LogInfo << "MaterialSynthesis | rearrange before: enter recipe page failed";
            return false;
        }
    }
    if (!ensure_maintain_recipe(material_id) || need_exit()) {
        LogInfo << "MaterialSynthesis | rearrange before: back to material failed" << material_id;
        return false;
    }

    // 干员槽是空的（已撤下）：扫一遍新的干员列表再选人
    processing_task.reset_material_synthesis_cache();
    processing_task.clear_last_selected();
    const bool operator_missing = run_task("MiniGame@MaterialSynthesis@NoOperator", 0);
    const Result select_result =
        select_processing_operator(material_id, material_rarity, operator_missing, operator_changed, processing_task);
    if (select_result != Result::Completed) {
        return false;
    }
    LogInfo << "MaterialSynthesis | rearrange before: reselected" << processing_task.last_selected_operator_id();
    return true;
}

bool asst::MaterialSynthesisTaskPlugin::run_maintain()
{
    LogTraceFunction;
    if (need_exit()) {
        return false;
    }

    // 计划列表：GUI 传整份计划；旧调用只给单个 material_id + count 时也兼容。
    std::vector<MaintainPlan> plans = m_maintain_plans;
    if (plans.empty() && !m_maintain_material_id.empty() && m_maintain_count > 0) {
        plans.push_back(MaintainPlan { .material_id = m_maintain_material_id, .count = m_maintain_count });
    }
    if (plans.empty()) {
        LogInfo << "MaterialSynthesis | maintain has no plan";
        report_result(Result::Completed);
        return true;
    }

    // 使用独立任务实例，避免材料合成缓存和页面操作进入常规基建任务对象。
    InfrastProcessingTask processing_task(m_callback, m_inst, m_task_chain);
    processing_task.set_task_id(m_task_id);
    {
        std::vector<InfrastProcessingTask::OperatorSpec> specs;
        specs.reserve(m_operators.size());
        for (const auto& op : m_operators) {
            specs.emplace_back(InfrastProcessingTask::OperatorSpec {
                .operator_id = op.operator_id,
                .material_ids = op.material_ids,
                .rarities = op.rarities,
                .min_bonus = op.min_bonus,
            });
        }
        processing_task.set_operator_specs(std::move(specs));
    }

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

    std::unordered_set<std::string> material_stack;
    // 目标数量大（含递归补料）时操作预算按目标放大，避免预算先于目标耗尽
    int operation_budget = std::max({ MaxMaterialOperations, MaxMaintainMoodCrafts * 4 });

    // 计划材料逐条处理：每条都按当前的缺口合成，干员心情不够时 Core 会换名单里下一位；
    // 名单里的干员都用完了（OperatorsExhausted）就收尾，这是正常结束。
    Result result = Result::Completed;
    for (const auto& plan : plans) {
        if (need_exit()) {
            result = Result::Cancelled;
            break;
        }
        if (plan.count <= 0) {
            continue;
        }
        if (!ensure_maintain_recipe(plan.material_id) || need_exit()) {
            if (need_exit()) {
                result = Result::Cancelled;
                break;
            }
            LogInfo << "MaterialSynthesis | maintain navigation failed" << plan.material_id;
            save_img(utils::path("debug") / utils::path("material_synthesis"), false);
            result = Result::NavigationFailed;
            break;
        }
        // 换材料后必须重新确认干员：每位干员的可用材料范围不同，不能让上一位硬套
        bool operator_selection_initialized = false;
        int target = plan.count;
        result = synthesize_material(
            0,
            material_stack,
            operation_budget,
            processing_task,
            operator_selection_initialized,
            &target);
        if (result == Result::OperatorsExhausted) {
            // 配置里的干员心情都用完了：整个任务正常结束，不再处理后面的计划
            LogInfo << "MaterialSynthesis | maintain operators exhausted" << plan.material_id
                    << "remaining operations" << operation_budget;
            break;
        }
        if (result != Result::Completed) {
            break;
        }
    }

    LogInfo << "MaterialSynthesis | maintain finished" << result_name(result) << "remaining operations"
            << operation_budget;
    const bool success = result == Result::Completed || result == Result::OperatorsExhausted;
    if (success && m_rearrange_dorm && !need_exit()) {
        if (!release_operator_and_rearrange_dorm()) {
            LogInfo << "MaterialSynthesis | maintain finished but release operator / rearrange dorm failed";
        }
    }
    if (result != Result::Cancelled && !need_exit()) {
        if (!success) {
            save_img(utils::path("debug") / utils::path("material_synthesis"), false);
        }
        report_result(success ? Result::Completed : result);
    }
    return success;
}

bool asst::MaterialSynthesisTaskPlugin::ensure_maintain_recipe(const std::string& material_id)
{
    LogTraceFunction;
    if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
        return false;
    }
    // 当前配方不是目标材料时，打开材料列表并选择目标材料
    const auto current = recognize_material();
    if (current && *current == material_id) {
        return true;
    }
    if (!run_task("MiniGame@MaterialSynthesis@Maintain@OpenMaterialList", 1) ||
        !detect_task("MiniGame@MaterialSynthesis@Maintain@RecipeListFlag") ||
        !select_material_from_list(material_id) || need_exit()) {
        return false;
    }
    if (!detect_task("MiniGame@MaterialSynthesis@Workshop")) {
        return false;
    }
    const auto selected = recognize_material();
    if (!selected || *selected != material_id) {
        LogInfo << "MaterialSynthesis | maintain material mismatch" << material_id << selected.value_or("<none>");
        return false;
    }
    return true;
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
            // 实测偶发：点中了卡片却没打开配方页（点落在卡片边缘 / 列表还在惯性滑动），
            // 之后 recognize 失败就直接判定导航失败。这里重试点击：首次沿用随机点，之后点矩形中心。
            const Point center { hit->rect.x + hit->rect.width / 2, hit->rect.y + hit->rect.height / 2 };
            for (int attempt = 0; attempt < 3 && !need_exit(); ++attempt) {
                if (attempt == 0) {
                    ctrler()->click(hit->rect);
                }
                else {
                    ctrler()->click(center);
                }
                sleep(1200);
                const auto now = recognize_material();
                if (now && *now == material_id) {
                    return true;
                }
                LogInfo << "MaterialSynthesis | maintain list click did not open target, retry" << attempt
                        << now.value_or("<none>");
                if (!detect_task("MiniGame@MaterialSynthesis@Maintain@RecipeListFlag")) {
                    LogInfo << "MaterialSynthesis | maintain list click opened wrong material" << now.value_or("<none>");
                    return false;
                }
            }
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
    // 选人失败（名单里没有可用干员 / 都已被排除）必须如实报 OperatorUnavailable，
    // 不能再当 Completed 返回，否则调用方拿不到“没人了”的信号。
    if (!return_to_workshop()) {
        return Result::NavigationFailed;
    }
    return Result::OperatorUnavailable;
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
    case Result::OperatorsExhausted:
        return "operators_exhausted";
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