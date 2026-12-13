#pragma once
#include <optional>
#include <string_view>

#include "Task/Roguelike/AbstractRoguelikeTaskPlugin.h"

namespace asst
{
// 投币重铸（俗称电表倒转）：在常乐节点里反复投钱。
// 轮次编排放在 C++ 里（5 衡 1 厉、刷钱与换藏品两个阶段），单次投币的流程放在资源层，
// 客户端只负责下发次数。
class RoguelikeCoppersRecastTaskPlugin final : public AbstractRoguelikeTaskPlugin
{
public:
    using AbstractRoguelikeTaskPlugin::AbstractRoguelikeTaskPlugin;
    ~RoguelikeCoppersRecastTaskPlugin() override = default;

    // 读取 coppers_recast_count / coppers_recast_relic_count，仅界园且投币重铸模式启用
    bool load_params(const json::value& params) override;

    // 在常乐节点的投币入口任务上接管
    bool verify(AsstMsg msg, const json::value& details) const override;

    // 进入新的一局时清零计数
    void reset_in_run_variables() override;

protected:
    bool _run() override;

private:
    // 本轮投哪种钱
    enum class RecastType
    {
        Heng, // 衡如常
        Li,   // 厉如锋
    };

    // 本轮拿什么奖励
    enum class RecastReward
    {
        Coin,   // 收下，源石锭直接入账
        Candle, // 要酒一壶，换 6 烛火
        Relic,  // 要兵器一对，换 6 件收藏品
    };

    // 一轮的结局
    enum class RoundOutcome
    {
        Ok,     // 投成了，走到 RoundEnd
        Failed, // 炸火收场，走到 RoundFail / LeaveDone
        Broken, // 认不出界面，整条链没能正常收尾
    };

    // 跑完一整轮：投币 → 结果对勾 → 领奖 → 收藏品弹窗 → 回面板
    RoundOutcome run_once(RecastType type, RecastReward reward);

    // 宏快路径：整轮只有结果页那一次 OCR 判成败，其余全是按标定坐标连点。
    // 返回 nullopt 表示宏链崩了，调用方要回退到 run_step（逐界面识别的慢链）；
    // 返回有值就是这一轮的结论，领奖、关弹窗、点中心回地图都已经在宏链里做完。
    std::optional<RoundOutcome> run_macro(RecastType type, RecastReward reward, bool first_entry);

    // 逐界面识别的慢链（原来的实现），宏路径失败时的兜底
    RoundOutcome run_step(RecastType type, RecastReward reward);

    // 等到「还能再投一次」的界面出现（钱卡面板或进节点选项）。
    // allow_tap 为 false 时只识别、不动屏幕：宏路径自己会用两次点中心把选项点出来，
    // 这里再点一遍就会多点（用户实测的「回地图/进节点后一直点屏幕中间」就是这么来的）。
    bool wait_for_panel(bool allow_tap);

    // OCR 引导的点中心：认到目标界面就不点，认不到才点一下中心，最多 max_taps 次。
    // 炸火收尾那一段界面不确定（可能停在「来就来」，也可能只剩「离开」），只能这么走。
    bool tap_center_until(std::string_view task, int max_taps);

    // 一轮投完之后回到节点地图，**由本插件自己**把同一个常乐节点重新点开。
    // 以前这里是 return true 交给 RoguelikeRoutingTaskPlugin 去导航，那等于把这一局
    // 交给普通肉鸽打关（打关 → 招募 → 燃烧生命 → 换新局），投币循环就此中止，
    // 用户明确要求不允许发生。这里改成自己点：扫常乐节点 → 点进入 → 点两下中心 → 验面板。
    bool reopen_node();

    // 收工：清掉还挡在地图上的弹窗，然后禁用主任务原地停止。**不退出、不放弃本局**。
    // 以前这里调 m_control_ptr->exit_then_stop(false)，而 JieGarden 的 ExitThenAbandon 是
    // next: [自己, Abandon]，节点地图上那颗 ✕ 永远命中 → 死循环点 ✕、客户端一路吐
    // 「已放弃本次探索」（20261212 事故）。上游那句「先退出再停」在本主题不成立。
    void finish_keep_run();

    // 跑一个只认不点的探针任务
    bool probe(std::string_view task);

    int m_recast_count = 0; // 刷钱次数
    int m_relic_count = 0;  // 换藏品次数
    int m_finished = 0;     // 已完成的投币次数，跨常乐节点累计

    // 投厉炸火（没换到烛火）后置位：下一次必须先补一口烛火再回到原节奏。
    // 补的这一次不计数，因为它是重投，不是计划内的那一投。
    bool m_need_candle = false;
    int m_candle_retries = 0; // 连续补烛火失败次数，防止界面卡死时无限烧钱

    // 本次进节点后有没有投过：第一轮要连「欣然应允／来就来」一起点，
    // 之后面板已经展开，直接点钱卡，否则会在空处多点一下。
    bool m_first_at_node = true;

    // 宏路径连续失败次数。连错两次说明界面和标定的坐标对不上（分辨率、UI 改版），
    // 之后整局都走慢链，别再把钱点飞。
    int m_macro_fail_streak = 0;

    // 本轮结束时屏幕是否已经在节点地图上。宏链最后一步（-MacroBack）会点掉屏幕中心回地图，
    // 走宏成功就不再让 wait_for_panel 补点——它每轮会白点好几次中心，加起来七八秒。
    bool m_ended_on_map = false;
};
}
