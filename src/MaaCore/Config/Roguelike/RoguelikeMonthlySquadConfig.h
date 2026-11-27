#pragma once

#include "Config/AbstractConfig.h"

#include <optional>
#include <string>
#include <unordered_map>

#include "MaaUtils/SingletonHolder.hpp"

namespace asst
{
enum class MonthlySquadTaskType
{
    ReachThirdFloor,
    DeployOperator,
    DeployOperatorSummon,
    UseOperatorSkill,
};

struct MonthlySquadTask
{
    MonthlySquadTaskType type = MonthlySquadTaskType::ReachThirdFloor;
    std::string squad_key; // "1"～"8" 或 "default"
    std::string oper_name;
    int required_count = 0;
    int skill = 0; // 使用几技能，0 表示未指定
};

class RoguelikeMonthlySquadConfig final :
    public MAA_NS::SingletonHolder<RoguelikeMonthlySquadConfig>,
    public AbstractConfig
{
public:
    virtual ~RoguelikeMonthlySquadConfig() override = default;

    std::optional<MonthlySquadTask> get_task(
        const std::string& theme,
        const std::optional<int>& squad_index) const;

protected:
    virtual bool parse(const json::value& json) override;

private:
    std::unordered_map<std::string, std::unordered_map<std::string, MonthlySquadTask>> m_tasks;
};

inline static auto& RoguelikeMonthlySquad = RoguelikeMonthlySquadConfig::get_instance();
} // namespace asst
