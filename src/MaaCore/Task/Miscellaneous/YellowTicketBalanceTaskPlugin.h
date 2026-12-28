#pragma once
#include "Task/AbstractTaskPlugin.h"

#include <optional>

namespace asst
{
// 领取奖励-月度兑换：找到在售商品后识别黄票数量，不足时结束本次黄票商店兑换
class YellowTicketBalanceTaskPlugin final : public AbstractTaskPlugin
{
public:
    using AbstractTaskPlugin::AbstractTaskPlugin;
    virtual ~YellowTicketBalanceTaskPlugin() override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;

private:
    virtual bool _run() override;

    // 连续两次识别结果一致才采用，避免读到数量变化过程中的数值
    std::optional<int> recognize_balance() const;
    static std::optional<int> analyze_balance(const cv::Mat& image);
};
}
