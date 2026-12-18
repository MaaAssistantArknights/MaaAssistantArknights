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
    bool select_difficulty(const int difficulty = 0);
    void walk_down_blackflow(const int difficulty);

    int m_current_difficulty = -1;
    mutable bool m_has_changed = false;

    mutable int m_collectible_difficulty = -1;
};
}
