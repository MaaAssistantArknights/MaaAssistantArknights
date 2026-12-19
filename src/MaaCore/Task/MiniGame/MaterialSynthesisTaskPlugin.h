#pragma once

#include "Task/AbstractTaskPlugin.h"

#include <optional>
#include <string>
#include <unordered_set>

namespace asst
{
class InfrastProcessingTask;

class MaterialSynthesisTaskPlugin final : public AbstractTaskPlugin
{
public:
    using AbstractTaskPlugin::AbstractTaskPlugin;
    virtual ~MaterialSynthesisTaskPlugin() override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;

    // 库存保持模式：给定目标材料与需要合成的数量，由插件自行进入加工站并合成
    void set_maintain_target(std::string material_id, int count);

    // 指定合成干员（operator_id，如 char_2014_nian）；空串表示自动选择最优干员
    void set_preferred_operator(std::string operator_id);

protected:
    virtual bool _run() override;

private:
    enum class Result
    {
        Completed,
        InsufficientResources,
        OperatorUnavailable,
        Unsupported,
        NavigationFailed,
        Cancelled,
    };

    Result synthesize_material(
        int depth,
        std::unordered_set<std::string>& material_stack,
        int& operation_budget,
        InfrastProcessingTask& processing_task,
        bool& operator_selection_initialized,
        std::optional<int> target_count);
    Result select_processing_operator(
        const std::string& material_id,
        int material_rarity,
        bool operator_missing,
        bool& operator_changed,
        InfrastProcessingTask& processing_task);

    bool run_task(const std::string& task_name, int retry_times = 3);
    bool detect_task(const std::string& task_name);
    bool run_maintain();
    bool select_material_from_list(const std::string& material_id);
    bool return_to_workshop();
    std::optional<int> read_number(const std::string& task_name);
    std::optional<std::string> recognize_material();
    void report_status(std::string what, json::value details = json::object());
    void report_result(Result result);

    static std::string_view result_name(Result result);

    std::string m_maintain_material_id;
    int m_maintain_count = 0;
    std::string m_preferred_operator_id;
};
} // namespace asst
