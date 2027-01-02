#pragma once
#include "Task/AbstractTask.h"

#include <optional>

#include "Common/AsstBattleDef.h"
#include "Task/Miscellaneous/BattleFormationTask.h"
#include "Vision/OCRer.h"

namespace asst
{
class BattleFormationTask;
class BattleProcessTask;

class MultiCopilotTaskPlugin : public AbstractTask
{
public:
    struct CopilotJob
    {
        std::filesystem::path copilot_file; // 文件名
        std::string nav_name;               // 关卡名, 仅在List模式下有效
        bool is_raid = false;               // 是否是突袭, 仅在List模式下有效
        int id = -1;
        std::shared_ptr<battle::copilot::OperUsageGroups> assigned_groups;
    };

    enum Mode
    {
        Single, // 普通单作业模式
        List,   // 作业列表模式，按列表顺序执行
        Repeat, // 单作业重复运行
    };

public:
    using AbstractTask::AbstractTask;
    MultiCopilotTaskPlugin(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~MultiCopilotTaskPlugin() override = default;

    void set_mode(Mode mode) noexcept { m_mode = mode; }

    void set_multi_copilot_config(std::vector<CopilotJob> config) { m_copilot_jobs = std::move(config); }

    void set_with_formation(bool value) noexcept { m_with_formation = value; }

    void set_formation_index(int index) noexcept { m_formation_index = index; }

    void set_add_trust(bool value) noexcept { m_add_trust = value; }

    void set_user_additional(std::vector<std::pair<std::string, int>> additional) noexcept
    {
        m_user_additional = std::move(additional);
    }

    void set_ignore_requirements(bool value) noexcept { m_ignore_requirements = value; }

    void set_support_unit_usage(BattleFormationTask::SupportUnitUsage usage) noexcept { m_support_unit_usage = usage; }

    void set_support_unit_name(const std::string& name) noexcept { m_support_unit_name = name; }

    void set_use_sanity_potion(bool value) noexcept { m_use_sanity_potion = value; }

    void set_repeat_times(int times) noexcept { m_repeat_times = times; }

    // _run() 会在作业开始前推进游标；重试同一作业时仅回退一次。
    bool retry_current_config() noexcept
    {
        if (m_index_current == 0) {
            return false;
        }
        --m_index_current;
        return true;
    }

private:
    virtual bool _run() override;
    bool process_copilot_job(const CopilotJob& config);
    bool load_job(const CopilotJob& config);     // 加载作业配置
    bool navigate_job(const CopilotJob& config); // 导航到作业

private:
    bool navigate_to_stage(const std::string& stage_name);
    bool enter_stage(const Rect rect, const std::string& stage_name);
    OCRer::ResultsVec find_stage(
        const cv::Mat& image,
        std::tuple<int, int, int> threshold_low,
        std::tuple<int, int, int> threshold_high);
    bool is_stage_detail_opened(const cv::Mat& image); // 检查关卡介绍是否已展开
    bool confirm_stage_name(const cv::Mat& image, const std::string& stage_name);

    Mode m_mode = Mode::Single;
    std::vector<CopilotJob> m_copilot_jobs;

    bool m_with_formation = false;
    int m_formation_index = 0;
    bool m_add_trust = false;
    std::vector<std::pair<std::string, int>> m_user_additional;
    bool m_ignore_requirements = false;
    BattleFormationTask::SupportUnitUsage m_support_unit_usage = BattleFormationTask::SupportUnitUsage::None;
    std::string m_support_unit_name;
    bool m_use_sanity_potion = false;
    int m_repeat_times = 0;

private:
    std::shared_ptr<BattleProcessTask> m_battle_task_ptr = nullptr;
    std::shared_ptr<BattleFormationTask> m_formation_task_ptr = nullptr;
    int m_max_retry = 20;
};
}
