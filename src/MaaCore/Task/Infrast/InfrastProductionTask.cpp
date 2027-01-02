#include "InfrastProductionTask.h"
#include "InfrastScore.h"
#include "ReplenishOriginiumShardTaskPlugin.h"

#include <algorithm>
#include <array>
#include <ranges>

#include <calculator/calculator.hpp>

#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/InfrastConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Status.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Hasher.h"
#include "Vision/Infrast/InfrastOperImageAnalyzer.h"
#include "Vision/Matcher.h"
#include "Vision/MultiMatcher.h"
#include "Vision/OCRer.h"
#include "Vision/RegionOCRer.h"

asst::InfrastProductionTask& asst::InfrastProductionTask::set_drones_usage_from_params(std::string usage) noexcept
{
    m_drones_usage_from_params = std::move(usage);
    return *this;
}

std::string asst::InfrastProductionTask::get_drones_usage_from_params() const noexcept
{
    return m_drones_usage_from_params;
}

void asst::InfrastProductionTask::set_custom_drones_config(infrast::CustomDronesConfig drones_config)
{
    m_is_use_drones_from_custom = true;
    m_custom_drones_config = std::move(drones_config);
}

void asst::InfrastProductionTask::clear_custom_drones_config()
{
    m_is_use_drones_from_custom = false;
}

void asst::InfrastProductionTask::set_product(std::string product_name) noexcept
{
    m_product = std::move(product_name);

    {
        json::value callback_info = basic_info_with_what("ProductOfFacility");
        callback_info["details"]["product"] = m_product;
        // 该回调注册了插件 DronesForShamareTaskPlugin
        callback(AsstMsg::SubTaskExtraInfo, callback_info);
    }

    if (m_is_custom && current_room_config().product != infrast::CustomRoomConfig::Product::Unknown) {
        static const std::unordered_map<std::string, infrast::CustomRoomConfig::Product> ProductMap = {
            { "CombatRecord", infrast::CustomRoomConfig::Product::BattleRecord },
            { "PureGold", infrast::CustomRoomConfig::Product::PureGold },
            { "OriginStone", infrast::CustomRoomConfig::Product::OriginiumShard },
            { "Chip", infrast::CustomRoomConfig::Product::Dualchip },
            { "Money", infrast::CustomRoomConfig::Product::LMD },
            { "SyntheticJade", infrast::CustomRoomConfig::Product::Orundum },
        };
        if (auto iter = ProductMap.find(m_product); iter != ProductMap.cend()) {
            bool is_same_product = iter->second == current_room_config().product;
            if (!is_same_product) {
                json::value callback_info = basic_info_with_what("ProductIncorrect");
                callback_info["details"]["product"] = m_product;
                callback(AsstMsg::SubTaskExtraInfo, callback_info);
            }
            m_is_product_incorrect = !is_same_product;
        }
        else {
            m_is_product_incorrect = false;
        }
    }
}

bool asst::InfrastProductionTask::change_product()
{
    auto has_confirm_product_change_button = [&]() {
        Matcher confirm_analyzer(ctrler()->get_image());
        confirm_analyzer.set_task_info("ConfirmProductChange");
        return static_cast<bool>(confirm_analyzer.analyze());
    };

    auto run_change_task =
        [&](const std::string& task_name, const std::string& verify_task_name, const std::string& target_product_key) {
            constexpr int ProductChangeMaxTimes = 3;
            for (int retry = 0; retry < ProductChangeMaxTimes; ++retry) {
                if (retry != 0) {
                    cv::Mat image = ctrler()->get_image();
                    Matcher verify_analyzer(image);
                    verify_analyzer.set_task_info(verify_task_name);
                    if (verify_analyzer.analyze()) {
                        Matcher confirm_analyzer(image);
                        confirm_analyzer.set_task_info("ConfirmProductChange");
                        if (!confirm_analyzer.analyze()) {
                            return true;
                        }
                    }
                }

                // 只有切换流程和产物复核都通过，才上报 ProductChanged。
                if (!ProcessTask(*this, { task_name }).run()) {
                    Log.warn("change product failed", task_name, retry);
                    continue;
                }

                if (!ProcessTask(*this, { verify_task_name }).run()) {
                    Log.warn("product verification failed", verify_task_name, retry);
                    continue;
                }
                sleep(500); // verify 有500ms delay, 勉强覆盖网络响应动画，此处加余量
                // 匹配到了则说明未能正确点击确认按钮完成产物更换，需要重试
                if (has_confirm_product_change_button()) {
                    Log.warn("failed to confirm product change to target product", target_product_key, retry);
                    continue;
                }

                return true;
            }

            Log.warn("failed to change product to target product", target_product_key);
            json::value fail_info = basic_info_with_what("ProductChangeFail");
            callback(AsstMsg::SubTaskExtraInfo, fail_info);
            return false;
        };

    auto run_trade_order_task =
        [&](const std::string& task_name, const std::string& verify_task_name, const std::string& target_product_key) {
            constexpr int TradeOrderChangeMaxTimes = 3;
            for (int retry = 0; retry < TradeOrderChangeMaxTimes; ++retry) {
                if (retry != 0) {
                    Matcher verify_analyzer(ctrler()->get_image());
                    verify_analyzer.set_task_info(verify_task_name);
                    if (verify_analyzer.analyze()) {
                        return true;
                    }
                }

                if (!ProcessTask(*this, { task_name }).run()) {
                    Log.warn("change trade order failed", task_name, retry);
                    continue;
                }

                return true;
            }

            Log.warn("failed to change trade order to target order", target_product_key);
            json::value fail_info = basic_info_with_what("ProductChangeFail");
            callback(AsstMsg::SubTaskExtraInfo, fail_info);
            return false;
        };

    auto customProduct = current_room_config().product;
    switch (customProduct) {
    /*制造站的产品类型*/
    case infrast::CustomRoomConfig::Product::BattleRecord: {
        if (!run_change_task(
                "ChangeProductToMiddleBattleRecord",
                "VerifyProductChangedToBattleRecord",
                "MiddleBattleRecord")) {
            return false;
        }
        m_product = "CombatRecord";
        m_is_product_incorrect = false;
        json::value callback_info = basic_info_with_what("ProductChanged");
        callback_info["details"]["product"] = "MiddleBattleRecord";
        callback(AsstMsg::SubTaskExtraInfo, callback_info);
        break;
    }
    case infrast::CustomRoomConfig::Product::PureGold: {
        if (!run_change_task("ChangeProductToPureGold", "VerifyProductChangedToPureGold", "PureGold")) {
            return false;
        }
        m_product = "PureGold";
        m_is_product_incorrect = false;
        json::value callback_info = basic_info_with_what("ProductChanged");
        callback_info["details"]["product"] = "PureGold";
        callback(AsstMsg::SubTaskExtraInfo, callback_info);
        break;
    }
    case infrast::CustomRoomConfig::Product::OriginiumShard: {
        if (!run_change_task(
                "ChangeProductToOriginiumShard",
                "VerifyProductChangedToOriginiumShard",
                "OriginiumShard")) {
            return false;
        }
        m_product = "OriginStone";
        m_is_product_incorrect = false;
        json::value callback_info = basic_info_with_what("ProductChanged");
        callback_info["details"]["product"] = "OriginiumShard";
        callback(AsstMsg::SubTaskExtraInfo, callback_info);
        break;
    }
    case infrast::CustomRoomConfig::Product::Dualchip: {
        break;
    }
    /*贸易站的订单类型*/
    case infrast::CustomRoomConfig::Product::LMD: {
        if (!run_trade_order_task("ChangeToMoneyOrder", "VerifyTradeOrderChangedToMoney", "Money")) {
            return false;
        }
        m_product = "Money";
        m_is_product_incorrect = false;
        json::value callback_info = basic_info_with_what("ProductChanged");
        callback_info["details"]["product"] = "Money";
        callback(AsstMsg::SubTaskExtraInfo, callback_info);
        break;
    }
    case infrast::CustomRoomConfig::Product::Orundum: {
        if (!run_trade_order_task(
                "ChangeToSyntheticJadeFlagOrder",
                "VerifyTradeOrderChangedToSyntheticJade",
                "SyntheticJade")) {
            return false;
        }
        m_product = "SyntheticJade";
        m_is_product_incorrect = false;
        json::value callback_info = basic_info_with_what("ProductChanged");
        callback_info["details"]["product"] = "SyntheticJade";
        callback(AsstMsg::SubTaskExtraInfo, callback_info);
        break;
    }

    default: {
        break;
    }
    }
    return true;
}

bool asst::InfrastProductionTask::is_replenish_originium_shard_enabled() const
{
    if (facility_name() != "Mfg") {
        return false;
    }
    for (const auto& plugin : get_plugins()) {
        if (auto replenish = std::dynamic_pointer_cast<ReplenishOriginiumShardTaskPlugin>(plugin);
            replenish && replenish->get_enable()) {
            return true;
        }
    }
    return false;
}

std::optional<asst::infrast::RoomProduct>
    asst::InfrastProductionTask::recognized_preset_product(size_t room_index) const
{
    if (!m_task_data) {
        return std::nullopt;
    }
    const auto iter = m_task_data->preset_recognized_products.find({ facility_name(), static_cast<int>(room_index) });
    if (iter == m_task_data->preset_recognized_products.cend() || iter->second == infrast::RoomProduct::Unknown) {
        return std::nullopt;
    }
    return iter->second;
}

bool asst::InfrastProductionTask::can_skip_preset_room(size_t room_index) const
{
    if (!m_is_custom || m_inspect_only || room_index >= m_custom_config.size()) {
        return false;
    }

    const auto& room = m_custom_config.at(room_index);
    if (room.skip || room.preset_queue <= 0) {
        return false;
    }

    if (m_is_use_drones_from_custom && m_custom_drones_config.index == static_cast<int>(room_index)) {
        return false;
    }

    const auto recognized = recognized_preset_product(room_index);
    if (room.product != infrast::CustomRoomConfig::Product::Unknown) {
        if (!recognized || *recognized != room.product) {
            return false;
        }
    }

    // 开启源石碎片补货时，配置为源石碎片、弹窗识别为源石材料或未识别出产物的制造站均须进房以便触发补货插件
    if (is_replenish_originium_shard_enabled()) {
        if (room.product == infrast::CustomRoomConfig::Product::OriginiumShard || !recognized ||
            *recognized == infrast::RoomProduct::OriginiumShard) {
            return false;
        }
    }

    return true;
}

bool asst::InfrastProductionTask::try_skip_preset_only_facility()
{
    if (!m_is_custom || m_custom_config.empty() || m_inspect_only || m_is_use_drones_from_custom) {
        return false;
    }

    bool has_preset_room = false;
    for (size_t i = 0; i < m_custom_config.size(); ++i) {
        if (m_custom_config.at(i).skip) {
            continue;
        }
        if (can_skip_preset_room(i)) {
            has_preset_room = true;
            continue;
        }
        return false;
    }
    if (!has_preset_room) {
        return false;
    }

    const auto recognized_count = status()->get_number("NumOf" + facility_name());
    if (recognized_count && static_cast<size_t>(*recognized_count) > m_custom_config.size()) {
        m_cur_facility_index = static_cast<int>(m_custom_config.size());
        notify_rooms_not_configured();
    }
    LogInfo << __FUNCTION__ << "all rooms handled by preset_queue or skip with no in-room work, skip entering"
            << facility_name();
    return true;
}

bool asst::InfrastProductionTask::shift_facility_list()
{
    LogTraceFunction;
    if (!facility_list_detect() || need_exit()) {
        return false;
    }
    const auto tab_task_ptr = Task.get("InfrastFacilityListTab" + facility_name());

    for (; static_cast<size_t>(m_cur_facility_index) < m_facility_list_tabs.size(); ++m_cur_facility_index) {
        Rect tab = m_facility_list_tabs.at(m_cur_facility_index);
        if (need_exit()) {
            return false;
        }
        // rooms 数组短于实际房间数时，从未配置的第一个房间起不再换班，整设施发一条未配置提示
        if (m_is_custom && static_cast<size_t>(m_cur_facility_index) >= m_custom_config.size()) {
            notify_rooms_not_configured();
            break;
        }
        if (can_skip_preset_room(static_cast<size_t>(m_cur_facility_index))) {
            LogInfo << __FUNCTION__ << "preset room has no in-room work, skip tab:" << facility_name()
                    << m_cur_facility_index;
            continue;
        }
        if (m_cur_facility_index != 0) {
            callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("EnterFacility"));
        }

        // 最近总是出现设施没选中，导致干员放错房间，多点一次，观察一段时间。最好是改为图像识别是几号。
        sleep(tab_task_ptr->pre_delay);
        ctrler()->click(tab);
        sleep(tab_task_ptr->post_delay);

        sleep(tab_task_ptr->pre_delay);
        ctrler()->click(tab);
        sleep(tab_task_ptr->post_delay);

        // 上一个设施留有未执行的制造计划时，切换页签会被 ｢尚未执行新的制造计划｣ 弹窗拦下，确认离开后重新点击页签。
        // 该弹窗只可能由制造站的补货（确认按钮未弹或未被点中时）或换产物失败留下，贸易站与
        // 两者都没发生的轮次没有此弹窗，直接用 OCRer 探测前先按此收紧，避免整块 OCR 白跑；
        // 正常切换时没有弹窗，裸探测也避免 ProcessTask 未命中上报 SubTaskError
        bool plan_may_be_unexecuted = m_plan_may_be_unexecuted;
        if (facility_name() == "Mfg" && !plan_may_be_unexecuted) {
            for (const auto& plugin : get_plugins()) {
                if (auto replenish = std::dynamic_pointer_cast<ReplenishOriginiumShardTaskPlugin>(plugin)) {
                    plan_may_be_unexecuted = replenish->ran_this_run();
                    break;
                }
            }
        }
        if (plan_may_be_unexecuted) {
            OCRer leave_analyzer(ctrler()->get_image());
            leave_analyzer.set_task_info("InfrastUnexecutedPlanLeaveConfirm");
            if (leave_analyzer.analyze()) {
                LogWarn << __FUNCTION__ << "left facility with unexecuted production plan, index"
                        << m_cur_facility_index;
                const auto leave_task_ptr = Task.get("InfrastUnexecutedPlanLeaveConfirm");
                ctrler()->click(leave_task_ptr->specific_rect);
                sleep(leave_task_ptr->post_delay);
                sleep(tab_task_ptr->pre_delay);
                ctrler()->click(tab);
                sleep(tab_task_ptr->post_delay);
            }
        }

        /* 识别当前制造/贸易站有没有添加干员按钮，没有就不换班 */
        const auto image = ctrler()->get_image();
        Matcher add_analyzer(image);
        const auto add_task_ptr = Task.get("InfrastAddOperator" + facility_name() + m_work_mode_name);
        add_analyzer.set_task_info(add_task_ptr);
        if (!add_analyzer.analyze()) {
            LogError << "no add button, just continue";
            continue;
        }
        Rect add_button = add_analyzer.get_result().rect;
        auto& rect_move = add_task_ptr->rect_move;
        if (!rect_move.empty()) {
            add_button = add_button.move(rect_move);
        }

        MultiMatcher locked_analyzer(image);
        locked_analyzer.set_task_info("InfrastOperLocked" + facility_name());
        if (locked_analyzer.analyze()) {
            m_cur_num_of_locked_opers = static_cast<int>(locked_analyzer.get_result().size());
        }
        else {
            m_cur_num_of_locked_opers = 0;
        }

        // 自定义基建 Pre 无人机
        if (m_is_use_drones_from_custom && m_custom_drones_config.order == infrast::CustomDronesConfig::Order::Pre &&
            m_custom_drones_config.index == m_cur_facility_index) {
            use_drone();
        }

        // skip 在此处直接判定而非调用 check_room_shift_intent：该函数会连带判定空意图并发出通知，
        // 空意图房间须先完成下方产物识别与换产物再拦截（含 mfg_info 巡检轮，巡检轮现状不发该通知）
        if (m_is_custom && current_room_config().skip) {
            // skip 房间不换班，Post 无人机没有相对换班的时序意义，配置命中时照常使用
            LogInfo << "skip this room";
            try_use_custom_post_drone();
            continue;
        }

        /* 产物识别紧靠换产物/换人：`ProductOfFacility` 与 Replenish / Shamare（仅贸易）监听该时点，早于 Pre。
           可信度：须达到对应 InfrastFlag* 模板的 templThreshold，避免出现 ｢最高分仍不可靠｣ 却仍选
           all_products.at(0)｣ 。 */
        // 识别产物时添加守卫，对后续逻辑没有本质影响
        const auto image_facility_products = ctrler()->get_image();
        Matcher product_analyzer(image_facility_products);
        auto& all_products = InfrastData.get_facility_info(facility_name()).products;
        std::string best_product;
        double best_score = 0.0;
        for (const auto& product : all_products) {
            product_analyzer.set_task_info("InfrastFlag" + product);
            if (!product_analyzer.analyze()) {
                continue;
            }
            const double score = product_analyzer.get_result().score;
            if (score > best_score) {
                best_score = score;
                best_product = product;
            }
        }

        bool cur_product_detection_valid = false;
        std::string cur_product_for_non_custom_drone;
        if (!best_product.empty() && best_score > 0) {
            auto templ_ptr = Task.get<MatchTaskInfo>("InfrastFlag" + best_product);
            if (templ_ptr == nullptr) {
                LogWarn << __FUNCTION__ << "| missing product task config:" << "InfrastFlag" + best_product;
            }
            else {
                const double thresh =
                    templ_ptr->templ_thresholds.empty() ? TemplThresholdDefault : templ_ptr->templ_thresholds.front();
                if (best_score >= thresh) {
                    set_product(best_product);
                    cur_product_detection_valid = true;
                    cur_product_for_non_custom_drone = best_product;
                }
            }
        }

        if (!cur_product_detection_valid) {
            LogWarn << __FUNCTION__
                    << "| product unrecognized or weak match, skip unreliable product:" << facility_name() << "| index"
                    << m_cur_facility_index << "| best" << best_product << "| score" << best_score;
            m_product.clear();
            m_is_product_incorrect = false;
            cur_product_for_non_custom_drone.clear();
        }

        if (m_default_mode && m_task_data && facility_name() == "Mfg") {
            if (cur_product_detection_valid && m_product == "PureGold") {
                m_task_data->gold_station_indices.emplace(m_cur_facility_index);
            }
            else {
                m_task_data->gold_station_indices.erase(m_cur_facility_index);
            }
            m_task_data->gold_station_num = static_cast<int>(m_task_data->gold_station_indices.size());
        }

        if (m_inspect_only) {
            continue;
        }

        /*启用自定义基建时，如果产物不一致则直接更换产物*/
        if (m_is_custom && m_is_product_incorrect) {
            if (!change_product()) {
                // 产物失败只报错，不阻断换人，尽量保证干员心情和恢复轴按排班推进。
                // 产物计划可能已改但未确认执行，标记后切页签时仍探测未执行计划弹窗
                m_plan_may_be_unexecuted = true;
                LogWarn << "change_product failed after retries, proceed with staffing" << facility_name()
                        << m_cur_facility_index;
            }
            else {
                cur_product_for_non_custom_drone = m_product;
                cur_product_detection_valid = true;
            }
        }

        /* 进入干员选择页面 */
        if (!m_skip_shift) {
            // 产物与补货已在上方完成，空意图与 preset_queue 房间在此拦截选人并照常执行 Post 无人机
            if (check_room_shift_intent() != RoomShiftIntent::Shift) {
                try_use_custom_post_drone();
                continue;
            }

            ctrler()->click(add_button);
            sleep(add_task_ptr->post_delay);

            close_quick_formation_expand_role();

            // 如果是使用了编队组来排班
            // 全部编组不可用时，候补名单非空则照常走候补选人，仅无候补且无 autofill 时保持房间原样，
            // 退出选人界面后跳过该房间，不回落默认算法自动选人，避免拆走后续设施点名/编组指定的干员；
            // 识别失败不是排班计划内的降级，不启用候补，同样保持房间原样并上报原因；
            // need_exit 场景留给选人循环开头的既有检查中止
            if (current_room_config().use_operator_groups) {
                const GroupMatchResult group_match_result = match_operator_groups();
                if (group_match_result == GroupMatchResult::AllUnavailable &&
                    current_room_config().candidates.empty() && !current_room_config().autofill && !need_exit()) {
                    LogInfo << "all operator groups unavailable with no candidates or autofill, keep room unchanged"
                            << facility_name() << m_cur_facility_index;
                    click_return_button();
                    try_use_custom_post_drone();
                    continue;
                }
                if (group_match_result == GroupMatchResult::RecogFailed && !need_exit()) {
                    LogInfo << "failed to recognize operators for group matching, keep room unchanged"
                            << facility_name() << m_cur_facility_index;
                    json::value info = basic_info_with_what("CustomInfrastRoomGroupsMatchFailed");
                    info["details"]["reason"] = "recognition_failed";
                    callback(AsstMsg::SubTaskExtraInfo, info);
                    click_return_button();
                    try_use_custom_post_drone();
                    continue;
                }
            }

            bool selection_ready = false;
            bool room_kept_unchanged = false;
            for (int i = 0; i <= OperSelectRetryTimes; ++i) {
                if (need_exit()) {
                    return false;
                }

                if (is_use_custom_opers()) {
                    if (swipe_and_select_custom_opers(false, false, &room_kept_unchanged)) {
                        selection_ready = true;
                        break;
                    }
                    // 计划内不可用（纯候补全部在其他设施工作）已在函数内保持原样退出选人界面（不确认），
                    // 不再重试，跳出后跳过确认继续下一间，处置对齐编组全部不可用分支
                    if (room_kept_unchanged) {
                        break;
                    }
                    swipe_to_the_left_of_operlist();
                    continue;
                }

                // 常规算法从包括在班干员在内的完整列表里挑人，先把筛选恢复为“全部”
                if (!ensure_notstationed_filter_off()) {
                    return false;
                }
                if (m_all_available_opers.empty()) {
                    if (!opers_detect_with_swipe()) {
                        return false;
                    }
                    swipe_to_the_left_of_operlist();
                }
                else {
                    opers_detect();
                }

                optimal_calc();

                // 清空按钮放到识别完之后，现在通过切换职业栏来回到界面最左侧，先清空会导致当前设施里的人排到最后面
                click_clear_button();
                if (!opers_choose()) {
                    m_all_available_opers.clear();
                    swipe_to_the_left_of_operlist();
                    continue;
                }
                selection_ready = true;
                break;
            }
            if (room_kept_unchanged) {
                // 保持原样的房间跳过确认，Post 无人机不依赖换班结果，配置命中时照常使用，继续下一间
                try_use_custom_post_drone();
                continue;
            }
            if (!selection_ready) {
                restore_last_matched_group_opers();
                discard_pending_selection();
                return false;
            }
            if (!click_confirm_button()) {
                // 选人未生效即失败，编组可用集回补，重试轮该组仍可重新匹配；
                // 断点续跑从失败间接续，已成功房间不受影响
                restore_last_matched_group_opers();
                return false;
            }
            m_last_matched_group_opers.clear();
        }
        else if (m_skip_shift) {
            LogInfo << "skip shift in rotation mode";
        }

        // 自定义基建 Post 无人机（含空意图/编组失败保持原样的房间）
        if (!try_use_custom_post_drone() && !m_is_custom && cur_product_detection_valid &&
            cur_product_for_non_custom_drone == m_drones_usage_from_params && m_drones_usage_from_params != "_NotUse" &&
            m_drones_usage_from_params != "_Used") {
            if (use_drone()) {
                m_drones_usage_from_params = "_Used";
            }
        }
    }
    return true;
}

bool asst::InfrastProductionTask::opers_detect_with_swipe()
{
    LogTraceFunction;
    m_all_available_opers.clear();

    while (true) {
        if (need_exit()) {
            return false;
        }
        size_t num = opers_detect();
        Log.trace("opers_detect return", num);

        if (num == 0) {
            break;
        }

        // 异步在最后会多滑动一下，耽误的时间还不如用同步
        swipe_of_operlist();
    }

    if (!m_all_available_opers.empty()) {
        return true;
    }
    return false;
}

size_t asst::InfrastProductionTask::opers_detect()
{
    LogTraceFunction;
    const auto image = ctrler()->get_image();

    InfrastOperImageAnalyzer oper_analyzer(image);
    oper_analyzer.set_to_be_calced(InfrastOperImageAnalyzer::ToBeCalced::All);
    oper_analyzer.set_facility(facility_name());

    if (!oper_analyzer.analyze()) {
        return 0;
    }
    const auto& cur_all_opers = oper_analyzer.get_result();
    max_num_of_opers_per_page = (std::max)(max_num_of_opers_per_page, cur_all_opers.size());

    const int face_hash_thres = Task.get("InfrastOperFace")->special_params[0];
    const size_t pre_size = m_all_available_opers.size();
    for (const auto& cur_oper : cur_all_opers) {
        {
            std::string skills_str = "[";
            for (const auto& skill : cur_oper.skills) {
                skills_str += skill.id + ", ";
            }
            skills_str += "]";
            Log.trace(skills_str, "mood", cur_oper.mood_ratio, "threshold", m_mood_threshold);
        }
        // 心情过低的干员则不可用
        if (cur_oper.mood_ratio < m_mood_threshold) {
            //--cur_available_num;
            continue;
        }

        auto find_iter = std::ranges::find_if(m_all_available_opers, [&](const infrast::Oper& oper) -> bool {
            if (oper.skills != cur_oper.skills) {
                return false;
            }
            // 有可能是同一个干员，比一下hash
            int dist = Hasher::hamming(cur_oper.face_hash, oper.face_hash);
            Log.debug("opers_detect hash dist |", dist);
            return dist < face_hash_thres;
        });
        // 如果两个的hash距离过小，则认为是同一个干员，不进行插入
        if (find_iter != m_all_available_opers.cend()) {
            continue;
        }

        auto resolved_oper = cur_oper;

        // 技能集合无法唯一确定身份时，通过姓名确认具体干员。身份仍有歧义时只计算通用技能效果，
        // 不触发依赖具体干员的特殊加成和跨设施联动。
        if (m_default_mode && resolved_oper.operator_id.empty() &&
            (!resolved_oper.skills.empty() || facility_name() == "Control")) {
            resolve_operator_identity(resolved_oper);
        }

        if (resolved_oper.skills.empty()) {
            const bool swire = facility_name() == "Control" && resolved_oper.operator_id == "char_308_swire";
            if (!swire) {
                continue;
            }
        }

        if (!resolved_oper.operator_id.empty()) {
            Log.trace("infrastructure operator candidate", facility_name(), resolved_oper.operator_id);
        }
        m_all_available_opers.emplace_back(std::move(resolved_oper));
    }
    return m_all_available_opers.size() - pre_size;
}

bool asst::InfrastProductionTask::resolve_operator_identity(infrast::Oper& oper) const
{
    if (!oper.operator_id.empty()) {
        return true;
    }

    RegionOCRer name_analyzer(oper.name_img);
    const auto& replace_task = Task.get<OcrTaskInfo>("CharsNameOcrReplace");
    name_analyzer.set_replace(replace_task->replace_map, replace_task->replace_full);
    name_analyzer.set_bin_expansion(0);
    const auto name = name_analyzer.analyze();
    if (!name) {
        return false;
    }

    const std::string& operator_id =
        BattleData.get_first_id(battle::Role::Unknown, name->text, true).value_or(std::string());
    if (!infrast::operator_id_matches_candidates(oper.operator_ids, operator_id)) {
        if (!operator_id.empty()) {
            LogWarn << __FUNCTION__ << "infrastructure operator identity conflicts with skills" << name->text
                    << operator_id;
        }
        return false;
    }

    oper.operator_ids = { operator_id };
    oper.operator_id = operator_id;
    LogTrace << __FUNCTION__ << "infrastructure operator identity" << facility_name() << name->text << operator_id;
    return true;
}

bool asst::InfrastProductionTask::optimal_calc()
{
    LogTraceFunction;
    auto& facility_info = InfrastData.get_facility_info(facility_name());
    int cur_max_num_of_opers = facility_info.max_num_of_opers - m_cur_num_of_locked_opers;
    if (m_is_custom) {
        cur_max_num_of_opers -= current_room_config().selected;
    }
    if (cur_max_num_of_opers == 0) {
        Log.warn("no need select opers");
        m_optimal_combs.clear();
        return true;
    }

    if (m_default_mode) {
        infrast::ScoreContext context;
        context.facility = facility_name();
        context.product = m_product;
        context.slots = cur_max_num_of_opers;
        context.level = cur_max_num_of_opers;
        context.mood_threshold = m_mood_threshold;
        if (m_task_data) {
            context.dormitory_capacity = m_task_data->dormitory_capacity;
            context.dormitory_level_sum = m_task_data->dormitory_level_sum;
            context.gold_station_num = m_task_data->gold_station_num;
            context.trading_station_num = m_task_data->trading_station_num;
            context.power_station_num = m_task_data->power_station_num;
            context.virtual_power_station_num = m_task_data->virtual_power_station_num;
            context.total_station_level = m_task_data->total_station_level;
            context.workbench_num = m_task_data->workbench_num;
            context.selected_operator_ids = m_task_data->operator_ids;
        }
        context.use_pinus_sylvestris = m_pinus_sylvestris_enabled;
        context.use_perception_information = m_perception_information_enabled;
        context.use_worldly_plight = m_worldly_plight_enabled;
        context.use_abyssal_hunter = m_abyssal_hunter_enabled;

        std::vector<infrast::ScoreOper> score_opers;
        score_opers.reserve(m_all_available_opers.size());
        for (const auto& oper : m_all_available_opers) {
            infrast::ScoreOper score_oper;
            for (const auto& skill : oper.skills) {
                score_oper.skills.emplace(skill.id);
            }
            score_oper.operator_id = oper.operator_id;
            score_oper.face_hash = oper.face_hash;
            score_oper.mood_ratio = oper.mood_ratio;
            score_opers.emplace_back(std::move(score_oper));
        }
        infrast::append_abyssal_hunter_candidates(score_opers, context);

        const auto result = infrast::select_best_opers(score_opers, context);
        m_optimal_combs.clear();
        m_optimal_combs.reserve(result.indices.size());
        for (const size_t index : result.indices) {
            infrast::SkillsComb comb;
            if (index < m_all_available_opers.size()) {
                const auto& oper = m_all_available_opers.at(index);
                comb = efficient_regex_calc(oper.skills);
                comb.face_hash = oper.face_hash;
                comb.operator_ids = oper.operator_ids;
                comb.operator_id = oper.operator_id;
                comb.name_img = oper.name_img;
            }
            else {
                const auto& oper = score_opers.at(index);
                comb.operator_ids = { oper.operator_id };
                comb.operator_id = oper.operator_id;
                comb.desc = std::string(infrast::AbyssalHunterSkill);
            }
            m_optimal_combs.emplace_back(std::move(comb));
        }
        Log.info("infrastructure optimal score", facility_name(), result.score, "operators", result.indices.size());
        return true;
    }

    std::vector<infrast::SkillsComb> all_available_combs;
    all_available_combs.reserve(m_all_available_opers.size());
    for (auto&& oper : m_all_available_opers) {
        auto comb = efficient_regex_calc(oper.skills);
        comb.name_img = oper.name_img;
        all_available_combs.emplace_back(std::move(comb));
    }

    // 安全获取效率值的辅助函数
    auto get_efficient = [&](const infrast::SkillsComb& comb) -> double {
        auto iter = comb.efficient.find(m_product);
        return iter != comb.efficient.cend() ? iter->second : 0.0;
    };

    // 先把单个的技能按效率排个序，取效率最高的几个
    std::vector<infrast::SkillsComb> optimal_combs;
    optimal_combs.reserve(cur_max_num_of_opers);
    double max_efficient = 0;
    std::ranges::sort(all_available_combs, [&](const infrast::SkillsComb& lhs, const infrast::SkillsComb& rhs) -> bool {
        return get_efficient(lhs) > get_efficient(rhs);
    });

    for (const auto& comb : all_available_combs) {
        std::string skill_str;
        for (const auto& skill : comb.skills) {
            skill_str += skill.id + " ";
        }
        Log.trace(skill_str, get_efficient(comb));
    }

    std::unordered_map<std::string, int> skills_num;
    for (size_t i = 0; i != m_all_available_opers.size(); ++i) {
        const auto& comb = all_available_combs.at(i);

        bool out_of_num = false;
        for (auto&& skill : comb.skills) {
            if (skills_num[skill.id] >= skill.max_num) {
                out_of_num = true;
                break;
            }
        }
        if (out_of_num) {
            continue;
        }

        optimal_combs.emplace_back(comb);
        max_efficient += get_efficient(all_available_combs.at(i));

        for (auto&& skill : comb.skills) {
            ++skills_num[skill.id];
        }

        if (optimal_combs.size() >= static_cast<size_t>(cur_max_num_of_opers)) {
            break;
        }
    }

    {
        std::string log_str = "[ ";
        for (const auto& comb : optimal_combs) {
            log_str += comb.desc.empty() ? comb.skills.begin()->names.front() : comb.desc;
            log_str += "; ";
        }
        log_str += "]";
        LogTrace << __FUNCTION__ << "Single comb efficient" << max_efficient << ", skills:" << log_str;
    }

    // 需要选的人和当前房间最大人数不想等，组合就不启用。
    // 可能是房间等级没升满，或者是自定义配置提前选了几个人等
    if (cur_max_num_of_opers != facility_info.max_num_of_opers) {
        m_optimal_combs = std::move(optimal_combs);
        return true;
    }

    // 遍历所有组合，找到效率最高的
    auto& all_group = InfrastData.get_skills_group(facility_name());
    for (const infrast::SkillsGroup& group : all_group) {
        LogTrace << group.desc;
        auto cur_available_opers = all_available_combs;
        bool group_unavailable = false;
        std::vector<infrast::SkillsComb> cur_combs;
        cur_combs.reserve(cur_max_num_of_opers);
        double cur_efficient = 0;
        // 条件判断，不符合的直接过滤掉
        bool meet_condition = true;
        for (const auto& [cond, cond_value] : group.conditions) {
            auto cond_opt = status()->get_number(cond);
            if (!cond_opt) {
                continue;
            }
            // TODO：这里做成除了不等于，还可计算大于、小于等不同条件的
            int cur_value = static_cast<int>(cond_opt.value());
            if (cur_value != cond_value) {
                meet_condition = false;
                break;
            }
        }
        if (!meet_condition) {
            continue;
        }
        // necessary里的技能，一个都不能少
        // TODO necessary暂时没做hash校验。因为没有需要比hash的necessary干员（
        for (const infrast::SkillsComb& nec_skills : group.necessary) {
            auto find_iter = std::ranges::find_if(cur_available_opers, [&](const infrast::SkillsComb& arg) -> bool {
                return arg == nec_skills;
            });
            if (find_iter == cur_available_opers.cend()) {
                group_unavailable = true;
                break;
            }
            cur_combs.emplace_back(nec_skills);
            if (auto iter = nec_skills.efficient_regex.find(m_product); iter != nec_skills.efficient_regex.cend()) {
                auto calc_comb = efficient_regex_calc(nec_skills.skills);
                auto calc_iter = calc_comb.efficient.find(m_product);
                cur_efficient += calc_iter != calc_comb.efficient.cend() ? calc_iter->second : 0.0;
            }
            else {
                auto nec_iter = nec_skills.efficient.find(m_product);
                cur_efficient += nec_iter != nec_skills.efficient.cend() ? nec_iter->second : 0.0;
            }
            cur_available_opers.erase(find_iter);
        }
        if (group_unavailable) {
            continue;
        }
        // 排个序，因为产物不同，效率可能会发生变化，所以配置文件里默认的顺序不一定准确
        auto optional = group.optional;
        for (auto&& opt : optional) {
            if (auto iter = opt.efficient_regex.find(m_product); iter != opt.efficient_regex.cend()) {
                opt = efficient_regex_calc(opt.skills);
            }
        }

        std::ranges::sort(optional, [&](const infrast::SkillsComb& lhs, const infrast::SkillsComb& rhs) -> bool {
            auto lhs_iter = lhs.efficient.find(m_product);
            auto rhs_iter = rhs.efficient.find(m_product);
            double lhs_eff = lhs_iter != lhs.efficient.cend() ? lhs_iter->second : 0.0;
            double rhs_eff = rhs_iter != rhs.efficient.cend() ? rhs_iter->second : 0.0;
            return lhs_eff > rhs_eff;
        });

        // 可能有多个干员有同样的技能，所以这里需要循环找同一个技能，直到找不到为止
        for (const infrast::SkillsComb& opt : optional) {
            auto find_iter = cur_available_opers.cbegin();
            while (cur_combs.size() != static_cast<size_t>(cur_max_num_of_opers)) {
                find_iter =
                    std::find_if(find_iter, cur_available_opers.cend(), [&](const infrast::SkillsComb& arg) -> bool {
                        return arg == opt;
                    });
                if (find_iter != cur_available_opers.cend()) {
                    bool hash_matched = false;
                    if (opt.name_filter.empty()) {
                        hash_matched = true;
                    }
                    else {
                        RegionOCRer name_analyzer(find_iter->name_img);
                        name_analyzer.set_replace(
                            Task.get<OcrTaskInfo>("CharsNameOcrReplace")->replace_map,
                            Task.get<OcrTaskInfo>("CharsNameOcrReplace")->replace_full);
                        LogTrace << "Analyze name filter";
                        if (name_analyzer.analyze()) {
                            std::string name = name_analyzer.get_result().text;
                            hash_matched = std::ranges::find(opt.name_filter, name) != opt.name_filter.cend();
                        }
                        else {
                            hash_matched = false;
                        }
                    }
                    if (!hash_matched) {
                        ++find_iter;
                        continue;
                    }

                    cur_combs.emplace_back(opt);
                    auto opt_iter = opt.efficient.find(m_product);
                    cur_efficient += opt_iter != opt.efficient.cend() ? opt_iter->second : 0.0;
                    find_iter = cur_available_opers.erase(find_iter);
                }
                else {
                    break;
                }
            }
        }

        // 说明可选的没凑满人
        if (cur_combs.size() < static_cast<size_t>(cur_max_num_of_opers)) {
            // 允许外部的话，就把单个干员凑进来
            if (group.allow_external) {
                size_t substitutes = cur_max_num_of_opers - cur_combs.size();
                for (size_t index = 0; index < substitutes; ++index) {
                    const auto& comb = cur_available_opers.at(index);
                    cur_combs.emplace_back(comb);
                    auto comb_iter = comb.efficient.find(m_product);
                    cur_efficient += comb_iter != comb.efficient.cend() ? comb_iter->second : 0.0;
                }
            }
            else { // 否则这个组合人不够，就不可用了
                continue;
            }
        }
        {
            std::string log_str = "[ ";
            for (const auto& comb : cur_combs) {
                log_str += comb.desc.empty() ? comb.skills.begin()->names.front() : comb.desc;
                log_str += "; ";
            }
            log_str += "]";
            LogTrace << group.desc << "efficient" << cur_efficient << ", skills:" << log_str;
        }

        if (cur_efficient > max_efficient) {
            optimal_combs = std::move(cur_combs);
            max_efficient = cur_efficient;
        }
    }
    {
        std::string log_str = "[ ";
        for (const auto& comb : optimal_combs) {
            log_str += comb.desc.empty() ? comb.skills.begin()->names.front() : comb.desc;
            log_str += "; ";
        }
        log_str += "]";
        LogTrace << __FUNCTION__ << "optimal efficient" << max_efficient << ", skills:" << log_str;
    }

    m_optimal_combs = std::move(optimal_combs);

    return true;
}

size_t asst::InfrastProductionTask::select_abyssal_hunters(const std::vector<std::string>& operator_ids)
{
    LogTraceFunction;
    if (operator_ids.empty()) {
        return 0;
    }

    std::unordered_set<std::string> remaining(operator_ids.begin(), operator_ids.end());
    const auto& ocr_replace = Task.get<OcrTaskInfo>("CharsNameOcrReplace");
    size_t selected = 0;
    const auto& candidates = infrast::get_abyssal_hunter_candidates();

    const bool expanded = ProcessTask(*this, { "BattleQuickFormationExpandRole" }).set_retry_times(3).run();
    if (expanded) {
        constexpr std::array<battle::Role, 2> Roles = { battle::Role::Warrior, battle::Role::Sniper };
        for (const battle::Role role : Roles) {
            const std::string role_name = enum_to_string(role, true);
            const bool has_target = std::ranges::any_of(candidates, [&](const auto& candidate) {
                return candidate.role == role && remaining.contains(candidate.operator_id);
            });
            if (!has_target) {
                continue;
            }

            ProcessTask(*this, { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" })
                .set_retry_times(0)
                .run();
            const std::string task_name = "BattleQuickFormationRole-" + role_name;
            if (!ProcessTask(*this, { task_name }).set_retry_times(0).run()) {
                LogWarn << __FUNCTION__ << "failed to select abyssal hunter role" << role_name;
                continue;
            }
            sleep(200);

            for (int page = 0; page < 18 && !remaining.empty() && !need_exit(); ++page) {
                const auto image = ctrler()->get_image();
                InfrastOperImageAnalyzer oper_analyzer(image);
                oper_analyzer.set_to_be_calced(InfrastOperImageAnalyzer::ToBeCalced::Selected);
                if (oper_analyzer.analyze()) {
                    oper_analyzer.sort_by_loc();
                    for (const auto& oper : oper_analyzer.get_result()) {
                        RegionOCRer name_analyzer(oper.name_img);
                        name_analyzer.set_replace(ocr_replace->replace_map, ocr_replace->replace_full);
                        name_analyzer.set_bin_expansion(0);
                        const auto name = name_analyzer.analyze();
                        if (!name) {
                            continue;
                        }

                        const auto& oper_ids = BattleData.get_ids(battle::Role::Unknown, name->text);
                        const auto& operator_id = oper_ids.empty() ? "" : oper_ids.front();
                        const auto candidate = std::ranges::find_if(candidates, [&](const auto& info) {
                            return info.operator_id == operator_id && info.role == role;
                        });
                        if (candidate == candidates.end() || !remaining.contains(operator_id)) {
                            continue;
                        }

                        if (!oper.selected) {
                            ctrler()->click(oper.rect);
                            sleep(100);
                        }
                        stage_operator_selection(operator_id);
                        remaining.erase(operator_id);
                        ++selected;
                    }
                }

                const bool role_complete = std::ranges::none_of(candidates, [&](const auto& candidate) {
                    return candidate.role == role && remaining.contains(candidate.operator_id);
                });
                if (role_complete) {
                    break;
                }
                swipe_of_operlist();
            }
        }
    }
    else {
        LogWarn << __FUNCTION__ << "failed to expand role list for abyssal hunter selection";
    }

    ProcessTask(*this, { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" }).set_retry_times(0).run();
    close_quick_formation_expand_role();

    for (const auto& operator_id : remaining) {
        LogWarn << __FUNCTION__ << "abyssal hunter operator not found, skip" << operator_id;
    }
    return selected;
}

bool asst::InfrastProductionTask::opers_choose()
{
    LogTraceFunction;
    discard_pending_selection();
    bool has_error = false;

    auto& facility_info = InfrastData.get_facility_info(facility_name());
    int cur_max_num_of_opers = facility_info.max_num_of_opers - m_cur_num_of_locked_opers;

    const int face_hash_thres = Task.get("InfrastOperFace")->special_params[0];

    int count = 0;
    int swipe_times = 0;

    std::vector<std::string> abyssal_hunter_ids;
    std::erase_if(m_optimal_combs, [&](const infrast::SkillsComb& comb) {
        if (facility_name() != "Mfg" || !infrast::is_abyssal_hunter(comb.operator_id)) {
            return false;
        }
        abyssal_hunter_ids.emplace_back(comb.operator_id);
        return true;
    });

    while (!m_optimal_combs.empty()) {
        if (need_exit()) {
            return false;
        }
        const auto image = ctrler()->get_image();
        InfrastOperImageAnalyzer oper_analyzer(image);
        oper_analyzer.set_to_be_calced(InfrastOperImageAnalyzer::ToBeCalced::All);
        oper_analyzer.set_facility(facility_name());
        if (!oper_analyzer.analyze()) {
            return false;
        }
        oper_analyzer.sort_by_loc();

        // 这个情况一般是滑动/识别出错了，把所有的干员都滑过去了
        if (oper_analyzer.get_num_of_opers_with_skills() == 0) {
            if (!has_error) {
                has_error = true;
                // 倒回去再来一遍
                swipe_to_the_left_of_operlist();
                continue;
            }
            else {
                // 如果已经出过一次错了，那就可能不是opers_choose出错，而是之前的opers_detect出错了
                return false;
            }
        }
        auto cur_all_opers = oper_analyzer.get_result();
        LogTrace << __FUNCTION__ << "before mood filter, opers size:" << cur_all_opers.size();
        // 小于心情阈值的干员则不可用
        std::erase_if(cur_all_opers, [&](const infrast::Oper& rhs) -> bool {
            return rhs.mood_ratio < m_mood_threshold;
        });
        LogTrace << __FUNCTION__ << "after mood filter, opers size:" << cur_all_opers.size();
        for (auto opt_iter = m_optimal_combs.begin(); opt_iter != m_optimal_combs.end();) {
            LogTrace << __FUNCTION__ << "to find"
                     << (opt_iter->skills.empty() ? opt_iter->operator_id : opt_iter->skills.begin()->names.front());
            auto find_iter = std::ranges::find_if(cur_all_opers, [&](const infrast::Oper& lhs) -> bool {
                if (lhs.skills != opt_iter->skills) {
                    return false;
                }
                if (!opt_iter->face_hash.empty()) {
                    const int dist = Hasher::hamming(lhs.face_hash, opt_iter->face_hash);
                    LogDebug << __FUNCTION__ << "opers_choose | expected face hash dist" << dist;
                    if (dist >= face_hash_thres) {
                        return false;
                    }
                }
                if (opt_iter->name_filter.empty()) {
                    return true;
                }
                else {
                    RegionOCRer name_analyzer(lhs.name_img);
                    name_analyzer.set_replace(
                        Task.get<OcrTaskInfo>("CharsNameOcrReplace")->replace_map,
                        Task.get<OcrTaskInfo>("CharsNameOcrReplace")->replace_full);
                    LogTrace << __FUNCTION__ << "Analyze name filter";
                    if (!name_analyzer.analyze()) {
                        return false;
                    }
                    std::string name = name_analyzer.get_result().text;
                    return std::ranges::find(std::as_const(opt_iter->name_filter), name) !=
                           opt_iter->name_filter.cend();
                }
            });

            if (find_iter == cur_all_opers.cend()) {
                ++opt_iter;
                LogTrace << __FUNCTION__ << "not found in this page";
                continue;
            }
            LogTrace << __FUNCTION__ << "found in this page";
            // 这种情况可能是需要选择两个同样的技能，上一次循环选了一个，但是没有把滑出当前页面，本次又识别到了这个已选择的人
            if (find_iter->selected == true) {
                if (cur_max_num_of_opers != 1) {
                    cur_all_opers.erase(find_iter);
                    LogTrace << __FUNCTION__ << "skill matched, but it's selected, pass";
                    continue;
                }
                // 但是如果当前设施只有一个位置，即不存在“上次循环”的情况，说明是清除干员按钮没点到
            }
            else {
                ctrler()->click(find_iter->rect);
            }
            {
                auto avlb_iter = std::ranges::find_if(m_all_available_opers, [&](const infrast::Oper& lhs) -> bool {
                    int dist = Hasher::hamming(lhs.face_hash, find_iter->face_hash);
                    LogDebug << __FUNCTION__ << "opers_choose | face hash dist" << dist;
                    return dist < face_hash_thres;
                });
                if (avlb_iter != m_all_available_opers.cend()) {
                    stage_operator_selection(avlb_iter->operator_id);
                    m_all_available_opers.erase(avlb_iter);
                }
                else {
                    LogError << __FUNCTION__ << "opers_choose | not found oper";
                }
            }
            ++count;
            cur_all_opers.erase(find_iter);
            opt_iter = m_optimal_combs.erase(opt_iter);
        }
        if (m_optimal_combs.empty()) {
            break;
        }

        // 因为识别完了还要点击，所以这里不能异步滑动
        swipe_of_operlist();
        ++swipe_times;
    }

    if (swipe_times) {
        swipe_to_the_left_of_operlist(swipe_times + 1);
    }
    count += static_cast<int>(select_abyssal_hunters(abyssal_hunter_ids));
    LogTrace << __FUNCTION__ << "| count" << count << "cur_max_num_of_opers" << cur_max_num_of_opers;
    if (count < cur_max_num_of_opers) {
        // 这种情况可能是萌新，可用干员人数不足以填满当前设施
        callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("NotEnoughStaff"));
    }
    // 点两次排序，让已选干员排到最前面
    ProcessTask(*this, { "InfrastOperListTabSkillUnClicked" }).run();
    ProcessTask(*this, { "InfrastOperListTabWorkStatusUnClicked" }).run();
    return select_opers_review(current_room_config(), count);
}

bool asst::InfrastProductionTask::use_drone()
{
    std::string task_name = "DroneAssist" + facility_name();
    ProcessTask task_temp(*this, { task_name });
    return task_temp.run();
}

bool asst::InfrastProductionTask::try_use_custom_post_drone()
{
    if (m_is_use_drones_from_custom && m_custom_drones_config.order == infrast::CustomDronesConfig::Order::Post &&
        m_custom_drones_config.index == m_cur_facility_index) {
        return use_drone();
    }
    return false;
}

asst::infrast::SkillsComb
    asst::InfrastProductionTask::efficient_regex_calc(std::unordered_set<infrast::Skill> skills) const
{
    infrast::SkillsComb comb(std::move(skills));
    // 根据正则，计算当前干员的实际效率
    for (auto&& [product, formula] : comb.efficient_regex) {
        std::string cur_formula = formula;
        for (size_t pos = 0; pos != std::string::npos;) {
            pos = cur_formula.find('[', pos);
            if (pos == std::string::npos) {
                break;
            }
            size_t rp_pos = cur_formula.find(']', pos);
            if (rp_pos == std::string::npos) {
                break;
                // TODO 报错！
            }
            std::string status_key = cur_formula.substr(pos + 1, rp_pos - pos - 1);
            auto status_opt = status()->get_number(status_key);
            const int64_t status_value = status_opt ? status_opt.value() : 0;
            cur_formula.replace(pos, rp_pos - pos + 1, std::to_string(status_value));
        }

        int eff = calculator::eval(cur_formula);
        comb.efficient[product] = eff;
    }
    return comb;
}

bool asst::InfrastProductionTask::facility_list_detect()
{
    LogTraceFunction;
    m_facility_list_tabs.clear();

    const auto image = ctrler()->get_image();
    MultiMatcher mm_analyzer(image);

    mm_analyzer.set_task_info("InfrastFacilityListTab" + facility_name());

    auto result_opt = mm_analyzer.analyze();
    if (!result_opt) {
        return false;
    }
    sort_by_vertical_(*result_opt);
    const auto result = mm_analyzer.get_result();
    for (const auto& res : *result_opt) {
        m_facility_list_tabs.emplace_back(res.rect);
    }

    return true;
}
