#pragma once

#include <algorithm>
#include <functional>
#include <optional>
#include <unordered_set>

#include "Common/AsstBattleDef.h"
#include "MaaUtils/NoWarningCVMat.hpp"
#include "Task/AbstractTask.h"
#include "Ui/BattleQuickFormation.h"
#include "Ui/SupportList.h"
#include "Vision/Oper/OperBoxImageAnalyzer.h"
#include "Vision/TemplDetOCRer.h"

namespace asst
{

class BattleFormationTask : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    BattleFormationTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~BattleFormationTask() override = default;

    enum class Filter
    {
        None,
        Trust,
        Cost,
    };

    struct AdditionalFormation
    {
        Filter filter = Filter::None;
        bool double_click_filter = true;
        battle::RoleCounts role_counts;
    };

    struct QuickFormationOper : public asst::TemplDetOCRer::Result
    {
        battle::Role role = battle::Role::Unknown;
        bool is_selected = false; // 是否选中
    };

    void append_additional_formation(AdditionalFormation formation) { m_additional.emplace_back(std::move(formation)); }

    // 设置追加自定干员列表
    void set_user_additional(std::vector<std::pair<std::string, int>> value) { m_user_additional = std::move(value); }

    // 是否追加低信赖干员
    void set_add_trust(bool add_trust) { m_add_trust = add_trust; }

    // 设置是否跳过未满足的干员属性要求
    void set_ignore_requirements(bool value) { m_ignore_requirements = value; }

    // 设置 SSS 工具人是否使用一图流干员数据确定（不扫描编队界面干员列表）
    void set_use_operbox(bool value) { m_use_operbox = value; }

    // 重置保全派驻本轮自动编队完成状态，使下一次任务启动时重新编队
    void reset_sss_formed() noexcept { m_sss_formed = false; }

    // 设置对指定编队自动编队
    void set_select_formation(int index) { m_select_formation_index = index; }

    std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> get_opers_in_formation() const
    {
        return m_opers_in_formation;
    }

    enum class DataResource
    {
        Copilot,
        SSSCopilot,
    };

    void set_data_resource(DataResource resource) { m_data_resource = resource; }

    // ————————————————————————————————
    // 助战干员选择相关
    // ————————————————————————————————
    enum class SupportUnitUsage // 助战干员使用策略
    {
        None = 0,               // 不加助战干员
        WhenNeeded = 1,         // 如果仅缺一名干员则尝试补助战,
        Specific = 2,           // 如果仅缺一名干员则尝试补助战，如无缺失则使用指定助战干员
        Random = 3              // 如果仅缺一名干员则尝试补助战，如无缺失则随机加一个助战干员
    };

    void set_support_unit_usage(const SupportUnitUsage& value) { m_support_unit_usage = value; }

    // 是否在有且仅有一名缺失干员时尝试寻找助战干员补齐编队
    bool use_suppprt_unit_when_needed() const
    {
        return m_support_unit_usage == SupportUnitUsage::WhenNeeded ||
               m_support_unit_usage == SupportUnitUsage::Specific || m_support_unit_usage == SupportUnitUsage::Random;
    }

    bool set_specific_support_unit(const std::string& name = ""); // 设置指定助战干员

    void set_assigned_groups(std::optional<battle::copilot::OperUsageGroups> groups)
    {
        m_assigned_groups = std::move(groups);
    }

protected:
    using OperGroup = battle::copilot::OperUsageGroup;

    struct OperInfo
    {
        battle::Role role;
        std::string name;
        int elite;
        int level;
        std::optional<int> skill_level;
    };

    virtual bool _run() override;
    bool parse_formation();
    // 判断当前编队是否与上次相同, 同时为相同部分添加进已选中, return 是否完全相同
    bool compare_formation();
    bool is_formation_valid(cv::Mat& img) const;
    enum class SssFormationScreen
    {
        Ready,        // 处于阵容确认界面，可执行自动编队
        InDeployment, // 已进入开始部署界面，跳过本次自动编队
        Timeout,      // 等待超时或外部中断，中止编队
    };

    // 保全派驻：等待并判定当前界面为阵容确认、开始部署还是超时失败
    SssFormationScreen wait_sss_formation_screen(cv::Mat& img) const;
    bool select_formation(int select_index, const cv::Mat& img);
    bool enter_selection_page(const cv::Mat& img = cv::Mat());
    // 进入快捷编队清空选择后执行，快速选择非干员组的干员
    void formation_with_last_opers();
    bool add_formation(battle::Role role, const std::vector<OperGroup*>& oper_group);
    // 追加附加干员（按部署费用等小分类）
    bool add_additional();
    // 补充刷信赖的干员，从最小的开始
    bool add_trust_operators();
    // 选择当前页中的干员, return 是否继续翻页
    bool select_opers_in_cur_page(const std::vector<OperGroup*>& groups);
    // 检查干员等级
    bool check_oper_level(const OperInfo& oper_info, const battle::OperUsage& oper, bool ignore);
    // 检查并选中技能, return 技能是否达到要求
    bool check_and_select_skill(OperInfo& oper_info, const battle::OperUsage& oper, bool ignore, int delay);
    void swipe_page();
    void swipe_to_the_left(int times = 2);
    bool confirm_selection();
    bool click_role_table(battle::Role role);
    bool select_random_support_unit();
    void report_missing_operators();

    // ————————————————————————————————
    // SSS 自动编队（工具人）相关
    // ————————————————————————————————
    struct SssToolMenCandidate
    {
        battle::Role role = battle::Role::Unknown;
        std::string name;
        int elite = 0;
        int level = 0;
        bool selected = false;
        battle::LocationType location = battle::LocationType::Invalid;
        std::string sub_profession_id;
    };

    struct SssPlannedOper
    {
        std::string name;
        int skill = 0;
    };

    struct SssRoleScanState
    {
        std::vector<SssToolMenCandidate> scanned;
        std::unordered_set<std::string> seen_names;
        std::optional<SssToolMenCandidate> first_ineligible;
        std::optional<SssToolMenCandidate> cutoff;
        int consecutive_ineligible = 0;
        bool fully_scanned = false;
        bool direct_selected = false;
    };

    struct SssRoleQuota
    {
        battle::Role role = battle::Role::Unknown;
        battle::sss::ToolMenCount required;
        int used_melee = 0;
        int used_ranged = 0;
        int used_all = 0;

        int total_used() const noexcept { return used_melee + used_ranged + used_all; }

        int remaining_total() const noexcept { return std::max(0, required.total() - total_used()); }

        bool is_full() const noexcept { return total_used() >= required.total(); }

        battle::LocationType normalize_location(battle::LocationType location) const noexcept;
        bool can_add(battle::LocationType location) const noexcept;
        bool add(battle::LocationType location) noexcept;
        battle::sss::ToolMenCount allocated_counts() const noexcept;
    };

    struct SssSelectAttemptResult
    {
        std::vector<SssPlannedOper> selected;
        std::vector<battle::OperUsage> failed;
    };

    bool add_sss_tool_men();
    void collect_sss_tool_men_from_operbox(
        const std::vector<battle::Role>& roles,
        std::unordered_map<battle::Role, SssRoleScanState>& scan_states) const;
    void scan_sss_tool_men_role(
        battle::Role role,
        SssRoleScanState& state,
        const std::function<bool()>& should_early_stop = {});
    bool direct_select_sss_tool_men_role(battle::Role role, SssRoleQuota& quota, SssRoleScanState& state);
    bool plan_sss_tool_men(
        const std::vector<battle::Role>& roles,
        const std::unordered_map<battle::Role, SssRoleScanState>& scan_states,
        const std::unordered_set<std::string>& excluded_names,
        std::unordered_map<battle::Role, std::vector<SssPlannedOper>>& planned_by_role);
    bool plan_sss_role_fill(
        battle::Role role,
        const SssRoleScanState& state,
        const std::unordered_set<std::string>& excluded_names,
        const std::unordered_set<std::string>& already_planned,
        SssRoleQuota& quota,
        std::vector<SssPlannedOper>& placed) const;
    SssSelectAttemptResult try_select_sss_tool_men(battle::Role role, const std::vector<SssPlannedOper>& planned);
    bool select_sss_tool_men_with_fallback(
        battle::Role role,
        std::vector<SssPlannedOper> planned,
        SssRoleScanState& state,
        std::unordered_set<std::string>& excluded_names);
    void report_sss_role_insufficient(
        battle::Role role,
        const SssRoleQuota& quota,
        const std::optional<SssToolMenCandidate>& cutoff);
    std::optional<OperInfo> get_or_analyze_oper_info(const cv::Mat& image, const QuickFormationOper& res);
    static bool is_oper_card_selected(const cv::Mat& image, const Rect& flag_rect);
    bool can_select_sss_tool_men_skill(battle::Role role, const std::string& name, int elite, int skill) const;
    void report_sss_tool_men_unavailable(const std::string& oper_name, const std::string& requirement_type);
    void report_sss_tool_men_missing(
        const std::string& group_name,
        const std::string& oper_name,
        const std::string& reason);
    void report_sss_tool_men_insufficient(battle::Role role, const std::string& location, int required, int found);
    // 干员组中有干员已被选中
    bool has_oper_selected(const std::vector<asst::battle::OperUsage>& opers) const;
    bool has_oper_unchecked(const std::vector<asst::battle::OperUsage>& opers) const;

    std::vector<QuickFormationOper> analyzer_opers(const cv::Mat& image);

    std::unordered_map<battle::Role, std::vector<OperGroup>> m_formation;      // 作业编队
    std::unordered_map<battle::Role, std::vector<OperGroup>> m_formation_last; // 上次的编队
    // 编队中的干员名称-所属组名, 传递给外部使用, 编入的干员需要存入该表
    std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> m_opers_in_formation =
        std::make_shared<std::unordered_map<battle::OperNameTag, std::string>>();
    bool m_add_trust = false;                                   // 是否需要追加信赖干员
    bool m_ignore_requirements = false;                         // 是否跳过未满足的干员属性要求
    bool m_use_operbox = false;                                 // SSS 是否用一图流数据确定工具人
    bool m_sss_formed = false;                                  // 本轮保全任务是否已完成一次完整编队
    std::vector<std::pair<std::string, int>> m_user_additional; // 追加干员表，从头往后加
    DataResource m_data_resource = DataResource::Copilot;
    std::vector<AdditionalFormation> m_additional;
    std::string m_last_oper_name;
    std::unordered_map<battle::OperNameTag, OperInfo> m_opers;
    int m_select_formation_index = 0;
    int m_missing_retry_times = 1; // 识别不到干员的重试次数

    // ————————————————————————————————
    // 助战干员选择相关
    // ————————————————————————————————
    using Friendship = battle::Friendship;
    using Role = battle::Role;
    using OperModule = battle::OperModule;
    using RequiredOper = battle::RequiredOper;

    std::optional<battle::OperNameTag> add_support_unit(
        const std::vector<RequiredOper>& required_opers = {},
        size_t max_refresh_times = 5,
        Friendship friendship = Friendship::Stranger);

    std::optional<std::string> add_support_unit_from_support_list(
        SupportList& support_list,
        const std::vector<RequiredOper>& required_opers,
        Friendship friendship = Friendship::Stranger);

    SupportUnitUsage m_support_unit_usage = SupportUnitUsage::None;
    bool m_used_support_unit = false; // 是否已经招募助战干员
    // ———————— 以下变量为指定助战干员设置，仅当 m_support_unit_usage == SupportUnitUsage::Specific 时有效 ————————
    battle::RequiredOper m_specific_support_unit;

    // ————————————————————————————————
    // 干员识别辅助编队相关
    // ————————————————————————————————
    std::optional<battle::copilot::OperUsageGroups> m_assigned_groups;

private:
    static constexpr battle::Role Roles[] = { battle::Role::Caster,  battle::Role::Medic,   battle::Role::Pioneer,
                                              battle::Role::Warrior, battle::Role::Special, battle::Role::Tank,
                                              battle::Role::Sniper,  battle::Role::Support };
    BattleQuickFormation m_quick_formation_ui;
};
} // namespace asst
