#pragma once
#include "InfrastProductionTask.h"

#include <optional>
#include <string>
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

    // 指定合成干员（operator_id，如 char_2014_nian）；空串表示自动选择最优干员
    void set_preferred_operator(std::string operator_id) noexcept;

    // 当前加工站干员对当前配方的副产品产出概率提升率（百分比数值，如 100 表示 +10%→+100%）
    // 返回值 < 0 表示未能识别（页面上没有可读的 ｢x%+y%｣）；无加成返回 0
    int read_output_bonus_percent();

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
    std::string m_preferred_operator_id;
};
}
