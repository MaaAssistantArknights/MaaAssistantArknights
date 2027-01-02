#include "AbstractRoguelikeTaskPlugin.h"

#include <algorithm>

#include "Utils/Logger.hpp"

asst::AbstractRoguelikeTaskPlugin::AbstractRoguelikeTaskPlugin(
    const AsstCallback& callback,
    Assistant* inst,
    std::string_view task_chain,
    const std::shared_ptr<RoguelikeConfig>& config,
    const std::shared_ptr<RoguelikeControlTaskPlugin>& control) :
    AbstractTaskPlugin(callback, inst, task_chain),
    m_config(config),
    m_control_ptr(control)
{
}

void asst::AbstractRoguelikeTaskPlugin::record_collection(const std::string& name)
{
    auto& collections = m_config->status().collections;
    if (std::ranges::find(collections, name) != collections.end()) {
        return;
    }
    collections.emplace_back(name);
    LogInfo << __FUNCTION__ << "| Recorded collection:" << name;

    json::value info = basic_info_with_what("RoguelikeDropCollection");
    info["details"]["collection"] = name;
    callback(AsstMsg::SubTaskExtraInfo, info);
}
