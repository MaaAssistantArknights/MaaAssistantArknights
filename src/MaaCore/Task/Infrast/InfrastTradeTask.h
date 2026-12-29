#pragma once
#include "InfrastProductionTask.h"

namespace asst
{
class InfrastTradeTask final : public InfrastProductionTask
{
public:
    using InfrastProductionTask::InfrastProductionTask;
    virtual ~InfrastTradeTask() override = default;

    virtual size_t max_num_of_facilities() const noexcept override { return 5ULL; }

    virtual size_t max_num_of_opers() const noexcept override { return 3ULL; }

    void set_save_trading_drones(bool enabled) noexcept { m_save_trading_drones = enabled; }

    bool save_trading_drones() const noexcept { return m_save_trading_drones; }

    virtual std::string drone_task_name() const override
    {
        return m_save_trading_drones ? "DroneAssistTradeSave" : "DroneAssistTrade";
    }

protected:
    virtual bool _run() override;

    virtual int operlist_swipe_times() const noexcept override { return 5; }

private:
    bool m_save_trading_drones = false;
};
}
