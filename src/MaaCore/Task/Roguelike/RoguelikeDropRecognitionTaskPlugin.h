#pragma once

#include <string>
#include <string_view>

#include "AbstractRoguelikeTaskPlugin.h"

namespace asst
{
class ProcessTask;

class RoguelikeDropRecognitionTaskPlugin : public AbstractRoguelikeTaskPlugin
{
public:
    using AbstractRoguelikeTaskPlugin::AbstractRoguelikeTaskPlugin;
    virtual ~RoguelikeDropRecognitionTaskPlugin() override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;
    virtual bool load_params(const json::value& params) override;

protected:
    virtual bool _run() override;

private:
    static bool is_drop_card_task(std::string_view task_view);
    static bool looks_like_recruit_voucher(std::string_view text);
    void record_collection(const std::string& name);
    void prioritize_recruit_next(ProcessTask& process, const std::string& task_name) const;

    bool m_use_operbox_recruit = false;
};
}
