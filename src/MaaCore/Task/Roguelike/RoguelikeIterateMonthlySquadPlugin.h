#pragma once

#include <optional>

#include "AbstractRoguelikeTaskPlugin.h"

namespace asst
{

class RoguelikeIterateMonthlySquadPlugin : public AbstractRoguelikeTaskPlugin
{
public:
    using AbstractRoguelikeTaskPlugin::AbstractRoguelikeTaskPlugin;
    virtual ~RoguelikeIterateMonthlySquadPlugin() override = default;
    virtual bool verify(AsstMsg msg, const json::value& details) const override;
    virtual bool load_params(const json::value& params) override;

protected:
    virtual bool _run() override;

private:
    // 月度小队数量
    std::unordered_map<std::string, int> monthlySquadCount = { { "Phantom", 8 },
                                                               { "Mizuki", 8 },
                                                               { "Sami", 8 },
                                                               { "Sarkaz", 8 },
                                                               { "JieGarden", 8 } };
    bool m_checkComms;
    bool m_iterateMS;
    // 奖励已领时点右箭头切到下一项并更新 index；奖励没领返回 false
    bool switch_to_next_monthly_squad(std::optional<int>& index);
    // 设置这次探索的任务和对应的选层表
    void start_with_monthly_squad_task(std::optional<MonthlySquadTask> task);
    bool is_monthly_squad_reward_completed() const;
    std::optional<int> recognize_monthly_squad_index() const;
    virtual bool try_task(const char*) const;
};

}
