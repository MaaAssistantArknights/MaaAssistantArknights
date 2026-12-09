#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "BlackFlowNodeExecutionTypes.h"
#include "Config/Roguelike/BlackFlow/BlackFlowStrategyConfig.h"

#include "BlackFlowTaskPort.h"

// 这部分实现类和相关类型统一放入 asst::blackflow，保持模块内组织一致。
namespace asst::blackflow
{
enum class FailureDisposition
{
    RestartRun,
    StopTask,
};

enum class CultivatedAnimalType
{
    Cat,
    FeatheredSerpent,
    Dog,
    Cerberus,
};

[[nodiscard]] std::string_view to_string(CultivatedAnimalType type) noexcept;
[[nodiscard]] std::optional<CultivatedAnimalType> parse_cultivated_animal_type(std::string_view value) noexcept;
[[nodiscard]] std::optional<CultivatedAnimalType> cultivated_animal_type_from_name(std::string_view name) noexcept;

// 襁褓羽蛇与襁褓三头犬要求本次探索通过至少两个区域才在下一局生效，因此它们走的策略
// 与猫、狗不同：培育出目标之后还要进入第三层才收工。两条策略共用同一份路线模块，
// 差别只在秘境行商目标的终点语义与终止规则，所以在这里按目标选 profile。
[[nodiscard]] std::string_view baby_animal_profile_for(CultivatedAnimalType target) noexcept;
[[nodiscard]] bool is_baby_animal_profile(std::string_view profile) noexcept;

struct BlackFlowStrategyResult
{
    std::string profile;
    std::string outcome;
    std::string termination_reason;
    int cultivated_animals = 0;
    bool succeeded = false;
    std::string next_action = "stop_run";
    std::string cultivation_target;
    std::vector<std::string> cultivated_animal_types;

    [[nodiscard]] json::object to_json() const;
};

enum class PageExecutionStage
{
    None,
    PendingDispatch,
    Running,
    Resolved,
};

struct VerifiedMoveArc
{
    std::string action_id;
    NodeId source = InvalidNodeId;
    NodeId target = InvalidNodeId;
    NodeId landing = InvalidNodeId;
    MovementKind movement = MovementKind::Walk;
    int exact_action_point_cost = 0;
    int required_action_points_after = UnreachableActionPointRequirement;
    std::optional<std::size_t> proof_depth;
    std::uint64_t map_revision = 0;
    std::uint64_t cost_revision = 0;
    std::uint64_t resources_revision = 0;
    std::uint64_t viewport_revision = 0;
};

struct PendingMoveCandidate
{
    MoveCandidate candidate;
    std::uint64_t run_revision = 0;
    std::uint64_t map_revision = 0;
    std::uint64_t cost_revision = 0;
    std::uint64_t resources_revision = 0;
    std::uint64_t viewport_revision = 0;
};

struct PageIdentityResolution
{
    NodeType type = NodeType::Unknown;
    std::string name;
};

[[nodiscard]] PageIdentityResolution resolve_page_identity(
    NodeType map_type,
    std::string map_name,
    const MovePreview* preview,
    const EnteredPageObservation& entered_page);

struct EncounterContext
{
    std::uint64_t run_revision = 0;
    std::uint64_t page_revision = 0;
    std::uint64_t sequence = 0;
    std::string event_name;
    std::size_t option_num = 0;
    std::optional<EncounterRule> rule;
};

struct PageExecutionContext
{
    std::uint64_t run_revision = 0;
    std::uint64_t page_revision = 0;
    std::string decision_id;
    std::string transaction_id;
    int floor = 0;
    NodeId node = InvalidNodeId;
    NodeType node_type = NodeType::Unknown;
    std::string node_name;
    std::string page_intent = "default";
    std::vector<std::string> entry_markers;
    PageExecutionStage stage = PageExecutionStage::None;
    std::optional<NodeStateUpdate> result;
    bool resolution_reported = false;
    std::optional<int> remaining_route_battles;
    std::uint64_t encounter_sequence = 0;
    std::optional<EncounterSelection> encounter_selection;
};

class BlackFlowSession
{
public:
    bool initialize(std::string profile, std::string* error = nullptr);
    void reset_run();
    bool configure_diagnostics(DiagnosticSettings settings, std::string* error = nullptr);

    bool update(const BlackFlowPerceptionSnapshot& snapshot, std::string* error = nullptr);
    bool apply_movement_panel_observation(
        MovementPanelObservation panel,
        std::optional<MovementKind> active_movement,
        std::string* error = nullptr);
    bool apply_movement_inventory_observation(
        const std::unordered_map<MovementKind, int>& visible_movements,
        std::string* error = nullptr);
    bool report_movement_unavailable(MovementKind target, std::string* error = nullptr);
    [[nodiscard]] BlackFlowPlan plan(std::string* error = nullptr);
    bool save_pending_candidate(const MoveCandidate& candidate, std::string* error = nullptr);
    [[nodiscard]] bool validate_pending_candidate(std::string* error = nullptr) const;
    bool begin_pending_transaction(std::string* error = nullptr);

    void clear_pending_candidate() noexcept { m_pending_candidate.reset(); }

    bool begin_transaction(const MoveCandidate& candidate, std::string* error = nullptr);
    PreviewDisposition accept_preview(MovePreview preview, std::string* error = nullptr);
    [[nodiscard]] bool validate_commit(std::string* error = nullptr) const;
    bool commit(EnteredPageObservation entered_page = {}, std::string* error = nullptr);
    void cancel_transaction();
    bool set_current_floor(int floor, std::string* error = nullptr);

    void clear_current_floor() noexcept { m_current_floor.reset(); }

    [[nodiscard]] std::optional<int> current_floor() const noexcept { return m_current_floor; }

    [[nodiscard]] bool completed_page_changes_floor() const noexcept;

    [[nodiscard]] bool fast_preparation() const noexcept;
    [[nodiscard]] bool fast_inventory_floor() const noexcept;
    [[nodiscard]] bool fast_third_floor() const noexcept;
    [[nodiscard]] bool fast_cultivation_can_finish_in_shop() const;
    [[nodiscard]] bool fast_third_floor_exploring() const noexcept;
    bool request_inventory_retry();

    [[nodiscard]] bool movement_inventory_refresh_required() const noexcept
    {
        return m_movement_inventory_refresh_required && (!m_movement_inventory_assumed || fast_inventory_floor());
    }

    bool request_exploration_probe(const BlackFlowPlan& plan);

    [[nodiscard]] std::optional<MovementKind> exploration_probe() const noexcept { return m_exploration_probe; }

    void clear_exploration_probe() noexcept { m_exploration_probe.reset(); }

    // 跳过背包时没人消费这个标志了，改由路由循环丢掉这一帧、重新观测一次。
    // 节点结算完的第一帧地图还在做揭示动画，目标节点可能没有屏幕坐标。
    [[nodiscard]] bool map_settle_required() const noexcept
    {
        return m_movement_inventory_assumed && m_movement_inventory_refresh_required &&
               !movement_inventory_refresh_required();
    }

    void mark_map_settled() noexcept { m_movement_inventory_refresh_required = false; }

    void request_movement_inventory_observation() noexcept
    {
        m_movement_inventory_assumed = false;
        m_movement_inventory_refresh_required = true;
    }

    // 开局干员、分队、职业组整局不变，策略条件靠它们判断这一局能不能拿到结构性原理。
    // 必须在 initialize() 之前设置：事实是在 initialize() 末尾写入的，reset_run() 也会再写一次。
    void set_start_loadout(std::string core_char, std::string squad, std::string roles);

    void set_cultivation_target(CultivatedAnimalType target) noexcept { m_cultivation_target = target; }

    void set_cultivated_animal_types(std::vector<CultivatedAnimalType> types);

    void set_cultivation_targets(std::vector<CultivatedAnimalType> targets)
    {
        m_cultivation_targets = std::move(targets);
    }

    void set_cultivation_alternatives(std::vector<std::vector<CultivatedAnimalType>> alternatives)
    {
        m_cultivation_alternatives = std::move(alternatives);
    }

    [[nodiscard]] std::optional<std::reference_wrapper<const ShoppingRule>> shopping_rule() const;
    // 当前生效的资源预留底线，多条预留取最大值。路线在无路可走时放弃预留只对那一步有效，这里不计。
    [[nodiscard]] int reserved_amount(std::string_view resource) const;
    bool apply_shopping_purchase(std::string_view name, std::string* error = nullptr);

    bool mark_page_running(std::string* error = nullptr);
    bool apply_node_task_result(
        const NodeTaskResult& result,
        const json::value& callback_details,
        std::string* error = nullptr);

    [[nodiscard]] std::optional<EncounterContext> prepare_encounter(
        std::string event_name,
        std::size_t option_num,
        const std::vector<std::string>& available_options,
        std::string* error = nullptr) const;
    bool apply_encounter_selection(
        const EncounterContext& context,
        EncounterSelection selection,
        std::string* error = nullptr);

    void fail(std::string outcome, std::string reason, FailureDisposition disposition = FailureDisposition::StopTask);
    // 本局按计划结束并重开，不经过策略终局规则，例如刷开局目标局第一层没有实托邦
    void conclude_and_restart(std::string outcome, std::string reason);

    [[nodiscard]] const std::optional<BlackFlowStrategyResult>& result() const noexcept { return m_result; }

    [[nodiscard]] bool terminated() const noexcept { return m_result.has_value(); }

    bool claim_result_report() noexcept;

    [[nodiscard]] const ViewportObservation& viewport() const noexcept { return m_map_version.coordinates; }

    [[nodiscard]] const RunState& run() const noexcept { return m_run; }

    [[nodiscard]] const NormalizedMap& map() const noexcept { return m_map_version.map; }

    [[nodiscard]] FactStore facts() const { return m_facts.merged(); }

    [[nodiscard]] const std::string& profile() const noexcept { return m_profile; }

    [[nodiscard]] const std::optional<PageExecutionContext>& page_context() const noexcept { return m_page_context; }

    [[nodiscard]] bool page_dispatch_required() const noexcept { return m_page_context.has_value(); }

    [[nodiscard]] const std::optional<PendingMoveCandidate>& pending_candidate() const noexcept
    {
        return m_pending_candidate;
    }

    [[nodiscard]] std::vector<BlackFlowTelemetryEvent> take_telemetry_events();
    [[nodiscard]] std::vector<DiagnosticArtifactRequest> take_diagnostic_requests();

    [[nodiscard]] MoveTransaction* transaction() noexcept
    {
        return m_transaction.has_value() ? &*m_transaction : nullptr;
    }

private:
    bool update_in_place(const BlackFlowPerceptionSnapshot& snapshot, std::string* error);
    bool synchronize_resource_facts(std::string* error);
    bool apply_granted_scraps(std::string* error);
    [[nodiscard]] std::optional<int> remaining_route_battles(const MoveCandidate& move) const;
    void refresh_mission();
    void publish_milestone_facts();
    void evaluate_milestone_miss_actions();
    [[nodiscard]] std::string resolve_page_intent(const PageIdentityResolution& identity, NodeId node, int floor) const;
    void evaluate_terminal_rules();
    bool apply_run_observation(const RunObservation& observation, std::string* error);
    bool merge_perception(
        const BlackFlowMapObservation& observation,
        const RunObservation& run,
        const FactStore& observed_facts,
        bool reconcile_move,
        std::string* error);
    bool reconcile_committed_move(const BlackFlowPerceptionSnapshot& snapshot, std::string* error);
    void finalize_entered_node(const PageExecutionContext& context, bool page_completed);
    void queue_map_summary(std::optional<NodeId> corrected_node = std::nullopt);
    bool synchronize_map_facts(std::string* error);
    PreviewDisposition
        accept_preview_in_place(MovePreview preview, std::string* error, bool reuse_corrected_preview = true);
    void queue_warning(std::string code, std::string message, DiagnosticTrigger trigger);
    void queue_decision();
    void queue_node_resolution(const PageExecutionContext& context);
    void request_diagnostics(DiagnosticTrigger trigger, json::object snapshot = {}, bool allow_images = true);
    bool apply_observed_facts(const FactStore& facts, std::string* error);
    bool set_fact(std::string_view name, FactValue value, std::string* error);
    bool apply_node_signal(
        FactContext& facts,
        const NodeStrategySignal& signal,
        const json::value& callback_details,
        std::string* error);

    std::string m_profile;
    std::string m_start_core_char;
    std::string m_start_squad;
    std::string m_start_roles;
    CultivatedAnimalType m_cultivation_target = CultivatedAnimalType::Cat;
    std::vector<CultivatedAnimalType> m_cultivated_animal_types;
    std::vector<CultivatedAnimalType> m_cultivation_targets;
    std::vector<std::vector<CultivatedAnimalType>> m_cultivation_alternatives;
    std::optional<ResolvedPolicy> m_policy;
    FactContext m_facts;
    MissionState m_mission;
    BlackFlowObservationAdapter m_observation_adapter;

    struct MapVersion
    {
        NormalizedMap map;
        ViewportObservation coordinates;
        // 本层沿用首次匹配得到的出口位置与类型（第三、五层是险路恶敌，其余层是险路尽头）。
        std::vector<GridPosition> exits;
        NodeType exit_type = NodeType::Final;
        PerceptionSummary observation;
    };

    MapVersion m_map_version;
    RunState m_run;
    std::optional<int> m_current_floor;
    ResourceRegistry m_resources;
    std::unordered_set<std::string> m_unreachable_actions;
    std::optional<NodeId> m_pending_probe_target;
    std::optional<VerifiedMoveArc> m_verified_move_arc;
    std::optional<PendingMoveCandidate> m_pending_candidate;
    std::optional<MoveTransaction> m_transaction;
    std::optional<BlackFlowPlan> m_last_plan;
    std::optional<PageExecutionContext> m_page_context;
    std::optional<BlackFlowStrategyResult> m_result;
    bool m_result_reported = false;
    bool m_movement_inventory_refresh_required = true;
    bool m_movement_inventory_assumed = false;
    NodeId m_inventory_retry_origin = InvalidNodeId;
    NodeId m_exploration_probe_origin = InvalidNodeId;
    std::unordered_set<MovementKind> m_exploration_probed;
    std::optional<MovementKind> m_exploration_probe;
    DiagnosticSettings m_diagnostics;
    std::size_t m_persisted_image_packages = 0;
    std::uint64_t m_run_revision = 0;
    std::uint64_t m_page_revision = 0;
    std::uint64_t m_decision_sequence = 0;
    std::uint64_t m_transaction_sequence = 0;
    std::uint64_t m_artifact_sequence = 0;
    NodeId m_observed_current_node = InvalidNodeId;
    std::string m_observation_id;
    std::string m_decision_id;
    std::string m_transaction_id;
    std::vector<BlackFlowTelemetryEvent> m_telemetry_events;
    std::vector<DiagnosticArtifactRequest> m_diagnostic_requests;
};
} // namespace asst::blackflow
