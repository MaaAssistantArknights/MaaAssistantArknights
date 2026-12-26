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

    bool fail(const std::string& why, json::object details = {});
    bool is_option_selected(const cv::Mat& image, int index, bool option_a);
    StrategyType recognize_current_strategy();
    StrategyType parse_target_strategy(const std::string& strategy) const;
    bool switch_strategy(StrategyType target);

    bool m_failed = false;
};
}
