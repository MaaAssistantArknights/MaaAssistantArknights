#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "Common/AsstInfrastDef.h"
#include "Task/Infrast/InfrastAbstractTask.h"
#include "Task/Infrast/InfrastPresetQueueTask.h"

namespace asst
{
class InfrastPresetSyncTask final : public InfrastAbstractTask
{
public:
    InfrastPresetSyncTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~InfrastPresetSyncTask() override = default;

    InfrastPresetSyncTask& set_targets(std::vector<infrast::CustomPresetQueueSyncTarget> targets) noexcept;

    virtual std::string facility_name() const override { return m_current_facility; }

    virtual size_t max_num_of_opers() const noexcept override { return m_current_capacity; }

protected:
    virtual bool _run() override;
    virtual bool on_run_fails() override;

private:
    bool ensure_queue_exists(infrast_preset::DialogPage& page, int target_queue);
    bool open_queue_editor(int target_queue);
    bool exit_editor_without_save(infrast_preset::DialogPage& page);
    bool verify_selection(const std::vector<std::string>& operators);
    void sync_room_preset_queue(
        infrast_preset::DialogPage& page,
        int room_index,
        int target_queue,
        const std::vector<std::string>& operators);
    void notify_sync_result(std::string_view facility, int index, int preset_queue, std::string_view status);

    std::vector<infrast::CustomPresetQueueSyncTarget> m_targets;
    std::string m_current_facility;
    size_t m_current_capacity = 1ULL;
};
} // namespace asst
