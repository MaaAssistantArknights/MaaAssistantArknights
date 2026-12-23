#pragma once
#include <vector>

#include "Task/AbstractTask.h"

namespace asst
{
class ProcessTask;

class StageNavigationTask : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    virtual ~StageNavigationTask() noexcept override = default;

    bool set_stage_name(const std::string& stage_name);

    void set_fight_task_ptr(std::shared_ptr<ProcessTask> fight_task_ptr) noexcept
    {
        m_fight_task_ptr = fight_task_ptr;
    };

protected:
    virtual bool _run() override;
    void clear() noexcept;

    bool chapter_wayfinding();
    bool swipe_and_find_stage();
    bool switch_difficulty_after_stage_selection();
    bool find_resource_stage(int start_level, bool wait_list_ready);

    // 是否有定义任务名的Task
    bool m_is_directly = false;
    std::string m_directly_task;
    // 资源关单屏选关模式；m_resource_auto_max_level > 0 时按无编号模式从高到低找最高可代理关
    bool m_is_resource_stage = false;
    std::string m_resource_prefix;
    int m_resource_auto_max_level = 0;
    // 常规 SideStory 普通关（第一期 <XX>-<N>），走按序号定向寻关
    bool m_is_sidestory_stage = false;
    std::string m_sidestory_prefix;
    int m_sidestory_stage_index = 0;
    // Not directly
    std::string m_chapter_task;
    std::vector<std::string> m_difficulty_tasks;
    std::string m_stage_code;
    bool m_switch_difficulty_after_stage_selection = false;
    std::shared_ptr<ProcessTask> m_fight_task_ptr = nullptr;
    static constexpr std::string_view AnnihilationSuffix = "Annihilation";

private:
    enum class ResourceSelectResult
    {
        Selected,
        NotUnlocked,
        WrongDetail,
        Failed,
    };

    enum class ResourceAgentStatus
    {
        CanAgent,
        UnableToAgent,
        Unknown,
    };

    bool try_last_battle();
    bool wait_resource_stage_list_ready(int max_level);
    bool close_resource_stage_detail();
    ResourceSelectResult verify_resource_stage_detail(const std::string& stage_code, int open_retry_times);
    ResourceSelectResult select_resource_stage(const std::string& stage_code, int retry_times);
    ResourceAgentStatus check_resource_stage_can_agent();
    bool m_last_battle_checked = false;
};
}
