#pragma once
#include "Task/AbstractTaskPlugin.h"

namespace asst
{
class SSSEquipmentTaskPlugin : public AbstractTaskPlugin
{
public:
    using AbstractTaskPlugin::AbstractTaskPlugin;
    virtual ~SSSEquipmentTaskPlugin() noexcept override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;

    bool failed() const noexcept { return m_failed; }

    void reset_failed() noexcept { m_failed = false; }

protected:
    bool _run() override;

private:
    enum class StrategyType
    {
        Unknown,
        Preferred,
        Free,
    };

    enum class StrategySwitchResult
    {
        Success,
        Unrecognized, // 全程未能识别当前策略（例如外服尚未适配中文策略 OCR），降级跳过
        Failed,       // 已识别出当前策略与目标不符，但切换后仍未生效
    };

    bool fail(const std::string& why, json::object details = {});
    bool is_option_selected(const cv::Mat& image, int index, bool option_a);
    StrategyType recognize_current_strategy();
    StrategyType parse_target_strategy(const std::string& strategy) const;
    StrategySwitchResult switch_strategy(StrategyType target);

    bool m_failed = false;
};
}
