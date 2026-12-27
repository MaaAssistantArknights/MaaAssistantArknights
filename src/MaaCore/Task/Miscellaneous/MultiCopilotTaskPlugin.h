#pragma once
#include "Common/AsstBattleDef.h"
#include "Task/AbstractTask.h"

#include <optional>

#include "MaaUtils/NoWarningCV.hpp"
#include "Vision/OCRer.h"

namespace asst
{
class BattleFormationTask;
class BattleProcessTask;

class MultiCopilotTaskPlugin : public AbstractTask
{
public:
    struct MultiCopilotConfig
    {
        std::filesystem::path copilot_file; // 文件名
        std::string nav_name;               // 关卡名
        bool is_raid = false;               // 是否是突袭
        int id;
        std::shared_ptr<battle::copilot::OperUsageGroups> assigned_groups;
    };

public:
    using AbstractTask::AbstractTask;
    virtual ~MultiCopilotTaskPlugin() override = default;

    void set_multi_copilot_config(std::vector<MultiCopilotConfig> config) { m_copilot_configs = std::move(config); }

    void set_battle_task_ptr(const std::shared_ptr<BattleProcessTask>& ptr) { m_battle_task_ptr = ptr; }

    void set_formation_task_ptr(const std::shared_ptr<BattleFormationTask>& ptr) { m_formation_task_ptr = ptr; }

    // _run() 会在作业开始前推进游标，重开同一作业前需回退一次
    bool retry_current_config() noexcept
    {
        if (m_index_current == 0) {
            return false;
        }
        --m_index_current;
        m_is_retrying = true;
        return true;
    }

    // 打开关卡介绍页并切换到指定难度
    // is_returning: 刚从该关卡的战斗中返回，介绍页可能仍然开着，确认后不再导航
    bool open_stage(const std::string& nav_name, bool is_raid, bool is_returning, int max_retry);

private:
    virtual bool _run() override;
    bool navigate_to_stage(const std::string& stage_name);
    bool enter_stage(const Rect rect, const std::string& stage_name);
    OCRer::ResultsVec find_stage(
        const cv::Mat& image,
        std::tuple<int, int, int> threshold_low,
        std::tuple<int, int, int> threshold_high);
    bool is_stage_detail_opened(const cv::Mat& image); // 检查关卡介绍是否已展开
    bool confirm_stage_name(const cv::Mat& image, const std::string& stage_name);

    std::vector<MultiCopilotConfig> m_copilot_configs;
    int m_index_current = 0;    // 当前执行的索引
    bool m_is_raid = false;     // 当前作业是否为突袭
    bool m_is_retrying = false; // 下一次执行是否为重开同一作业
    std::shared_ptr<BattleProcessTask> m_battle_task_ptr = nullptr;
    std::shared_ptr<BattleFormationTask> m_formation_task_ptr = nullptr;
    int m_max_retry = 20;
};
}
