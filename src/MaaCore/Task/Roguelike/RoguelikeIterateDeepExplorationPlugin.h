#pragma once

#include "AbstractRoguelikeTaskPlugin.h"

namespace asst
{
class RoguelikeIterateDeepExplorationPlugin : public AbstractRoguelikeTaskPlugin
{
public:
    using AbstractRoguelikeTaskPlugin::AbstractRoguelikeTaskPlugin;
    virtual bool verify(AsstMsg msg, const json::value& details) const override;
    virtual bool load_params(const json::value& params) override;

protected:
    virtual bool _run() override;

private:
    struct Page
    {
        std::string name;
        bool claimed = false;
    };

    std::optional<Page> recognize_page(const std::string& previous) const;
    bool select_task();

    bool m_auto_iterate = false;
};
} // namespace asst
