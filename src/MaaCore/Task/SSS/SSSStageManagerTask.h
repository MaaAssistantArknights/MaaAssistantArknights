#pragma once
#include "Task/AbstractTask.h"

#include <memory>
#include <optional>
#include <unordered_map>

#include "Common/AsstBattleDef.h"

namespace asst
{
class SSSStageManagerTask : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    virtual ~SSSStageManagerTask() override = default;

    void set_formation_task_ptr(std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> value);

private:
    virtual bool _run() override;

    void preprocess_data();
    std::optional<std::string> analyze_stage();
    bool confirm_battle_complete();
    bool click_start_button();
    bool settle(); // 结算奖励（退出整局保全战斗）
    bool check_on_start_screen();

    std::unordered_map<std::string, int> m_stage_try_times;
    std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> m_formation_ptr = nullptr;
};
}
