#pragma once
#include "Task/InterfaceTask.h"

namespace asst
{
class SwitchThemeTask final : public InterfaceTask
{
public:
    inline static constexpr std::string_view TaskType = "SwitchTheme";

    SwitchThemeTask(const AsstCallback& callback, Assistant* inst);
    virtual ~SwitchThemeTask() override = default;

    virtual bool set_params(const json::value& params) override;
    // UiConfigGuardTask 恢复主题时会直接构造本任务并调用 run
    virtual bool run() override;

private:
    std::vector<std::string> m_candidates; // 候选主题名，多个时随机抽取
};
}
