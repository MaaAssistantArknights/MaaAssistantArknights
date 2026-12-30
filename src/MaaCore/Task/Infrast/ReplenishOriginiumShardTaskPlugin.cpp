#include "ReplenishOriginiumShardTaskPlugin.h"

#include "InfrastProductionTask.h"
#include "Task/ProcessTask.h"

bool asst::ReplenishOriginiumShardTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskExtraInfo || details.get("subtask", std::string()) != "InfrastMfgTask") {
        return false;
    }

    if (details.at("what").as_string() == "ProductOfFacility" &&
        details.at("details").at("product").as_string() == "OriginStone") {
        return true;
    }
    else {
        return false;
    }
}

bool asst::ReplenishOriginiumShardTaskPlugin::_run()
{
    const auto* prod_task = dynamic_cast<const InfrastProductionTask*>(m_task_ptr);
    const auto recipe = prod_task ? prod_task->originium_shard_recipe() : infrast::OriginiumShardRecipe::Default;
    if (recipe != infrast::OriginiumShardRecipe::Default) {
        if (prod_task->is_switching_away_from_originium_shard()) {
            return true;
        }
        m_ran = true;
        const std::string task_name = recipe == infrast::OriginiumShardRecipe::Device
                                          ? "ReplenishOriginiumShardDevice"
                                          : "ReplenishOriginiumShardOrirock";
        ProcessTask task(*this, { task_name });
        task.clear_plugin();
        return task.run();
    }

    m_ran = true;
    ProcessTask task(*this, { "ReplenishToMax" });
    return task.run();
}
