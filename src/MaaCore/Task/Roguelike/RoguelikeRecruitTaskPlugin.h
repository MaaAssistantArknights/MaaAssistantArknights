#pragma once
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "AbstractRoguelikeTaskPlugin.h"
#include "Common/AsstBattleDef.h"
#include "Config/Roguelike/RoguelikeRecruitConfig.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Vision/Oper/OperBoxImageAnalyzer.h"

namespace asst
{
// 干员招募信息
struct RoguelikeRecruitInfo
{
    std::string name;          // 干员名字
    int priority = 0;          // 招募优先级 (0-1000)
    int page_index = 0;        // 所在页码 (用于判断翻页方向)
    bool is_alternate = false; // 是否后备干员 (允许重复招募、划到后备干员时不再往右划动)
};

class RoguelikeRecruitTaskPlugin : public AbstractRoguelikeTaskPlugin
{
public:
    using AbstractRoguelikeTaskPlugin::AbstractRoguelikeTaskPlugin;
    virtual ~RoguelikeRecruitTaskPlugin() override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;
    virtual bool load_params(const json::value& params) override;

protected:
    virtual bool _run() override;
    virtual void reset_in_run_variables() override;
    // 滑动到干员列表的最左侧
    void swipe_to_the_left_of_operlist(int loop_times = 2);
    // 缓慢向干员列表的左侧/右侧滑动
    void slowly_swipe(bool to_left, int swipe_dist = 500);

private:
    // 尝试招募指定助战干员
    bool recruit_support_char(const std::string& name, const int max_refresh);
    // 招募指定的自有干员
    bool recruit_own_char(const std::string& name);
    // 直接招募第一个干员
    bool lazy_recruit();
    // 招募指定干员
    //
    // 输入参数:
    //   char_name: 干员名称
    //   is_rtl: 滑动方向 (true: 从右向左; false: 从左向右，需要先滑动到最左侧)
    // 返回值: 招募结果 (true: 成功; false: 失败)
    bool recruit_appointed_char(const std::string& char_name, bool is_rtl = false);
    // 选择干员
    void select_oper(const battle::roguelike::Recruitment& oper);
    // 保留月度干员晋升希望时，是否允许本次招募
    bool is_zero_hope_recruit(const std::string& name) const;
    // 找出给定的 Offset 组所有满足条件的干员
    std::unordered_set<std::string> calculate_condition_oper(
        const RecruitPriorityOffset& condition,
        const std::unordered_map<std::string, RoguelikeOper>& chars_map);

    // 招募券选择界面（由插件接管点击）
    enum class VoucherScreenKind
    {
        None,
        RecruitMain,          // 开局/券选干员：招募
        RecruitOther,         // 其他招募券选择：招募
        GetDropSelectRecruit, // 抉择后多选一招募券：招募
        GetDropCard,          // 战后掉落卡片中的单张招募券：收下/招募
    };

    // 招募券/调度函/配给券信息（支持特殊券名）
    struct VoucherInfo
    {
        std::string name;
        std::vector<battle::Role> roles; // 空表示任意职业
        int max_rarity = 6;            // 可招募/进阶的最高星级
        bool promotion_only = false;   // 只能用于进阶（物资配给券）
        bool promotion_free = false;   // 进阶不消耗希望
        bool random_temp = false;      // 随机临时招募，无需选择干员
        bool valid = false;
    };

    struct VoucherOption
    {
        VoucherInfo voucher;
        Rect rect;
    };

    struct OperCandidate
    {
        std::string name;
        battle::Role role = battle::Role::Unknown;
        int priority = 0;
        int hope_cost = 0;
        int rarity = 0;
        bool is_promotion = false;
    };

    struct VoucherPickPlan
    {
        battle::Role role = battle::Role::Unknown;
        std::string target_name;
        bool is_promotion = false;
        bool fallback_reserve = false;
        int priority = 0;
        int hope_cost = 0;
    };

    bool run_voucher_screen(VoucherScreenKind kind);
    bool run_voucher_pick(VoucherScreenKind kind, const cv::Mat& image);
    // 战斗后掉落卡片：仅当本次点击的卡片是招募券时生成招募目标，否则继续原收下逻辑
    bool run_get_drop_card(const cv::Mat& image);
    // 处理单张已识别的招募券
    bool accept_voucher_option(const VoucherOption& chosen, const cv::Mat& image);
    // 按旧逻辑点击当前任务匹配到的位置
    void click_like_click_self();
    // 识别屏幕上的招募券名称，按横坐标排序
    std::vector<VoucherOption> detect_voucher_options(
        const cv::Mat& image,
        const std::string& ocr_task = "Roguelike@RecruitVoucherOcr") const;
    // 识别右上角黄色当前希望值
    std::optional<int> detect_current_hope(const cv::Mat& image) const;
    // 通过 SubTaskExtraInfo 通知界面输出当前招募券、希望值与预选干员
    void notify_recruit_context(
        const std::vector<std::string>& vouchers,
        std::optional<int> hope,
        const std::string& target);
    // 预选干员未找到或无法选择时通知界面回退普通招募逻辑
    void notify_recruit_target_fallback(const std::string& target);
    // 用干员识别数据、招募优先级与当前希望生成候选干员
    std::vector<OperCandidate> collect_operbox_candidates(int recruit_count);
    // 解析招募券/调度函/配给券名称
    static VoucherInfo parse_voucher_info(const std::string& text);
    // 该券是否允许招募/进阶指定职业
    static bool voucher_allows_role(const VoucherInfo& voucher, battle::Role role);
    // 该券是否允许该候选干员、以及该券下的希望消耗
    static bool voucher_accepts_candidate(const VoucherInfo& voucher, const OperCandidate& candidate);
    static int voucher_candidate_cost(const VoucherInfo& voucher, const OperCandidate& candidate);
    // 为某张招募券选择要招募/进阶的干员，单职业券无合适候选时回退预备干员
    VoucherPickPlan pick_plan_for_voucher(
        const VoucherInfo& voucher,
        const std::vector<OperCandidate>& candidates,
        int hope) const;
    // 点击指定招募券对应的“招募”按钮
    bool click_voucher_button(const VoucherOption& option, const cv::Mat& image, int fallback_y_offset);
    // 刷新开局干员/阵容完备度状态
    void update_team_status(int recruit_count);
    bool is_after_sarkaz() const;
    // 当前实际难度；已识别则用识别值，否则按配置推断
    int effective_difficulty() const;
    // 当前实际分队；优先取开局选择时记录的分队
    std::string current_squad() const;
    // 干员是否满足希望消耗修正规则的限制条件
    static bool hope_modifier_matches(
        const HopeCostModifier& modifier,
        int rarity,
        battle::Role role,
        battle::SubRole sub_role);
    int recruit_hope_cost(
        int rarity,
        battle::Role role,
        battle::SubRole sub_role = battle::SubRole::Unknown) const;
    int promote_hope_cost(
        int rarity,
        battle::Role role,
        battle::SubRole sub_role = battle::SubRole::Unknown) const;
    static battle::Role role_from_voucher_text(const std::string& text);
    static std::string reserve_name_for_role(battle::Role role);

    int m_recruit_count = 0;                // 第几次招募
    mutable bool m_initail_recruit = false; // 是否第一次招募，第一次招募时会进行一些初始化操作
    bool m_starts_complete = false; // 开局干员是否已经招募，阵容中必须有开局干员，没有前仅招募start干员或预备干员
    bool m_team_complete = false;   // 阵容是否完备，阵容完备前，仅招募key干员或预备干员
    // 指定的黑流策略；刷等级为空时 Core 推断为会飞三层的 burn 系策略
    std::string m_blackflow_strategy;
    // 参数里的分队，用于开局分队未记录时推断希望消耗
    std::string m_squad;
    std::string m_collectible_squad;

    bool m_use_operbox_recruit = false;
    std::vector<OperBoxInfo> m_operbox_opers;
    mutable VoucherScreenKind m_voucher_screen_kind = VoucherScreenKind::None;
    std::optional<VoucherPickPlan> m_pending_plan;
};
}
