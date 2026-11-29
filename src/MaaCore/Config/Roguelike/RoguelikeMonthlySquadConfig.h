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
    std::string oper_name;
    int required_count = 0;
    int skill = 0; // 技能任务使用几技能
};

class RoguelikeMonthlySquadConfig final :
    public MAA_NS::SingletonHolder<RoguelikeMonthlySquadConfig>,
    public AbstractConfig
{
public:
    virtual ~RoguelikeMonthlySquadConfig() override = default;

    // 这个主题的任务是否按小队序号区分。不区分的主题只有 default 一条，小队页上不用读序号
    bool tasks_by_index(const std::string& theme) const;

    // 按序号取任务；没有序号或这个序号没配置时取 default
    std::optional<MonthlySquadTask> get_task(
        const std::string& theme,
        const std::optional<int>& squad_index) const;

protected:
    virtual bool parse(const json::value& json) override;

private:
    struct ThemeTasks
    {
        std::optional<MonthlySquadTask> default_task;
        std::unordered_map<int, MonthlySquadTask> by_index;
    };

    std::unordered_map<std::string, ThemeTasks> m_tasks;
};

inline static auto& RoguelikeMonthlySquad = RoguelikeMonthlySquadConfig::get_instance();
} // namespace asst
