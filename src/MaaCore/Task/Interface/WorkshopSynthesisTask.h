#pragma once

#include "Task/InterfaceTask.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace asst
{
namespace infrast
{
struct TaskData;
}

class WorkshopSynthesisTask final : public InterfaceTask
{
public:
    inline static constexpr std::string_view TaskType = "WorkshopSynthesis";

    WorkshopSynthesisTask(const AsstCallback& callback, Assistant* inst);
    virtual ~WorkshopSynthesisTask() override = default;

    virtual bool set_params(const json::value& params) override;

private:
    struct TargetItem
    {
        std::string id;
        int initial_count = 0;
        int remaining_count = 0;
        int crafted_count = 0;
        int rarity = 3;
        bool ingredients_insufficient = false;
        bool recipe_not_found = false;
    };

    virtual bool run() override;

    bool run_process_task(const std::string& task_name, int retry_times = 3);

    bool enter_workshop_and_station_operator(
        const std::shared_ptr<infrast::TaskData>& task_data,
        const std::string& operator_name);
    bool exit_workshop_to_base();
    bool run_fiammetta_recovery(
        const std::shared_ptr<infrast::TaskData>& task_data,
        const std::string& operator_name);

    bool is_current_recipe_matching(const std::string& item_id);
    bool select_recipe(const std::string& item_id, const std::string& item_name);
    bool try_select_material_on_page(const std::string& item_id, const std::string& item_name);
    bool has_missing_ingredients();

    void report_status(std::string what, json::value details = json::object());

    mutable std::mutex m_params_mutex;
    std::string m_operator = "年";
    bool m_use_fiammetta = true;
    std::vector<TargetItem> m_items;
};
} // namespace asst
