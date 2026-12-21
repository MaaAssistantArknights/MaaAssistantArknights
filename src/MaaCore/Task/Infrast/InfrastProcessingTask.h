#pragma once
#include "InfrastProductionTask.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace asst
{
class InfrastProcessingTask final : public InfrastProductionTask
{
public:
    using InfrastProductionTask::InfrastProductionTask;
    virtual ~InfrastProcessingTask() override = default;

    // 材料合成使用独立实例调用此入口，不读写常规基建排班配置和缓存。
    bool select_operator(const std::string& material_id, int material_rarity, bool& operator_changed);

    // 从基建主界面进入加工站（复用 _run 的设施进入逻辑），供合成维护任务调用
    bool enter_workshop();

    // 合成干员规格：按用户设定顺序排列。
    // material_ids 非空时只对这些材料生效；rarities 非空时只对这些稀有度生效（3=紫 4=金）；
    // 两者都空表示任意精英材料。min_bonus 为要求的产出率提升（%）。
    // 非空时只在规格内挑干员，没有可用/不达标的干员就不合成（不回落到自动最优）。
    struct OperatorSpec
    {
        std::string operator_id;
        std::vector<std::string> material_ids;
        std::vector<int> rarities;
        int min_bonus = 0;
    };

    // 判断某规格是否覆盖给定材料
    static bool spec_covers(const OperatorSpec& spec, const std::string& material_id, int material_rarity) noexcept;

    void set_operator_specs(std::vector<OperatorSpec> specs) noexcept;

    // 因效率不达标 / 心情用尽而跳过的干员（后续选人/重建缓存都不再使用）
    // 同时按 face_hash 排除：身份识别有歧义（技能交集多人）时 operator_id 可能是别人的。
    void reject_operator(std::string operator_id);

    // 按脸排除（身份不可靠时用）
    void reject_face(const std::string& face_hash);

    // 当前选中干员的脸 / 清空选择
    const std::string& last_selected_operator_face() const noexcept { return m_last_selected_operator_face; }
    void clear_last_selected() noexcept
    {
        m_last_selected_operator_id.clear();
        m_last_selected_operator_face.clear();
    }

    // 该干员是否已被跳过
    bool is_operator_rejected(const std::string& operator_id) const noexcept
    {
        return is_rejected_operator(operator_id, m_rejected_operators);
    }

    // 干员列表已重新打开（撤下干员/重排宿舍后）：缓存作废，下一次选人重新扫描
    void reset_material_synthesis_cache() noexcept { invalidate_material_synthesis_cache(); }

    // 最近一次成功选中并确认的干员 id
    const std::string& last_selected_operator_id() const noexcept { return m_last_selected_operator_id; }



    // 当前加工站干员对当前配方的副产品产出概率：{基础概率, 干员带来的加点}
    // 页面显示形如 ｢10%+10%｣：基础 10%，干员技能 +100% 只等于 +10 个百分点。
    // 识别失败返回 nullopt。
    std::optional<std::pair<int, int>> read_output_bonus();

    // 撤下加工站当前干员（干员列表页点选已选中卡片取消选中 → 确认 → 回到配方页）
    bool release_operator();

protected:
    virtual bool _run() override;

private:
    struct MaterialSynthesisScanResult
    {
        size_t skilled_operators = 0;
        size_t new_candidates = 0;
    };

    bool rebuild_material_synthesis_cache();
    std::optional<MaterialSynthesisScanResult> scan_material_synthesis_page();
    std::optional<size_t>
        find_best_material_synthesis_operator(const std::string& material_id, int material_rarity) const;
    bool locate_and_select_material_synthesis_operator(const infrast::Oper& target, bool& selection_changed);
    bool review_material_synthesis_selection(const infrast::Oper& target);
    bool confirm_material_synthesis_selection();
    bool is_material_synthesis_operator_list() const;
    void invalidate_material_synthesis_cache();

    static bool
        same_material_synthesis_operator(const infrast::Oper& lhs, const infrast::Oper& rhs, int face_hash_threshold);
    static bool
        material_synthesis_avatar_matches(const infrast::Oper& lhs, const infrast::Oper& rhs, int face_hash_threshold);

    std::vector<infrast::Oper> m_material_synthesis_operator_cache;
    bool m_material_synthesis_cache_valid = false;
    std::vector<OperatorSpec> m_operator_specs;
    std::string m_last_selected_operator_id;
    std::string m_last_selected_operator_face;
    std::vector<std::string> m_rejected_operators;
    std::vector<std::string> m_rejected_faces;

    bool matches_operator_spec(const infrast::Oper& oper) const noexcept;
    bool is_rejected_operator(const std::string& operator_id,
                              const std::vector<std::string>& ids) const noexcept;
    bool operator_allowed_for(const std::string& operator_id, const std::string& material_id) const noexcept;
};
}
