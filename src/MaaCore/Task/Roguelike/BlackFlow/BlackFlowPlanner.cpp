#include "BlackFlowPlanner.h"

#include "BlackFlowSafetyValue.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <deque>
#include <future>
#include <iterator>
#include <limits>
#include <queue>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace asst::blackflow
{
namespace
{
std::vector<std::string> sorted_types(const std::unordered_set<std::string>& types)
{
    std::vector<std::string> result(types.begin(), types.end());
    std::ranges::sort(result);
    return result;
}

struct ReachableFeatures
{
    std::unordered_set<std::string> node_types;
    bool has_badged = false;
    bool has_badged_incident = false;
};

// 羽瞰点无需前往就会揭示曼哈顿距离 2 以内的节点，前往之后揭示范围扩大到 3。
// 前两圈在观测里本来就是已揭示的，所以规划器只需要预测踩上去多开出来的第三圈。
constexpr int LightRevealRadius = 3;

bool is_unrevealed_secret(const Node& node) noexcept
{
    return node.type == NodeType::HideInvisible && !node.identity_revealed && node.progress == NodeProgress::Active;
}

bool revealed_by_consumed_light(
    const MapSnapshot& map,
    const OnDemandStateGraph& graph,
    SafetyStateId state,
    NodeId node)
{
    for (const auto& [light_id, light] : map.nodes()) {
        if (light.type != NodeType::Light || !graph.is_light_consumed(state, light_id)) {
            continue;
        }
        const auto revealed = map.nodes_within_manhattan(light_id, LightRevealRadius);
        if (std::ranges::find(revealed, node) != revealed.end()) {
            return true;
        }
    }
    return false;
}

int unknown_big_nodes_revealed(
    const MapSnapshot& map,
    const OnDemandStateGraph& graph,
    SafetyStateId state,
    NodeId light,
    bool secrets_only = false)
{
    const Node* light_node = map.find_node(light);
    if (light_node == nullptr || light_node->type != NodeType::Light) {
        return 0;
    }
    if (secrets_only && graph.is_light_consumed(state, light)) {
        return 0;
    }
    const auto ordinary = secrets_only ? map.reveal_through_transparent_nodes(light) : std::unordered_set<NodeId> {};
    int count = 0;
    for (const NodeId id : map.nodes_within_manhattan(light, LightRevealRadius)) {
        const Node* candidate = map.find_node(id);
        if (candidate == nullptr || candidate->type == NodeType::Empty || candidate->identity_revealed ||
            graph.is_completed(state, id) || graph.source_run().revealed_nodes.contains(id) ||
            revealed_by_consumed_light(map, graph, state, id) ||
            (secrets_only && (!is_unrevealed_secret(*candidate) || ordinary.contains(id)))) {
            continue;
        }
        ++count;
    }
    return count;
}

int intermediate_interaction_cost(NodeType type) noexcept
{
    return type == NodeType::Empty || type == NodeType::ScrapShop ? 0 : 1;
}

struct RouteMetric
{
    int battles = 0;
    int processing_moves = 0;
    // 跨层保留的加工品才有残值。过期的（M04、M07）下楼即作废，本层不用就是白扔，
    // 所以比较取舍时只看这一项，过期的不计。
    int persistent_processing_moves = 0;
    int duration = 0;
    int mobility_cost = 0;
};

RouteMetric add_metric(RouteMetric lhs, const RouteMetric& rhs) noexcept
{
    const auto add = [](int first, int second) {
        return static_cast<int>(
            std::min<std::int64_t>(static_cast<std::int64_t>(first) + second, std::numeric_limits<int>::max()));
    };
    lhs.battles = add(lhs.battles, rhs.battles);
    lhs.processing_moves = add(lhs.processing_moves, rhs.processing_moves);
    lhs.persistent_processing_moves = add(lhs.persistent_processing_moves, rhs.persistent_processing_moves);
    lhs.duration = add(lhs.duration, rhs.duration);
    lhs.mobility_cost = add(lhs.mobility_cost, rhs.mobility_cost);
    return lhs;
}

std::int64_t route_penalty(const RouteMetric& metric) noexcept
{
    return static_cast<std::int64_t>(metric.battles) + metric.processing_moves + metric.duration;
}

// 行动力残值为零，跨层保留的加工品残值为正，所以打平时先比后者。
bool route_metric_weakly_better(const RouteMetric& lhs, const RouteMetric& rhs) noexcept
{
    return route_penalty(lhs) <= route_penalty(rhs) &&
           std::tie(lhs.battles, lhs.persistent_processing_moves, lhs.duration) <=
               std::tie(rhs.battles, rhs.persistent_processing_moves, rhs.duration);
}

struct RouteMilestone
{
    const Milestone* definition = nullptr;
    int initial_progress = 0;
    // 本轮被可行性阶梯锁定。锁定的目标排在字典序最高位，降级的回到软层按 kind 计分。
    bool binding = false;
};

std::vector<RouteMilestone> route_milestones(
    const ResolvedPolicy& policy,
    const MissionState& mission,
    int floor,
    const FactStore& facts,
    const std::unordered_set<std::string>& binding_milestone_ids)
{
    std::vector<RouteMilestone> result;
    for (const Milestone& milestone : policy.milestones) {
        const MilestoneStatus status = mission.status(milestone.id);
        if (floor < milestone.floor_begin || floor > milestone.floor_end || status == MilestoneStatus::Satisfied ||
            status == MilestoneStatus::Missed || status == MilestoneStatus::Impossible ||
            !milestone.active_if.evaluate(facts) || milestone.selector.empty()) {
            continue;
        }
        result.emplace_back(
            RouteMilestone {
                &milestone,
                mission.progress(milestone.id),
                binding_milestone_ids.contains(milestone.id),
            });
    }
    std::ranges::sort(result, [](const RouteMilestone& lhs, const RouteMilestone& rhs) {
        if (lhs.binding != rhs.binding) {
            return lhs.binding;
        }
        return std::tie(lhs.definition->kind, lhs.definition->rank, lhs.definition->id) <
               std::tie(rhs.definition->kind, rhs.definition->rank, rhs.definition->id);
    });
    return result;
}

bool simulated_prerequisites_satisfied(
    const Milestone& milestone,
    const std::vector<RouteMilestone>& milestones,
    const std::vector<int>& progress,
    const MissionState& mission)
{
    return std::ranges::all_of(milestone.prerequisites, [&](const std::string& prerequisite) {
        if (mission.status(prerequisite) == MilestoneStatus::Satisfied) {
            return true;
        }
        for (std::size_t index = 0; index < milestones.size(); ++index) {
            if (milestones[index].definition->id == prerequisite) {
                return progress[index] >= milestones[index].definition->required_count;
            }
        }
        return false;
    });
}

using CountedNodes = std::vector<std::vector<NodeId>>;

std::vector<std::string> advance_milestones(
    const Node& node,
    const std::vector<RouteMilestone>& milestones,
    const MissionState& mission,
    std::vector<int>& progress,
    CountedNodes& counted,
    int unknown_nodes_revealed = 0)
{
    std::vector<std::string> advanced;
    const std::vector<int> before = progress;
    for (std::size_t index = 0; index < milestones.size(); ++index) {
        const Milestone& milestone = *milestones[index].definition;
        if (before[index] >= milestone.required_count || !milestone_matches_node(milestone, node) ||
            milestone.minimum_unknown_nodes_revealed > unknown_nodes_revealed ||
            std::ranges::find(counted[index], node.id) != counted[index].end() ||
            !simulated_prerequisites_satisfied(milestone, milestones, before, mission)) {
            continue;
        }
        progress[index] = std::min(milestone.required_count, before[index] + 1);
        counted[index].emplace_back(node.id);
        std::ranges::sort(counted[index]);
        advanced.emplace_back(milestone.id);
    }
    return advanced;
}

// 已锁定目标占字典序最高位。锁定过的目标一定排在 milestones 的前缀，所以这里从头扫到第一个
// 非锁定项为止即可。
std::vector<int> binding_progress_score(const std::vector<RouteMilestone>& milestones, const std::vector<int>& progress)
{
    std::vector<int> score;
    std::size_t begin = 0;
    while (begin < milestones.size() && milestones[begin].binding) {
        const int rank = milestones[begin].definition->rank;
        int completed = 0;
        int sum = 0;
        std::size_t end = begin;
        while (end < milestones.size() && milestones[end].binding && milestones[end].definition->rank == rank) {
            completed += progress[end] >= milestones[end].definition->required_count ? 1 : 0;
            sum += milestones[end].definition->weight *
                   std::min(progress[end], milestones[end].definition->required_count);
            ++end;
        }
        score.emplace_back(completed);
        score.emplace_back(sum);
        begin = end;
    }
    return score;
}

std::vector<std::int64_t> preferred_progress_score(
    const std::vector<RouteMilestone>& milestones,
    const std::vector<int>& progress,
    std::vector<bool>* ordinary_shop_groups = nullptr)
{
    std::vector<std::int64_t> score;
    for (const MilestoneKind kind : { MilestoneKind::Preferred, MilestoneKind::Opportunistic }) {
        std::size_t begin = 0;
        while (begin < milestones.size()) {
            while (begin < milestones.size() &&
                   (milestones[begin].binding || milestones[begin].definition->kind != kind)) {
                ++begin;
            }
            if (begin == milestones.size()) {
                break;
            }
            const int rank = milestones[begin].definition->rank;
            std::int64_t reward = 0;
            bool ordinary_shop = true;
            std::size_t end = begin;
            while (end < milestones.size() && !milestones[end].binding && milestones[end].definition->kind == kind &&
                   milestones[end].definition->rank == rank) {
                const Milestone& milestone = *milestones[end].definition;
                ordinary_shop = ordinary_shop && milestone.page_intent == "shop.seed_priority";
                const int gained = std::max(
                    0,
                    std::min(progress[end], milestone.required_count) -
                        std::min(milestones[end].initial_progress, milestone.required_count));
                reward += static_cast<std::int64_t>(milestone.weight) * gained;
                ++end;
            }
            score.emplace_back(reward);
            if (ordinary_shop_groups != nullptr) {
                ordinary_shop_groups->push_back(ordinary_shop);
            }
            begin = end;
        }
    }
    return score;
}

bool score_greater(const std::vector<int>& lhs, const std::vector<int>& rhs)
{
    return std::lexicographical_compare(rhs.begin(), rhs.end(), lhs.begin(), lhs.end());
}

struct RouteLabel
{
    SafetyStateId state = 0;
    int action_points = 0;
    std::vector<int> progress;
    CountedNodes counted;
    RouteMetric metric;
    int intermediate_interactions = 0;
    std::vector<std::string> immediate_milestone_ids;
    std::vector<NodeId> route;
    std::vector<PlannedRouteStep> steps;
    bool local_fast = false;
    bool explore_reveal = false;
    bool evacuate_exit = false;
    std::unordered_set<NodeId> revealed;
    int useful_reveals = 0;
    bool complete = false;
};

// Geometry only: deliberately excludes AP, inventory, policy and revealed identities.
// Exact structural equality (not revision alone) permits safe reuse across successive
// observations and across independent sessions on the same planning thread.
struct VisibilityGeometry
{
    using Mask = std::uint64_t;
    using Signature = std::tuple<NodeId, int, int, int, bool, bool>;
    std::vector<Signature> signature;
    std::vector<Edge> edges;
    std::vector<NodeId> ids;
    std::unordered_map<NodeId, std::size_t> indices;
    std::array<Mask, 64> neighbors {}, radius {};
    std::array<std::unordered_map<Mask, Mask>, 64> closures;
    Mask blockers = 0;
    std::size_t cache_entries = 0;

    static Mask bit(std::size_t i) { return Mask { 1 } << i; }

    Mask mask(NodeId id) const
    {
        const auto it = indices.find(id);
        return it == indices.end() ? 0 : bit(it->second);
    }

    bool prepare(const MapSnapshot& map, int floor)
    {
        if (map.nodes().size() > 64 || map.nodes().empty()) {
            return false;
        }
        std::vector<Signature> sig;
        sig.reserve(map.nodes().size());
        for (const auto& [id, n] : map.nodes()) {
            if (n.floor != floor) {
                return false; // graph bit ordering must match exactly
            }
            sig.emplace_back(
                id,
                n.floor,
                n.position.row,
                n.position.column,
                n.progress == NodeProgress::Removed,
                n.traversal.blocks_vision);
        }
        std::ranges::sort(sig);
        if (sig == signature && edges == map.edges()) {
            return true;
        }
        signature = std::move(sig);
        edges = map.edges();
        ids.clear();
        indices.clear();
        neighbors.fill(0);
        radius.fill(0);
        blockers = 0;
        cache_entries = 0;
        for (auto& c : closures) {
            c.clear();
        }
        for (const auto& n : signature) {
            indices.emplace(std::get<0>(n), ids.size());
            ids.push_back(std::get<0>(n));
        }
        for (std::size_t i = 0; i < ids.size(); ++i) {
            if (std::get<5>(signature[i])) {
                blockers |= bit(i);
            }
            for (auto id : map.neighbors(ids[i], GraphLayer::Confirmed)) {
                const auto* n = map.find_node(id);
                if (n && n->progress != NodeProgress::Removed) {
                    neighbors[i] |= mask(id);
                }
            }
            for (auto id : map.nodes_within_manhattan(ids[i], LightRevealRadius)) {
                radius[i] |= mask(id);
            }
        }
        return true;
    }

    Mask visible(NodeId landing, Mask completed)
    {
        const auto it = indices.find(landing);
        if (it == indices.end()) {
            return 0;
        }
        const auto i = it->second;
        const Mask key = completed & blockers;
        auto& cache = closures[i];
        if (const auto hit = cache.find(key); hit != cache.end()) {
            return hit->second;
        }
        Mask seen = bit(i), pending = seen;
        const Mask transparent = ~blockers | key;
        while (pending) {
            const auto next = static_cast<std::size_t>(std::countr_zero(pending));
            pending &= pending - 1;
            const Mask added = neighbors[next] & ~seen;
            seen |= added;
            pending |= added & transparent;
        }
        if (cache_entries < 32'768) {
            cache.emplace(key, seen);
            ++cache_entries;
        }
        return seen;
    }
};

struct RouteVisibilityCache
{
    VisibilityGeometry* geometry = nullptr;
    VisibilityGeometry::Mask eligible = 0;

    explicit RouteVisibilityCache(const MapSnapshot& map, const OnDemandStateGraph& graph, bool enabled)
    {
        if (!enabled) {
            return;
        }
        // One cache per planning thread. Never shares mutable entries with workers.
        static thread_local VisibilityGeometry storage;
        if (!storage.prepare(map, graph.source_run().floor)) {
            return;
        }
        geometry = &storage;
        // Rebuild dynamic eligibility every time, even when geometry is unchanged.
        for (const auto& [id, n] : map.nodes()) {
            if (is_unrevealed_secret(n) && !graph.source_run().revealed_nodes.contains(id) &&
                !graph.is_completed(graph.initial_state(), id)) {
                eligible |= geometry->mask(id);
            }
        }
    }

    void extend(
        RouteLabel& route,
        const OnDemandStateGraph& graph,
        SafetyStateId before,
        const MoveCandidate& move,
        const Node& target)
    {
        auto mask = geometry->mask(move.target);
        if (graph.source_run().floor != 3 || route.action_points != 0) {
            mask |= geometry->visible(graph.state(route.state).node, graph.state(route.state).completed_nodes);
            if (target.type == NodeType::Light && !graph.is_light_consumed(before, target.id)) {
                const auto i = geometry->indices.find(target.id);
                if (i != geometry->indices.end()) {
                    mask |= geometry->radius[i->second];
                }
            }
        }
        mask &= eligible;
        while (mask) {
            auto i = static_cast<std::size_t>(std::countr_zero(mask));
            mask &= mask - 1;
            if (route.revealed.emplace(geometry->ids[i]).second) {
                ++route.useful_reveals;
            }
        }
    }
};

// Count each newly observed node once over a complete route. Follow actual
// confirmed roads; an opened content node is transparent in the successor
// state. The light's radius is unioned with ordinary vision.
void extend_route_reveal(
    RouteLabel& route,
    const MapSnapshot& map,
    const OnDemandStateGraph& graph,
    SafetyStateId before,
    const MoveCandidate& move,
    RouteVisibilityCache* cache = nullptr)
{
    const Node* target = map.find_node(move.target);
    route.evacuate_exit = target != nullptr && target->type == NodeType::Evacuate;
    if (!route.explore_reveal) {
        return;
    }
    if (target == nullptr || is_exit_node_type(target->type)) {
        return;
    }
    if (cache && cache->geometry) {
        cache->extend(route, graph, before, move, *target);
        return;
    }
    std::unordered_set<NodeId> visible;
    std::deque<NodeId> queue;
    const NodeId landing = graph.state(route.state).node;
    if (map.find_node(landing) != nullptr) {
        visible.emplace(landing);
        queue.emplace_back(landing);
    }
    while (!queue.empty()) {
        const NodeId id = queue.front();
        queue.pop_front();
        for (const NodeId neighbor : map.neighbors(id, GraphLayer::Confirmed)) {
            const Node* node = map.find_node(neighbor);
            if (node == nullptr || node->progress == NodeProgress::Removed || !visible.emplace(neighbor).second) {
                continue;
            }
            if (!node->traversal.blocks_vision || graph.is_completed(route.state, neighbor)) {
                queue.emplace_back(neighbor);
            }
        }
    }
    visible.emplace(move.target);
    if (target->type == NodeType::Light && !graph.is_light_consumed(before, target->id)) {
        const auto range = map.nodes_within_manhattan(target->id, LightRevealRadius);
        visible.insert(range.begin(), range.end());
    }
    // On floor three, a last AP spent on an unrelated node cannot be used
    // to visit a newly revealed shop. Only its own hidden identity is actionable.
    if (graph.source_run().floor == 3 && route.action_points == 0) {
        visible.clear();
        visible.emplace(move.target);
    }
    for (const NodeId id : visible) {
        const Node* node = map.find_node(id);
        if (node == nullptr || node->type == NodeType::Empty || node->progress == NodeProgress::Removed ||
            node->identity_revealed || graph.source_run().revealed_nodes.contains(id) ||
            graph.is_completed(graph.initial_state(), id)) {
            continue;
        }
        // Only an unknown node that can become a merchant is relevant.
        if (is_unrevealed_secret(*node) && route.revealed.emplace(id).second) {
            ++route.useful_reveals;
        }
    }
}

int route_reveal_utility(const RouteLabel& route)
{
    // No reward/loot or combat-reveal bonus in preparation. Only potential
    // cultivation merchants, movement cost and remaining mobility matter.
    return 8 * route.useful_reveals - 2 * route.metric.duration - route.intermediate_interactions -
           route.metric.mobility_cost;
}

bool route_label_better(
    const RouteLabel& lhs,
    const RouteLabel& rhs,
    const std::vector<RouteMilestone>& milestones,
    bool minimize_intermediate_interactions = false)
{
    const auto lhs_end = binding_progress_score(milestones, lhs.progress);
    const auto rhs_end = binding_progress_score(milestones, rhs.progress);
    if (score_greater(lhs_end, rhs_end)) {
        return true;
    }
    if (score_greater(rhs_end, lhs_end)) {
        return false;
    }
    std::vector<bool> ordinary_shop_groups;
    const auto lhs_preferred = preferred_progress_score(milestones, lhs.progress, &ordinary_shop_groups);
    const auto rhs_preferred = preferred_progress_score(milestones, rhs.progress);
    for (std::size_t index = 0; index < std::min(lhs_preferred.size(), rhs_preferred.size()); ++index) {
        if (lhs_preferred[index] == rhs_preferred[index]) {
            continue;
        }
        const bool shop = lhs.local_fast && rhs.local_fast && ordinary_shop_groups[index];
        const std::int64_t lhs_utility = lhs_preferred[index] - route_penalty(lhs.metric) -
                                         (shop ? lhs.metric.mobility_cost : 0) -
                                         (minimize_intermediate_interactions ? lhs.intermediate_interactions : 0);
        const std::int64_t rhs_utility = rhs_preferred[index] - route_penalty(rhs.metric) -
                                         (shop ? rhs.metric.mobility_cost : 0) -
                                         (minimize_intermediate_interactions ? rhs.intermediate_interactions : 0);
        if (lhs_utility != rhs_utility) {
            return lhs_utility > rhs_utility;
        }
        return lhs_preferred[index] > rhs_preferred[index];
    }
    if (lhs.explore_reveal && rhs.explore_reveal) {
        const int lv = route_reveal_utility(lhs);
        const int rv = route_reveal_utility(rhs);
        if (lv != rv) {
            return lv > rv;
        }
        if (lhs.useful_reveals != rhs.useful_reveals) {
            return lhs.useful_reveals > rhs.useful_reveals;
        }
    }
    if (lhs.local_fast && rhs.local_fast && lhs.metric.mobility_cost != rhs.metric.mobility_cost) {
        return lhs.metric.mobility_cost < rhs.metric.mobility_cost;
    }
    if (minimize_intermediate_interactions) {
        const auto lhs_metric = std::tie(
            lhs.metric.battles,
            lhs.intermediate_interactions,
            lhs.metric.persistent_processing_moves,
            lhs.metric.duration);
        const auto rhs_metric = std::tie(
            rhs.metric.battles,
            rhs.intermediate_interactions,
            rhs.metric.persistent_processing_moves,
            rhs.metric.duration);
        if (lhs_metric != rhs_metric) {
            return lhs_metric < rhs_metric;
        }
    }
    else if (
        std::tie(lhs.metric.battles, lhs.metric.persistent_processing_moves, lhs.metric.duration) !=
        std::tie(rhs.metric.battles, rhs.metric.persistent_processing_moves, rhs.metric.duration)) {
        return std::tie(lhs.metric.battles, lhs.metric.persistent_processing_moves, lhs.metric.duration) <
               std::tie(rhs.metric.battles, rhs.metric.persistent_processing_moves, rhs.metric.duration);
    }
    if (lhs.local_fast && rhs.local_fast && lhs.complete && rhs.complete && !lhs.steps.empty() && !rhs.steps.empty()) {
        // Exit preference is also applied to the whole route by the policy below.
        // Do not let an equal-cost final route erase the rare-item exit alternative.
        const bool l = lhs.evacuate_exit;
        const bool r = rhs.evacuate_exit;
        if (l != r) {
            return l;
        }
    }
    return lhs.action_points > rhs.action_points;
}

bool boolean_fact(const FactStore& facts, std::string_view name)
{
    const FactValue* value = facts.find(name);
    return value != nullptr && std::holds_alternative<bool>(*value) && std::get<bool>(*value);
}

struct BudgetStateKey
{
    SafetyStateId state = 0;
    int action_points = 0;

    bool operator==(const BudgetStateKey&) const noexcept = default;
};

struct BudgetStateKeyHash
{
    std::size_t operator()(const BudgetStateKey& key) const noexcept
    {
        const std::size_t first = std::hash<SafetyStateId> {}(key.state);
        const std::size_t second = std::hash<int> {}(key.action_points);
        return first ^ (second + 0x9e3779b97f4a7c15ULL + (first << 6U) + (first >> 2U));
    }
};

class OnDemandSafetyOracle
{
public:
    explicit OnDemandSafetyOracle(
        OnDemandStateGraph& graph,
        std::string instance_name,
        bool enable_resource_dominance = true) :
        m_graph(graph),
        m_solver([&graph, instance_name = std::move(instance_name), enable_resource_dominance]() mutable {
            auto problem = make_on_demand_safety_value_problem(graph, std::move(instance_name));
            if (!enable_resource_dominance) {
                problem.dominance_descriptor = {};
            }
            return problem;
        }())
    {
    }

    bool certifies(SafetyStateId state, int action_points)
    {
        const int required = exact_requirement(state, action_points);
        return required < UnreachableActionPointRequirement && action_points >= required;
    }

    bool action_certifies(const OnDemandSafetyAction& action, int action_points, std::size_t* proof_depth = nullptr)
    {
        const int required = exact_action_requirement(action, action_points);
        if (required >= UnreachableActionPointRequirement || action_points < required) {
            return false;
        }
        std::size_t depth = 0;
        for (const OnDemandSafetyOutcome& outcome : action.outcomes) {
            const int remaining =
                action_points_after(action_points, action.action_point_cost, outcome.action_point_gain);
            const auto successor_proof = proof(outcome.successor, remaining);
            if (!successor_proof.has_value()) {
                return false;
            }
            depth = std::max(depth, successor_proof->depth + 1);
        }
        if (proof_depth != nullptr) {
            *proof_depth = depth;
        }
        return true;
    }

    int requirement(SafetyStateId state, int maximum_action_points)
    {
        return exact_requirement(state, maximum_action_points);
    }

    int action_requirement(const OnDemandSafetyAction& action, int maximum_action_points)
    {
        return exact_action_requirement(action, maximum_action_points);
    }

    // 安全层关闭时没有可证的命题，证明深度与见证动作都不存在。求解器对这两问会按
    // ｢未求解｣ 报错，因此在这里一并短路。
    std::optional<std::size_t> cached_depth(SafetyStateId state, int action_points)
    {
        if (m_graph.exhaustion_terminates()) {
            return std::size_t { 0 };
        }
        std::string error;
        const auto depth = m_solver.bounded_proof_depth(state, action_points, &error);
        if (!error.empty()) {
            m_error = std::move(error);
        }
        return depth;
    }

    std::optional<std::string> lexicographic_first_action(SafetyStateId state, int action_points)
    {
        if (m_graph.exhaustion_terminates()) {
            return std::nullopt;
        }
        std::string error;
        const auto action = m_solver.bounded_witness(state, action_points, &error);
        if (!error.empty()) {
            m_error = std::move(error);
        }
        return action;
    }

    std::optional<std::string> first_action(SafetyStateId state, int action_points)
    {
        return lexicographic_first_action(state, action_points);
    }

    const std::string& error() const noexcept { return m_error; }

private:
    struct Proof
    {
        std::size_t depth = 0;
        std::string action_id;
    };

    // 锁定目标为空且策略允许耗尽收工时，任何走法都能合法收场，安全层没有可证的命题。
    // 直接返回零比让求解器把整个闭包展开一遍再得出同一结论便宜得多。
    int exact_requirement(SafetyStateId state, int maximum_action_points)
    {
        if (m_graph.exhaustion_terminates()) {
            return 0;
        }
        std::string error;
        const int required = m_solver.N_bounded(state, maximum_action_points, &error);
        if (!error.empty()) {
            m_error = std::move(error);
        }
        return required;
    }

    int exact_action_requirement(const OnDemandSafetyAction& action, int maximum_action_points)
    {
        const int first_budget = std::max(action.minimum_action_points_to_start, action.action_point_cost);
        // 下面的扫描在预算不足时一次都不进循环，因而 ｢付不起｣ 与 ｢不可达｣ 共用同一个返回值，
        // 调用方只检查这一个。短路必须保持同一约定，否则付不起的动作会被当成可行。
        //
        // 这条短路同时跳过了对全部结果的遍历，随机落点的动作（目前只有 M07 小八界）因此
        // 不再按最坏落点定价。襁褓动物在最后一层可以接受——落到哪里都算收工，而 M07 本层
        // 不用就作废。换到 ｢走不出去有代价｣ 的层或策略上复用时，这一条必须重新评估。
        if (m_graph.exhaustion_terminates()) {
            return first_budget <= maximum_action_points ? first_budget : UnreachableActionPointRequirement;
        }
        for (int action_points = first_budget; action_points <= maximum_action_points; ++action_points) {
            bool safe = true;
            for (const OnDemandSafetyOutcome& outcome : action.outcomes) {
                const int remaining =
                    action_points_after(action_points, action.action_point_cost, outcome.action_point_gain);
                const int successor = exact_requirement(outcome.successor, remaining);
                if (successor >= UnreachableActionPointRequirement || successor > remaining) {
                    safe = false;
                    break;
                }
            }
            if (safe) {
                return action_points;
            }
        }
        return UnreachableActionPointRequirement;
    }

    std::optional<Proof> proof(SafetyStateId state, int action_points)
    {
        if (m_graph.is_terminal(state) || m_graph.exhaustion_terminates()) {
            return Proof {};
        }
        const BudgetStateKey key { state, action_points };
        if (const auto found = m_proofs.find(key); found != m_proofs.end()) {
            return found->second;
        }
        std::unordered_set<BudgetStateKey, BudgetStateKeyHash> visiting;
        return build_proof(state, action_points, visiting);
    }

    std::optional<Proof> build_proof(
        SafetyStateId state,
        int action_points,
        std::unordered_set<BudgetStateKey, BudgetStateKeyHash>& visiting)
    {
        if (m_graph.is_terminal(state) || m_graph.exhaustion_terminates()) {
            return Proof {};
        }
        const BudgetStateKey key { state, action_points };
        if (const auto found = m_proofs.find(key); found != m_proofs.end()) {
            return found->second;
        }
        if (!visiting.emplace(key).second) {
            return std::nullopt;
        }
        const int state_requirement = exact_requirement(state, action_points);
        const auto* actions = m_graph.actions(state, &m_error);
        if (actions == nullptr) {
            visiting.erase(key);
            return std::nullopt;
        }
        const auto attempt = [&](const OnDemandSafetyAction& action) -> std::optional<Proof> {
            if (exact_action_requirement(action, action_points) != state_requirement) {
                return std::nullopt;
            }
            std::size_t depth = 0;
            for (const OnDemandSafetyOutcome& outcome : action.outcomes) {
                const int remaining =
                    action_points_after(action_points, action.action_point_cost, outcome.action_point_gain);
                const auto successor = build_proof(outcome.successor, remaining, visiting);
                if (!successor.has_value()) {
                    return std::nullopt;
                }
                depth = std::max(depth, successor->depth + 1);
            }
            return Proof { depth, action.candidate.action_id };
        };
        std::optional<Proof> selected;
        for (const OnDemandSafetyAction& action : *actions) {
            const bool direct_terminal =
                std::ranges::all_of(action.outcomes, [&](const OnDemandSafetyOutcome& outcome) {
                    return m_graph.is_terminal(outcome.successor);
                });
            if (direct_terminal && (selected = attempt(action)).has_value()) {
                break;
            }
        }
        if (!selected.has_value()) {
            for (const OnDemandSafetyAction& action : *actions) {
                const bool direct_terminal =
                    std::ranges::all_of(action.outcomes, [&](const OnDemandSafetyOutcome& outcome) {
                        return m_graph.is_terminal(outcome.successor);
                    });
                if (!direct_terminal && (selected = attempt(action)).has_value()) {
                    break;
                }
            }
        }
        visiting.erase(key);
        if (selected.has_value()) {
            m_proofs.insert_or_assign(key, *selected);
        }
        return selected;
    }

    OnDemandStateGraph& m_graph;
    SafetyValueSolver m_solver;
    std::unordered_map<BudgetStateKey, Proof, BudgetStateKeyHash> m_proofs;
    std::string m_error;
};

NodeType route_node_type(const MapSnapshot& map, const OnDemandStateGraph& graph, SafetyStateId source, NodeId node)
{
    const Node* target = map.find_node(node);
    if (target == nullptr) {
        return NodeType::Unknown;
    }
    if (!target->traversal.repeatable && graph.is_completed(source, node)) {
        return NodeType::Empty;
    }
    return target->type;
}

RouteMetric move_metric(
    const MapSnapshot& map,
    const OnDemandStateGraph& graph,
    SafetyStateId source,
    const MoveCandidate& move)
{
    const bool battle = is_combat_node_type(route_node_type(map, graph, source, move.target));
    const MovementSpec* spec = find_movement_spec(move.movement);
    const bool processing = move.movement != MovementKind::Walk;
    const bool persistent = processing && spec != nullptr && !spec->expires_on_floor_end;
    // Inventory-aware opportunity cost. Four short hops are easier to
    // replace than the last long straight hop or an unrestricted flight.
    int mobility_cost = 0;
    if (persistent) {
        int weight = 3;
        switch (spec->range) {
        case MovementRange::WalkEdges:
            weight = 0;
            break;
        case MovementRange::OrthogonalTwo:
            weight = 2;
            break;
        case MovementRange::SurroundingEight:
            weight = 3;
            break;
        case MovementRange::ManhattanTwo:
            weight = 3;
            break;
        case MovementRange::OrthogonalThree:
            weight = 4;
            break;
        case MovementRange::SameRowOrColumn:
            weight = 5;
            break;
        case MovementRange::FullMap:
            weight = 8;
            break;
        }
        if (move.movement == MovementKind::M10 || move.movement == MovementKind::M13 ||
            move.movement == MovementKind::M16) {
            weight = 1; // restricted, purpose-built
        }
        // The last unrestricted flight is disproportionately valuable on
        // transit floors. A small extra reveal is not worth spending it.
        if (move.movement == MovementKind::M11) {
            weight = graph.source_run().floor <= 2 ? 24 : 12;
        }
        const int charges = std::max(
            1,
            static_cast<int>(graph.state(source).movement_charges[static_cast<std::size_t>(move.movement)]));
        mobility_cost = (2 * weight + charges - 1) / charges;
        if (move.movement == MovementKind::M10) {
            mobility_cost = 0; // merchant +4 ingots
        }
    }
    return {
        battle ? 1 : 0,     processing ? 1 : 0,
        persistent ? 1 : 0, processing ? 1 : std::max(1, static_cast<int>(move.path.size())),
        mobility_cost,
    };
}

int maximum_future_entries(
    const MapSnapshot& map,
    const OnDemandStateGraph& graph,
    SafetyStateId state_id,
    int action_points)
{
    const PlannerState& state = graph.state(state_id);
    int remaining_nodes = 0;
    int possible_light_gains = 0;
    for (const auto& [id, node] : map.nodes()) {
        if (node.progress == NodeProgress::Removed || route_node_type(map, graph, state_id, id) == NodeType::Empty) {
            continue;
        }
        ++remaining_nodes;
        if (node.type == NodeType::Light) {
            ++possible_light_gains;
        }
    }
    if (remaining_nodes == 0) {
        return 0;
    }

    const DynamicCostModel& costs = graph.source_run().costs;
    if (costs.walk_cost_per_edge == 0 ||
        std::ranges::any_of(costs.action_cost_overrides, [](const auto& value) { return value.second == 0; })) {
        return remaining_nodes;
    }

    std::int64_t entries = std::max(action_points, 0) + possible_light_gains;
    for (const MovementSpec& movement : movement_specs()) {
        if (movement.kind == MovementKind::Walk) {
            continue;
        }
        const int charges = state.movement_charges[static_cast<std::size_t>(movement.kind)];
        if (charges <= 0) {
            continue;
        }
        const int cost = costs.movement_cost(movement);
        if (cost == 0) {
            entries += charges;
        }
        entries += static_cast<std::int64_t>(charges) * std::max(movement.effect.action_point_gain, 0);
    }
    return static_cast<int>(std::min<std::int64_t>(remaining_nodes, entries));
}

bool route_may_beat(
    const MapSnapshot& map,
    const OnDemandStateGraph& graph,
    const std::vector<RouteMilestone>& milestones,
    const RouteLabel& current,
    const RouteLabel& incumbent,
    bool minimize_intermediate_interactions,
    bool cached_bounds = false)
{
    // With no locked milestone, both binding vectors are empty and the
    // existing local-fast branch returns true regardless of this upper bound.
    if (cached_bounds && current.local_fast && (milestones.empty() || !milestones.front().binding)) {
        return true;
    }
    std::vector<int> upper_progress = current.progress;
    const int entry_limit = maximum_future_entries(map, graph, current.state, current.action_points);
    const int nonterminal_entry_limit = std::max(entry_limit - 1, 0);
    for (std::size_t index = 0; index < milestones.size(); ++index) {
        const Milestone& milestone = *milestones[index].definition;
        int matching_nonterminals = 0;
        bool matching_exact_terminal = false;
        for (const auto& [id, stored] : map.nodes()) {
            if (stored.progress == NodeProgress::Removed ||
                std::ranges::find(current.counted[index], id) != current.counted[index].end()) {
                continue;
            }
            Node node = stored;
            node.type = route_node_type(map, graph, current.state, id);
            if (node.type == NodeType::Empty) {
                node.name.clear();
            }
            if (!milestone_matches_node(milestone, node)) {
                continue;
            }
            if (graph.is_terminal_node(id)) {
                matching_exact_terminal = true;
            }
            else {
                ++matching_nonterminals;
            }
        }
        const int possible_increment = std::min(matching_nonterminals, nonterminal_entry_limit) +
                                       (entry_limit > 0 && matching_exact_terminal ? 1 : 0);
        upper_progress[index] = std::min(milestone.required_count, current.progress[index] + possible_increment);
    }

    const auto upper_end = binding_progress_score(milestones, upper_progress);
    const auto incumbent_end = binding_progress_score(milestones, incumbent.progress);
    if (score_greater(upper_end, incumbent_end)) {
        return true;
    }
    if (score_greater(incumbent_end, upper_end)) {
        return false;
    }

    if (current.local_fast) {
        return true;
    }
    RouteMetric minimum_metric = current.metric;
    if (!graph.is_terminal(current.state)) {
        minimum_metric.duration = add_metric(minimum_metric, RouteMetric { .duration = 1 }).duration;
        bool has_terminal = false;
        bool every_terminal_is_combat = true;
        for (const auto& [id, node] : map.nodes()) {
            if (node.progress == NodeProgress::Removed || !graph.is_terminal_node(id)) {
                continue;
            }
            has_terminal = true;
            every_terminal_is_combat = every_terminal_is_combat && is_combat_node_type(node.type);
        }
        if (has_terminal && every_terminal_is_combat) {
            minimum_metric.battles = add_metric(minimum_metric, RouteMetric { .battles = 1 }).battles;
        }
    }

    const auto lower_preferred = preferred_progress_score(milestones, current.progress);
    std::vector<std::int64_t> bounded_upper_preferred = preferred_progress_score(milestones, upper_progress);
    const auto incumbent_preferred = preferred_progress_score(milestones, incumbent.progress);
    const std::int64_t current_penalty =
        route_penalty(current.metric) + (minimize_intermediate_interactions ? current.intermediate_interactions : 0);
    const std::int64_t minimum_penalty =
        route_penalty(minimum_metric) + (minimize_intermediate_interactions ? current.intermediate_interactions : 0);
    const std::int64_t incumbent_penalty =
        route_penalty(incumbent.metric) +
        (minimize_intermediate_interactions ? incumbent.intermediate_interactions : 0);
    std::vector<std::int64_t> upper_utilities;
    upper_utilities.reserve(bounded_upper_preferred.size());
    std::size_t score_index = 0;
    for (const MilestoneKind kind : { MilestoneKind::Preferred, MilestoneKind::Opportunistic }) {
        std::size_t begin = 0;
        while (begin < milestones.size()) {
            while (begin < milestones.size() &&
                   (milestones[begin].binding || milestones[begin].definition->kind != kind)) {
                ++begin;
            }
            if (begin == milestones.size()) {
                break;
            }
            const int rank = milestones[begin].definition->rank;
            std::size_t end = begin;
            while (end < milestones.size() && !milestones[end].binding && milestones[end].definition->kind == kind &&
                   milestones[end].definition->rank == rank) {
                ++end;
            }

            int best_terminal_reward = 0;
            int best_terminal_net = std::numeric_limits<int>::min();
            bool has_terminal = false;
            std::vector<int> nonterminal_rewards;
            std::vector<int> nonterminal_nets;
            for (const auto& [id, stored] : map.nodes()) {
                if (stored.progress == NodeProgress::Removed) {
                    continue;
                }
                Node node = stored;
                node.type = route_node_type(map, graph, current.state, id);
                if (node.type == NodeType::Empty) {
                    node.name.clear();
                }
                int reward = 0;
                for (std::size_t milestone_index = begin; milestone_index < end; ++milestone_index) {
                    const Milestone& milestone = *milestones[milestone_index].definition;
                    if (current.progress[milestone_index] >= milestone.required_count ||
                        std::ranges::find(current.counted[milestone_index], id) !=
                            current.counted[milestone_index].end() ||
                        !milestone_matches_node(milestone, node)) {
                        continue;
                    }
                    reward += milestone.weight;
                }
                const bool terminal = graph.is_terminal_node(id);
                const int interaction_penalty =
                    minimize_intermediate_interactions ? (terminal ? 0 : intermediate_interaction_cost(node.type)) : 1;
                const int net = reward - interaction_penalty - (is_combat_node_type(node.type) ? 1 : 0);
                if (terminal) {
                    has_terminal = true;
                    best_terminal_reward = std::max(best_terminal_reward, reward);
                    best_terminal_net = std::max(best_terminal_net, net);
                }
                else if (reward > 0) {
                    nonterminal_rewards.emplace_back(reward);
                    nonterminal_nets.emplace_back(net);
                }
            }
            if (!has_terminal || score_index >= bounded_upper_preferred.size()) {
                return true;
            }
            std::ranges::sort(nonterminal_rewards, std::greater {});
            std::ranges::sort(nonterminal_nets, std::greater {});
            const std::size_t optional_slots =
                std::min<std::size_t>(nonterminal_rewards.size(), static_cast<std::size_t>(nonterminal_entry_limit));
            std::int64_t additive_reward_upper = lower_preferred[score_index] + best_terminal_reward;
            for (std::size_t position = 0; position < optional_slots; ++position) {
                additive_reward_upper += nonterminal_rewards[position];
            }
            bounded_upper_preferred[score_index] =
                std::min(bounded_upper_preferred[score_index], additive_reward_upper);

            std::int64_t additive_utility_upper = lower_preferred[score_index] - current_penalty + best_terminal_net;
            const std::size_t net_slots =
                std::min<std::size_t>(nonterminal_nets.size(), static_cast<std::size_t>(nonterminal_entry_limit));
            for (std::size_t position = 0; position < net_slots && nonterminal_nets[position] > 0; ++position) {
                additive_utility_upper += nonterminal_nets[position];
            }
            upper_utilities.emplace_back(
                std::min(additive_utility_upper, bounded_upper_preferred[score_index] - minimum_penalty));
            ++score_index;
            begin = end;
        }
    }
    if (score_index != bounded_upper_preferred.size()) {
        return true;
    }

    for (std::size_t index = 0; index < bounded_upper_preferred.size(); ++index) {
        const std::int64_t lower_reward = lower_preferred[index];
        const std::int64_t upper_reward = bounded_upper_preferred[index];
        const std::int64_t incumbent_reward = incumbent_preferred[index];
        const std::int64_t upper_utility = upper_utilities[index];
        const std::int64_t incumbent_utility = incumbent_reward - incumbent_penalty;
        if (upper_utility > incumbent_utility ||
            (upper_utility == incumbent_utility && upper_reward > incumbent_reward)) {
            return true;
        }
        if (incumbent_reward < lower_reward || incumbent_reward > upper_reward) {
            return false;
        }
    }

    if (minimize_intermediate_interactions) {
        const auto minimum_tie = std::tie(
            minimum_metric.battles,
            current.intermediate_interactions,
            minimum_metric.persistent_processing_moves,
            minimum_metric.duration);
        const auto incumbent_tie = std::tie(
            incumbent.metric.battles,
            incumbent.intermediate_interactions,
            incumbent.metric.persistent_processing_moves,
            incumbent.metric.duration);
        if (minimum_tie != incumbent_tie) {
            return minimum_tie < incumbent_tie;
        }
    }
    else {
        const auto minimum_tie =
            std::tie(minimum_metric.battles, minimum_metric.persistent_processing_moves, minimum_metric.duration);
        const auto incumbent_tie =
            std::tie(incumbent.metric.battles, incumbent.metric.persistent_processing_moves, incumbent.metric.duration);
        if (minimum_tie != incumbent_tie) {
            return minimum_tie < incumbent_tie;
        }
    }
    return true;
}

struct RouteSearchBudget
{
    std::chrono::steady_clock::time_point deadline;
    std::size_t remaining_expansions = 0;
    std::size_t initial_expansions = 0;

    [[nodiscard]] bool exhausted() const noexcept
    {
        return remaining_expansions == 0 || std::chrono::steady_clock::now() >= deadline;
    }

    [[nodiscard]] std::size_t consumed_expansions() const noexcept { return initial_expansions - remaining_expansions; }

    [[nodiscard]] bool time_exhausted() const noexcept { return std::chrono::steady_clock::now() >= deadline; }

    bool consume() noexcept
    {
        if (exhausted()) {
            return false;
        }
        --remaining_expansions;
        return true;
    }
};

RouteLabel best_route_after_outcome(
    const MapSnapshot& map,
    OnDemandStateGraph& graph,
    OnDemandSafetyOracle& oracle,
    const std::vector<RouteMilestone>& milestones,
    const MissionState& mission,
    const MoveCandidate& root_move,
    const OnDemandSafetyAction& root_action,
    const OnDemandSafetyOutcome& root_outcome,
    int initial_action_points,
    int remaining_action_points,
    const RouteSearchOptions& search_options,
    RouteSearchBudget& search_budget,
    bool minimize_intermediate_interactions,
    bool local_fast,
    bool explore_reveal,
    std::string* error)
{
    RouteVisibilityCache visibility(map, graph, search_options.cache_route_visibility && explore_reveal);
    RouteLabel initial;
    initial.local_fast = local_fast;
    initial.explore_reveal = explore_reveal;
    initial.state = root_outcome.successor;
    initial.action_points = remaining_action_points;
    initial.progress.reserve(milestones.size());
    initial.counted.resize(milestones.size());
    for (std::size_t index = 0; index < milestones.size(); ++index) {
        const RouteMilestone& milestone = milestones[index];
        initial.progress.emplace_back(milestone.initial_progress);
        const auto counted = mission.milestone_nodes.find(milestone.definition->id);
        if (counted != mission.milestone_nodes.end()) {
            initial.counted[index].assign(counted->second.begin(), counted->second.end());
            std::ranges::sort(initial.counted[index]);
        }
    }
    initial.metric = move_metric(map, graph, graph.initial_state(), root_move);
    extend_route_reveal(initial, map, graph, graph.initial_state(), root_move, &visibility);
    initial.steps.emplace_back(
        PlannedRouteStep {
            root_move,
            initial_action_points,
            root_action.action_point_cost,
            root_outcome.action_point_gain,
            remaining_action_points,
        });
    NodeId entered_node = root_move.target;
    if (entered_node == InvalidNodeId) {
        entered_node = graph.state(root_outcome.successor).node;
    }
    if (minimize_intermediate_interactions && !graph.is_terminal(root_outcome.successor)) {
        initial.intermediate_interactions =
            intermediate_interaction_cost(route_node_type(map, graph, graph.initial_state(), entered_node));
    }
    if (const Node* target = map.find_node(entered_node); target != nullptr) {
        Node entered = *target;
        entered.type = route_node_type(map, graph, graph.initial_state(), target->id);
        if (entered.type == NodeType::Empty) {
            entered.name.clear();
        }
        initial.immediate_milestone_ids = advance_milestones(
            entered,
            milestones,
            mission,
            initial.progress,
            initial.counted,
            search_options.cache_route_visibility && milestones.empty()
                ? 0
                : unknown_big_nodes_revealed(map, graph, graph.initial_state(), entered.id));
        initial.route.emplace_back(target->id);
    }

    std::unordered_map<SafetyStateId, std::vector<RouteLabel>> labels;
    labels[initial.state].emplace_back(initial);

    struct PendingRoute
    {
        RouteLabel route;
        std::size_t terminal_depth = std::numeric_limits<std::size_t>::max();
    };

    const auto make_pending = [&](RouteLabel route) {
        return PendingRoute {
            route,
            oracle.cached_depth(route.state, route.action_points).value_or(std::numeric_limits<std::size_t>::max()),
        };
    };
    const auto lower_priority = [&](const PendingRoute& lhs, const PendingRoute& rhs) {
        if (route_label_better(lhs.route, rhs.route, milestones, minimize_intermediate_interactions)) {
            return false;
        }
        if (route_label_better(rhs.route, lhs.route, milestones, minimize_intermediate_interactions)) {
            return true;
        }
        return lhs.terminal_depth > rhs.terminal_depth;
    };
    std::priority_queue<PendingRoute, std::vector<PendingRoute>, decltype(lower_priority)> pending(lower_priority);
    pending.emplace(make_pending(initial));
    std::optional<RouteLabel> best;
    const std::size_t route_expansion_budget_per_root = search_options.expansions_per_root;
    std::size_t expanded_routes = 0;

    const auto build_next = [&](const RouteLabel& current,
                                const OnDemandSafetyAction& action,
                                bool verify_safety = true) -> std::optional<RouteLabel> {
        if (action.outcomes.size() != 1) {
            return std::nullopt;
        }
        const int requirement = verify_safety
                                    ? oracle.action_requirement(action, current.action_points)
                                    : std::max(action.minimum_action_points_to_start, action.action_point_cost);
        if (requirement >= UnreachableActionPointRequirement || current.action_points < requirement) {
            return std::nullopt;
        }
        const OnDemandSafetyOutcome& outcome = action.outcomes.front();
        const int remaining =
            action_points_after(current.action_points, action.action_point_cost, outcome.action_point_gain);
        RouteLabel next = current;
        next.state = outcome.successor;
        next.action_points = remaining;
        next.metric = add_metric(next.metric, move_metric(map, graph, current.state, action.candidate));
        extend_route_reveal(next, map, graph, current.state, action.candidate, &visibility);
        if (minimize_intermediate_interactions && !graph.is_terminal(outcome.successor)) {
            next.intermediate_interactions +=
                intermediate_interaction_cost(route_node_type(map, graph, current.state, action.candidate.target));
        }
        MoveCandidate planned_move = action.candidate;
        planned_move.action_point_requirement = requirement;
        next.steps.emplace_back(
            PlannedRouteStep {
                std::move(planned_move),
                current.action_points,
                action.action_point_cost,
                outcome.action_point_gain,
                remaining,
            });
        NodeId target_id = action.candidate.target;
        if (target_id == InvalidNodeId) {
            target_id = graph.state(outcome.successor).node;
        }
        if (const Node* target = map.find_node(target_id); target != nullptr) {
            Node entered = *target;
            entered.type = route_node_type(map, graph, current.state, target->id);
            if (entered.type == NodeType::Empty) {
                entered.name.clear();
            }
            (void)advance_milestones(
                entered,
                milestones,
                mission,
                next.progress,
                next.counted,
                search_options.cache_route_visibility && milestones.empty()
                    ? 0
                    : unknown_big_nodes_revealed(map, graph, current.state, entered.id));
            next.route.emplace_back(target->id);
        }
        return next;
    };

    // 一条路线走到头的两种方式：站在合法收工点上，或者行动力再也付不起任何一步。
    // 后者只在策略允许耗尽收工时成立，此时安全层已经关闭，路线不必再为出口留行动力。
    const auto route_is_complete = [&](const RouteLabel& route) {
        if (graph.is_terminal(route.state)) {
            return true;
        }
        if (!graph.exhaustion_terminates()) {
            return false;
        }
        const auto* actions = graph.actions(route.state, error);
        if (actions == nullptr) {
            return true;
        }
        return std::ranges::none_of(*actions, [&](const OnDemandSafetyAction& action) {
            return route.action_points >= std::max(action.minimum_action_points_to_start, action.action_point_cost);
        });
    };

    const auto flexibility_score = [&](const RouteLabel& route) {
        const PlannerState& state = graph.state(route.state);
        int score = 0;
        for (const MovementSpec& movement : movement_specs()) {
            if (movement.kind == MovementKind::Walk) {
                continue;
            }
            int range_weight = 1;
            switch (movement.range) {
            case MovementRange::WalkEdges:
                range_weight = 1;
                break;
            case MovementRange::SurroundingEight:
                range_weight = 4;
                break;
            case MovementRange::OrthogonalTwo:
            case MovementRange::ManhattanTwo:
                range_weight = 3;
                break;
            case MovementRange::OrthogonalThree:
            case MovementRange::SameRowOrColumn:
                range_weight = 4;
                break;
            case MovementRange::FullMap:
                range_weight = 8;
                break;
            }
            const int charges = state.movement_charges[static_cast<std::size_t>(movement.kind)];
            score += range_weight * charges;
            if (charges > 0) {
                score += 4;
            }
        }
        return score;
    };
    const auto heuristic_better = [&](const RouteLabel& lhs, const RouteLabel& rhs) {
        const auto lhs_end = binding_progress_score(milestones, lhs.progress);
        const auto rhs_end = binding_progress_score(milestones, rhs.progress);
        if (score_greater(lhs_end, rhs_end)) {
            return true;
        }
        if (score_greater(rhs_end, lhs_end)) {
            return false;
        }
        const auto lhs_preferred = preferred_progress_score(milestones, lhs.progress);
        const auto rhs_preferred = preferred_progress_score(milestones, rhs.progress);
        for (std::size_t index = 0; index < std::min(lhs_preferred.size(), rhs_preferred.size()); ++index) {
            const std::int64_t lhs_utility = lhs_preferred[index] - route_penalty(lhs.metric) -
                                             (minimize_intermediate_interactions ? lhs.intermediate_interactions : 0);
            const std::int64_t rhs_utility = rhs_preferred[index] - route_penalty(rhs.metric) -
                                             (minimize_intermediate_interactions ? rhs.intermediate_interactions : 0);
            if (lhs_utility != rhs_utility) {
                return lhs_utility > rhs_utility;
            }
            if (lhs_preferred[index] != rhs_preferred[index]) {
                return lhs_preferred[index] > rhs_preferred[index];
            }
        }
        if (lhs.local_fast && rhs.local_fast) {
            return route_label_better(lhs, rhs, milestones, minimize_intermediate_interactions);
        }
        const int lhs_flexibility = flexibility_score(lhs);
        const int rhs_flexibility = flexibility_score(rhs);
        if (lhs_flexibility != rhs_flexibility) {
            return lhs_flexibility > rhs_flexibility;
        }
        return route_label_better(lhs, rhs, milestones, minimize_intermediate_interactions);
    };
    const auto complete_greedy = [&](RouteLabel greedy) -> std::optional<RouteLabel> {
        struct PreviewedAction
        {
            const OnDemandSafetyAction* action = nullptr;
            RouteLabel preview;
        };
        struct PreviewedPair
        {
            const OnDemandSafetyAction* first = nullptr;
            const OnDemandSafetyAction* second = nullptr;
            RouteLabel preview;
        };
        struct PreviewedSequence
        {
            std::vector<const OnDemandSafetyAction*> actions;
            RouteLabel preview;
        };

        std::unordered_set<BudgetStateKey, BudgetStateKeyHash> greedy_seen;
        while (!route_is_complete(greedy) &&
               greedy_seen.emplace(BudgetStateKey { greedy.state, greedy.action_points }).second) {
            const auto* actions = graph.actions(greedy.state, error);
            if (actions == nullptr) {
                break;
            }
            const auto witness = oracle.first_action(greedy.state, greedy.action_points);
            std::vector<PreviewedAction> previews;
            previews.reserve(actions->size());
            for (const OnDemandSafetyAction& action : *actions) {
                if (auto preview = build_next(greedy, action, false); preview.has_value()) {
                    previews.emplace_back(PreviewedAction { &action, std::move(*preview) });
                }
            }

            std::unordered_map<const OnDemandSafetyAction*, std::optional<RouteLabel>> verified;
            const auto verify_first = [&](const OnDemandSafetyAction* action) -> std::optional<RouteLabel> {
                if (const auto found = verified.find(action); found != verified.end()) {
                    return found->second;
                }
                if (!search_budget.consume()) {
                    return std::nullopt;
                }
                auto next = build_next(greedy, *action);
                verified.emplace(action, next);
                return next;
            };

            std::optional<RouteLabel> selected;
            if (root_move.movement == MovementKind::Walk && search_options.greedy_preview_depth > 2) {
                std::vector<PreviewedSequence> sequences;
                sequences.reserve(previews.size());
                for (const PreviewedAction& first : previews) {
                    PreviewedSequence sequence { { first.action }, first.preview };
                    std::unordered_set<BudgetStateKey, BudgetStateKeyHash> preview_seen;
                    preview_seen.emplace(BudgetStateKey { sequence.preview.state, sequence.preview.action_points });
                    while (static_cast<int>(sequence.actions.size()) < search_options.greedy_preview_depth &&
                           !graph.is_terminal(sequence.preview.state) && !search_budget.time_exhausted()) {
                        const auto* deeper_actions = graph.actions(sequence.preview.state, error);
                        if (deeper_actions == nullptr) {
                            break;
                        }
                        std::optional<PreviewedAction> best_next;
                        for (const OnDemandSafetyAction& deeper_action : *deeper_actions) {
                            auto next = build_next(sequence.preview, deeper_action, false);
                            if (!next.has_value()) {
                                continue;
                            }
                            if (!graph.is_terminal(next->state) && !heuristic_better(*next, sequence.preview)) {
                                continue;
                            }
                            if (!best_next.has_value() || heuristic_better(*next, best_next->preview)) {
                                best_next = PreviewedAction { &deeper_action, std::move(*next) };
                            }
                        }
                        if (!best_next.has_value() || !preview_seen
                                                           .emplace(
                                                               BudgetStateKey {
                                                                   best_next->preview.state,
                                                                   best_next->preview.action_points,
                                                               })
                                                           .second) {
                            break;
                        }
                        sequence.actions.emplace_back(best_next->action);
                        sequence.preview = std::move(best_next->preview);
                    }
                    sequences.emplace_back(std::move(sequence));
                }
                std::ranges::stable_sort(sequences, [&](const PreviewedSequence& lhs, const PreviewedSequence& rhs) {
                    return heuristic_better(lhs.preview, rhs.preview);
                });
                for (const PreviewedSequence& sequence : sequences) {
                    auto first = verify_first(sequence.actions.front());
                    if (!first.has_value()) {
                        if (search_budget.exhausted()) {
                            break;
                        }
                        continue;
                    }
                    RouteLabel verified_route = *first;
                    bool valid = true;
                    for (std::size_t index = 1; index < sequence.actions.size(); ++index) {
                        if (!search_budget.consume()) {
                            valid = false;
                            break;
                        }
                        auto next = build_next(verified_route, *sequence.actions[index]);
                        if (!next.has_value()) {
                            valid = false;
                            break;
                        }
                        verified_route = std::move(*next);
                    }
                    if (valid) {
                        selected = std::move(*first);
                        break;
                    }
                }
            }
            else if (root_move.movement == MovementKind::Walk && search_options.greedy_preview_depth <= 1) {
                std::ranges::stable_sort(previews, [&](const PreviewedAction& lhs, const PreviewedAction& rhs) {
                    return heuristic_better(lhs.preview, rhs.preview);
                });
                for (const PreviewedAction& preview : previews) {
                    if (auto first = verify_first(preview.action); first.has_value()) {
                        selected = std::move(*first);
                        break;
                    }
                    if (search_budget.exhausted()) {
                        break;
                    }
                }
            }
            else if (root_move.movement == MovementKind::Walk) {
                std::vector<PreviewedPair> pairs;
                for (const PreviewedAction& first : previews) {
                    pairs.emplace_back(PreviewedPair { first.action, nullptr, first.preview });
                    const auto* second_actions = graph.actions(first.preview.state, error);
                    if (second_actions == nullptr) {
                        continue;
                    }
                    for (const OnDemandSafetyAction& second_action : *second_actions) {
                        auto second = build_next(first.preview, second_action, false);
                        if (second.has_value() && heuristic_better(*second, first.preview)) {
                            pairs.emplace_back(
                                PreviewedPair {
                                    first.action,
                                    &second_action,
                                    std::move(*second),
                                });
                        }
                    }
                }
                std::ranges::stable_sort(pairs, [&](const PreviewedPair& lhs, const PreviewedPair& rhs) {
                    return heuristic_better(lhs.preview, rhs.preview);
                });
                for (const PreviewedPair& pair : pairs) {
                    auto first = verify_first(pair.first);
                    if (!first.has_value()) {
                        if (search_budget.exhausted()) {
                            break;
                        }
                        continue;
                    }
                    if (pair.second != nullptr) {
                        if (!search_budget.consume()) {
                            break;
                        }
                        if (!build_next(*first, *pair.second).has_value()) {
                            continue;
                        }
                    }
                    selected = std::move(*first);
                    break;
                }
            }
            else {
                std::ranges::stable_sort(previews, [&](const PreviewedAction& lhs, const PreviewedAction& rhs) {
                    return route_label_better(lhs.preview, rhs.preview, milestones, minimize_intermediate_interactions);
                });
                const auto find_first_safe = [&](const auto& predicate) -> std::optional<RouteLabel> {
                    for (const PreviewedAction& preview : previews) {
                        if (!predicate(preview)) {
                            continue;
                        }
                        if (auto next = verify_first(preview.action); next.has_value()) {
                            return next;
                        }
                        if (search_budget.exhausted()) {
                            break;
                        }
                    }
                    return std::nullopt;
                };
                selected = find_first_safe(
                    [&](const PreviewedAction& preview) { return preview.preview.progress != greedy.progress; });
                if (!selected.has_value()) {
                    selected = find_first_safe(
                        [&](const PreviewedAction& preview) { return graph.is_terminal(preview.preview.state); });
                }
                if (!selected.has_value() && witness.has_value()) {
                    selected = find_first_safe([&](const PreviewedAction& preview) {
                        return preview.action->candidate.action_id == *witness;
                    });
                }
                if (!selected.has_value()) {
                    selected = find_first_safe([](const PreviewedAction&) { return true; });
                }
            }

            if (!selected.has_value() && witness.has_value()) {
                const auto witness_action = std::ranges::find_if(*actions, [&](const OnDemandSafetyAction& action) {
                    return action.candidate.action_id == *witness;
                });
                if (witness_action != actions->end()) {
                    selected = build_next(greedy, *witness_action);
                }
            }
            if (!selected.has_value()) {
                break;
            }
            greedy = std::move(*selected);
        }
        return route_is_complete(greedy) ? std::optional<RouteLabel>(std::move(greedy)) : std::nullopt;
    };
    const auto consider = [&](RouteLabel route) {
        route.complete = true;
        if (!best.has_value() || route_label_better(route, *best, milestones, minimize_intermediate_interactions)) {
            best = std::move(route);
        }
    };
    if (auto greedy = complete_greedy(initial); greedy.has_value()) {
        consider(std::move(*greedy));
    }
    if (route_is_complete(initial) || (explore_reveal && graph.source_run().floor == 3 && initial.action_points >= 1)) {
        consider(initial);
    }
    while (!pending.empty() && expanded_routes < route_expansion_budget_per_root && search_budget.consume()) {
        RouteLabel current = pending.top().route;
        pending.pop();
        ++expanded_routes;
        if (route_is_complete(current)) {
            consider(current);
            continue;
        }
        if (explore_reveal && graph.source_run().floor == 3 && current.action_points >= 1) {
            consider(current);
        }
        if (best.has_value() && !route_may_beat(
                                    map,
                                    graph,
                                    milestones,
                                    current,
                                    *best,
                                    minimize_intermediate_interactions,
                                    search_options.cache_route_visibility)) {
            continue;
        }

        const auto* actions = graph.actions(current.state, error);
        if (actions == nullptr) {
            return best.value_or(initial);
        }
        for (const OnDemandSafetyAction& action : *actions) {
            if (action.outcomes.size() != 1) {
                continue;
            }
            const int requirement = oracle.action_requirement(action, current.action_points);
            if (requirement >= UnreachableActionPointRequirement) {
                continue;
            }
            const OnDemandSafetyOutcome& outcome = action.outcomes.front();
            const int remaining =
                action_points_after(current.action_points, action.action_point_cost, outcome.action_point_gain);
            RouteLabel next = current;
            next.state = outcome.successor;
            next.action_points = remaining;
            next.metric = add_metric(next.metric, move_metric(map, graph, current.state, action.candidate));
            extend_route_reveal(next, map, graph, current.state, action.candidate, &visibility);
            if (minimize_intermediate_interactions && !graph.is_terminal(outcome.successor)) {
                next.intermediate_interactions +=
                    intermediate_interaction_cost(route_node_type(map, graph, current.state, action.candidate.target));
            }
            MoveCandidate planned_move = action.candidate;
            planned_move.action_point_requirement = requirement;
            next.steps.emplace_back(
                PlannedRouteStep {
                    std::move(planned_move),
                    current.action_points,
                    action.action_point_cost,
                    outcome.action_point_gain,
                    remaining,
                });
            if (const Node* target = map.find_node(action.candidate.target); target != nullptr) {
                Node entered = *target;
                entered.type = route_node_type(map, graph, current.state, target->id);
                if (entered.type == NodeType::Empty) {
                    entered.name.clear();
                }
                (void)advance_milestones(
                    entered,
                    milestones,
                    mission,
                    next.progress,
                    next.counted,
                    search_options.cache_route_visibility && milestones.empty()
                        ? 0
                        : unknown_big_nodes_revealed(map, graph, current.state, entered.id));
                next.route.emplace_back(target->id);
            }
            auto& existing = labels[next.state];
            const bool dominated = std::ranges::any_of(existing, [&](const RouteLabel& value) {
                return value.progress == next.progress && value.counted == next.counted &&
                       (!local_fast ||
                        (std::ranges::all_of(next.revealed, [&](NodeId id) { return value.revealed.contains(id); }) &&
                         value.metric.mobility_cost <= next.metric.mobility_cost &&
                         value.metric.duration <= next.metric.duration &&
                         value.intermediate_interactions <= next.intermediate_interactions)) &&
                       value.action_points >= next.action_points &&
                       (!minimize_intermediate_interactions ||
                        value.intermediate_interactions <= next.intermediate_interactions) &&
                       route_metric_weakly_better(value.metric, next.metric);
            });
            if (dominated) {
                continue;
            }
            std::erase_if(existing, [&](const RouteLabel& value) {
                return value.progress == next.progress && value.counted == next.counted &&
                       (!local_fast ||
                        (std::ranges::all_of(value.revealed, [&](NodeId id) { return next.revealed.contains(id); }) &&
                         next.metric.mobility_cost <= value.metric.mobility_cost &&
                         next.metric.duration <= value.metric.duration &&
                         next.intermediate_interactions <= value.intermediate_interactions)) &&
                       next.action_points >= value.action_points &&
                       (!minimize_intermediate_interactions ||
                        next.intermediate_interactions <= value.intermediate_interactions) &&
                       route_metric_weakly_better(next.metric, value.metric);
            });
            existing.emplace_back(next);
            pending.emplace(make_pending(std::move(next)));
        }
    }
    return best.value_or(initial);
}

ReachableFeatures planned_route_features(const MapSnapshot& map, const std::vector<NodeId>& route)
{
    ReachableFeatures result;
    for (const NodeId id : route) {
        const Node* node = map.find_node(id);
        if (node == nullptr || node->type == NodeType::Empty || node->progress == NodeProgress::Removed) {
            continue;
        }
        result.node_types.emplace(to_string(node->type));
        if (node->type == NodeType::BattleBoss || node->type == NodeType::Final) {
            result.node_types.emplace("final");
        }
        result.has_badged = result.has_badged || node->badged;
        result.has_badged_incident = result.has_badged_incident || (node->badged && node->type == NodeType::Incident);
    }
    return result;
}

void merge_route_union(ReachableFeatures& destination, const ReachableFeatures& source)
{
    destination.node_types.insert(source.node_types.begin(), source.node_types.end());
    destination.has_badged = destination.has_badged || source.has_badged;
    destination.has_badged_incident = destination.has_badged_incident || source.has_badged_incident;
}

void intersect_route_features(ReachableFeatures& destination, const ReachableFeatures& source)
{
    std::erase_if(destination.node_types, [&](const std::string& type) { return !source.node_types.contains(type); });
    destination.has_badged = destination.has_badged && source.has_badged;
    destination.has_badged_incident = destination.has_badged_incident && source.has_badged_incident;
}

void set_route_feature_facts(FactStore& facts, const ReachableFeatures& possible, const ReachableFeatures& guaranteed)
{
    facts.set("candidate.route_node_types", sorted_types(possible.node_types));
    facts.set("candidate.guaranteed_route_node_types", sorted_types(guaranteed.node_types));
    facts.set("candidate.route_has_badged", possible.has_badged);
    facts.set("candidate.guaranteed_route_has_badged", guaranteed.has_badged);
    facts.set("candidate.route_has_badged_incident", possible.has_badged_incident);
    facts.set("candidate.guaranteed_route_has_badged_incident", guaranteed.has_badged_incident);
}

void set_first_move_facts(FactStore& facts, const RunState& run, const MoveCandidate& move)
{
    facts.set("candidate.movement", std::string(to_string(move.movement)));
    facts.set(
        "candidate.move_edges",
        static_cast<std::int64_t>(move.movement == MovementKind::Walk ? move.path.size() : 0));
    facts.set(
        "candidate.requires_movement_switch",
        !run.active_movement.has_value() || *run.active_movement != move.movement);
}

FactStore on_demand_candidate_facts(
    const MapSnapshot& map,
    OnDemandStateGraph& graph,
    const OnDemandSafetyAction& root_action,
    const RunState& run,
    bool strategy_end,
    bool local_fast)
{
    FactStore facts;
    const MoveCandidate& move = root_action.candidate;
    const Node* target = map.find_node(move.target);
    facts.set("candidate.node_type", std::string(target == nullptr ? "unclassified" : to_string(target->type)));
    facts.set("candidate.node_name", target == nullptr ? std::string() : target->name);
    facts.set("candidate.badged", target != nullptr && target->badged);
    const bool combat = target != nullptr && is_combat_node_type(target->type);
    facts.set("candidate.combat", combat);
    facts.set("candidate.boss", combat && target->type == NodeType::BattleBoss);
    facts.set("candidate.exit", target != nullptr && is_exit_node_type(target->type));
    facts.set("candidate.strategy_end", strategy_end);
    facts.set("candidate.uses_processing_item", move.movement != MovementKind::Walk);
    set_first_move_facts(facts, run, move);
    facts.set(
        "candidate.light_reveal_count",
        static_cast<std::int64_t>(
            target != nullptr && target->type == NodeType::Light
                ? unknown_big_nodes_revealed(map, graph, graph.initial_state(), target->id, local_fast)
                : 0));

    // Predict vision from the post-move landing, not coordinate adjacency.
    // A landing itself is visible, and existing vision traversal follows confirmed
    // roads through transparent nodes only. A light adds its independent range.
    auto revealed = map.reveal_through_transparent_nodes(move.landing);
    revealed.emplace(move.target);
    if (target != nullptr && target->type == NodeType::Light) {
        const auto light_range = map.nodes_within_manhattan(target->id, LightRevealRadius);
        revealed.insert(light_range.begin(), light_range.end());
    }
    std::int64_t reveal_count = 0;
    std::int64_t useful_reveal_count = 0;
    if (target != nullptr && !is_exit_node_type(target->type)) {
        for (const NodeId id : revealed) {
            const Node* node = map.find_node(id);
            if (node == nullptr || node->type == NodeType::Empty || node->progress == NodeProgress::Removed ||
                node->identity_revealed || run.revealed_nodes.contains(id) ||
                graph.is_completed(graph.initial_state(), id)) {
                continue;
            }
            ++reveal_count;
            // Hidden combat nodes cannot reveal a cultivation merchant.
            if (local_fast
                    ? is_unrevealed_secret(*node)
                    : (node->type == NodeType::HideInvisible || node->type == NodeType::Unknown ||
                       (node->identity_state == NodeIdentityState::Unclassified && !is_combat_node_type(node->type)))) {
                ++useful_reveal_count;
            }
        }
    }
    facts.set("candidate.reveal_count", reveal_count);
    facts.set("candidate.useful_reveal_count", useful_reveal_count);

    set_route_feature_facts(facts, ReachableFeatures {}, ReachableFeatures {});
    return facts;
}

// Local preparation profile only: every simulated step must avoid combat,
// and floor three ends by cultivation or exhaustion, never by floor four.
void apply_fast_exploration_options(StateExpansionOptions& options, const BlackFlowPlanRequest& request)
{
    if (request.policy->profile_id != "start_run_animals" ||
        std::ranges::find(request.policy->modules, "local_fast_opening") == request.policy->modules.end()) {
        return;
    }
    options.avoid_combat = request.run->floor <= 3;
    options.avoid_exit = request.run->floor == 3;
    // Offline experiment only; the runtime does not request compression.
    options.compress_equivalent_moves = request.route_search.compress_equivalent_moves && request.run->floor == 3;
}

struct BindingResolution
{
    std::vector<std::string> locked;
    std::vector<std::string> demoted;
    std::string error;
};

// 可行性阶梯。候选按优先级从高到低给出，这里从全体开始，每次证不出 ｢加上这些约束仍有安全解｣
// 就把优先级最低的一个降级，直到证得出为止。
//
// 关键在于约束只在证明通过之后才施加：被拒绝的路线一定有一条已经证明存在的合规路线可以替代，
// 所以强制目标不会像无条件必达那样把整层判成无解。候选为空时一次求解都不做。
//
// 判定放在 Confirmed 层：它只认已确认的地图事实，因而是保守的。偶尔会因为通路只存在于推断边
// 而误判不可行，代价仅是这一轮降级成倾向，等地图确认更多之后重规划会重新锁上。
BindingResolution resolve_binding_milestones(const BlackFlowPlanRequest& request)
{
    BindingResolution resolution;
    resolution.locked = request.binding_milestone_candidates;
    const int current_action_points = request.run->resources.action_points;
    while (resolution.locked.size() > request.undemotable_binding_count) {
        const std::unordered_set<std::string> ids(resolution.locked.begin(), resolution.locked.end());
        std::string error;
        auto goal = SafetyGoalProgram::compile(*request.policy, *request.mission, *request.facts, ids, &error);
        if (!goal.has_value()) {
            resolution.error = "binding feasibility goal compilation failed: " + error;
            return resolution;
        }

        StateExpansionOptions options;
        options.strategy_terminal_nodes = request.strategy_terminal_nodes;
        options.no_AP_is_terminal = request.no_AP_is_terminal;
        apply_fast_exploration_options(options, request);
        options.graph_layer = GraphLayer::Confirmed;
        options.safety_goal = &*goal;
        options.safety_goal_facts = request.facts;
        options.maximum_states = request.maximum_states;
        if (request.forbidden_actions != nullptr) {
            options.forbidden_action_ids = *request.forbidden_actions;
        }

        OnDemandStateGraph graph;
        if (!graph.initialize(*request.map, *request.run, std::move(options), &error)) {
            resolution.error = "binding feasibility graph initialization failed: " + error;
            return resolution;
        }
        OnDemandSafetyOracle oracle(graph, "Binding feasibility", request.route_search.safety_resource_dominance);
        const int requirement = oracle.requirement(graph.initial_state(), current_action_points);
        if (!oracle.error().empty()) {
            resolution.error = "binding feasibility calculation failed: " + oracle.error();
            return resolution;
        }
        // N_bounded 以当前行动力为上界，取到有限值就等于 ｢现在的行动力够｣ 。
        if (requirement < UnreachableActionPointRequirement) {
            return resolution;
        }
        resolution.demoted.emplace_back(std::move(resolution.locked.back()));
        resolution.locked.pop_back();
    }
    return resolution;
}
} // namespace

BlackFlowPlan BlackFlowPlanner::plan(const BlackFlowPlanRequest& request) const
{
    try {
        return plan_impl(request);
    }
    catch (const std::exception& exception) {
        BlackFlowPlan result;
        result.error = std::string("planner exception: ") + exception.what();
        return result;
    }
    catch (...) {
        BlackFlowPlan result;
        result.error = "planner exception: unknown error";
        return result;
    }
}

PreviewSafetyVerification BlackFlowPlanner::verify_previewed_move(
    const BlackFlowPlanRequest& request,
    const MoveCandidate& move,
    int exact_action_point_cost) const
{
    try {
        return verify_previewed_move_impl(request, move, exact_action_point_cost);
    }
    catch (const std::exception& exception) {
        PreviewSafetyVerification result;
        result.error = std::string("planner exception: ") + exception.what();
        return result;
    }
    catch (...) {
        PreviewSafetyVerification result;
        result.error = "planner exception: unknown error";
        return result;
    }
}

PreviewSafetyVerification BlackFlowPlanner::verify_previewed_move_impl(
    const BlackFlowPlanRequest& request,
    const MoveCandidate& move,
    int exact_action_point_cost) const
{
    PreviewSafetyVerification result;
    if (request.map == nullptr || request.run == nullptr || request.policy == nullptr || request.facts == nullptr ||
        request.mission == nullptr) {
        result.error = "preview safety request is incomplete";
        return result;
    }

    StateExpansionOptions preview_options;
    apply_fast_exploration_options(preview_options, request);
    if (const Node* node = request.map->find_node(move.target);
        node != nullptr && ((preview_options.avoid_combat && is_combat_node_type(node->type)) ||
                            (preview_options.avoid_exit && is_exit_node_type(node->type)))) {
        return result;
    }
    auto projected = project_move_outcome(*request.map, *request.run, move, exact_action_point_cost, &result.error);
    if (!projected.has_value()) {
        return result;
    }
    result.action_points_after = projected->run.resources.action_points;

    // 预览验证沿用规划当轮已经定下的锁定集合，不再重跑可行性阶梯：这一步只回答
    // ｢这一步落地之后还走得完｣ ，锁定集合改变属于下一次规划的事。
    const std::unordered_set<std::string> binding_ids(
        request.binding_milestone_candidates.begin(),
        request.binding_milestone_candidates.end());
    std::string goal_error;
    auto safety_goal =
        SafetyGoalProgram::compile(*request.policy, *request.mission, *request.facts, binding_ids, &goal_error);
    if (!safety_goal.has_value()) {
        result.error = "strategy preview safety goal compilation failed: " + goal_error;
        return result;
    }
    SafetyGoalProgressId preview_goal_progress = safety_goal->initial_progress_id();
    if (const Node* entered = request.map->find_node(move.target); entered != nullptr) {
        int newly_revealed_unknown_big_nodes = 0;
        if (entered->type == NodeType::Light) {
            StateExpansionOptions source_options;
            source_options.strategy_terminal_nodes = request.strategy_terminal_nodes;
            source_options.no_AP_is_terminal = request.no_AP_is_terminal;
            apply_fast_exploration_options(source_options, request);
            source_options.graph_layer = GraphLayer::Confirmed;
            source_options.maximum_states = request.maximum_states;
            if (request.forbidden_actions != nullptr) {
                source_options.forbidden_action_ids = *request.forbidden_actions;
            }

            OnDemandStateGraph source_graph;
            if (!source_graph.initialize(*request.map, *request.run, std::move(source_options), &result.error)) {
                result.error = "confirmed source graph initialization failed: " + result.error;
                return result;
            }
            newly_revealed_unknown_big_nodes =
                unknown_big_nodes_revealed(*request.map, source_graph, source_graph.initial_state(), entered->id);
        }

        const auto advanced = safety_goal->advance_node(
            preview_goal_progress,
            *entered,
            newly_revealed_unknown_big_nodes,
            *request.facts,
            &goal_error);
        if (!advanced.has_value()) {
            result.error = "strategy preview safety goal transition failed: " + goal_error;
            return result;
        }
        preview_goal_progress = *advanced;
    }

    StateExpansionOptions options;
    options.strategy_terminal_nodes = request.strategy_terminal_nodes;
    options.no_AP_is_terminal = request.no_AP_is_terminal;
    apply_fast_exploration_options(options, request);
    options.graph_layer = GraphLayer::Confirmed;
    options.safety_goal = &*safety_goal;
    options.safety_goal_facts = request.facts;
    options.initial_goal_progress_id = preview_goal_progress;
    options.maximum_states = request.maximum_states;
    if (request.forbidden_actions != nullptr) {
        options.forbidden_action_ids = *request.forbidden_actions;
    }

    OnDemandStateGraph graph;
    if (!graph.initialize(*request.map, projected->run, std::move(options), &result.error)) {
        result.error = "confirmed successor graph initialization failed: " + result.error;
        return result;
    }
    OnDemandSafetyOracle oracle(graph, "Confirmed preview", request.route_search.safety_resource_dominance);
    result.required_action_points_after =
        oracle.requirement(graph.initial_state(), projected->run.resources.action_points);
    if (!oracle.error().empty()) {
        result.error = "confirmed successor safety calculation failed: " + oracle.error();
        return result;
    }
    result.safe = result.required_action_points_after < UnreachableActionPointRequirement;
    if (result.safe) {
        result.proof_depth = oracle.cached_depth(graph.initial_state(), result.required_action_points_after);
    }
    return result;
}

BlackFlowPlan BlackFlowPlanner::plan_impl(const BlackFlowPlanRequest& request) const
{
    BlackFlowPlan result;
    if (request.map == nullptr || request.run == nullptr || request.policy == nullptr || request.facts == nullptr ||
        request.mission == nullptr) {
        result.error = "BlackFlow planner request is incomplete";
        return result;
    }
    if (request.route_search.time_budget_ms <= 0 || request.route_search.total_expansions == 0 ||
        request.route_search.expansions_per_root == 0 || request.route_search.greedy_preview_depth <= 0) {
        result.error = "route search options must be positive";
        return result;
    }
    result.map_revision = request.map->revision;
    result.cost_revision = request.run->costs.revision;
    const bool minimize_intermediate_interactions =
        std::ranges::find(request.policy->route_preferences, RoutePreference::MinimizeIntermediateInteractions) !=
        request.policy->route_preferences.end();
    std::string error;

    auto binding = resolve_binding_milestones(request);
    if (!binding.error.empty()) {
        result.error = std::move(binding.error);
        return result;
    }
    result.binding_milestone_ids.insert(binding.locked.begin(), binding.locked.end());
    result.demoted_milestone_ids = binding.demoted;

    // 已锁定目标的匹配节点。策略规则靠 candidate.strategy_end 区分 ｢这个商店是本轮的硬目标｣
    // 和 ｢只是顺路的商店｣ ，例如没资源时不进秘境行商的那条禁止规则就要放行硬目标。
    std::unordered_set<NodeId> binding_goal_nodes;
    for (const std::string& id : binding.locked) {
        const auto definition = std::ranges::find(request.policy->milestones, id, &Milestone::id);
        if (definition == request.policy->milestones.end()) {
            continue;
        }
        for (const auto& [node_id, node] : request.map->nodes()) {
            if (node.progress != NodeProgress::Removed && milestone_matches_node(*definition, node)) {
                binding_goal_nodes.emplace(node_id);
            }
        }
    }

    auto safety_goal = SafetyGoalProgram::compile(
        *request.policy,
        *request.mission,
        *request.facts,
        result.binding_milestone_ids,
        &error);
    if (!safety_goal.has_value()) {
        result.error = "strategy safety goal compilation failed: " + error;
        return result;
    }
    SafetyGoalProgram relaxed_safety_goal = *safety_goal;

    StateExpansionOptions confirmed_options;
    confirmed_options.strategy_terminal_nodes = request.strategy_terminal_nodes;
    confirmed_options.no_AP_is_terminal = request.no_AP_is_terminal;
    apply_fast_exploration_options(confirmed_options, request);
    confirmed_options.graph_layer = GraphLayer::Confirmed;
    confirmed_options.safety_goal = &*safety_goal;
    confirmed_options.safety_goal_facts = request.facts;
    confirmed_options.maximum_states = request.maximum_states;
    if (request.forbidden_actions != nullptr) {
        confirmed_options.forbidden_action_ids = *request.forbidden_actions;
    }

    OnDemandStateGraph confirmed_graph;
    if (!confirmed_graph.initialize(*request.map, *request.run, confirmed_options, &error)) {
        result.error = "confirmed on-demand graph initialization failed: " + error;
        return result;
    }
    StateExpansionOptions relaxed_options = confirmed_options;
    relaxed_options.graph_layer = GraphLayer::Relaxed;
    relaxed_options.safety_goal = &relaxed_safety_goal;
    OnDemandStateGraph relaxed_graph;
    if (!relaxed_graph.initialize(*request.map, *request.run, relaxed_options, &error)) {
        result.error = "relaxed on-demand graph initialization failed: " + error;
        return result;
    }

    const int current_action_points = request.run->resources.action_points;
    OnDemandSafetyOracle confirmed_oracle(confirmed_graph, "Confirmed", request.route_search.safety_resource_dominance);
    OnDemandSafetyOracle relaxed_oracle(relaxed_graph, "Relaxed", request.route_search.safety_resource_dominance);
    result.safety.required_action_points =
        confirmed_oracle.requirement(confirmed_graph.initial_state(), current_action_points);
    result.relaxed_safety.required_action_points =
        relaxed_oracle.requirement(relaxed_graph.initial_state(), current_action_points);
    if (!confirmed_oracle.error().empty() || !relaxed_oracle.error().empty()) {
        result.error = "root safety calculation failed: " +
                       (!confirmed_oracle.error().empty() ? confirmed_oracle.error() : relaxed_oracle.error());
        return result;
    }
    if (result.safety.required_action_points < UnreachableActionPointRequirement) {
        result.safety.proof_depth =
            confirmed_oracle.cached_depth(confirmed_graph.initial_state(), result.safety.required_action_points);
        result.safety.first_action = confirmed_oracle.lexicographic_first_action(
            confirmed_graph.initial_state(),
            result.safety.required_action_points);
    }

    const auto* confirmed_root_action_list = confirmed_graph.actions(confirmed_graph.initial_state(), &error);
    if (confirmed_root_action_list == nullptr) {
        result.error = "confirmed root action generation failed: " + error;
        return result;
    }

    if (result.relaxed_safety.required_action_points < UnreachableActionPointRequirement) {
        result.relaxed_safety.proof_depth =
            relaxed_oracle.cached_depth(relaxed_graph.initial_state(), result.relaxed_safety.required_action_points);
        result.relaxed_safety.first_action = relaxed_oracle.lexicographic_first_action(
            relaxed_graph.initial_state(),
            result.relaxed_safety.required_action_points);
    }

    const auto* relaxed_root_action_list = relaxed_graph.actions(relaxed_graph.initial_state(), &error);
    if (relaxed_root_action_list == nullptr) {
        result.error = "relaxed root action generation failed: " + error;
        return result;
    }
    result.confirmed_state_count = confirmed_graph.state_count();
    result.relaxed_state_count = relaxed_graph.state_count();
    std::unordered_map<std::string, const OnDemandSafetyAction*> confirmed_root_actions;
    for (const OnDemandSafetyAction& action : *confirmed_root_action_list) {
        confirmed_root_actions.insert_or_assign(action.candidate.action_id, &action);
    }

    std::unordered_map<std::string, int> confirmed_root_requirements;
    std::unordered_map<std::string, int> relaxed_root_requirements;
    confirmed_root_requirements.reserve(confirmed_root_action_list->size());
    relaxed_root_requirements.reserve(relaxed_root_action_list->size());
    for (const OnDemandSafetyAction& action : *relaxed_root_action_list) {
        relaxed_root_requirements.emplace(
            action.candidate.action_id,
            relaxed_oracle.action_requirement(action, current_action_points));
    }
    for (const OnDemandSafetyAction& action : *confirmed_root_action_list) {
        if (!action.candidate.controllable) {
            confirmed_root_requirements.emplace(
                action.candidate.action_id,
                confirmed_oracle.action_requirement(action, current_action_points));
        }
    }
    if (!confirmed_oracle.error().empty() || !relaxed_oracle.error().empty()) {
        result.error = "batched root safety calculation failed: " +
                       (!confirmed_oracle.error().empty() ? confirmed_oracle.error() : relaxed_oracle.error());
        return result;
    }

    const bool local_fast =
        request.policy->profile_id == "start_run_animals" &&
        std::ranges::find(request.policy->modules, "local_fast_opening") != request.policy->modules.end();
    const bool explore_reveal = local_fast && request.run->floor <= 3 &&
                                !boolean_fact(*request.facts, "cultivation_completed") &&
                                !boolean_fact(*request.facts, "cultivation_target_obtained") &&
                                !boolean_fact(*request.facts, "scrap_shop_available") &&
                                (request.run->floor > 1 || !boolean_fact(*request.facts, "shop_seed_checked"));
    const auto milestones = route_milestones(
        *request.policy,
        *request.mission,
        request.run->floor,
        *request.facts,
        result.binding_milestone_ids);
    auto route_options = request.route_search;
    if (explore_reveal) {
        route_options.time_budget_ms = std::max(route_options.time_budget_ms, 2500);
        route_options.total_expansions = std::max<std::size_t>(route_options.total_expansions, 16'384);
        route_options.expansions_per_root = std::max<std::size_t>(route_options.expansions_per_root, 192);
    }
    RouteSearchBudget route_search_budget {
        std::chrono::steady_clock::now() + std::chrono::milliseconds(route_options.time_budget_ms),
        route_options.total_expansions,
        route_options.total_expansions,
    };
    std::vector<PolicyCandidate> policy_candidates;
    std::vector<const OnDemandSafetyAction*> ordered_root_actions;
    ordered_root_actions.reserve(relaxed_root_action_list->size());
    for (const OnDemandSafetyAction& action : *relaxed_root_action_list) {
        ordered_root_actions.emplace_back(&action);
    }
    // Score every first landing before spending the search budget. Candidate
    // ordering is not a forced choice; the complete safe route still decides.
    std::unordered_map<std::string, int> root_scores;
    if (explore_reveal) {
        for (const auto* root : ordered_root_actions) {
            const auto facts = on_demand_candidate_facts(
                *request.map,
                relaxed_graph,
                *root,
                *request.run,
                binding_goal_nodes.contains(root->candidate.target),
                local_fast);
            const auto* value = facts.find("candidate.useful_reveal_count");
            const auto* count = value == nullptr ? nullptr : std::get_if<std::int64_t>(value);
            const auto metric =
                move_metric(*request.map, relaxed_graph, relaxed_graph.initial_state(), root->candidate);
            root_scores.emplace(
                root->candidate.action_id,
                8 * (count == nullptr ? 0 : static_cast<int>(*count)) - 2 * metric.duration - metric.mobility_cost);
        }
    }
    std::ranges::stable_sort(ordered_root_actions, [&](const auto* lhs, const auto* rhs) {
        if (explore_reveal) {
            const int l = root_scores.at(lhs->candidate.action_id);
            const int r = root_scores.at(rhs->candidate.action_id);
            if (l != r) {
                return l > r;
            }
        }
        const int lhs_processing = lhs->candidate.movement == MovementKind::Walk ? 0 : 1;
        const int rhs_processing = rhs->candidate.movement == MovementKind::Walk ? 0 : 1;
        return lhs_processing < rhs_processing;
    });
    // The serial path retains the original dynamic budgets. The optional worker
    // path is isolated to third-floor fast exploration with no exit safety obligation.
    const auto evaluate_root = [&](const OnDemandSafetyAction* action_pointer,
                                   OnDemandStateGraph& relaxed_graph,
                                   OnDemandSafetyOracle& relaxed_oracle,
                                   RouteSearchBudget& budget,
                                   std::string& error,
                                   std::string& failure) -> std::optional<PolicyCandidate> {
        const OnDemandSafetyAction& action = *action_pointer;
        PolicyCandidate candidate;
        candidate.move = action.candidate;
        const int relaxed_requirement = relaxed_root_requirements.at(action.candidate.action_id);
        candidate.move.action_point_requirement = relaxed_requirement;
        const bool relaxed_safe = relaxed_requirement < UnreachableActionPointRequirement;
        bool confirmed_safe = false;
        const OnDemandSafetyAction* confirmed_action = nullptr;
        if (const auto confirmed = confirmed_root_actions.find(candidate.move.action_id);
            confirmed != confirmed_root_actions.end()) {
            confirmed_action = confirmed->second;
            if (local_fast && request.run->floor <= 2 && relaxed_safe &&
                !confirmed_root_requirements.contains(candidate.move.action_id)) {
                confirmed_root_requirements.emplace(
                    candidate.move.action_id,
                    confirmed_oracle.action_requirement(*confirmed_action, current_action_points));
                if (!confirmed_oracle.error().empty()) {
                    failure = confirmed_oracle.error();
                    return std::nullopt;
                }
            }
            const auto requirement = confirmed_root_requirements.find(candidate.move.action_id);
            if (requirement != confirmed_root_requirements.end() &&
                requirement->second < UnreachableActionPointRequirement) {
                candidate.move = confirmed->second->candidate;
                candidate.move.action_point_requirement = requirement->second;
                confirmed_safe = true;
            }
        }
        candidate.safe = confirmed_safe || (relaxed_safe && candidate.move.controllable);
        const bool probing_target = request.probe_target.has_value() && candidate.move.target == *request.probe_target;
        candidate.move.requires_preview_verification = candidate.safe && (!confirmed_safe || probing_target);
        candidate.facts = on_demand_candidate_facts(
            *request.map,
            relaxed_graph,
            action,
            *request.run,
            binding_goal_nodes.contains(action.candidate.target),
            local_fast);
        if (!error.empty() || !relaxed_oracle.error().empty()) {
            failure = "candidate reachability calculation failed: " + (!error.empty() ? error : relaxed_oracle.error());
            return std::nullopt;
        }
        candidate.facts.set("candidate.preview_required", candidate.move.requires_preview_verification);
        const Node* target = request.map->find_node(candidate.move.target);
        candidate.battle_count = target != nullptr && is_combat_node_type(target->type) ? 1 : 0;
        candidate.estimated_duration = candidate.move.movement == MovementKind::Walk
                                           ? std::max(1, static_cast<int>(candidate.move.path.size()))
                                           : 1;
        candidate.risk_score = target == nullptr || !target->identity_revealed
                                   ? 5
                                   : (target->type == NodeType::BattleElite || target->type == NodeType::BattleBoss
                                          ? 10
                                          : candidate.battle_count * 4);

        if (!candidate.safe) {
            return candidate;
        }

        bool first_outcome = true;
        int worst_utility = std::numeric_limits<int>::max();
        int min_reveal = std::numeric_limits<int>::max();
        int min_useful = std::numeric_limits<int>::max();
        int max_mobility_cost = 0;
        bool complete_route = true;
        const bool use_confirmed = local_fast && request.run->floor <= 2 && confirmed_safe;
        auto& route_graph = use_confirmed ? confirmed_graph : relaxed_graph;
        auto& route_oracle = use_confirmed ? confirmed_oracle : relaxed_oracle;
        const auto& route_action = use_confirmed ? *confirmed_action : action;
        ReachableFeatures possible_route_features;
        std::optional<ReachableFeatures> guaranteed_route_features;
        std::vector<int> guaranteed_progress;
        RouteMetric worst_metric;
        int worst_intermediate_interactions = 0;
        for (const OnDemandSafetyOutcome& outcome : route_action.outcomes) {
            const int remaining =
                action_points_after(current_action_points, route_action.action_point_cost, outcome.action_point_gain);
            RouteLabel route = best_route_after_outcome(
                *request.map,
                route_graph,
                route_oracle,
                milestones,
                *request.mission,
                candidate.move,
                route_action,
                outcome,
                current_action_points,
                remaining,
                route_options,
                budget,
                minimize_intermediate_interactions,
                local_fast,
                explore_reveal,
                &error);
            complete_route = complete_route && route.complete;
            worst_utility = std::min(worst_utility, route_reveal_utility(route));
            min_reveal = std::min(min_reveal, static_cast<int>(route.revealed.size()));
            min_useful = std::min(min_useful, route.useful_reveals);
            max_mobility_cost = std::max(max_mobility_cost, route.metric.mobility_cost);
            if (!error.empty() || !route_oracle.error().empty()) {
                failure = "candidate route calculation failed: " + (!error.empty() ? error : route_oracle.error());
                return std::nullopt;
            }
            worst_intermediate_interactions =
                std::max(worst_intermediate_interactions, route.intermediate_interactions);
            const ReachableFeatures outcome_features = planned_route_features(*request.map, route.route);
            merge_route_union(possible_route_features, outcome_features);
            if (!guaranteed_route_features.has_value()) {
                guaranteed_route_features = outcome_features;
            }
            else {
                intersect_route_features(*guaranteed_route_features, outcome_features);
            }
            if (first_outcome) {
                guaranteed_progress = route.progress;
                candidate.immediate_milestone_ids = route.immediate_milestone_ids;
                candidate.planned_route = route.route;
                candidate.planned_route_steps = route.steps;
                worst_metric = route.metric;
                first_outcome = false;
            }
            else {
                for (std::size_t index = 0; index < guaranteed_progress.size(); ++index) {
                    guaranteed_progress[index] = std::min(guaranteed_progress[index], route.progress[index]);
                }
                std::erase_if(candidate.immediate_milestone_ids, [&](const std::string& id) {
                    return std::ranges::find(route.immediate_milestone_ids, id) == route.immediate_milestone_ids.end();
                });
                worst_metric.battles = std::max(worst_metric.battles, route.metric.battles);
                worst_metric.processing_moves = std::max(worst_metric.processing_moves, route.metric.processing_moves);
                worst_metric.persistent_processing_moves =
                    std::max(worst_metric.persistent_processing_moves, route.metric.persistent_processing_moves);
                worst_metric.duration = std::max(worst_metric.duration, route.metric.duration);
                candidate.planned_route.clear();
                candidate.planned_route_steps.clear();
            }
        }
        set_route_feature_facts(
            candidate.facts,
            possible_route_features,
            guaranteed_route_features.value_or(ReachableFeatures {}));
        for (std::size_t index = 0; index < milestones.size(); ++index) {
            candidate.milestone_progress.emplace(milestones[index].definition->id, guaranteed_progress[index]);
        }
        candidate.battle_count = worst_metric.battles;
        candidate.intermediate_interaction_count = worst_intermediate_interactions;
        candidate.processing_move_count = worst_metric.processing_moves;
        candidate.persistent_processing_move_count = worst_metric.persistent_processing_moves;
        candidate.estimated_duration = worst_metric.duration;
        candidate.development_score = 0;
        if (local_fast) {
            candidate.facts.set("candidate.route_mobility_cost", static_cast<std::int64_t>(max_mobility_cost));
            candidate.facts.set("candidate.route_complete", complete_route);
            candidate.facts.set("candidate.route_confirmed", confirmed_safe);
            if (explore_reveal && !first_outcome) {
                candidate.facts.set("candidate.route_reveal_count", static_cast<std::int64_t>(min_reveal));
                candidate.facts.set("candidate.route_useful_reveal_count", static_cast<std::int64_t>(min_useful));
                candidate.facts.set("candidate.route_reveal_utility", static_cast<std::int64_t>(worst_utility));
            }
        }
        return candidate;
    };
    bool parallel_done = false;
    const auto workers =
        std::min<std::size_t>({ request.route_search.parallel_workers, ordered_root_actions.size(), 8 });
    if (workers > 1 && ordered_root_actions.size() >= 8 && explore_reveal && request.run->floor == 3 &&
        relaxed_graph.exhaustion_terminates()) {
        struct WorkerResult
        {
            std::vector<std::pair<std::size_t, PolicyCandidate>> candidates;
            std::size_t expansions = 0;
            bool valid = true;
        };

        const auto worker_deadline = route_search_budget.deadline;
        const auto root_count = ordered_root_actions.size();
        const auto share = route_search_budget.remaining_expansions / root_count;
        const auto extra = route_search_budget.remaining_expansions % root_count;
        std::vector<std::future<WorkerResult>> jobs;
        jobs.reserve(workers);
        for (std::size_t worker = 0; worker < workers; ++worker) {
            jobs.emplace_back(std::async(std::launch::async, [&, worker] {
                WorkerResult out;
                std::string local_error, failure;
                // Each worker has its own graph, including lazy states and all
                // mutable caches. Only immutable request inputs are shared.
                auto goal = relaxed_safety_goal;
                auto options = relaxed_options;
                options.safety_goal = &goal;
                OnDemandStateGraph graph;
                if (!graph.initialize(*request.map, *request.run, options, &local_error)) {
                    out.valid = false;
                    return out;
                }
                OnDemandSafetyOracle oracle(graph, "Parallel relaxed", request.route_search.safety_resource_dominance);
                const auto* roots = graph.actions(graph.initial_state(), &local_error);
                if (roots == nullptr) {
                    out.valid = false;
                    return out;
                }
                for (std::size_t index = worker; index < root_count; index += workers) {
                    const auto& id = ordered_root_actions[index]->candidate.action_id;
                    const auto it = std::ranges::find_if(*roots, [&](const OnDemandSafetyAction& a) {
                        return a.candidate.action_id == id;
                    });
                    if (it == roots->end() || share == 0) {
                        out.valid = false;
                        return out;
                    }
                    const auto allocation = share + (index < extra ? 1 : 0);
                    RouteSearchBudget budget { worker_deadline, allocation, allocation };
                    auto candidate = evaluate_root(&*it, graph, oracle, budget, local_error, failure);
                    out.expansions += budget.consumed_expansions();
                    // The original serial search also returns its bounded best candidate.
                    // An exhausted quota alone is not a solver error. Reuse the
                    // bounded candidate only in the explicit compression experiment.
                    if (!candidate || (!request.route_search.compress_equivalent_moves && budget.exhausted()) ||
                        !local_error.empty() || !failure.empty()) {
                        out.valid = false;
                        return out;
                    }
                    out.candidates.emplace_back(index, std::move(*candidate));
                }
                return out;
            }));
        }
        std::vector<std::pair<std::size_t, PolicyCandidate>> merged;
        std::size_t consumed = 0;
        bool valid = true;
        for (auto& job : jobs) {
            auto out = job.get();
            valid = valid && out.valid;
            consumed += out.expansions;
            for (auto& entry : out.candidates) {
                merged.emplace_back(std::move(entry));
            }
        }
        if (valid && merged.size() == root_count && consumed <= route_search_budget.remaining_expansions) {
            std::ranges::sort(merged, {}, &std::pair<std::size_t, PolicyCandidate>::first);
            for (auto& entry : merged) {
                policy_candidates.emplace_back(std::move(entry.second));
            }
            route_search_budget.remaining_expansions -= consumed;
            parallel_done = true;
            result.parallel_workers_used = workers;
        }
        else {
            // Never choose from partial worker results. Re-run the exact serial
            // algorithm with its original full time and expansion budget.
            route_search_budget.deadline =
                std::chrono::steady_clock::now() + std::chrono::milliseconds(route_options.time_budget_ms);
            result.parallel_fallback = true;
        }
    }
    if (!parallel_done) {
        std::size_t remaining_roots = ordered_root_actions.size();
        for (const OnDemandSafetyAction* action_pointer : ordered_root_actions) {
            const auto roots_this_round = std::max<std::size_t>(1, remaining_roots--);
            auto root_budget = route_search_budget;
            if (explore_reveal) {
                const auto now = std::chrono::steady_clock::now();
                root_budget.deadline =
                    now + std::max(route_search_budget.deadline - now, std::chrono::steady_clock::duration::zero()) /
                              static_cast<int>(roots_this_round);
                root_budget.remaining_expansions = route_search_budget.remaining_expansions / roots_this_round;
                root_budget.initial_expansions = root_budget.remaining_expansions;
            }
            auto candidate = evaluate_root(
                action_pointer,
                relaxed_graph,
                relaxed_oracle,
                explore_reveal ? root_budget : route_search_budget,
                error,
                result.error);
            if (!candidate) {
                return result;
            }
            if (explore_reveal) {
                route_search_budget.remaining_expansions -= root_budget.consumed_expansions();
            }
            policy_candidates.emplace_back(std::move(*candidate));
        }
    }

    const bool has_safe_noncombat_alternative =
        std::ranges::any_of(policy_candidates, [](const PolicyCandidate& candidate) {
            return candidate.safe && !boolean_fact(candidate.facts, "candidate.combat");
        });
    for (auto& candidate : policy_candidates) {
        candidate.facts.set(
            "candidate.combat_is_optional",
            candidate.safe && boolean_fact(candidate.facts, "candidate.combat") && has_safe_noncombat_alternative);
    }

    bool has_safe_direct_exit = false;
    bool has_safe_non_exit = false;
    for (const auto& candidate : policy_candidates) {
        if (!candidate.safe) {
            continue;
        }
        if (boolean_fact(candidate.facts, "candidate.exit")) {
            has_safe_direct_exit = true;
        }
        else {
            has_safe_non_exit = true;
        }
    }
    FactStore policy_facts = *request.facts;
    policy_facts.set(
        "safety_margin_low",
        boolean_fact(*request.facts, "safety_margin_low") || (has_safe_direct_exit && !has_safe_non_exit));
    policy_facts.set(
        "floor_development_exhausted",
        boolean_fact(*request.facts, "floor_development_exhausted") || !has_safe_non_exit);

    ResourceRegistry resources;
    PolicyExecutor executor;
    if (request.probe_target.has_value()) {
        std::vector<PolicyCandidate> probe_candidates;
        std::ranges::copy_if(
            policy_candidates,
            std::back_inserter(probe_candidates),
            [&](const PolicyCandidate& candidate) {
                return candidate.safe && candidate.move.target == *request.probe_target;
            });
        if (!probe_candidates.empty()) {
            result.decision = executor.choose(
                *request.policy,
                policy_facts,
                *request.mission,
                *request.run,
                resources,
                result.binding_milestone_ids,
                probe_candidates);
        }
    }
    if (!result.decision.selected.has_value()) {
        result.decision = executor.choose(
            *request.policy,
            policy_facts,
            *request.mission,
            *request.run,
            resources,
            result.binding_milestone_ids,
            policy_candidates);
    }
    if (!result.decision.selected.has_value()) {
        result.error = result.decision.reason;
    }
    else if (result.decision.selected->controllable) {
        const auto confirmed = confirmed_root_actions.find(result.decision.selected->action_id);
        if (confirmed != confirmed_root_actions.end()) {
            const int confirmed_requirement =
                confirmed_oracle.action_requirement(*confirmed->second, current_action_points);
            if (!confirmed_oracle.error().empty()) {
                result.error = "selected confirmed safety calculation failed: " + confirmed_oracle.error();
                return result;
            }
            if (confirmed_requirement < UnreachableActionPointRequirement) {
                MoveCandidate selected = confirmed->second->candidate;
                selected.action_point_requirement = confirmed_requirement;
                selected.requires_preview_verification =
                    request.probe_target.has_value() && selected.target == *request.probe_target;
                result.decision.selected = selected;
                if (!result.decision.planned_route_steps.empty() &&
                    result.decision.planned_route_steps.front().move.action_id == selected.action_id) {
                    result.decision.planned_route_steps.front().move = selected;
                }
            }
        }
    }
    result.confirmed_state_count = confirmed_graph.state_count();
    result.relaxed_state_count = relaxed_graph.state_count();
    result.route_search_expansions = route_search_budget.consumed_expansions();
    result.route_search_time_exhausted = route_search_budget.time_exhausted();
    result.route_search_expansions_exhausted = route_search_budget.remaining_expansions == 0;
    return result;
}
} // namespace asst::blackflow
