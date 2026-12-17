#pragma once

#include "Common/AsstTypes.h"
#include "Task/AbstractTask.h"

#include <cstdint>
#include <initializer_list>

namespace asst
{
// 由牛杂入口启动，在界园地图执行投骰或令节点的奖励流程。
class AmmeterReverseTask final : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    inline static constexpr std::string_view Entry = "MiniGame@AmmeterReverse@Begin";

    bool set_params(const json::value& params);

protected:
    bool _run() override;

private:
    enum class Reward
    {
        Money,
        Candle,
        Ticket,
        Collection,
    };

    struct Totals
    {
        std::int64_t money = 0;
        std::int64_t candles = 0;
        std::int64_t tickets = 0;
        std::int64_t failed_offers = 0;
        bool money_known = true;
    };

    template <typename Probe>
    auto wait_for_frame(Probe probe, std::string_view expected, unsigned poll_interval = 350);
    template <typename Target>
    bool click_after_ready(const Target& target);
    bool map_ready(const cv::Mat& image) const;
    std::optional<bool> wait_for_offer_result(Reward reward);
    bool dismiss_offer_result(Reward reward, bool success, std::string_view step);
    void report_step(
        std::string_view step,
        int current = 0,
        int total = 0,
        std::string_view label = {},
        const Totals* totals = nullptr,
        const cv::Mat* screenshot = nullptr,
        const json::array* failed_rounds = nullptr);
    bool tap(Point point, unsigned delay, std::string_view step, std::string_view label = {}, int current = 0);
    bool choose_option(
        std::initializer_list<std::string_view> titles,
        std::string_view label,
        int current = 0,
        std::string_view card_title = {});
    bool roll_for_money(int limit = -1);
    bool visit_ling(Reward reward);
    bool finish_reward(Reward reward);
    bool claim_reward(Reward reward);
    bool recover_failed_offer(Reward reward);
    bool run_round();

    Point m_ling; // 用户所选令节点换算后的 1280×720 坐标。
    std::string m_action;
    bool m_logistics = false;
    int m_count = 1;       // 循环模式下为轮数，0 表示持续运行；单项模式下为执行次数。
    int m_money_groups = 4;
    int m_dice_limit = -1; // 后勤循环每轮最大投骰次数，-1 表示投完当前可用骰子。
    int m_candle_groups = 1;
    int m_ticket_groups = 2;
    Totals m_round_totals;
    int m_round_money_spends = 0;
};
}
