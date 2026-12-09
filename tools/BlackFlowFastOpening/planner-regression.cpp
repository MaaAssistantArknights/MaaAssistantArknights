#include "Task/Roguelike/BlackFlow/BlackFlowPlanner.h"
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <iostream>
using namespace asst::blackflow;
static std::size_t test_workers=1;
struct Scenario {
 MapSnapshot map; RunState run; ResolvedPolicy policy; FactStore facts; MissionState mission; std::unordered_set<NodeId> goals;
 Scenario(int floor,int ap) {
  run.floor=floor;run.resources.action_points=ap;
  policy.profile_id="start_run_animals";policy.modules={"local_fast_opening"};
  facts.set("cultivation_completed",false);facts.set("cultivation_target_obtained",false);
  facts.set("scrap_shop_available",false);facts.set("shop_seed_checked",true);
 }
 NodeId node(int row,int col,NodeType type,bool revealed=true){
  Node n;n.id=*make_stable_node_id(run.floor,{row,col});n.floor=run.floor;n.position={row,col};n.type=type;n.identity_revealed=revealed;n.identity_state=revealed?NodeIdentityState::Classified:NodeIdentityState::Hidden;n.traversal=default_traversal_for(type);
  assert(map.upsert_node(n));return n.id;
 }
 void edge(NodeId a,NodeId b,bool forced=false){
  Edge e;e.first=a;e.second=b;e.knowledge=EdgeKnowledge::Confirmed;e.evidence.forced_by_connectivity_constraint=forced;assert(map.upsert_edge(e));
 }
 void start(NodeId n){run.current_node=n;run.visited_nodes.insert(n);run.revealed_nodes.insert(n);}
 BlackFlowPlan plan(){
  BlackFlowPlanRequest r;r.map=&map;r.run=&run;r.policy=&policy;r.facts=&facts;r.mission=&mission;r.no_AP_is_terminal=run.floor==3; r.strategy_terminal_nodes=goals; r.route_search.parallel_workers=test_workers; r.route_search.compress_equivalent_moves=true; r.route_search.cache_route_visibility=true;
  auto p=BlackFlowPlanner{}.plan(r);
  std::cout<<"floor="<<run.floor<<" safety="<<p.safety.required_action_points<<" err="<<p.error<<" coverage="<<p.decision.route_reveal_count<<" useful="<<p.decision.route_useful_reveal_count<<" mobility="<<p.decision.route_mobility_cost<<" utility="<<p.decision.route_reveal_utility<<" steps="<<p.decision.planned_route_steps.size()<<'\n';
  for(auto& s:p.decision.planned_route_steps)std::cout<<s.move.action_id<<" AP "<<s.action_points_before<<"->"<<s.action_points_after<<'\n';
  if(p.decision.selected)std::cout<<"selected="<<p.decision.selected->action_id<<'\n';
  return p;
 }
};
int main(int argc,char** argv){ std::cout << std::unitbuf; if(argc>1)test_workers=std::strtoul(argv[1],nullptr,10);
 // Actual geometric range, not square distance.
 {
 Scenario s(2,6);auto a=s.node(0,0,NodeType::Empty);auto b=s.node(1,1,NodeType::HideInvisible,false);
 auto c=s.node(2,1,NodeType::HideInvisible,false);auto d=s.node(0,3,NodeType::HideInvisible,false);
 assert(is_in_geometric_range(s.map,a,b,*find_movement_spec(MovementKind::M05)));
 assert(!is_in_geometric_range(s.map,a,c,*find_movement_spec(MovementKind::M05)));
 assert(is_in_geometric_range(s.map,a,d,*find_movement_spec(MovementKind::M06)));
 assert(!is_in_geometric_range(s.map,a,b,*find_movement_spec(MovementKind::M06)));
 std::cout<<"PASS ranges\n";
 }
 // The same safe destination has several substitute items. Prefer four
 // local hops to two long straight hops and two unrestricted flights.
 {
 Scenario s(2,3);
 auto a=s.node(0,0,NodeType::Empty);auto b=s.node(0,1,NodeType::BattleNormal);auto c=s.node(0,2,NodeType::HideInvisible,false);auto d=s.node(0,3,NodeType::Final);
 auto u=s.node(1,2,NodeType::HideInvisible,false);
 s.edge(a,b);s.edge(b,c);s.edge(c,d);s.edge(c,u);s.start(a);
 s.run.resources.movement_charges={{MovementKind::M05,4},{MovementKind::M06,2},{MovementKind::M11,2}};
 auto p=s.plan();assert(p);assert(p.decision.selected->target==c);assert(p.decision.selected->movement==MovementKind::M05);
 assert(p.decision.route_useful_reveal_count==2);
 assert(!p.decision.planned_route_steps.empty());assert(p.decision.planned_route_steps.back().move.target==d);
 std::cout<<"PASS same landing uses abundant local item, exit preserved\n";
 }
 // A safe first walk may have zero information itself, but opens up the
 // ability to use a local hop and reveal multiple nodes before the exit.
 {
 Scenario s(2,6);
 auto a=s.node(0,0,NodeType::Empty);auto b=s.node(0,1,NodeType::Rest);
 auto c=s.node(0,2,NodeType::BattleNormal);auto d=s.node(0,3,NodeType::HideInvisible,false);
 auto e=s.node(0,4,NodeType::HideInvisible,false);auto f=s.node(0,5,NodeType::Final);
 auto u=s.node(1,3,NodeType::HideInvisible,false);auto v=s.node(1,4,NodeType::HideInvisible,false);
 s.edge(a,b);s.edge(b,c);s.edge(c,d);s.edge(d,e);s.edge(e,f);s.edge(d,u);s.edge(e,v);s.start(a);
 s.run.resources.movement_charges={{MovementKind::M05,1}};
 auto p=s.plan();assert(p);assert(p.decision.selected->movement==MovementKind::Walk);assert(p.decision.selected->target==b);
 assert(p.decision.route_useful_reveal_count==4);assert(p.decision.planned_route_steps.size()>=3);
 assert(p.decision.planned_route_steps.back().move.target==f);
 std::cout<<"PASS zero-reveal first step, cumulative deduplicated four nodes and exit\n";
 }
 // A high-reveal isolated branch must not consume the only means of
 // reaching the exit. No inferred edge is allowed to count as vision.
 {
 Scenario s(2,5);
 auto a=s.node(0,0,NodeType::Empty);auto b=s.node(0,1,NodeType::Rest);
 auto f=s.node(0,2,NodeType::Final);
 auto trap=s.node(3,3,NodeType::HideInvisible,false);
 auto u=s.node(3,4,NodeType::HideInvisible,false);auto v=s.node(2,3,NodeType::HideInvisible,false);auto w=s.node(4,3,NodeType::HideInvisible,false);
 s.edge(a,b);s.edge(b,f);s.edge(trap,u);s.edge(trap,v);s.edge(trap,w);s.start(a);
 s.run.resources.movement_charges={{MovementKind::M11,1}};
 auto p=s.plan();assert(p);assert(p.decision.selected->target!=trap);
 assert(p.decision.route_useful_reveal_count==0);
 std::cout<<"PASS isolated high-value landing rejected for unsafe exit\n";
 }
 // Third-floor coverage can stop with AP in reserve for the merchant.
 {
 Scenario s(3,3);
 auto a=s.node(0,0,NodeType::Empty);auto b=s.node(0,1,NodeType::Rest);
 auto c=s.node(0,2,NodeType::HideInvisible,false);auto d=s.node(0,3,NodeType::HideInvisible,false);
 auto f=s.node(1,2,NodeType::HideInvisible,false);auto x=s.node(1,3,NodeType::BattleBoss);
 s.edge(a,b);s.edge(b,c);s.edge(c,d);s.edge(c,f);s.edge(d,x);s.start(a);
 s.run.resources.movement_charges={{MovementKind::M05,4},{MovementKind::M10,2},{MovementKind::M11,2}};
 auto p=s.plan();assert(p);assert(p.decision.selected->target==b || p.decision.selected->target==c);
 assert(p.decision.route_useful_reveal_count==3);assert(p.decision.planned_route_steps.back().action_points_after>=1);
 std::cout<<"PASS third-floor actionable reveals with AP reserved\n";
 }
 {
 Scenario s(3,3); auto a=s.node(0,0,NodeType::Empty);auto b=s.node(0,1,NodeType::BattleNormal);auto c=s.node(0,3,NodeType::ScrapShop);s.edge(a,b);s.start(a);s.goals.insert(c);
 s.facts.set("scrap_shop_available",true);s.run.resources.movement_charges={{MovementKind::M10,2},{MovementKind::M11,2},{MovementKind::M06,2}};
 PolicyRule rule;rule.id="fast_opening_direct_cultivation";rule.kind=RuleKind::Prefer;rule.tier=PolicyTier::ResourceReserve;rule.candidate_if.kind=ConditionKind::Predicate;rule.candidate_if.fact="candidate.node_type";rule.candidate_if.compare=CompareOperator::Equal;rule.candidate_if.value=std::string("scrap_shop");s.policy.rules.push_back(rule);
 auto p=s.plan();assert(p);assert(p.decision.selected->target==c);assert(p.decision.selected->movement==MovementKind::M10);
 std::cout<<"PASS known merchant uses specialized +4 ingot flight\n";
 }
 {
 Scenario s(2,2); auto a=s.node(1,1,NodeType::Empty); auto c=s.node(0,2,NodeType::HideInvisible,false); auto d=s.node(0,3,NodeType::Final); auto u=s.node(1,2,NodeType::HideInvisible,false); s.edge(c,d);s.edge(c,u);s.start(a);
 auto remote=s.node(4,4,NodeType::HideInvisible,false);auto r1=s.node(4,3,NodeType::HideInvisible,false);auto r2=s.node(3,4,NodeType::HideInvisible,false);auto end=s.node(4,5,NodeType::Final);s.edge(remote,r1);s.edge(remote,r2);s.edge(remote,end);
 s.run.resources.movement_charges={{MovementKind::M03,3},{MovementKind::M11,2}};
 auto p=s.plan();assert(p);assert(p.decision.selected->movement==MovementKind::M03);assert(p.decision.selected->target==c);assert(p.decision.planned_route_steps.back().move.target==d);assert(p.decision.route_useful_reveal_count==2);
 std::cout<<"PASS abundant engine beats one extra remote reveal, safe walk exit\n";
 s.run.resources.movement_charges.erase(MovementKind::M03);p=s.plan();assert(p);assert(p.decision.selected->movement==MovementKind::M11);
 std::cout<<"PASS full-map fallback remains available\n";
 }
 {
 Scenario s(1,6); auto a=s.node(0,0,NodeType::Empty);auto b=s.node(0,1,NodeType::Rest);auto d=s.node(0,2,NodeType::Final);auto store=s.node(4,4,NodeType::Shop);auto combat=s.node(4,3,NodeType::BattleNormal);s.edge(a,b);s.edge(b,d);s.edge(store,combat);s.start(a);
 s.facts.set("shop_seed_checked",false);s.run.resources.movement_charges={{MovementKind::M11,3}};
 Milestone shop;shop.id="baby_check_seed_shop";shop.kind=MilestoneKind::Opportunistic;shop.rank=10;shop.weight=3;shop.floor_begin=1;shop.floor_end=1;shop.page_intent="shop.seed_priority";shop.selector.node_types={NodeType::Shop};s.policy.milestones.push_back(shop);
 auto p=s.plan();assert(p);assert(p.decision.selected->movement==MovementKind::Walk);assert(p.decision.selected->target!=store);assert(p.decision.route_mobility_cost==0);assert(p.decision.planned_route_steps.back().move.target==d);
 std::cout<<"PASS floor1 shop behind combat does not spend two full-map flights\n";
 }
 {
 Scenario s(1,6);auto a=s.node(0,0,NodeType::Empty);auto shop=s.node(0,1,NodeType::Shop);auto d=s.node(0,2,NodeType::Final);s.edge(a,shop);s.edge(shop,d);s.start(a);s.facts.set("shop_seed_checked",false);s.run.resources.movement_charges={{MovementKind::M11,3}};
 Milestone m;m.id="baby_check_seed_shop";m.kind=MilestoneKind::Opportunistic;m.rank=10;m.weight=3;m.floor_begin=1;m.floor_end=1;m.page_intent="shop.seed_priority";m.selector.node_types={NodeType::Shop};s.policy.milestones.push_back(m);
 auto p=s.plan();assert(p);assert(p.decision.selected->target==shop);assert(p.decision.selected->movement==MovementKind::Walk);assert(p.decision.route_mobility_cost==0);std::cout<<"PASS floor1 naturally routed shop remains preferred\n";
 }

 // A direct three-node reveal is better than flying above it and walking
 // down. Both roots can reach the same unknowns, but the direct root saves AP.
 {
 Scenario s(3,4);
 auto start=s.node(0,0,NodeType::Empty);
 auto upper=s.node(2,1,NodeType::HideInvisible,false);
 auto lower=s.node(3,1,NodeType::HideInvisible,false);
 auto left=s.node(3,0,NodeType::HideInvisible,false);
 auto right=s.node(3,2,NodeType::HideInvisible,false);
 s.edge(upper,lower);s.edge(lower,left);s.edge(lower,right);s.start(start);
 s.run.resources.movement_charges={{MovementKind::M11,2}};
 auto p=s.plan();assert(p);assert(p.decision.selected->target==lower);
 assert(p.decision.route_useful_reveal_count==4);
 std::cout<<"PASS direct four-point landing avoids redundant upper landing\n";
 }
 // Revealing hidden combat is not part of the merchant objective.
 {
 Scenario s(3,3);
 auto start=s.node(0,0,NodeType::Empty);
 auto useful=s.node(2,1,NodeType::HideInvisible,false);
 auto near=s.node(2,2,NodeType::HideInvisible,false);
 auto bad=s.node(4,3,NodeType::HideInvisible,false);
 auto battle1=s.node(4,2,NodeType::HideBattle,false);
 auto battle2=s.node(4,4,NodeType::HideBattle,false);
 auto battle3=s.node(3,3,NodeType::HideBattle,false);
 s.edge(useful,near);s.edge(bad,battle1);s.edge(bad,battle2);s.edge(bad,battle3);s.start(start);
 s.run.resources.movement_charges={{MovementKind::M11,1}};
 auto p=s.plan();assert(p);assert(p.decision.selected->target==useful || p.decision.selected->target==near);
 assert(p.decision.route_useful_reveal_count==2);
 std::cout<<"PASS hidden combat has no search reward\n";
 }


 // A zero-secret light detour must not win against the normal exit.
 {
 Scenario s(2,4);auto a=s.node(0,0,NodeType::Empty);auto e=s.node(0,1,NodeType::Final);auto l=s.node(1,0,NodeType::Light);
 auto b=s.node(2,0,NodeType::HideBattle,false);auto u=s.node(2,1,NodeType::Unknown,false);auto k=s.node(1,1,NodeType::Rest,true);
 s.edge(a,e);s.edge(a,l);s.edge(l,b);s.edge(b,u);s.edge(b,k);s.start(a);
 auto p=s.plan();assert(p);assert(p.decision.selected->target==e);assert(p.decision.route_useful_reveal_count==0);
 std::cout<<"PASS no secret: no light detour\n";
 }
 // A light on the required route is not forbidden just because it reveals nothing.
 {
 Scenario s(2,4);auto a=s.node(0,0,NodeType::Empty);auto l=s.node(0,1,NodeType::Light);auto e=s.node(0,2,NodeType::Final);s.edge(a,l);s.edge(l,e);s.start(a);
 auto p=s.plan();assert(p);assert(p.decision.selected->target==l);assert(p.decision.light_reveal_count==0);assert(p.decision.route_useful_reveal_count==0);
 std::cout<<"PASS zero reveal light allowed on required route\n";
 }
 // Only an unrevealed secret outside normal vision is an extra light reveal.
 {
 Scenario s(2,4);auto a=s.node(0,0,NodeType::Empty);auto l=s.node(0,1,NodeType::Light);auto e=s.node(0,2,NodeType::Final);
 auto b=s.node(1,1,NodeType::HideBattle,false);auto u=s.node(2,1,NodeType::HideInvisible,false);auto k=s.node(1,2,NodeType::HideInvisible,true);auto g=s.node(2,2,NodeType::Unknown,false);
 s.edge(a,l);s.edge(l,e);s.edge(l,b);s.edge(b,u);s.edge(b,k);s.edge(u,g);s.start(a);
 auto p=s.plan();assert(p);assert(p.decision.selected->target==l);assert(p.decision.light_reveal_count==1);assert(p.decision.route_useful_reveal_count==1);
 std::cout<<"PASS light count excludes combat, known and generic unknown\n";
 s.run.revealed_nodes.insert(u);p=s.plan();assert(p);assert(p.decision.light_reveal_count==0);assert(p.decision.route_useful_reveal_count==0);
 std::cout<<"PASS already revealed secret not counted\n";
 }

 // Equal-time, equally safe exit: prefer the evacuation path.
 {
 Scenario s(2,4);auto a=s.node(1,1,NodeType::Empty);auto e=s.node(1,2,NodeType::Final);auto v=s.node(2,1,NodeType::Evacuate);s.edge(a,e);s.edge(a,v);s.start(a);
 Milestone m;m.id="burn_floor2_final";m.enforcement=MilestoneEnforcement::FeasibleHard;m.floor_begin=2;m.floor_end=2;m.selector.node_types={NodeType::Final,NodeType::Evacuate};s.policy.milestones.push_back(m);
 auto p=s.plan();assert(p);assert(p.decision.selected->target==v);std::cout<<"PASS equivalent small-path exit preferred\n";
 }
 // An evacuation exit alone is a valid endpoint, not an obstacle.
 {
 Scenario s(2,4);auto a=s.node(1,1,NodeType::Empty);auto v=s.node(2,1,NodeType::Evacuate);s.edge(a,v);s.start(a);
 auto p=s.plan();assert(p);assert(p.decision.selected->target==v);std::cout<<"PASS evacuation-only exit remains reachable\n";
 }

 // Equivalence is only enabled in the experimental compact action generator.
 {
 Scenario s(3,4);auto a=s.node(1,1,NodeType::Empty);auto b=s.node(2,2,NodeType::HideInvisible,false);s.start(a);
 s.run.resources.movement_charges={{MovementKind::M02,1},{MovementKind::M03,3}};
 auto counts=[&](bool compress,bool forbidden=false){StateExpansionOptions o;o.no_AP_is_terminal=true;o.avoid_exit=true;o.avoid_combat=true;o.compress_equivalent_moves=compress;if(forbidden)o.forbidden_action_ids.insert("unrelated-action");OnDemandStateGraph g;std::string e;assert(g.initialize(s.map,s.run,o,&e));auto* acts=g.actions(g.initial_state(),&e);assert(acts);int m2=0,m3=0;for(auto& x:*acts){if(x.candidate.target==b){m2+=x.candidate.movement==MovementKind::M02;m3+=x.candidate.movement==MovementKind::M03;}}return std::pair{m2,m3};};
 assert((counts(false)==std::pair{1,1}));assert((counts(true)==std::pair{0,1}));assert((counts(true,true)==std::pair{1,1}));
 s.run.costs.movement_cost_overrides[MovementKind::M02]=0;assert((counts(true)==std::pair{1,1}));s.run.costs.movement_cost_overrides.clear();
 s.run.resources.movement_charges[MovementKind::M03]=1;assert((counts(true)==std::pair{1,0}));
 std::cout<<"PASS equivalent movement pruning and cost/forbidden guards\n";
 }
 std::cout<<"ALL FULL PLANNER TESTS PASSED\n";
}
