#include "InfrastTask.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "Utils/Logger.hpp"

#include "Status.h"
#include "Task/Infrast/DronesForShamareTaskPlugin.h"
#include "Task/Infrast/InfrastAssistantChangeTask.h"
#include "Task/Infrast/InfrastControlTask.h"
#include "Task/Infrast/InfrastDormTask.h"
#include "Task/Infrast/InfrastInfoTask.h"
#include "Task/Infrast/InfrastMfgTask.h"
#include "Task/Infrast/InfrastOfficeTask.h"
#include "Task/Infrast/InfrastPowerTask.h"
#include "Task/Infrast/InfrastPresetQueueTask.h"
#include "Task/Infrast/InfrastPresetSyncTask.h"
#include "Task/Infrast/InfrastProcessingTask.h"
#include "Task/Infrast/InfrastReceptionTask.h"
#include "Task/Infrast/InfrastRecycleTask.h"
#include "Task/Infrast/InfrastRewardRecycleProductTaskPlugin.h"
#include "Task/Infrast/InfrastTradeTask.h"
#include "Task/Infrast/InfrastTrainingTask.h"
#include "Task/Infrast/ReplenishOriginiumShardTaskPlugin.h"
#include "Task/Miscellaneous/ScreenshotTaskPlugin.h"
#include "Task/ProcessTask.h"

namespace asst
{
// 仅工作区 7 类支持游戏内编辑队列的设施解析 preset_queue；其余设施误写时记警告忽略
static const std::unordered_map<std::string, std::string>& preset_facility_map()
{
    static const std::unordered_map<std::string, std::string> Map = {
        { "control", "Control" }, { "meeting", "Reception" }, { "manufacture", "Mfg" }, { "trading", "Trade" },
        { "power", "Power" },     { "hire", "Office" },       { "recycle", "Recycle" },
    };
    return Map;
}

// 统一用 is<double>() + double 校验整数值与范围，避免 as_integer() / as_double() 对小数或溢出数值抛异常
static std::optional<int> parse_preset_queue_value(const json::value& pq_val)
{
    if (!pq_val.is<double>()) {
        return std::nullopt;
    }
    const double val = pq_val.as_double();
    if (!std::isfinite(val) || std::trunc(val) != val || val < 1.0 || val > 3.0) {
        return std::nullopt;
    }
    return static_cast<int>(val);
}
} // namespace asst

asst::InfrastTask::InfrastTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    m_infrast_begin_task_ptr(std::make_shared<ProcessTask>(callback, inst, TaskType)),
    m_queue_rotation_task(std::make_shared<ProcessTask>(callback, inst, TaskType)),
    m_info_task_ptr(std::make_shared<InfrastInfoTask>(callback, inst, TaskType)),
    m_preset_queue_task_ptr(std::make_shared<InfrastPresetQueueTask>(callback, inst, TaskType)),
    m_preset_sync_task_ptr(std::make_shared<InfrastPresetSyncTask>(callback, inst, TaskType)),
    m_mfg_task_ptr(std::make_shared<InfrastMfgTask>(callback, inst, TaskType)),
    m_mfg_info_task_ptr(std::make_shared<InfrastMfgTask>(callback, inst, TaskType)),
    m_trade_task_ptr(std::make_shared<InfrastTradeTask>(callback, inst, TaskType)),
    m_power_task_ptr(std::make_shared<InfrastPowerTask>(callback, inst, TaskType)),
    m_control_task_ptr(std::make_shared<InfrastControlTask>(callback, inst, TaskType)),
    m_reception_task_ptr(std::make_shared<InfrastReceptionTask>(callback, inst, TaskType)),
    m_office_task_ptr(std::make_shared<InfrastOfficeTask>(callback, inst, TaskType)),
    m_processing_task_ptr(std::make_shared<InfrastProcessingTask>(callback, inst, TaskType)),
    m_training_task_ptr(std::make_shared<InfrastTrainingTask>(callback, inst, TaskType)),
    m_recycle_task_ptr(std::make_shared<InfrastRecycleTask>(callback, inst, TaskType)),
    m_dorm_task_ptr(std::make_shared<InfrastDormTask>(callback, inst, TaskType)),
    m_dorm_task_ptr_post(std::make_shared<InfrastDormTask>(callback, inst, TaskType)),
    m_assistant_change_task_ptr(std::make_shared<InfrastAssistantChangeTask>(callback, inst, TaskType))
{
    LogTraceFunction;

    m_infrast_begin_task_ptr->set_tasks({ "InfrastBegin" }).set_ignore_error(false);
    m_infrast_begin_task_ptr->register_plugin<ScreenshotTaskPlugin>();
    m_infrast_begin_task_ptr->register_plugin<InfrastRewardRecycleProductTaskPlugin>();
    m_queue_rotation_task->set_tasks({ "InfrastEnterRotation" }).set_ignore_error(true);
    m_replenish_task_ptr = m_mfg_task_ptr->register_plugin<ReplenishOriginiumShardTaskPlugin>();
    m_info_task_ptr->set_ignore_error(true);
    // InfrastInfoTask 内部按布局完整性最多尝试三轮，避免框架重试再次放大次数。
    m_info_task_ptr->set_retry_times(0);
    m_preset_queue_task_ptr->set_ignore_error(true);
    // sync_preset_queues 作为独立写入任务须保留失败上报，不设 ignore_error
    m_mfg_task_ptr->set_ignore_error(true);
    m_mfg_info_task_ptr->set_ignore_error(true);
    m_mfg_info_task_ptr->set_inspect_only(true);
    m_trade_task_ptr->set_ignore_error(true);
    m_power_task_ptr->set_ignore_error(true);
    m_control_task_ptr->set_ignore_error(true);
    m_reception_task_ptr->set_ignore_error(true);
    m_office_task_ptr->set_ignore_error(true);
    m_training_task_ptr->set_ignore_error(true);
    m_processing_task_ptr->set_ignore_error(true);
    m_recycle_task_ptr->set_ignore_error(true);
    m_dorm_task_ptr->set_ignore_error(true);
    m_dorm_task_ptr_post->set_ignore_error(true);
    m_dorm_task_ptr->set_prepare_phase(true);
    m_dorm_task_ptr_post->set_prepare_phase(false);
    m_assistant_change_task_ptr->set_ignore_error(true);
    m_assistant_change_task_ptr->set_retry_times(0);

    m_subtasks.emplace_back(m_infrast_begin_task_ptr);
}

bool asst::InfrastTask::run()
{
    // 编组可用集存于跨任务持久的 Status，跨轮基建会继承上一轮的消耗与陈旧心情快照，
    // 上一轮已进驻的编组本轮将永远匹配不到；写入空集让首个编组房间重新收集。
    // 默认模式（无编组）不读该键，无条件清空无影响
    status()->set_str(Status::InfrastAvailableOpersForGroup, json::array().dumps());
    return InterfaceTask::run();
}

bool asst::InfrastTask::set_params(const json::value& params)
{
    LogTraceFunction;

    auto mode = static_cast<Mode>(params.get("mode", 0));
    // 仅常规模式支持菲亚梅塔配对；关闭时不把前置宿舍步骤纳入子任务序列。
    const bool fiammetta_recovery_enabled = mode == Mode::Default && params.get("fiammetta_recovery_enabled", false);
    const std::initializer_list<std::shared_ptr<InfrastProductionTask>> shift_tasks = { m_mfg_task_ptr,
                                                                                        m_trade_task_ptr,
                                                                                        m_reception_task_ptr };

    for (auto&& task : shift_tasks) {
        if (task) {
            task->set_skip_shift(mode == Mode::Rotation);
        }
    }

    const std::initializer_list<std::shared_ptr<InfrastProductionTask>> selection_tasks = {
        m_mfg_task_ptr,       m_mfg_info_task_ptr, m_trade_task_ptr, m_power_task_ptr,     m_control_task_ptr,
        m_reception_task_ptr, m_office_task_ptr,   m_dorm_task_ptr,  m_dorm_task_ptr_post,
    };
    for (const auto& task : selection_tasks) {
        task->set_default_mode(mode == Mode::Default);
    }

    if (!m_running) {
        auto facility_opt = params.find<json::array>("facility");
        if (!facility_opt) {
            return false;
        }

        m_task_data = std::make_shared<infrast::TaskData>();
        const std::initializer_list<std::shared_ptr<InfrastAbstractTask>> data_tasks = {
            m_info_task_ptr,       m_preset_sync_task_ptr, m_mfg_task_ptr,
            m_mfg_info_task_ptr,   m_trade_task_ptr,       m_power_task_ptr,
            m_control_task_ptr,    m_reception_task_ptr,   m_office_task_ptr,
            m_processing_task_ptr, m_training_task_ptr,    m_recycle_task_ptr,
            m_dorm_task_ptr,       m_dorm_task_ptr_post,   m_assistant_change_task_ptr,
        };
        for (const auto& task : data_tasks) {
            task->set_task_data(m_task_data);
        }
        m_preset_queue_task_ptr->set_task_data(m_task_data);

        auto append_infrast_begin = [&]() {
            m_subtasks.emplace_back(m_infrast_begin_task_ptr);
        };

        m_subtasks.clear();
        append_infrast_begin();

        if (mode == Mode::Rotation) {
            m_subtasks.emplace_back(m_queue_rotation_task);
        }

        m_subtasks.emplace_back(m_info_task_ptr);

        auto add_facility = [&](const std::shared_ptr<InfrastAbstractTask>& task) {
            m_subtasks.emplace_back(task);
            append_infrast_begin();
        };

        auto get_task = [&](infrast::FacilityStep step) -> std::shared_ptr<InfrastAbstractTask> {
            switch (step) {
            case infrast::FacilityStep::DormPrepare:
                return m_dorm_task_ptr;
            case infrast::FacilityStep::DormRearrange:
                return m_dorm_task_ptr_post;
            case infrast::FacilityStep::MfgInspect:
                return m_mfg_info_task_ptr;
            case infrast::FacilityStep::Mfg:
                return m_mfg_task_ptr;
            case infrast::FacilityStep::Trade:
                return m_trade_task_ptr;
            case infrast::FacilityStep::Power:
                return m_power_task_ptr;
            case infrast::FacilityStep::Office:
                return m_office_task_ptr;
            case infrast::FacilityStep::ControlForce:
                return m_control_task_ptr;
            case infrast::FacilityStep::Reception:
                return m_reception_task_ptr;
            case infrast::FacilityStep::Processing:
                return m_processing_task_ptr;
            case infrast::FacilityStep::Training:
                return m_training_task_ptr;
            case infrast::FacilityStep::Recycle:
                return m_recycle_task_ptr;
            case infrast::FacilityStep::AssistantChange:
                return m_assistant_change_task_ptr;
            }
            return nullptr;
        };

        std::vector<std::string> facilities;
        facilities.reserve(facility_opt->size());
        for (const auto& facility_json : facility_opt.value()) {
            if (!facility_json.is_string()) {
                m_subtasks.clear();
                append_infrast_begin();
                return false;
            }
            facilities.emplace_back(facility_json.as_string());
        }

        const auto plan_mode = mode == Mode::Default  ? infrast::FacilityPlanMode::Default
                               : mode == Mode::Custom ? infrast::FacilityPlanMode::Custom
                                                      : infrast::FacilityPlanMode::Rotation;
        const auto plan = infrast::build_facility_plan(plan_mode, facilities);
        if (!plan) {
            Log.error(__FUNCTION__, "| Unknown facility in configuration");
            m_subtasks.clear();
            append_infrast_begin();
            return false;
        }
        m_enabled_facilities = std::unordered_set<std::string>(facilities.begin(), facilities.end());
        m_preset_queue_task_ptr->set_targets({});
        m_preset_sync_task_ptr->set_targets({});
        for (const auto step : *plan) {
            if (step == infrast::FacilityStep::DormPrepare && mode == Mode::Default && !fiammetta_recovery_enabled) {
                continue;
            }
            // 贸易站评分依赖赤金生产线数量。制造站未启用时只读取产品类型，
            // 不进入干员选择，也不执行无人机或补货操作。
            add_facility(get_task(step));
        }
        m_info_task_ptr->set_layout_required(mode == Mode::Default);
        m_info_task_ptr->set_ignore_error(mode != Mode::Default);
    }

    bool continue_training = params.get("continue_training", false);
    m_training_task_ptr->set_continue_training(continue_training);

    if (mode != Mode::Custom) {
        std::string drones = params.get("drones", "_NotUse");
        m_mfg_task_ptr->set_drones_usage_from_params(drones);
        m_trade_task_ptr->set_drones_usage_from_params(drones);
        m_trade_task_ptr->register_plugin<DronesForShamareTaskPlugin>()->set_retry_times(0);
    }

    double threshold = params.get("threshold", 0.3);
    m_info_task_ptr->set_mood_threshold(threshold);
    m_mfg_task_ptr->set_mood_threshold(threshold);
    m_trade_task_ptr->set_mood_threshold(threshold);
    m_power_task_ptr->set_mood_threshold(threshold);
    m_control_task_ptr->set_mood_threshold(threshold);
    m_reception_task_ptr->set_mood_threshold(threshold);
    m_office_task_ptr->set_mood_threshold(threshold);
    m_processing_task_ptr->set_mood_threshold(threshold);
    m_recycle_task_ptr->set_mood_threshold(threshold);
    m_dorm_task_ptr->set_mood_threshold(threshold);
    m_dorm_task_ptr_post->set_mood_threshold(threshold);
    // 训练室协助者候补同按生产类语义过滤低心情（低于阈值跳过）
    m_training_task_ptr->set_mood_threshold(threshold);

    bool dorm_notstationed_enabled = params.get("dorm_notstationed_enabled", false);
    m_dorm_task_ptr->set_notstationed_enabled(dorm_notstationed_enabled);

    bool dorm_trust_enabled = params.get("dorm_trust_enabled", false);
    m_dorm_task_ptr->set_trust_enabled(dorm_trust_enabled);
    m_dorm_task_ptr_post->set_notstationed_enabled(dorm_notstationed_enabled);
    m_dorm_task_ptr_post->set_trust_enabled(dorm_trust_enabled);

    const bool default_mode = mode == Mode::Default;
    const auto fiammetta_targets =
        default_mode && fiammetta_recovery_enabled
            ? infrast::normalize_fiammetta_targets(params.get("fiammetta_targets", std::vector<std::string> {}))
            : std::vector<std::string> {};
    m_dorm_task_ptr->set_fiammetta_targets(fiammetta_targets);
    const bool pinus_sylvestris_enabled = default_mode && params.get("use_pinus_sylvestris", false);
    const bool perception_information_enabled = default_mode && params.get("use_perception_information", false);
    const bool worldly_plight_enabled = default_mode && params.get("use_worldly_plight", false);
    const bool abyssal_hunter_enabled = default_mode && params.get("use_abyssal_hunter", false);
    for (const auto& task : selection_tasks) {
        task->set_pinus_sylvestris_enabled(pinus_sylvestris_enabled);
        task->set_perception_information_enabled(perception_information_enabled);
        task->set_worldly_plight_enabled(worldly_plight_enabled);
        task->set_abyssal_hunter_enabled(abyssal_hunter_enabled);
    }

    bool reception_message_board = params.get("reception_message_board", true);
    m_reception_task_ptr->set_receive_message_board(reception_message_board);

    bool reception_clue_exchange = params.get("reception_clue_exchange", true);
    m_reception_task_ptr->set_enable_clue_exchange(reception_clue_exchange);

    bool reception_send_clue = params.get("reception_send_clue", true);
    m_reception_task_ptr->set_send_clue(reception_send_clue);

    bool reception_send_clue = params.get("reception_send_all_clues", true);
    m_reception_task_ptr->set_send_all_clues(reception_send_all_clues);

    bool replenish = params.get("replenish", false);
    m_replenish_task_ptr->set_enable(replenish);

    if (mode == Mode::Custom && !m_running) {
        auto filename_opt = params.find<std::string>("filename");
        if (!filename_opt) {
            Log.error("filename is not set while custom mode is enabled");
            return false;
        }
        std::string filename = filename_opt.value();
        const bool sync_preset_queues = params.get("sync_preset_queues", false);

        try {
            if (sync_preset_queues) {
                return parse_and_set_preset_sync_config(utils::path(filename));
            }
            int index = params.get("plan_index", 0);
            return parse_and_set_custom_config(utils::path(filename), index);
        }
        catch (const json::exception& e) {
            Log.error("Json parse failed", utils::path(filename), e.what());
            return false;
        }
        catch (const std::exception& e) {
            Log.error("Json parse failed", utils::path(filename), e.what());
            return false;
        }
    }

    return true;
}

bool asst::InfrastTask::parse_and_set_custom_config(const std::filesystem::path& path, int index)
{
    LogTraceFunction;

    if (!std::filesystem::exists(path) || !std::filesystem::is_regular_file(path)) {
        LogError << "custom infrast file does not exist:" << path;
        return false;
    }

    auto custom_json_opt = json::open(path, true, true);
    if (!custom_json_opt) {
        LogError << "failed to open json file:" << path;
        return false;
    }
    auto& custom_json = custom_json_opt.value();
    LogTrace << __FUNCTION__ << "| custom json:" << custom_json.to_string();

    auto& all_plans = custom_json.at("plans").as_array();
    if (index < 0 || index >= int(all_plans.size())) {
        LogError << "index is out of range, plans size:" << all_plans.size() << ", index:" << index;
        return false;
    }
    auto& cur_plan = all_plans.at(index);

    // 录入干员编组；保序容器，匹配顺序即此处的录入顺序
    std::vector<std::pair<std::string, std::vector<std::string>>> ori_operator_groups;
    if (auto opt = cur_plan.find<json::array>("groups")) {
        for (const auto& group_info : opt.value()) {
            std::vector<std::string> oper_group;
            for (const auto& oper_info : group_info.at("operators").as_array()) {
                oper_group.emplace_back(oper_info.as_string());
            }
            ori_operator_groups.emplace_back(group_info.at("name").as_string(), std::move(oper_group));
        }
    }

    const auto& preset_facilities = preset_facility_map();
    std::vector<infrast::CustomPresetQueueTarget> preset_targets;

    for (const auto& [facility, facility_info] : cur_plan.at("rooms").as_object()) {
        infrast::CustomFacilityConfig facility_config;
        const auto preset_facility_iter = preset_facilities.find(facility);
        int room_idx = 0;

        for (const auto& room_info : facility_info.as_array()) {
            infrast::CustomRoomConfig room_config;
            room_config.skip = room_info.get("skip", false);
            room_config.autofill = room_info.get("autofill", false);
            room_config.sort = room_info.get("sort", false);
            room_config.use_operator_groups = room_info.get("use_operator_groups", false);

            if (room_info.contains("preset_queue")) {
                if (preset_facility_iter == preset_facilities.cend()) {
                    LogWarn << __FUNCTION__ << "preset_queue is not supported for facility, ignore:" << facility;
                }
                else {
                    const auto& pq_val = room_info.at("preset_queue");
                    const auto pq_opt = parse_preset_queue_value(pq_val);
                    if (!pq_opt) {
                        LogWarn << __FUNCTION__ << "invalid preset_queue value, ignore:" << facility << room_idx
                                << pq_val.to_string();
                    }
                    else {
                        room_config.preset_queue = *pq_opt;
                        if (!room_config.skip && m_enabled_facilities.contains(preset_facility_iter->second)) {
                            preset_targets.emplace_back(
                                infrast::CustomPresetQueueTarget {
                                    .facility = preset_facility_iter->second,
                                    .index = room_idx,
                                    .preset_queue = room_config.preset_queue,
                                });
                        }
                    }
                }
            }

            static std::unordered_map<std::string, infrast::CustomRoomConfig::Product> ProductNames = {
                { "Battle Record", infrast::CustomRoomConfig::Product::BattleRecord },
                { "Pure Gold", infrast::CustomRoomConfig::Product::PureGold },
                { "Dualchip", infrast::CustomRoomConfig::Product::Dualchip },
                { "Originium Shard", infrast::CustomRoomConfig::Product::OriginiumShard },
                { "LMD", infrast::CustomRoomConfig::Product::LMD },
                { "Orundum", infrast::CustomRoomConfig::Product::Orundum },
            };
            std::string product = room_info.get("product", std::string());
            if (!product.empty()) {
                if (auto iter = ProductNames.find(product); iter != ProductNames.cend()) {
                    room_config.product = iter->second;
                }
                else {
                    // 兼容配置表先于 Core 更新，未知产物保留默认 Unknown，该房间照常换人但不校验、不更换产物
                    LogWarn << __FUNCTION__ << "Unknown product, keep as Unknown:" << product;
                }
            }

            // 设置干员
            if (auto opers_opt = room_info.find<json::array>("operators")) {
                for (const auto& oper_name : opers_opt.value()) {
                    std::string name = oper_name.as_string();
                    if (name.empty()) {
                        LogWarn << "operators.name is empty";
                        continue;
                    }
                    room_config.names.emplace_back(std::move(name));
                }
                if (room_config.use_operator_groups) {
                    // 将引用了的干员编组，装载到对应房间配置（按 groups 定义顺序）
                    // name数组此后可以作废
                    std::set<std::string> name_set;
                    name_set.insert(room_config.names.begin(), room_config.names.end());
                    std::ranges::for_each(
                        ori_operator_groups,
                        [name_set, &room_config](const std::pair<std::string, std::vector<std::string>>& pair) {
                            if (name_set.contains(pair.first)) {
                                // 拷贝而非移动：ori 是全计划共享的模板，后续房间还会引用同名组
                                room_config.operator_groups.emplace_back(pair.first, pair.second);
                            }
                        });
                    for (const auto& name : name_set) {
                        const auto defined = std::ranges::any_of(
                            room_config.operator_groups,
                            [&name](const std::pair<std::string, std::vector<std::string>>& pair) {
                                return pair.first == name;
                            });
                        if (!defined) {
                            LogWarn << __FUNCTION__ << " operator group not defined in groups: " << name;
                        }
                    }
                }
            }

            // 备选干员
            if (auto candidates_opt = room_info.find<json::array>("candidates")) {
                for (const auto& candidate_name : candidates_opt.value()) {
                    std::string name = candidate_name.as_string();
                    if (name.empty()) {
                        LogWarn << "operators.candidates is empty";
                        continue;
                    }
                    room_config.candidates.emplace_back(std::move(name));
                }
            }

            // 训练室的双槽位字段：operatorsA 为协助者候选池，operatorsB 为训练位干员候选池，仅训练室解析。
            // 与 is_room_config_without_intent 的空意图判定联动，必须只在训练室解析：
            // 其他设施误写这两个字段时不解析、trainee_names/assistant_names 恒空，误写房间仍判空意图保持原样；
            // 若无条件解析，空意图判定会把误写 operatorsA 的房间翻成 Shift，走默认算法整房换血
            if (facility == "training") {
                if (auto trainees_opt = room_info.find<json::array>("operatorsB")) {
                    for (const auto& trainee_name : trainees_opt.value()) {
                        std::string name = trainee_name.as_string();
                        if (name.empty()) {
                            LogWarn << "operatorsB.name is empty";
                            continue;
                        }
                        room_config.trainee_names.emplace_back(std::move(name));
                    }
                }
                if (auto assistants_opt = room_info.find<json::array>("operatorsA")) {
                    for (const auto& assistant_name : assistants_opt.value()) {
                        std::string name = assistant_name.as_string();
                        if (name.empty()) {
                            LogWarn << "operatorsA.name is empty";
                            continue;
                        }
                        room_config.assistant_names.emplace_back(std::move(name));
                    }
                }
            }
            facility_config.emplace_back(std::move(room_config));
            ++room_idx;
        }

        // 不同类型建筑配置
        if (facility == "control") {
            m_control_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "manufacture") {
            m_mfg_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "trading") {
            m_trade_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "power") {
            m_power_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "meeting") {
            m_reception_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "hire") {
            m_office_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "processing") {
            m_processing_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "dormitory") {
            m_dorm_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "training") {
            m_training_task_ptr->set_custom_config(facility_config);
        }
        else if (facility == "recycle") {
            m_recycle_task_ptr->set_custom_config(facility_config);
        }
        else {
            // 兼容游戏新增设施、配置表先于 MAA 适配的场景，不认识的设施类型直接跳过，不影响已知设施
            LogWarn << __FUNCTION__ << "unknown facility, skip:" << facility;
            continue;
        }
    }

    // 菲亚梅塔
    bool Fia_is_pre = false;
    do {
        auto Fia_opt = cur_plan.find<json::object>("Fiammetta");
        if (!Fia_opt) {
            break;
        }
        const auto& Fia_json = Fia_opt.value();
        bool enable = Fia_json.get("enable", true);
        if (!enable) {
            break;
        }
        std::string target = Fia_json.get("target", std::string());
        if (target.empty()) {
            LogWarn << "Fiammetta's target is unsetted or empty";
            break;
        }
        LogTrace << "Fiammetta's target:" << target;

        static const std::string FiaName = "菲亚梅塔";

        // 如果肥鸭在换班前就在宿舍的第二个位置，直接换并不会让她的技能生效（位置没变，还在第二个位置）
        // 所以强制给他换个顺序
        infrast::CustomFacilityConfig pre_facility_config(1);
        auto& pre_room_config = pre_facility_config.front();
        pre_room_config.names = { target };
        auto pre_task_ptr = std::make_shared<InfrastDormTask>(m_callback, m_inst, TaskType);
        pre_task_ptr->set_custom_config(std::move(pre_facility_config));
        // 只配 1 间但宿舍循环会跑满全部房间，越界 break 是正常终止，不发面向用户的未配置提示
        pre_task_ptr->set_suppress_unconfigured_notice(true);

        infrast::CustomFacilityConfig facility_config(1);
        auto& room_config = facility_config.front();
        room_config.names = { target, FiaName };
        room_config.sort = true;

        auto Fia_task_ptr = std::make_shared<InfrastDormTask>(m_callback, m_inst, TaskType);
        Fia_task_ptr->set_custom_config(std::move(facility_config));
        // 同上：单间配置跑满宿舍循环，越界为正常终止
        Fia_task_ptr->set_suppress_unconfigured_notice(true);

        if (Fia_json.get("order", "pre") != "post") {
            m_subtasks.insert(m_subtasks.begin(), { m_infrast_begin_task_ptr, pre_task_ptr, Fia_task_ptr });
            Fia_is_pre = true;
        }
        else {
            m_subtasks.insert(m_subtasks.end(), { pre_task_ptr, Fia_task_ptr, m_infrast_begin_task_ptr });
        }
    } while (false);

    if (!preset_targets.empty()) {
        m_preset_queue_task_ptr->set_targets(preset_targets);
        auto info_iter = std::ranges::find(m_subtasks, std::static_pointer_cast<AbstractTask>(m_info_task_ptr));
        if (info_iter != m_subtasks.end()) {
            m_subtasks.insert(std::next(info_iter), { m_preset_queue_task_ptr, m_infrast_begin_task_ptr });
        }
        else {
            m_subtasks.insert(m_subtasks.begin(), { m_infrast_begin_task_ptr, m_preset_queue_task_ptr });
        }
    }

    // 无人机
    do {
        auto drones_opt = cur_plan.find<json::object>("drones");
        if (!drones_opt) {
            break;
        }
        const auto& drones_json = drones_opt.value();
        bool enable = drones_json.get("enable", true);
        if (!enable) {
            break;
        }
        infrast::CustomDronesConfig drones_config;
        drones_config.index = drones_json.get("index", 1) - 1;
        drones_config.order = drones_json.get("order", "pre") == "post" ? infrast::CustomDronesConfig::Order::Post
                                                                        : infrast::CustomDronesConfig::Order::Pre;
        std::string room = drones_json.get("room", std::string());
        if (room.empty()) {
            LogWarn << "drones room is unsetted or empty";
            break;
        }
        else if (room != "trading" && room != "manufacture") {
            LogError << "error drones config, unknown room" << room;
            return false;
        }

        const std::string drone_facility = room == "trading" ? "Trade" : "Mfg";
        const bool drone_target_uses_preset = std::ranges::any_of(preset_targets, [&](const auto& target) {
            return target.facility == drone_facility && target.index == drones_config.index;
        });
        // Pre 无人机遇前置菲亚梅塔或目标房走前置预设切换时须先于两者执行，保住换班前加速语义
        const bool additional_advance_drones =
            drones_config.order == infrast::CustomDronesConfig::Order::Pre && (Fia_is_pre || drone_target_uses_preset);

        // 无人机和肥鸭同时为true时，优先使用无人机
        if (additional_advance_drones) {
            std::shared_ptr<InfrastProductionTask> drones_only_task_ptr = nullptr;
            if (room == "trading") {
                drones_only_task_ptr = std::make_shared<InfrastTradeTask>(m_callback, m_inst, TaskType);
            }
            else if (room == "manufacture") {
                drones_only_task_ptr = std::make_shared<InfrastMfgTask>(m_callback, m_inst, TaskType);
            }

            // 无人机失败不阻断后续预设切换与设施换班
            drones_only_task_ptr->set_ignore_error(true);
            drones_only_task_ptr->set_custom_config(
                infrast::CustomFacilityConfig(drones_config.index + 1, infrast::CustomRoomConfig { .skip = true }));
            drones_only_task_ptr->set_custom_drones_config(std::move(drones_config));
            // 只配到无人机目标间数，后续房间越界 break 是正常终止，不发面向用户的未配置提示
            drones_only_task_ptr->set_suppress_unconfigured_notice(true);
            m_subtasks.insert(m_subtasks.begin(), { m_infrast_begin_task_ptr, drones_only_task_ptr });
        }
        else {
            if (room == "trading") {
                m_trade_task_ptr->set_custom_drones_config(std::move(drones_config));
            }
            else if (room == "manufacture") {
                m_mfg_task_ptr->set_custom_drones_config(std::move(drones_config));
            }
        }
    } while (false);

    return true;
}

bool asst::InfrastTask::parse_and_set_preset_sync_config(const std::filesystem::path& path)
{
    LogTraceFunction;

    if (!std::filesystem::exists(path) || !std::filesystem::is_regular_file(path)) {
        LogError << __FUNCTION__ << "custom infrast file does not exist:" << path;
        return false;
    }

    auto custom_json_opt = json::open(path, true, true);
    if (!custom_json_opt) {
        LogError << __FUNCTION__ << "failed to open json file:" << path;
        return false;
    }
    const auto& custom_json = custom_json_opt.value();
    const auto& all_plans = custom_json.at("plans").as_array();

    const auto& preset_facilities = preset_facility_map();

    // key: (facility, room_index, preset_queue) -> operators，跨班次同房间同队列须名单一致
    std::map<std::tuple<std::string, int, int>, std::vector<std::string>> merged_targets;

    for (size_t plan_idx = 0; plan_idx < all_plans.size(); ++plan_idx) {
        const auto& plan = all_plans.at(plan_idx);
        const auto rooms_opt = plan.find<json::object>("rooms");
        if (!rooms_opt) {
            continue;
        }

        for (const auto& [facility_key, facility_info] : *rooms_opt) {
            const auto facility_iter = preset_facilities.find(facility_key);
            if (facility_iter == preset_facilities.cend()) {
                continue;
            }
            const std::string& facility_name = facility_iter->second;
            if (!m_enabled_facilities.contains(facility_name)) {
                continue;
            }

            if (!facility_info.is_array()) {
                LogError << __FUNCTION__ << "invalid facility rooms structure (expected array):" << facility_name;
                return false;
            }
            const size_t capacity = static_cast<size_t>(infrast_preset::facility_slot_capacity(facility_name));
            const auto& room_array = facility_info.as_array();
            for (size_t room_idx = 0; room_idx < room_array.size(); ++room_idx) {
                const auto& room_info = room_array.at(room_idx);
                if (!room_info.is_object()) {
                    LogError << __FUNCTION__ << "invalid room entry (expected object):" << facility_name << room_idx;
                    return false;
                }
                if (room_info.get("skip", false) || !room_info.contains("preset_queue")) {
                    continue;
                }

                const auto& pq_val = room_info.at("preset_queue");
                const auto pq_opt = parse_preset_queue_value(pq_val);
                if (!pq_opt) {
                    LogError << __FUNCTION__ << "invalid preset_queue value:" << facility_name << room_idx
                             << pq_val.to_string();
                    return false;
                }
                const int preset_queue = *pq_opt;

                // 仅写入严格固定名单；含编组、自动补人或候补干员的动态配置跳过，不写入游戏预设
                const bool use_groups = room_info.get("use_operator_groups", false);
                const bool autofill = room_info.get("autofill", false);
                const auto candidates_opt = room_info.find<json::array>("candidates");
                if (use_groups || autofill || (candidates_opt && !candidates_opt->empty())) {
                    LogInfo << __FUNCTION__ << "skip dynamic room config for preset sync:" << facility_name << room_idx
                            << "queue" << preset_queue;
                    continue;
                }

                if (!room_info.contains("operators") || room_info.at("operators").is_null()) {
                    continue;
                }
                if (!room_info.at("operators").is_array()) {
                    LogError << __FUNCTION__ << "invalid operators field (expected array):" << facility_name << room_idx
                             << "queue" << preset_queue;
                    return false;
                }
                const auto& opers = room_info.at("operators").as_array();
                if (opers.empty()) {
                    continue;
                }
                if (opers.size() > capacity) {
                    LogError << __FUNCTION__ << "operators count exceeds facility capacity:" << facility_name
                             << room_idx << "queue" << preset_queue << opers.size() << ">" << capacity;
                    return false;
                }

                std::vector<std::string> operators;
                operators.reserve(opers.size());
                std::set<std::string> unique_opers;
                for (const auto& oper_val : opers) {
                    if (!oper_val.is_string() || oper_val.as_string().empty()) {
                        LogError << __FUNCTION__ << "invalid empty operator name:" << facility_name << room_idx
                                 << "queue" << preset_queue;
                        return false;
                    }
                    const std::string& name = oper_val.as_string();
                    if (!unique_opers.emplace(name).second) {
                        LogError << __FUNCTION__ << "duplicate operator in preset queue:" << facility_name << room_idx
                                 << "queue" << preset_queue << name;
                        return false;
                    }
                    operators.emplace_back(name);
                }

                const auto key = std::make_tuple(facility_name, static_cast<int>(room_idx), preset_queue);
                if (auto iter = merged_targets.find(key); iter != merged_targets.end()) {
                    if (iter->second != operators) {
                        LogError << __FUNCTION__ << "conflicting operator rosters across plans:" << facility_name
                                 << room_idx << "queue" << preset_queue << "plan" << plan_idx;
                        return false;
                    }
                }
                else {
                    merged_targets.emplace(key, std::move(operators));
                }
            }
        }
    }

    if (merged_targets.empty()) {
        LogWarn << __FUNCTION__ << "no valid preset queue targets found to sync";
        return false;
    }

    std::vector<infrast::CustomPresetQueueSyncTarget> targets;
    targets.reserve(merged_targets.size());
    for (auto& [key, operators] : merged_targets) {
        targets.emplace_back(
            infrast::CustomPresetQueueSyncTarget {
                .facility = std::get<0>(key),
                .index = std::get<1>(key),
                .preset_queue = std::get<2>(key),
                .operators = std::move(operators),
            });
    }

    m_preset_sync_task_ptr->set_targets(std::move(targets));
    m_subtasks.clear();
    m_subtasks.emplace_back(m_infrast_begin_task_ptr);
    m_subtasks.emplace_back(m_preset_sync_task_ptr);
    return true;
}
