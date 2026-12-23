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

protected:
    bool _run() override;

private:
    enum class StrategyType
    {
        Unknown,
        Preferred,
        Free,
    };

    bool confirm_equipment_screen();
    bool is_option_selected(const cv::Mat& image, int index, bool option_a);
    StrategyType recognize_current_strategy();
    StrategyType parse_target_strategy(const std::string& strategy) const;
    bool switch_strategy(StrategyType target);
};
}
