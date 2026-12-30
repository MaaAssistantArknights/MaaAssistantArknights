#pragma once
#include "Task/InterfaceTask.h"

namespace asst
{
class ProcessTask;

class CustomTask final : public InterfaceTask
{
public:
    inline static constexpr std::string_view TaskType = "Custom";

    CustomTask(const AsstCallback& callback, Assistant* inst);
    virtual ~CustomTask() override = default;
    virtual bool set_params(const json::value& params) override;

private:
    void register_task_plugins(
        ProcessTask& target_task,
        const std::string& task_name,
        const json::value& params,
        std::string& resolved_task);

    bool parse_and_register_secretfront(
        ProcessTask& target_task,
        const std::string& task_name,
        std::string& resolved_task);

    bool parse_and_register_auto_raise_potential(
        ProcessTask& target_task,
        const std::string& task_name,
        const json::value& params);

    bool parse_and_register_pixel_paint(
        ProcessTask& target_task,
        const std::string& task_name,
        const json::value& params);

    bool parse_and_register_material_synthesis(ProcessTask& target_task, const std::string& task_name);

    bool parse_and_register_event_shop(
        ProcessTask& target_task,
        const std::string& task_name,
        const json::value& params);
};
}
