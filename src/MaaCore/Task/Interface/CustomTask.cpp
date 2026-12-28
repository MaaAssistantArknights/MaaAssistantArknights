#include "CustomTask.h"

#include "Config/TaskData.h"
#include "Task/MiniGame/AutoRaisePotentialTaskPlugin.h"
#include "Task/MiniGame/EventShopTaskPlugin.h"
#include "Task/MiniGame/MaterialSynthesisTaskPlugin.h"
#include "Task/MiniGame/PixelPaintTaskPlugin.h"
#include "Task/MiniGame/SecretFrontTaskPlugin.h"
#include "Task/Miscellaneous/ScreenshotTaskPlugin.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"

#include <algorithm>
#include <charconv>

asst::CustomTask::CustomTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    m_custom_task_ptr(std::make_shared<ProcessTask>(callback, inst, TaskType))
{
    LogTraceFunction;
    m_custom_task_ptr->register_plugin<ScreenshotTaskPlugin>();
}

bool asst::CustomTask::set_params(const json::value& params)
{
    LogTraceFunction;

    auto tasks_opt = params.find<json::array>("task_names");
    if (!tasks_opt) {
        Log.error("set_params failed, task_names not found");
        return false;
    }
    std::vector<std::string> tasks;

    for (const auto& t : *tasks_opt) {
        if (!t.is_string()) {
            Log.error("set_params failed, task is not string");
            return false;
        }

        std::string task_name = t.as_string();
        std::string resolved_task = task_name;

        if (parse_and_register_secretfront(task_name, resolved_task)) {
            Log.info("Parsed and registered SecretFront task: ", task_name, " -> ", resolved_task);
        }
        else if (parse_and_register_auto_raise_potential(task_name, params)) {
            LogInfo << "Parsed and registered AutoRaisePotential task:" << task_name;
        }
        else if (parse_and_register_pixel_paint(task_name, params)) {
            Log.info("Parsed and registered PixelPaint task: ", task_name);
        }
        else if (parse_and_register_material_synthesis(task_name, params)) {
            LogInfo << "Parsed and registered MaterialSynthesis task:" << task_name;
        }
        else if (parse_and_register_event_shop(task_name, params)) {
            LogInfo << "Parsed and registered EventShop task:" << task_name;
        }

        if (Task.get(resolved_task) == nullptr) {
            Log.error("set_params failed, task not found: ", resolved_task);
            return false;
        }

        tasks.emplace_back(std::move(resolved_task));
    }
    m_custom_task_ptr->set_tasks(std::move(tasks));
    // set_params 会被重复调用（GUI 在仓库识别完成后重算缺口、用 AsstSetTaskParams 覆盖参数），
    // 每次调用只应更新任务内容，不能重复挂载同一个子任务，否则同一条任务会执行多遍。
    if (std::ranges::find(m_subtasks, m_custom_task_ptr) == m_subtasks.end()) {
        m_subtasks.emplace_back(m_custom_task_ptr);
    }
    return true;
}

bool asst::CustomTask::parse_and_register_material_synthesis(const std::string& task_name, const json::value& params)
{
    if (task_name != "MiniGame@MaterialSynthesis@Begin" && task_name != "MiniGame@MaterialSynthesis@Maintain@Begin") {
        return false;
    }
    auto plugin = m_custom_task_ptr->find_plugin<MaterialSynthesisTaskPlugin>();
    if (plugin == nullptr) {
        plugin = m_custom_task_ptr->register_plugin<MaterialSynthesisTaskPlugin>();
    }
    if (plugin == nullptr) {
        LogError << __FUNCTION__ << "| failed to register MaterialSynthesisTaskPlugin";
        return false;
    }
    plugin->set_retry_times(0);

    if (task_name == "MiniGame@MaterialSynthesis@Maintain@Begin") {
        const auto params_opt = params.find<json::object>("params");
        if (!params_opt) {
            LogError << __FUNCTION__ << "| params not found for material synthesis maintain";
            return false;
        }
        const auto maintain_opt = params_opt->find<json::object>("material_synthesis_maintain");
        if (!maintain_opt) {
            LogError << __FUNCTION__ << "| params.material_synthesis_maintain not found";
            return false;
        }
        const std::string material_id = maintain_opt->get("material_id", std::string());
        const int count = maintain_opt->get("count", 0);
        std::vector<MaterialSynthesisTaskPlugin::MaintainPlan> plans;
        if (const auto plans_opt = maintain_opt->find<json::array>("plans"); plans_opt) {
            for (const auto& plan : *plans_opt) {
                if (!plan.is_object()) {
                    continue;
                }
                const std::string plan_material = plan.get("material_id", std::string());
                const int plan_count = plan.get("count", 0);
                if (!plan_material.empty() && plan_count > 0) {
                    plans.push_back(MaterialSynthesisTaskPlugin::MaintainPlan {
                        .material_id = plan_material,
                        .count = plan_count,
                    });
                }
            }
        }
        if (plans.empty() && (material_id.empty() || count <= 0)) {
            LogError << __FUNCTION__ << "| invalid material_synthesis_maintain params" << material_id << count;
            return false;
        }
        if (!plans.empty()) {
            plugin->set_maintain_plans(std::move(plans));
        }
        else {
            plugin->set_maintain_target(material_id, count);
        }

        std::vector<MaterialSynthesisTaskPlugin::OperatorSpec> operators;
        if (const auto ops = maintain_opt->find<json::array>("operators"); ops) {
            for (const auto& op : *ops) {
                if (!op.is_object()) {
                    continue;
                }
                const std::string operator_id = op.get("operator_id", std::string());
                if (operator_id.empty()) {
                    continue;
                }
                MaterialSynthesisTaskPlugin::OperatorSpec spec {
                    .operator_id = operator_id,
                };
                if (const auto ids = op.find<json::array>("material_ids"); ids) {
                    for (const auto& id : *ids) {
                        if (id.is_string()) {
                            spec.material_ids.emplace_back(id.as_string());
                        }
                        else if (id.is_number()) {
                            spec.material_ids.emplace_back(std::to_string(id.as_integer()));
                        }
                    }
                }
                if (const auto rarities = op.find<json::array>("rarities"); rarities) {
                    for (const auto& rarity : *rarities) {
                        if (rarity.is_number()) {
                            spec.rarities.emplace_back(rarity.as_integer());
                        }
                    }
                }
                spec.min_bonus = op.get("min_bonus", 0);
                spec.rearrange_before = op.get("rearrange_before", false);
                operators.emplace_back(std::move(spec));
            }
        }
        plugin->set_operators(std::move(operators));

        std::unordered_map<int, int> reserve;
        if (const auto reserves = maintain_opt->find<json::object>("reserve_by_rarity"); reserves) {
            for (const auto& [key, value] : *reserves) {
                int rarity = 0;
                const auto [ptr, ec] = std::from_chars(key.data(), key.data() + key.size(), rarity);
                if (ec == std::errc {} && value.is_number()) {
                    reserve.emplace(rarity, value.as_integer());
                }
            }
        }
        plugin->set_reserve_by_rarity(std::move(reserve));
        plugin->set_rearrange_dorm(maintain_opt->get("rearrange_dorm", false));
    }
    return true;
}

bool asst::CustomTask::parse_and_register_auto_raise_potential(const std::string& task_name, const json::value& params)
{
    if (task_name != "MiniGame@AutoRaisePotential@Begin") {
        return false;
    }

    auto plugin_ptr = m_custom_task_ptr->register_plugin<AutoRaisePotentialTaskPlugin>();
    if (!plugin_ptr) {
        LogError << __FUNCTION__ << "| failed to register AutoRaisePotentialTaskPlugin";
        return false;
    }

    // 中坚信物不足的确认弹窗默认点 × 放弃提升；勾选后覆写分发节点的 next，改走点 √ 消耗普通信物的分支
    const auto params_opt = params.find<json::object>("params");
    if (params_opt && params_opt->get("auto_raise_potential", "use_normal_token", false)) {
        static constexpr std::string_view dialog_task = "MiniGame@AutoRaisePotential@TokenConfirmDialog";
        static constexpr std::string_view use_task = "MiniGame@AutoRaisePotential@TokenConfirmUse";
        if (!m_custom_task_ptr->override_next(dialog_task, { std::string(use_task) })) {
            LogError << __FUNCTION__ << "| failed to override next for" << dialog_task;
            return false;
        }
        LogInfo << "AutoRaisePotential will use normal tokens when mid tokens are insufficient";
    }

    return true;
}

bool asst::CustomTask::parse_and_register_event_shop(const std::string& task_name, const json::value& params)
{
    if (task_name != "SS@Store@Begin") {
        return false;
    }

    auto params_opt = params.find<json::object>("params");
    if (!params_opt) {
        return false;
    }
    auto event_shop_opt = params_opt->find<json::object>("event_shop");
    if (!event_shop_opt) {
        return false;
    }
    std::vector<std::string> blacklist;
    if (auto blacklist_opt = event_shop_opt->find<json::array>("blacklist")) {
        for (const auto& item : *blacklist_opt) {
            if (!item.is_string()) {
                LogError << "set_params failed, event shop blacklist item is not string";
                return false;
            }
            if (std::string name = item.as_string(); !name.empty()) {
                blacklist.emplace_back(std::move(name));
            }
        }
    }

    if (blacklist.empty()) {
        return false;
    }

    if (!m_custom_task_ptr->override_next("SS@Store@Begin", {})) {
        LogError << "Failed to override EventShop entry task";
        return false;
    }
    auto plugin_ptr = m_custom_task_ptr->register_plugin<EventShopTaskPlugin>();
    plugin_ptr->set_blacklist(std::move(blacklist));
    return true;
}

bool asst::CustomTask::parse_and_register_pixel_paint(const std::string& task_name, const json::value& params)
{
    // 仅当任务名确实是像素画入口时才解析（资源只定义了 @Begin）
    if (task_name != "MiniGame@PixelPaint@Begin") {
        return false;
    }

    auto params_opt = params.find<json::object>("params");
    if (!params_opt) {
        Log.error("set_params failed, params not found for pixel paint");
        return false;
    }
    auto pixel_opt = params_opt->find<json::object>("pixel_paint");
    if (!pixel_opt) {
        Log.error("set_params failed, params.pixel_paint not found");
        return false;
    }

    auto groups_opt = pixel_opt->find<json::array>("groups");
    if (!groups_opt || groups_opt->empty()) {
        Log.error("set_params failed, params.pixel_paint.groups not found");
        return false;
    }

    std::vector<PixelPaintTaskPlugin::Group> groups;
    for (const auto& g : *groups_opt) {
        PixelPaintTaskPlugin::Group group;
        group.color = g.get("color", 0);
        if (group.color < 0 || group.color >= PixelPaintTaskPlugin::Group::PaletteSize) {
            Log.error("set_params failed, pixel paint color out of range:", group.color);
            continue;
        }
        if (auto points_opt = g.find<json::array>("points"); points_opt) {
            for (const auto& p : *points_opt) {
                // 畸形点直接丢弃，避免 as_array 抛异常穿过 C ABI
                if (!p.is_array()) {
                    continue;
                }
                auto arr = p.as_array();
                if (arr.size() < 2 || !arr[0].is_number() || !arr[1].is_number()) {
                    continue;
                }
                const int x = arr[0].as_integer();
                const int y = arr[1].as_integer();
                if (x < 0 || x >= PixelPaintTaskPlugin::Group::GridSize || y < 0 ||
                    y >= PixelPaintTaskPlugin::Group::GridSize) {
                    continue;
                }
                group.points.emplace_back(x, y);
            }
        }
        if (!group.points.empty()) {
            groups.emplace_back(std::move(group));
        }
    }

    if (groups.empty()) {
        Log.error("set_params failed, params.pixel_paint.groups is empty");
        return false;
    }

    auto plugin_ptr = m_custom_task_ptr->register_plugin<PixelPaintTaskPlugin>();
    plugin_ptr->set_groups(std::move(groups));
    plugin_ptr->set_swipe_enabled(pixel_opt->get("swipe", true));
    // grid_delay：每格额外等待；兼容旧键 grid_click_delay
    plugin_ptr->set_grid_delay(
        static_cast<unsigned>(pixel_opt->get("grid_delay", pixel_opt->get("grid_click_delay", 0))));
    Log.info("PixelPaint groups:", plugin_ptr->get_groups().size());
    return true;
}

bool asst::CustomTask::parse_and_register_secretfront(const std::string& task_name, std::string& resolved_task)
{
    if (!task_name.starts_with("MiniGame@SecretFront@Begin")) {
        return false;
    }

    std::optional<std::string> event_name;
    std::optional<std::string> ending_token;

    // 允许识别形式：MiniGame@SecretFront@Begin@Ending[A-E](@(支援作战平台|游侠|诡影迷踪))?
    size_t start = strlen("MiniGame@SecretFront@Begin");
    if (start < task_name.size() && task_name[start] == '@') {
        ++start; // skip the separator '@'
    }

    // 提取 Ending token（直到下一个 '@' 或末尾）
    size_t next_at = task_name.find('@', start);
    std::string ending;
    if (start < task_name.size()) {
        if (next_at == std::string::npos) {
            ending = task_name.substr(start);
        }
        else {
            ending = task_name.substr(start, next_at - start);
        }
    }

    if (!ending.empty()) {
        ending_token = ending;
    }

    // 如果存在第二个 '@' 分隔，后续内容视为事件名（直到末尾）
    if (next_at != std::string::npos && next_at + 1 < task_name.size()) {
        event_name = task_name.substr(next_at + 1);
    }

    auto plugin_ptr = m_custom_task_ptr->register_plugin<SecretFrontTaskPlugin>();
    if (!plugin_ptr) {
        Log.error("Failed to register SecretFrontTaskPlugin");
        return false;
    }

    if (event_name && !event_name->empty()) {
        plugin_ptr->set_event_name(*event_name);
        Log.info("Set SecretFront event name:", *event_name);
    }
    if (ending_token && !ending_token->empty()) {
        if (*ending_token == "EndingA") {
            plugin_ptr->set_ending(SecretFrontTaskPlugin::Ending::A);
        }
        else if (*ending_token == "EndingB") {
            plugin_ptr->set_ending(SecretFrontTaskPlugin::Ending::B);
        }
        else if (*ending_token == "EndingC") {
            plugin_ptr->set_ending(SecretFrontTaskPlugin::Ending::C);
        }
        else if (*ending_token == "EndingD") {
            plugin_ptr->set_ending(SecretFrontTaskPlugin::Ending::D);
        }
        else if (*ending_token == "EndingE") {
            plugin_ptr->set_ending(SecretFrontTaskPlugin::Ending::E);
        }
        Log.info("Set SecretFront ending:", *ending_token);
    }

    resolved_task = "MiniGame@SecretFront@Begin";

    return true;
}
