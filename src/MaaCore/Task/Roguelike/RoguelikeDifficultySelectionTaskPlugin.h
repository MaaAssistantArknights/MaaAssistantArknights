#pragma once
#include "AbstractRoguelikeTaskPlugin.h"

namespace asst
{
class RoguelikeDifficultySelectionTaskPlugin : public AbstractRoguelikeTaskPlugin
{
public:
    using AbstractRoguelikeTaskPlugin::AbstractRoguelikeTaskPlugin;
    virtual ~RoguelikeDifficultySelectionTaskPlugin() override = default;
    virtual bool verify(AsstMsg msg, const json::value& details) const override;
    virtual bool load_params(const json::value& params) override;

protected:
    virtual bool _run() override;

private:
    int detect_current_difficulty() const;
    void swipe_to_top() const;
    bool walk_down_to(const int difficulty) const;
    // 返回 false 表示没能确认切到目标难度（含中途停止），此时未点击 ｢选择｣
    bool select_difficulty(const int difficulty = 0);
    void report_not_reached(const int difficulty);

    int m_current_difficulty = -1;
    mutable bool m_has_changed = false;

    mutable int m_collectible_difficulty = -1;
};
}
