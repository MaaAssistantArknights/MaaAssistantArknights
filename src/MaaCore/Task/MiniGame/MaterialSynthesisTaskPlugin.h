#pragma once

#include "Task/AbstractTaskPlugin.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace asst
{
class InfrastProcessingTask;

class MaterialSynthesisTaskPlugin final : public AbstractTaskPlugin
{
public:
    using AbstractTaskPlugin::AbstractTaskPlugin;
    virtual ~MaterialSynthesisTaskPlugin() override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;

    // 库存保持模式：给定目标材料与需要合成的数量，由插件自行进入加工站并合成
    void set_maintain_target(std::string material_id, int count);

    // 库存保持模式（计划列表）：外层按干员顺序、内层按材料顺序，按缺口合成。
    // count 是该材料的剩余缺口（库存已达到目标的材料不传或传 0）。
    struct MaintainPlan
    {
        std::string material_id;
        int count = 0;
    };

    void set_maintain_plans(std::vector<MaintainPlan> plans);

    // 合成干员规格：按优先级排列；目标材料为空表示任意精英材料；min_bonus 为要求的产出率提升（%）
    // rearrange_before：使用该干员前先撤下加工站干员并按基建换班的宿舍轮重排宿舍（芳汀/白铁靠宿舍人数加成）
    struct OperatorSpec
    {
        std::string operator_id;
        std::vector<std::string> material_ids;
        std::vector<int> rarities;
        int min_bonus = 0;
        bool rearrange_before = false;
    };

    void set_operators(std::vector<OperatorSpec> operators);

    // 按品质（稀有度）设置素材保留量：配料时保证该品质的下级素材库存不低于该值
    void set_reserve_by_rarity(std::unordered_map<int, int> reserve);

    // 合成完成后是否撤下加工站干员并重排宿舍（同基建换班的宿舍轮），默认 false
    void set_rearrange_dorm(bool rearrange_dorm) noexcept;

protected:
    virtual bool _run() override;

private:
    enum class Result
    {
        Completed,
        InsufficientResources,
        OperatorUnavailable,
        // 维护模式：配置里的干员都用完心情了（正常结束，不是失败）
        OperatorsExhausted,
        Unsupported,
        NavigationFailed,
        Cancelled,
    };

    Result synthesize_material(
        int depth,
        std::unordered_set<std::string>& material_stack,
        int& operation_budget,
        InfrastProcessingTask& processing_task,
        bool& operator_selection_initialized,
        int* target_count);
    Result select_processing_operator(
        const std::string& material_id,
        int material_rarity,
        bool operator_missing,
        bool& operator_changed,
        InfrastProcessingTask& processing_task);

    bool run_task(const std::string& task_name, int retry_times = 3);
    bool detect_task(const std::string& task_name);
    bool run_maintain();
    // 切到指定材料的配方页（已在配方页且材料一致时直接返回 true）
    bool ensure_maintain_recipe(const std::string& material_id);
    bool release_operator_and_rearrange_dorm();
    // 撤下加工站干员并重排宿舍后回到当前材料配方页，重新选人（芳汀/白铁用前调用）
    bool rearrange_dorm_and_reselect(const std::string& material_id, int material_rarity,
                                     bool& operator_changed, InfrastProcessingTask& processing_task);
    std::optional<std::pair<int, int>> read_ingredient_counts(int ingredient);
    int clamp_batch_by_reserve(const std::string& material_id, int material_rarity, int batch_count);
    bool select_material_from_list(const std::string& material_id);
    bool return_to_workshop();
    std::optional<int> read_number(const std::string& task_name);
    std::optional<std::string> recognize_material();
    void report_status(std::string what, json::value details = json::object());
    void report_result(Result result);

    static std::string_view result_name(Result result);

    std::string m_maintain_material_id;
    int m_maintain_count = 0;
    std::vector<MaintainPlan> m_maintain_plans;
    std::vector<OperatorSpec> m_operators;
    std::unordered_map<int, int> m_reserve_by_rarity;
    int spec_min_bonus_for(const std::string& operator_id, const std::string& material_id, int material_rarity) const noexcept;
    bool spec_rearrange_before(const std::string& operator_id) const noexcept;
    std::unordered_set<std::string> m_rearranged_operators;
    bool m_rearrange_dorm = false;
};
} // namespace asst
