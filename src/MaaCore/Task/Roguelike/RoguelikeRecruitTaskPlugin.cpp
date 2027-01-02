#include "RoguelikeRecruitTaskPlugin.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cmath>
#include <ranges>
#include <unordered_map>

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/OperBoxDataConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/Platform.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"
#include "Vision/RegionOCRer.h"
#include "Vision/Roguelike/RoguelikeRecruitImageAnalyzer.h"
#include "Vision/Roguelike/RoguelikeRecruitSupportAnalyzer.h"
#include "Vision/VisionHelper.h"

using namespace asst::battle::roguelike;

bool asst::RoguelikeRecruitTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    if (!RoguelikeConfig::is_valid_theme(m_config->get_theme())) {
        Log.error("Roguelike name doesn't exist!");
        return false;
    }
    const std::string roguelike_name = m_config->get_theme() + "@";
    const std::string& task = details.get("details", "task", "");
    std::string_view task_view = task;
    if (task_view.starts_with(roguelike_name)) {
        task_view.remove_prefix(roguelike_name.length());
    }
    if (task_view.ends_with("Roguelike@NextLevel") || task_view.ends_with("Roguelike@CloseInterview") ||
        task_view.starts_with("Roguelike@StrategyChange") || task_view.ends_with("Roguelike@MapPrepare-Ready") ||
        task_view.starts_with("Roguelike@Stages")) {
        m_initail_recruit = false;
    }

    if (msg == AsstMsg::SubTaskStart) {
        if (task_view.ends_with("Roguelike@RecruitMain")) {
            if (m_config->consume_start_recruit_handled()) {
                LogInfo << __FUNCTION__ << "| Start recruit already handled by custom start";
                return false;
            }
            m_voucher_screen_kind = VoucherScreenKind::RecruitMain;
            return true;
        }
        if (task_view.ends_with("Roguelike@RecruitOther")) {
            if (m_config->consume_start_recruit_handled()) {
                LogInfo << __FUNCTION__ << "| Start recruit already handled by custom start";
                return false;
            }
            m_voucher_screen_kind = VoucherScreenKind::RecruitOther;
            return true;
        }
        if (task_view.ends_with("Roguelike@GetDropSelectRecruit")) {
            m_voucher_screen_kind = VoucherScreenKind::GetDropSelectRecruit;
            return true;
        }
        if (task_view.ends_with("Roguelike@OperListScan")) {
            m_voucher_screen_kind = VoucherScreenKind::OperListScan;
            return true;
        }
        return false;
    }

    if (msg != AsstMsg::SubTaskCompleted) {
        return false;
    }

    if (task_view.ends_with("Roguelike@StartExplore")) {
        m_initail_recruit = true;
    }
    if (task_view.ends_with("Roguelike@EnterAfterRecruit")) {
        m_initail_recruit = false;
    }
    if (task_view.ends_with("Roguelike@ChooseOper")) {
        return true;
    }
    else {
        return false;
    }
}

bool asst::RoguelikeRecruitTaskPlugin::load_params(const json::value& params)
{
    m_blackflow_strategy = params.get("blackflow_strategy", std::string());
    m_squad = params.get("squad", std::string());
    m_collectible_squad = params.get("collectible_mode_squad", std::string());

    m_config->set_use_operbox_recruit(false);
    m_operbox_opers.clear();
    m_pending_plan.reset();
    m_voucher_screen_kind = VoucherScreenKind::None;
    m_oper_list_scanned = false;

    if (!params.get("use_operbox_recruit", false)) {
        return true;
    }
    if (m_config->get_mode() == RoguelikeMode::Squad) {
        Log.info(__FUNCTION__, "| monthly squad mode, skip operbox recruit");
        return true;
    }

    const std::string operbox_data_path = params.get("operbox_data_path", std::string());
    if (operbox_data_path.empty()) {
        Log.warn(
            __FUNCTION__,
            "| use_operbox_recruit enabled but operbox_data_path is empty, fallback to normal recruit");
        return true;
    }
    if (!OperBoxData.load(utils::path(operbox_data_path))) {
        Log.warn(__FUNCTION__, "| failed to load operbox data:", operbox_data_path, ", fallback to normal recruit");
        return true;
    }
    m_operbox_opers = OperBoxData.get_data();
    if (m_operbox_opers.empty()) {
        Log.warn(__FUNCTION__, "| operbox data is empty, fallback to normal recruit");
        return true;
    }
    m_config->set_use_operbox_recruit(true);
    Log.info(__FUNCTION__, "| use operbox recruit, oper count:", m_operbox_opers.size());
    return true;
}

std::unordered_set<std::string> asst::RoguelikeRecruitTaskPlugin::calculate_condition_oper(
    const RecruitPriorityOffset& condition,
    const std::unordered_map<std::string, RoguelikeOper>& chars_map)
{
    std::unordered_set<std::string> opers; // 符合这个策略组的干员
    for (const auto& [oper_name, oper_level] : chars_map) {
        if (condition.opers.contains(oper_name)) {
            opers.insert(oper_name);
        }
    }
    return opers;
}

bool asst::RoguelikeRecruitTaskPlugin::_run()
{
    LogTraceFunction;

    const VoucherScreenKind voucher_screen_kind = std::exchange(m_voucher_screen_kind, VoucherScreenKind::None);
    if (voucher_screen_kind == VoucherScreenKind::OperListScan) {
        return scan_oper_list();
    }
    if (voucher_screen_kind != VoucherScreenKind::None) {
        return run_voucher_screen(voucher_screen_kind);
    }

    ++m_recruit_count;

    auto& theme = m_config->get_theme();
    auto mode = m_config->get_mode();
    auto& squad = m_config->get_squad();
    auto difficulty = m_config->get_difficulty();

    if (theme == RoguelikeTheme::Sarkaz && mode == RoguelikeMode::Investment) {
        if (squad == "点刺成锭分队") {
            m_pending_plan.reset();
            ProcessTask(*this, { "Sarkaz@RoguelikeRecruit-GiveUp" }).run();
            return true;
        }
        if (squad == "蓝图测绘分队" && m_recruit_count > 1) {
            m_pending_plan.reset();
            lazy_recruit();
            return true;
        }
    }

    // 精二机械师保证了结构性原理，整局都不必打架，多招干员只会拖慢开局。刷等级指定了结局策略就不飞，照常招募；
    // 刷开局只看准备局，目标局按自己的开局配置招募。
    if (theme == RoguelikeTheme::BlackFlow && m_initail_recruit && m_recruit_count > 1 &&
        ((mode == RoguelikeMode::Exp && m_blackflow_strategy.empty()) || mode == RoguelikeMode::Investment ||
         (mode == RoguelikeMode::BlackFlowStartRun && m_config->get_run_for_collectible())) &&
        m_config->get_core_char() == "机械师" && (squad == "特勤分队" || squad == "堡垒战术分队") &&
        (m_config->get_start_roles() == "稳扎稳打" || m_config->get_start_roles() == "坚不可摧")) {
        m_pending_plan.reset();
        ProcessTask(*this, { "BlackFlow@RoguelikeRecruit-GiveUp" }).run();
        return true;
    }

    // 时光之末的特殊用法
    if (theme == RoguelikeTheme::JieGarden && squad == "指挥分队" && difficulty >= 3) {
        if (mode == RoguelikeMode::Investment ||
            (mode == RoguelikeMode::Collectible && m_config->get_run_for_collectible())) {
            if (m_config->get_skip_recruit_in_fast_pass()) {
                m_pending_plan.reset();
                ProcessTask(*this, { "JieGarden@RoguelikeRecruit-GiveUp" }).run();
                return true;
            }
        }
    }

    // 刷常乐节点保存路上招募券
    // 只在非开局招募时保存招募券
    if (theme == RoguelikeTheme::JieGarden && mode == RoguelikeMode::FindPlaytime && !m_initail_recruit) {
        bool ret = ProcessTask(*this, { "JieGarden@Roguelike@ReserveRecruitmentVoucher" }).run();
        if (ret) {
            // 判断当前界面是否存在尚未消失的确认招募按钮，等待其消失
            Matcher analyzer;
            analyzer.set_task_info("JieGarden@Roguelike@ChooseOperConfirm");
            for (int i = 0; i < 5; ++i) {
                analyzer.set_image(ctrler()->get_image());
                if (analyzer.analyze().has_value()) {
                    Log.info(__FUNCTION__, "| Waiting for confirm button to disappear...");
                    sleep(200);
                }
                else {
                    m_pending_plan.reset();
                    return true;
                }
            }
            // 没有消失的话就继续招募流程
            Log.warn(__FUNCTION__, "| Confirm button did not disappear in time, continue recruitment process.");
        }
    }

    if (m_initail_recruit) {
        // 开局指定招募：顺位无论成败都消耗，本次没招到则落入下方默认优先级遍历
        const RoguelikeStartOper* start_oper = m_config->get_current_start_oper();
        if (start_oper != nullptr) {
            const int max_refresh = Task.get("RoguelikeRefreshSupportBtnOcr")->special_params.front();
            const bool recruited = start_oper->use_support ? recruit_support_char(start_oper->name, max_refresh)
                                                           : recruit_own_char(start_oper->name);
            m_config->advance_start_oper_index();
            if (recruited) {
                m_starts_complete = true;
                m_pending_plan.reset();
                return true;
            }
        }
    }

    VoucherPickPlan plan;
    if (m_config->get_use_operbox_recruit()) {
        if (m_pending_plan.has_value()) {
            plan = *std::exchange(m_pending_plan, std::nullopt);
            LogInfo << __FUNCTION__ << "| OperBox plan target:" << plan.target_name
                    << "role:" << static_cast<int>(plan.role) << "promotion:" << plan.is_promotion
                    << "priority:" << plan.priority << "hope_cost:" << plan.hope_cost;
        }
        else {
            const std::string applied_voucher =
                std::exchange(m_config->status().pending_recruit_voucher, std::string());
            const std::optional<int> pending_hope =
                std::exchange(m_config->status().pending_recruit_hope, std::nullopt);
            if (!applied_voucher.empty()) {
                const auto hope_opt =
                    pending_hope.has_value() ? pending_hope : detect_current_hope(ctrler()->get_image());
                LogInfo << __FUNCTION__ << "| Pending voucher recruitment, voucher:" << applied_voucher
                        << "hope:" << (hope_opt.has_value() ? std::to_string(*hope_opt) : "unknown");
                const VoucherInfo voucher = parse_voucher_info(applied_voucher);
                const bool hope_ready = voucher.promotion_only || hope_opt.has_value();
                if (voucher.valid && !voucher.random_temp && hope_ready) {
                    const int hope = hope_opt.value_or(0);
                    const auto candidates = collect_operbox_candidates(m_recruit_count);
                    plan = pick_plan_for_voucher(voucher, candidates, hope);
                    LogInfo << __FUNCTION__ << "| Pending voucher plan, voucher:" << applied_voucher
                            << "target:" << plan.target_name << "promotion:" << plan.is_promotion
                            << "reserve:" << plan.fallback_reserve << "priority:" << plan.priority
                            << "cost:" << plan.hope_cost << "hope:" << hope;
                }
                else {
                    Log.warn(
                        __FUNCTION__,
                        "| Pending voucher cannot plan:",
                        applied_voucher,
                        "valid:",
                        voucher.valid,
                        "random_temp:",
                        voucher.random_temp,
                        "hope_detected:",
                        hope_opt.has_value(),
                        "fallback to legacy recruit");
                }
                notify_recruit_context({ applied_voucher }, hope_opt, plan.target_name);
            }
        }
    }
    else {
        m_config->status().pending_recruit_voucher.clear();
        m_config->status().pending_recruit_hope.reset();
    }

    bool team_full_without_rookie = m_config->status().team_full_without_rookie;
    const auto& chars_map = m_config->status().opers;

    // 月度干员随队入场，第一张券可能早于编队识别。确认精二前都要为晋升留希望。
    const std::optional<std::string> monthly_promotion_target = m_config->monthly_squad_promotion_target();
    const bool reserve_hope_for_monthly = monthly_promotion_target.has_value();
    if (reserve_hope_for_monthly) {
        LogInfo << __FUNCTION__ << "reserve hope for monthly squad operator:" << *monthly_promotion_target;
    }

    update_team_status(m_recruit_count);

    // 候选干员
    std::vector<RoguelikeRecruitInfo> recruit_list;

    // 干员名字的识别位置
    std::unordered_map<std::string, Rect> last_oper_rects;

    int SwipeTimes = Task.get("RoguelikeRecruitSwipeMaxTime")->max_times;
    int i = 0;
    std::unordered_set<std::string> pre_oper_names;

    // 开始识别前先往前翻两页，是方舟的bug，有可能进招募界面时不是从最左边开始
    swipe_to_the_left_of_operlist();

    bool temp_recruit_exist = false; // 检测是否存在临时招募
    auto image = ctrler()->get_image();
    Matcher temp_recruit_analyzer(image);
    temp_recruit_analyzer.set_task_info("Roguelike@TempRecruitFlag");
    temp_recruit_exist = temp_recruit_analyzer.analyze().has_value();
    Log.trace(__FUNCTION__, "temp_recruit_exist", temp_recruit_exist);

    // 翻页找出所有候选干员
    for (; i != SwipeTimes; ++i) {
        if (need_exit()) {
            return false;
        }
        image = ctrler()->get_image();
        RoguelikeRecruitImageAnalyzer analyzer(image);
        if (!analyzer.analyze()) {
            Log.trace(__FUNCTION__, "| Page", i, "recruit list analyse failed");
            // 还没滑动就识别失败，通常是招募界面为空，视为招募成功并退出
            if (i == 0 && !reserve_hope_for_monthly) {
                return true;
            }
            // 已经滑动过，识别失败可能是干员不可选
            break;
        }

        std::unordered_set<std::string> oper_names;
        const auto& oper_list = analyzer.get_result();
        if (reserve_hope_for_monthly) {
            const auto promotion = std::ranges::find_if(oper_list, [&](const auto& oper) {
                return oper.name == *monthly_promotion_target && oper.elite == 2;
            });
            if (promotion != oper_list.end()) {
                LogInfo << __FUNCTION__ << "promote monthly squad operator:" << promotion->name;
                select_oper(*promotion);
                return true;
            }
        }
        if (!plan.target_name.empty()) {
            const auto target = std::ranges::find_if(oper_list, [&](const auto& oper) {
                return oper.name == plan.target_name && (!plan.is_promotion || oper.elite == 2);
            });
            if (target != oper_list.end()) {
                LogInfo << __FUNCTION__ << "| OperBox target found:" << target->name;
                select_oper(*target);
                return true;
            }
        }
        bool stop_swipe = false;
        const auto& owned_collection = m_config->status().collections;

        int max_oper_x = 0;
        for (const auto& oper_info : oper_list) {
            oper_names.emplace(oper_info.name);

            max_oper_x = std::max(max_oper_x, oper_info.rect.x);
            // 查询上次识别位置
            const auto& rect_it = last_oper_rects.find(oper_info.name);
            if (rect_it == last_oper_rects.cend()) {
                last_oper_rects.emplace(oper_info.name, oper_info.rect);
            }
            else {
                const auto x_offset = abs(rect_it->second.x - oper_info.rect.x);
                const auto y_offset = abs(rect_it->second.y - oper_info.rect.y);

                // 偏移低于阈值，代表划动没有效果，已经到达屏幕最右侧
                if (x_offset < 20 && y_offset < 5) {
                    stop_swipe = true;
                    Log.trace(
                        __FUNCTION__,
                        "| Page",
                        i,
                        "oper",
                        oper_info.name,
                        "last rect:",
                        rect_it->second.to_string(),
                        "current rect:",
                        oper_info.rect.to_string(),
                        " - stop swiping");
                    break;
                }

                rect_it->second = oper_info.rect;
            }

            // 查询招募配置
            const auto& recruit_info = RoguelikeRecruit.get_oper_info(m_config->get_theme(), oper_info.name);
            int priority = 0;

            // 查询编队是否已持有该干员
            if (const auto& char_opt = chars_map.find(oper_info.name); char_opt != chars_map.end()) {
                // 干员已在编队中，又出现在招募列表，只有待晋升和预备干员两种情况
                if (recruit_info.is_alternate) {
                    // 预备干员可以重复招募，但是最好不要重复招募预备干员占用编队位置
                    priority = recruit_info.recruit_priority_when_team_full;
                }
                else {
                    // 干员待晋升
                    priority = team_full_without_rookie ? recruit_info.promote_priority_when_team_full
                                                        : recruit_info.promote_priority;
                    if (temp_recruit_exist) { // 临时招募干员的进阶优先级略微提高
                        priority += 150;
                        temp_recruit_exist = false;
                    }
                    if (oper_info.elite < 2) { // 若未精二，则晋升无意义
                        priority = 0;
                    }
                }
            }
            else {
                // 干员待招募，检查练度
                if (oper_info.elite == 2) {
                    // TODO: 招募时已精二 (随机提升或对应分队) => promoted_priority
                    priority = team_full_without_rookie ? recruit_info.recruit_priority_when_team_full +
                                                              recruit_info.promote_priority_when_team_full
                                                        : recruit_info.recruit_priority + recruit_info.promote_priority;
                }
                else if (oper_info.elite == 1 && (oper_info.level >= 55 || oper_info.level == 0)) {
                    // 精一55级以上
                    // 等级是 0 一般是识别错了，多发生于外服，一般都是一错全错，先凑合着招一个吧，比不招人强 orz
                    priority = team_full_without_rookie ? recruit_info.recruit_priority_when_team_full
                                                        : recruit_info.recruit_priority;
                }
                else {
                    // 精一55级以下，默认不招募
                    Log.trace(
                        __FUNCTION__,
                        "| Ignored low level oper:",
                        oper_info.name,
                        oper_info.elite,
                        oper_info.level);

                    // REFACTOR ME: 不招募情况没有对 oper_list 进行处理
                    // 若遇到 offset ，最终 priority 可能为正，会导致练度不够也招募 @Daydreamer114 @Saratoga-Official
                    priority -= 114'514;
                }

                if (temp_recruit_exist && !oper_info.name.starts_with("预备干员")) {
                    // 临时招募干员具有极高抓取优先级，但是在编队时会占用前面的位置
                    priority += 600;
                    temp_recruit_exist = false;
                }

                if (!recruit_info.is_alternate) {
                    for (const auto& priority_offset : recruit_info.recruit_priority_offsets) {
                        std::unordered_set<std::string> opers = // 符合这个策略组的干员
                            calculate_condition_oper(priority_offset, chars_map);
                        if (priority_offset.is_less) {
                            if (int(opers.size()) <= priority_offset.threshold) {
                                priority += priority_offset.offset;
                            }
                        }
                        else {
                            if (int(opers.size()) >= priority_offset.threshold) {
                                priority += priority_offset.offset;
                            }
                        }
                    }
                    for (const auto& priority_offset : recruit_info.collection_priority_offsets) {
                        auto iter =
                            std::find(owned_collection.begin(), owned_collection.end(), priority_offset.collection);
                        if (iter != owned_collection.end()) {
                            priority += priority_offset.offset;
                        }
                    }
                    if (!m_starts_complete) {
                        if (!recruit_info.is_start) {
                            priority -= 1000;
                        }
                    }
                    else if (!m_team_complete) {
                        if (!recruit_info.is_key) {
                            priority -= 1000;
                        }
                    }
                }
            }

            if (reserve_hope_for_monthly && !is_zero_hope_recruit(oper_info.name)) {
                continue;
            }

            // 优先级为0，可能练度不够被忽略
            if (priority <= 0) {
                continue;
            }

            // 添加到候选名单
            auto existing_it = std::ranges::find_if(recruit_list, [&](const RoguelikeRecruitInfo& pri) -> bool {
                return pri.name == recruit_info.name;
            });
            if (existing_it == recruit_list.cend()) {
                RoguelikeRecruitInfo info;
                info.name = recruit_info.name;
                info.priority = priority;
                info.is_alternate = recruit_info.is_alternate;
                info.page_index = i;
                recruit_list.emplace_back(info);
            }
            Log.info(__FUNCTION__, "| Operator", recruit_info.name, "priority:", priority);
        }

        Log.info(__FUNCTION__, "| Page", i, "oper list:", oper_names);

        if (stop_swipe) {
            break;
        }

        // 每列4个干员，未滑动时可以显示2列，滑动后至少可以显示1列
        const size_t oper_count = oper_list.size();
        if ((i == 0 && oper_count < 8) || (oper_count != 4 && oper_count != 8)) {
            Log.trace(__FUNCTION__, "| Page", i, "oper count:", oper_count, "- stop swiping");
            break;
        }
        if (pre_oper_names == oper_names) {
            Log.trace(__FUNCTION__, "| Oper list not changed, stop swiping");
            break;
        }
        pre_oper_names = std::move(oper_names);

        // 向右滑动
        Log.trace(__FUNCTION__, "| Page", i, "oper count:", oper_count, "- continue swiping");
        slowly_swipe(false, max_oper_x - 200);
        sleep(Task.get("RoguelikeCustom-HijackCoChar")->post_delay);
    }

    if (!plan.target_name.empty()) {
        LogWarn << __FUNCTION__
                << "| Preferred target not found or unselectable, fallback to normal recruit:" << plan.target_name;
        notify_recruit_target_fallback(plan.target_name);
    }

    bool recruited = false;
    auto recruit_oper = [&](const battle::roguelike::Recruitment& info) {
        select_oper(info);
        recruited = true;
    };

    // 没有候选干员，进入后备逻辑
    if (recruit_list.empty()) {
        Log.trace(__FUNCTION__, "| No oper in recruit list.");
        if (reserve_hope_for_monthly) {
            return true; // 本券没有可选目标，放弃招募，保留晋升希望。
        }

        // 如果划动过，先划回最左边
        if (i != 0) {
            swipe_to_the_left_of_operlist(i + 1);
        }

        image = ctrler()->get_image();
        RoguelikeRecruitImageAnalyzer analyzer(image);
        if (!analyzer.analyze()) {
            Log.error(__FUNCTION__, "| Random recruitment analyse failed");
            return false;
        }

        const auto& oper_list = analyzer.get_result();

        // 可能有临时招募的精二的，不要白不要
        for (const auto& info : oper_list) {
            if (info.elite != 2) {
                continue;
            }
            Log.trace(__FUNCTION__, "| Choose temporary recruitment elite 2:", info.name, info.elite, info.level);
            recruit_oper(info);
            return true;
        }

        //// 仍然没选，随便选个精一 50 以上的
        // for (const auto& info : oper_list) {
        //     if (info.elite == 0 || (info.elite == 1 && info.level < 50)) {
        //         continue;
        //     }
        //     Log.trace(__FUNCTION__, "| Choose random elite 1:", info.name, info.elite, info.level);
        //     recruit_oper(info);
        //     return true;
        // }

        Log.trace(__FUNCTION__, "| Did not choose oper");
        return true;
    }

    // 选择优先级最高的干员
    auto selected_oper =
        std::ranges::max_element(recruit_list, std::less {}, std::mem_fn(&RoguelikeRecruitInfo::priority));
    if (selected_oper == recruit_list.cend()) {
        Log.trace(__FUNCTION__, "| No opers in recruit list.");
        return false;
    }

    std::string char_name = selected_oper->name;
    Log.trace(
        __FUNCTION__,
        "| Top priority oper:",
        char_name,
        selected_oper->priority,
        "page",
        selected_oper->page_index,
        "/",
        i);

    // 滑动方向
    // 页码大于一半: 从右往左划动
    // 页码小于一半: 划回最左边再往右
    bool is_rtl = false;

    // 如果划动过，判断目标角色离哪个方向更近
    if (i != 0) {
        is_rtl = (selected_oper->page_index * 2) >= i;
        if (!is_rtl) {
            // 从左往右需要先划回最左边
            swipe_to_the_left_of_operlist(i + 1);
        }
    }

    return recruit_appointed_char(char_name, is_rtl);
}

bool asst::RoguelikeRecruitTaskPlugin::scan_oper_list()
{
    LogTraceFunction;

    if (!m_config->get_use_operbox_recruit()) {
        LogTrace << __FUNCTION__ << "| operbox recruit disabled, skip oper list scan";
        return true;
    }
    if (m_oper_list_scanned) {
        return true;
    }
    if (!m_config->status().opers.empty()) {
        LogInfo << __FUNCTION__ << "| Operators already known, skip oper list scan";
        m_oper_list_scanned = true;
        return true;
    }

    const auto hit = get_hit_detail<Matcher::Result>();
    if (hit == nullptr) {
        LogWarn << __FUNCTION__ << "| Oper list button hit detail is missing";
        return true;
    }

    ctrler()->click(hit->rect);

    bool opened = false;
    for (int i = 0; i != 5 && !opened; ++i) {
        sleep(300);
        Matcher matcher(ctrler()->get_image());
        matcher.set_task_info("Roguelike@OperListClose");
        opened = matcher.analyze().has_value();
    }
    if (!opened) {
        LogWarn << __FUNCTION__ << "| Oper list did not open";
        return true;
    }

    swipe_to_the_left_of_operlist();

    const int SwipeTimes = Task.get("RoguelikeRecruitSwipeMaxTime")->max_times;
    std::unordered_map<std::string, Rect> last_oper_rects;
    std::unordered_set<std::string> pre_oper_names;
    int i = 0;
    for (; i != SwipeTimes; ++i) {
        if (need_exit()) {
            return false;
        }
        const auto image = ctrler()->get_image();
        RoguelikeRecruitImageAnalyzer analyzer(image);
        if (!analyzer.analyze_oper_list()) {
            Log.trace(__FUNCTION__, "| Page", i, "oper list analyse failed");
            break;
        }

        const auto& oper_list = analyzer.get_result();
        std::unordered_set<std::string> oper_names;
        bool stop_swipe = false;
        int max_oper_x = 0;

        for (const auto& oper_info : oper_list) {
            oper_names.emplace(oper_info.name);
            max_oper_x = std::max(max_oper_x, oper_info.rect.x);

            const auto& rect_it = last_oper_rects.find(oper_info.name);
            if (rect_it == last_oper_rects.cend()) {
                last_oper_rects.emplace(oper_info.name, oper_info.rect);
            }
            else {
                const int x_offset = abs(rect_it->second.x - oper_info.rect.x);
                const int y_offset = abs(rect_it->second.y - oper_info.rect.y);
                if (x_offset < 20 && y_offset < 5) {
                    stop_swipe = true;
                    Log.trace(__FUNCTION__, "| Page", i, "oper", oper_info.name, "did not move, stop swiping");
                    break;
                }
                rect_it->second = oper_info.rect;
            }

            if (!m_config->status().opers.contains(oper_info.name)) {
                LogInfo << __FUNCTION__ << "| Record oper:" << oper_info.name << "elite:" << oper_info.elite
                        << "level:" << oper_info.level;
            }
            m_config->status().opers[oper_info.name] = { .elite = oper_info.elite, .level = oper_info.level };
        }

        LogInfo << __FUNCTION__ << "| Page" << i << "oper list:" << oper_names;

        if (stop_swipe) {
            break;
        }

        const size_t oper_count = oper_list.size();
        if ((i == 0 && oper_count < 8) || (oper_count != 4 && oper_count != 8)) {
            Log.trace(__FUNCTION__, "| Page", i, "oper count:", oper_count, "- stop swiping");
            break;
        }
        if (pre_oper_names == oper_names) {
            Log.trace(__FUNCTION__, "| Oper list not changed, stop swiping");
            break;
        }
        pre_oper_names = std::move(oper_names);

        Log.trace(__FUNCTION__, "| Page", i, "oper count:", oper_count, "- continue swiping");
        slowly_swipe(false, max_oper_x - 200);
        sleep(Task.get("RoguelikeCustom-HijackCoChar")->post_delay);
    }

    m_oper_list_scanned = true;
    ProcessTask(*this, { "Roguelike@OperListClose" }).run();
    return true;
}

void asst::RoguelikeRecruitTaskPlugin::reset_in_run_variables()
{
    m_recruit_count = 0;
    m_starts_complete = false;
    m_team_complete = false;
    m_pending_plan.reset();
    m_voucher_screen_kind = VoucherScreenKind::None;
    m_oper_list_scanned = false;
    m_config->reset_start_oper_index();
}

bool asst::RoguelikeRecruitTaskPlugin::lazy_recruit()
{
    LogTraceFunction;

    ProcessTask(*this, { "RoguelikeRecruitLazyClick1" }).run();
    return true;
}

bool asst::RoguelikeRecruitTaskPlugin::recruit_appointed_char(const std::string& char_name, bool is_rtl)
{
    LogTraceFunction;
    // 最大滑动次数
    int SwipeTimes = Task.get("RoguelikeRecruitSwipeMaxTime")->max_times;
    std::unordered_set<std::string> pre_oper_names;
    bool has_been_same = false;
    int i = 0;
    // 是否凹直升
    bool start_with_elite_two = m_config->get_start_with_elite_two();
    bool only_start_with_elite_two = m_config->get_only_start_with_elite_two();

    for (; i != SwipeTimes; ++i) {
        if (need_exit()) {
            return false;
        }
        auto image = ctrler()->get_image();
        RoguelikeRecruitImageAnalyzer analyzer(image);

        int max_oper_x = 700;
        // 只处理识别成功的情况，失败(无任何结果)时继续滑动
        if (analyzer.analyze()) {
            const auto& chars = analyzer.get_result();
            max_oper_x = std::ranges::max(chars | std::views::transform([&](const auto& x) { return x.rect.x; }));
            auto it = std::ranges::find_if(chars, [&](const battle::roguelike::Recruitment& oper) -> bool {
                return oper.name == char_name;
            });

            std::unordered_set<std::string> oper_names;
            std::ranges::transform(
                chars,
                std::inserter(oper_names, oper_names.end()),
                std::mem_fn(&battle::roguelike::Recruitment::name));
            Log.info(__FUNCTION__, "| Oper list:", oper_names);

            if (it != chars.cend()) {
                // !get_run_for_collectible() 即当前没有在烧开水/水已经烧好了
                // 需要凹直升且，要么已经烧好了水，要么只需要凹直升不需要烧水
                // 凹直升只对第一位招募的干员生效
                if (start_with_elite_two && (!m_config->get_run_for_collectible() || only_start_with_elite_two) &&
                    m_recruit_count == 1) {
                    if (it->elite == 2) {
                        if (m_config->get_first_floor_foldartal()) {
                            select_oper(*it); // 放心选择精二，之后还要继续凹密文板
                        }
                        else {
                            m_task_ptr->set_enable(false); // 仅当之后没有东西要凹了才停止
                        }
                    }
                    else {
                        // 非只凹直升时，重新烧水
                        if (!only_start_with_elite_two) {
                            m_config->set_run_for_collectible(true);
                        }
                        m_control_ptr->exit_then_stop();
                    }
                }
                else {
                    select_oper(*it);
                }
                return true;
            }
            if (pre_oper_names == oper_names) {
                if (has_been_same) {
                    Log.trace(__FUNCTION__, "| Oper list not changed for three times, stop swiping");
                    break;
                }
                else {
                    has_been_same = true;
                }
            }
            else {
                has_been_same = false;
                pre_oper_names = std::move(oper_names);
            }
        }

        // 没识别到目标干员，可能不在这一页，继续划动
        if (is_rtl) {
            slowly_swipe(true);
        }
        else {
            slowly_swipe(false, max_oper_x - 200);
        }
        sleep(Task.get("RoguelikeCustom-HijackCoChar")->post_delay);
    }
    Log.info(__FUNCTION__, "| Cannot find oper `" + char_name + "`");
    swipe_to_the_left_of_operlist(i + 1);
    return false;
}

bool asst::RoguelikeRecruitTaskPlugin::recruit_support_char(const std::string& name, const int max_refresh)
{
    LogTraceFunction;

    // 判断是否存在“选择助战”按钮，存在则点击
    auto screen_choose = ctrler()->get_image();
    RoguelikeRecruitSupportAnalyzer analyzer_choose(screen_choose);
    analyzer_choose.set_mode(SupportAnalyzeMode::ChooseSupportBtn);
    if (!analyzer_choose.analyze()) { // 非开局招募，无助战按钮
        return false;
    }
    const auto& choose_btn_rect = analyzer_choose.get_result_choose_support();
    Log.info(__FUNCTION__, "| check choose support btn ", choose_btn_rect);
    ctrler()->click(choose_btn_rect);
    ProcessTask(*this, { "RoguelikeRecruitSupportEnterFlag" }).run(); // 等待页面加载

    // 识别所有干员，应该最多两页
    const int MaxPageCnt = 2;

    std::vector<RecruitSupportCharInfo> satisfied_chars;
    for (int retry = 0; retry <= max_refresh; ++retry) {
        for (int page = 0; page < MaxPageCnt; ++page) {
            auto screen_char = ctrler()->get_image();
            RoguelikeRecruitSupportAnalyzer analyzer_char(screen_char);
            analyzer_char.set_mode(SupportAnalyzeMode::AnalyzeChars);
            analyzer_char.set_required({ name });
            if (analyzer_char.analyze()) {
                auto& chars_page = analyzer_char.get_result_char();

                bool use_nonfriend_support = m_config->get_use_nonfriend_support();
                auto check_satisfy = [&use_nonfriend_support](const RecruitSupportCharInfo& chara) {
                    return chara.is_friend || use_nonfriend_support;
                };
                std::copy_if(
                    chars_page.begin(),
                    chars_page.end(),
                    std::inserter(satisfied_chars, std::begin(satisfied_chars)),
                    check_satisfy);

                if (satisfied_chars.size()) {
                    break;
                }
            }
            if (page != MaxPageCnt - 1) {
                ProcessTask(*this, { "RoguelikeSupportSwipeRight" }).run();
            }
        }
        if (satisfied_chars.size()) {
            break;
        }

        // 刷新助战
        if (retry >= max_refresh) {
            break;
        }
        auto screen_refresh = ctrler()->get_image();
        RoguelikeRecruitSupportAnalyzer analyzer_refresh(screen_refresh);
        analyzer_refresh.set_mode(SupportAnalyzeMode::RefreshSupportBtn);
        if (!analyzer_refresh.analyze()) {
            click_return_button();
            return false;
        }
        auto& refresh_info = analyzer_refresh.get_result_refresh();
        if (refresh_info.in_cooldown) {
            sleep(refresh_info.remain_secs * 1000);
        }
        ctrler()->click(refresh_info.rect);
        sleep(Task.get("RoguelikeRefreshSupportBtnOcr")->post_delay);
        ProcessTask(*this, { "RoguelikeSupportSwipeLeft" }).run();
    }
    if (satisfied_chars.empty()) {
        // 找不到需要的助战干员，返回正常招募逻辑
        Log.info(__FUNCTION__, "| can't find support char `", name, "`");
        click_return_button();
        return false;
    }

    // 点击干员并记录信息
    auto& satisfied_char = satisfied_chars.front();
    select_oper(satisfied_char.oper_info);

    sleep(500);

    // 确认选择
    ProcessTask(*this, { "Roguelike@RecruitSupportConfirm" }).set_retry_times(20).run();
    return true;
}

bool asst::RoguelikeRecruitTaskPlugin::recruit_own_char(const std::string& name)
{
    LogTraceFunction;

    return recruit_appointed_char(name);
}

bool asst::RoguelikeRecruitTaskPlugin::is_zero_hope_recruit(const std::string& name) const
{
    const battle::Role role = BattleData.get_first_role(name);
    const int rarity = BattleData.get_rarity(role, name);
    if (rarity == 4) {
        const auto& theme = m_config->get_theme();
        return (theme == RoguelikeTheme::JieGarden || theme == RoguelikeTheme::Sarkaz) &&
               !m_config->status().opers.contains(name);
    }
    return rarity > 0 && rarity <= 3;
}

bool asst::RoguelikeRecruitTaskPlugin::is_after_sarkaz() const
{
    const auto theme = m_config->get_theme();
    return theme == RoguelikeTheme::Sarkaz || theme == RoguelikeTheme::JieGarden || theme == RoguelikeTheme::BlackFlow;
}

int asst::RoguelikeRecruitTaskPlugin::effective_difficulty() const
{
    const int actual = m_config->get_actual_difficulty();
    if (actual >= 0) {
        return actual;
    }
    const int configured = m_config->get_difficulty();
    if (configured == INT_MAX) {
        return RoguelikeRecruit.get_max_difficulty(m_config->get_theme());
    }
    return configured >= 0 ? configured : 0;
}

std::string asst::RoguelikeRecruitTaskPlugin::current_squad() const
{
    if (!m_config->get_squad().empty()) {
        return m_config->get_squad();
    }
    if (m_config->get_run_for_collectible() && !m_collectible_squad.empty()) {
        return m_collectible_squad;
    }
    return m_squad;
}

bool asst::RoguelikeRecruitTaskPlugin::hope_modifier_matches(
    const HopeCostModifier& modifier,
    int rarity,
    battle::Role role,
    battle::SubRole sub_role)
{
    if (rarity < modifier.min_rarity || rarity > modifier.max_rarity) {
        return false;
    }
    if (!modifier.roles.empty() && std::ranges::find(modifier.roles, role) == modifier.roles.end()) {
        return false;
    }
    if (!modifier.sub_roles.empty() && std::ranges::find(modifier.sub_roles, sub_role) == modifier.sub_roles.end()) {
        return false;
    }
    return true;
}

int asst::RoguelikeRecruitTaskPlugin::recruit_hope_cost(int rarity, battle::Role role, battle::SubRole sub_role) const
{
    int cost = 0;
    if (rarity >= 6) {
        cost = 6;
    }
    else if (rarity == 5) {
        cost = is_after_sarkaz() ? 2 : 3;
    }
    else if (rarity == 4) {
        cost = is_after_sarkaz() ? 0 : 2;
    }

    const std::string theme = m_config->get_theme();
    const int difficulty = effective_difficulty();
    const int floor = m_config->status().floor;
    for (const auto& modifier : RoguelikeRecruit.get_difficulty_hope_modifiers(theme)) {
        if (difficulty < modifier.min_difficulty || difficulty > modifier.max_difficulty) {
            continue;
        }
        if (floor < modifier.min_floor || floor > modifier.max_floor) {
            continue;
        }
        if (modifier.non_initial_only && m_initail_recruit) {
            continue;
        }
        if (!hope_modifier_matches(modifier, rarity, role, sub_role)) {
            continue;
        }
        if (modifier.recruit.has_value()) {
            cost += *modifier.recruit;
        }
    }

    const std::string squad = current_squad();
    for (const auto& modifier : RoguelikeRecruit.get_squad_hope_modifiers(theme)) {
        if (modifier.squad != squad) {
            continue;
        }
        if (!hope_modifier_matches(modifier, rarity, role, sub_role)) {
            continue;
        }
        if (modifier.recruit.has_value()) {
            cost += *modifier.recruit;
        }
    }

    const auto& owned_collections = m_config->status().collections;
    for (const auto& modifier : RoguelikeRecruit.get_collectible_hope_modifiers(theme)) {
        if (modifier.floor_parity == FloorParity::Odd && (floor <= 0 || floor % 2 == 0)) {
            continue;
        }
        if (modifier.floor_parity == FloorParity::Even && (floor <= 0 || floor % 2 != 0)) {
            continue;
        }
        const bool owned = std::ranges::any_of(modifier.collections, [&](const std::string& collection) {
            return std::ranges::find(owned_collections, collection) != owned_collections.end();
        });
        if (!owned || !hope_modifier_matches(modifier, rarity, role, sub_role)) {
            continue;
        }
        if (modifier.recruit.has_value()) {
            cost += *modifier.recruit;
        }
    }

    return std::max(cost, 0);
}

int asst::RoguelikeRecruitTaskPlugin::promote_hope_cost(int rarity, battle::Role role, battle::SubRole sub_role) const
{
    int cost = 0;
    if (rarity >= 6) {
        cost = 3;
    }
    else if (rarity == 5) {
        cost = is_after_sarkaz() ? 1 : 2;
    }
    else if (rarity == 4) {
        cost = 1;
    }

    const std::string theme = m_config->get_theme();
    const int difficulty = effective_difficulty();
    const int floor = m_config->status().floor;
    for (const auto& modifier : RoguelikeRecruit.get_difficulty_hope_modifiers(theme)) {
        if (difficulty < modifier.min_difficulty || difficulty > modifier.max_difficulty) {
            continue;
        }
        if (floor < modifier.min_floor || floor > modifier.max_floor) {
            continue;
        }
        if (modifier.non_initial_only && m_initail_recruit) {
            continue;
        }
        if (!hope_modifier_matches(modifier, rarity, role, sub_role)) {
            continue;
        }
        if (modifier.promote_override.has_value()) {
            cost = *modifier.promote_override;
        }
        if (modifier.promote.has_value()) {
            cost += *modifier.promote;
        }
    }

    const std::string squad = current_squad();
    for (const auto& modifier : RoguelikeRecruit.get_squad_hope_modifiers(theme)) {
        if (modifier.squad != squad) {
            continue;
        }
        if (!hope_modifier_matches(modifier, rarity, role, sub_role)) {
            continue;
        }
        if (modifier.promote_override.has_value()) {
            cost = *modifier.promote_override;
        }
        if (modifier.promote.has_value()) {
            cost += *modifier.promote;
        }
    }

    const auto& owned_collections = m_config->status().collections;
    for (const auto& modifier : RoguelikeRecruit.get_collectible_hope_modifiers(theme)) {
        if (modifier.floor_parity == FloorParity::Odd && (floor <= 0 || floor % 2 == 0)) {
            continue;
        }
        if (modifier.floor_parity == FloorParity::Even && (floor <= 0 || floor % 2 != 0)) {
            continue;
        }
        const bool owned = std::ranges::any_of(modifier.collections, [&](const std::string& collection) {
            return std::ranges::find(owned_collections, collection) != owned_collections.end();
        });
        if (!owned || !hope_modifier_matches(modifier, rarity, role, sub_role)) {
            continue;
        }
        if (modifier.promote_override.has_value()) {
            cost = *modifier.promote_override;
        }
        if (modifier.promote.has_value()) {
            cost += *modifier.promote;
        }
    }

    return std::max(cost, 0);
}

asst::battle::Role asst::RoguelikeRecruitTaskPlugin::role_from_voucher_text(const std::string& text)
{
    struct RoleKeyword
    {
        const char* keyword;
        battle::Role role;
    };

    static constexpr std::array<RoleKeyword, 8> RoleKeywords { {
        { "先锋", battle::Role::Pioneer },
        { "近卫", battle::Role::Warrior },
        { "重装", battle::Role::Tank },
        { "狙击", battle::Role::Sniper },
        { "术师", battle::Role::Caster },
        { "医疗", battle::Role::Medic },
        { "辅助", battle::Role::Support },
        { "特种", battle::Role::Special },
    } };
    for (const auto& [keyword, role] : RoleKeywords) {
        if (text.find(keyword) != std::string::npos) {
            return role;
        }
    }
    return battle::Role::Unknown;
}

std::string asst::RoguelikeRecruitTaskPlugin::reserve_name_for_role(battle::Role role)
{
    switch (role) {
    case battle::Role::Pioneer:
    case battle::Role::Warrior:
    case battle::Role::Special:
        return "预备干员-近战";
    case battle::Role::Caster:
    case battle::Role::Support:
        return "预备干员-术师";
    case battle::Role::Sniper:
        return "预备干员-狙击";
    case battle::Role::Medic:
        return "预备干员-后勤";
    case battle::Role::Tank:
        return "预备干员-重装";
    default:
        return {};
    }
}

void asst::RoguelikeRecruitTaskPlugin::update_team_status(int recruit_count)
{
    const auto& chars_map = m_config->status().opers;
    if (!m_starts_complete) {
        for (const auto& oper : chars_map) {
            auto& recruit_info = RoguelikeRecruit.get_oper_info(m_config->get_theme(), oper.first);
            if (recruit_info.is_start) {
                m_starts_complete = true;
                break;
            }
        }
    }

    if (!m_team_complete) {
        bool complete = true;
        int complete_count = 0;
        const auto& team_complete_condition = RoguelikeRecruit.get_team_complete_info(m_config->get_theme());
        for (const auto& condition : team_complete_condition) { // 每个完备度的策略组
            std::unordered_set<std::string> opers =
                calculate_condition_oper(condition, chars_map); // 符合这个策略组的干员

            complete_count += int(opers.size());
            if (int(opers.size()) < condition.threshold) {
                complete = false;
            }

            Log.trace("__FUNCTION__", "groups:", condition.groups);
            Log.trace("__FUNCTION__", "opers:", opers);
        }
        m_team_complete = complete;
        if (complete_count <= RoguelikeRecruit.get_team_complete_require(m_config->get_theme()) / 2 &&
            recruit_count >= 10) {
            m_team_complete = true;
        }
        Log.trace("__FUNCTION__", "complete_count:", complete_count, "m_team_complete:", m_team_complete);
    }

    if (recruit_count >= 3 && !m_starts_complete) {
        m_starts_complete = true;
        m_team_complete = true;
    }
}

asst::RoguelikeRecruitTaskPlugin::VoucherInfo
    asst::RoguelikeRecruitTaskPlugin::parse_voucher_info(const std::string& text)
{
    VoucherInfo info;
    info.name = text;
    std::string clean;
    clean.reserve(text.size());
    for (const char c : text) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            clean.push_back(c);
        }
    }
    if (clean.empty()) {
        return info;
    }

    if (clean.find("招募券") == std::string::npos && clean.find("调度函") == std::string::npos &&
        clean.find("配给券") == std::string::npos && clean.find("随机直升") == std::string::npos &&
        clean.find("高级资深干员") == std::string::npos) {
        return info;
    }

    auto add_role = [&info](battle::Role role) {
        if (role == battle::Role::Unknown) {
            return;
        }
        if (std::ranges::find(info.roles, role) == info.roles.end()) {
            info.roles.emplace_back(role);
        }
    };

    const auto voucher_role = role_from_voucher_text(clean);
    const bool advanced_role =
        voucher_role != battle::Role::Unknown && clean.starts_with("高级" + enum_to_string(voucher_role) + "招募券");
    if (advanced_role || clean.find("随机直升") != std::string::npos ||
        clean.find("高级资深干员") != std::string::npos || clean.find("高级招募券") != std::string::npos ||
        clean.find("精锐") != std::string::npos) {
        info.valid = true;
        info.random_temp = true;
        return info;
    }
    if (clean.find("配给券") != std::string::npos) {
        info.valid = true;
        info.promotion_only = true;
        info.promotion_free = true;
        info.max_rarity = clean.find("临时") != std::string::npos ? 5 : 6;
        return info;
    }
    if (clean.find("人事") != std::string::npos || clean.find("调度函") != std::string::npos) {
        info.valid = true;
        if (clean.find("高级") == std::string::npos && clean.find("特别") == std::string::npos &&
            clean.find("资深") == std::string::npos) {
            info.max_rarity = 5;
        }
        return info;
    }

    if (clean.find("突击") != std::string::npos) {
        add_role(battle::Role::Pioneer);
        add_role(battle::Role::Warrior);
    }
    else if (clean.find("堡垒") != std::string::npos) {
        add_role(battle::Role::Tank);
        add_role(battle::Role::Support);
    }
    else if (clean.find("远程") != std::string::npos) {
        add_role(battle::Role::Medic);
        add_role(battle::Role::Sniper);
    }
    else if (clean.find("破坏") != std::string::npos) {
        add_role(battle::Role::Caster);
        add_role(battle::Role::Special);
    }
    if (info.roles.empty() && clean.find("前线") != std::string::npos) {
        add_role(battle::Role::Pioneer);
        add_role(battle::Role::Warrior);
        add_role(battle::Role::Tank);
        add_role(battle::Role::Special);
    }
    else if (info.roles.empty() && clean.find("后方") != std::string::npos) {
        add_role(battle::Role::Medic);
        add_role(battle::Role::Sniper);
        add_role(battle::Role::Support);
        add_role(battle::Role::Caster);
    }
    if (info.roles.empty()) {
        add_role(voucher_role);
    }
    if (!info.roles.empty()) {
        info.valid = true;
    }
    return info;
}

bool asst::RoguelikeRecruitTaskPlugin::voucher_allows_role(const VoucherInfo& voucher, battle::Role role)
{
    if (!voucher.valid || voucher.random_temp) {
        return false;
    }
    if (voucher.roles.empty()) {
        return true;
    }
    return std::ranges::find(voucher.roles, role) != voucher.roles.end();
}

bool asst::RoguelikeRecruitTaskPlugin::voucher_accepts_candidate(
    const VoucherInfo& voucher,
    const OperCandidate& candidate)
{
    if (!voucher.valid || voucher.random_temp) {
        return false;
    }
    if (voucher.promotion_only && !candidate.is_promotion) {
        return false;
    }
    if (candidate.rarity > voucher.max_rarity) {
        return false;
    }
    if (!voucher.roles.empty() && std::ranges::find(voucher.roles, candidate.role) == voucher.roles.end()) {
        return false;
    }
    return true;
}

int asst::RoguelikeRecruitTaskPlugin::voucher_candidate_cost(const VoucherInfo& voucher, const OperCandidate& candidate)
{
    if (voucher.promotion_only && voucher.promotion_free) {
        return 0;
    }
    return candidate.hope_cost;
}

std::vector<asst::RoguelikeRecruitTaskPlugin::VoucherOption>
    asst::RoguelikeRecruitTaskPlugin::detect_voucher_options(const cv::Mat& image, const std::string& ocr_task) const
{
    std::vector<VoucherOption> options;
    const auto task_ptr = Task.get<OcrTaskInfo>(ocr_task);
    if (!task_ptr) {
        Log.error(__FUNCTION__, "| Task not found:", ocr_task);
        return options;
    }

    OCRer analyzer(image);
    analyzer.set_task_info(ocr_task);
    if (const auto replace_ptr = Task.get<OcrTaskInfo>("RoguelikeCustom-HijackCoChar"); replace_ptr) {
        analyzer.set_replace(replace_ptr->replace_map, replace_ptr->replace_full);
    }
    auto result_opt = analyzer.analyze();
    if (!result_opt) {
        Log.warn(__FUNCTION__, "| Voucher name ocr failed");
        return options;
    }

    for (const auto& res : *result_opt) {
        VoucherInfo voucher = parse_voucher_info(res.text);
        if (!voucher.valid) {
            Log.trace(__FUNCTION__, "| Ignored voucher text:", res.text, res.rect);
            continue;
        }
        LogInfo << __FUNCTION__ << "| Voucher:" << res.text << "rect:" << res.rect.to_string()
                << "role_count:" << voucher.roles.size() << "max_rarity:" << voucher.max_rarity
                << "promotion_only:" << voucher.promotion_only << "random_temp:" << voucher.random_temp;
        options.emplace_back(VoucherOption { .voucher = std::move(voucher), .rect = res.rect });
    }
    std::ranges::sort(options, [](const VoucherOption& lhs, const VoucherOption& rhs) {
        return lhs.rect.x < rhs.rect.x;
    });
    return options;
}

std::optional<int> asst::RoguelikeRecruitTaskPlugin::detect_current_hope(const cv::Mat& image)
{
    const auto task_ptr = Task.get("Roguelike@RecruitHopeOcr");
    if (!task_ptr) {
        Log.error(__FUNCTION__, "| Task Roguelike@RecruitHopeOcr not found");
        return std::nullopt;
    }

    Rect roi = task_ptr->roi;
    roi.x = std::clamp(roi.x, 0, image.cols);
    roi.y = std::clamp(roi.y, 0, image.rows);
    roi.width = std::clamp(roi.width, 0, image.cols - roi.x);
    roi.height = std::clamp(roi.height, 0, image.rows - roi.y);
    if (roi.width <= 0 || roi.height <= 0) {
        return std::nullopt;
    }

    const cv::Mat region = make_roi(image, roi);
    cv::Mat yellow_mask = cv::Mat::zeros(region.size(), CV_8UC1);
    for (int y = 0; y < region.rows; ++y) {
        const cv::Vec3b* row = region.ptr<cv::Vec3b>(y);
        uchar* mask_row = yellow_mask.ptr<uchar>(y);
        for (int x = 0; x < region.cols; ++x) {
            const cv::Vec3b& bgr = row[x];
            if (bgr[2] > 180 && bgr[1] > 140 && bgr[0] < 110) {
                mask_row[x] = 255;
            }
        }
    }

    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int label_count = cv::connectedComponentsWithStats(yellow_mask, labels, stats, centroids, 8, CV_32S);
    if (label_count <= 1) {
        Log.warn(__FUNCTION__, "| No yellow component found in hope area");
        return std::nullopt;
    }

    int bar_label = -1;
    int bar_area = 0;
    for (int label = 1; label < label_count; ++label) {
        const int w = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int h = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (w <= 0 || h <= 0 || h < 20) {
            continue;
        }
        const double fill = static_cast<double>(area) / (w * h);
        if (fill >= 0.9 && area >= 100 && area > bar_area) {
            bar_label = label;
            bar_area = area;
        }
    }
    if (bar_label < 0) {
        Log.warn(__FUNCTION__, "| Hope bar not found");
        return std::nullopt;
    }
    const int bar_right = stats.at<int>(bar_label, cv::CC_STAT_LEFT) + stats.at<int>(bar_label, cv::CC_STAT_WIDTH);

    std::vector<int> digit_labels;
    int min_x = INT_MAX;
    int min_y = INT_MAX;
    int max_x = -1;
    int max_y = -1;
    for (int label = 1; label < label_count; ++label) {
        if (label == bar_label) {
            continue;
        }
        const int x = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int y = stats.at<int>(label, cv::CC_STAT_TOP);
        const int w = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int h = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (x < bar_right + 5 || h < 12 || h > 40 || w > 35 || area < 12) {
            continue;
        }
        digit_labels.emplace_back(label);
        min_x = std::min(min_x, x);
        min_y = std::min(min_y, y);
        max_x = std::max(max_x, x + w - 1);
        max_y = std::max(max_y, y + h - 1);
    }
    if (digit_labels.empty()) {
        Log.warn(__FUNCTION__, "| Hope digits not found");
        return std::nullopt;
    }

    const int pad = 4;
    const int crop_x0 = std::max(0, min_x - pad);
    const int crop_y0 = std::max(0, min_y - pad);
    const int crop_x1 = std::min(region.cols, max_x + 1 + pad);
    const int crop_y1 = std::min(region.rows, max_y + 1 + pad);
    const int crop_w = crop_x1 - crop_x0;
    const int crop_h = crop_y1 - crop_y0;
    if (crop_w <= 0 || crop_h <= 0) {
        return std::nullopt;
    }

    cv::Mat digit_image = cv::Mat::zeros(crop_h, crop_w, CV_8UC3);
    for (int label : digit_labels) {
        const int lx = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int ly = stats.at<int>(label, cv::CC_STAT_TOP);
        const int lw = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int lh = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        for (int y = ly; y < ly + lh; ++y) {
            for (int x = lx; x < lx + lw; ++x) {
                if (labels.at<int>(y, x) == label) {
                    digit_image.at<cv::Vec3b>(y - crop_y0, x - crop_x0) = cv::Vec3b(255, 255, 255);
                }
            }
        }
    }

    RegionOCRer analyzer(digit_image);
    analyzer.set_task_info("NumberOcrReplace");
    analyzer.set_roi(Rect(0, 0, crop_w, crop_h));
    analyzer.set_bin_expansion(1);
    if (!analyzer.analyze()) {
        Log.warn(__FUNCTION__, "| Hope digits ocr failed");
        return std::nullopt;
    }
    const std::string& text = analyzer.get_result().text;
    if (text.empty() ||
        !std::ranges::all_of(text, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        Log.warn(__FUNCTION__, "| Hope ocr result is not number:", text);
        return std::nullopt;
    }
    int hope = 0;
    for (const char c : text) {
        hope = hope * 10 + (c - '0');
    }
    Log.info(__FUNCTION__, "| Current hope:", hope);
    return hope;
}

void asst::RoguelikeRecruitTaskPlugin::notify_recruit_context(
    const std::vector<std::string>& vouchers,
    std::optional<int> hope,
    const std::string& target)
{
    json::value info = basic_info_with_what("RoguelikeRecruit");
    json::array voucher_array;
    for (const auto& voucher : vouchers) {
        voucher_array.emplace_back(voucher);
    }
    info["details"]["vouchers"] = std::move(voucher_array);
    if (hope.has_value()) {
        info["details"]["hope"] = *hope;
    }
    info["details"]["target"] = target;
    callback(AsstMsg::SubTaskExtraInfo, info);
}

void asst::RoguelikeRecruitTaskPlugin::notify_recruit_target_fallback(const std::string& target)
{
    json::value info = basic_info_with_what("RoguelikeRecruitFallback");
    info["details"]["target"] = target;
    callback(AsstMsg::SubTaskExtraInfo, info);
}

std::vector<asst::RoguelikeRecruitTaskPlugin::OperCandidate>
    asst::RoguelikeRecruitTaskPlugin::collect_operbox_candidates(int recruit_count)
{
    update_team_status(recruit_count);

    std::vector<OperCandidate> candidates;
    const auto& theme = m_config->get_theme();
    const auto& chars_map = m_config->status().opers;
    const bool team_full_without_rookie = m_config->status().team_full_without_rookie;
    const auto& owned_collection = m_config->status().collections;

    for (const auto& box_oper : m_operbox_opers) {
        if (!box_oper.own || box_oper.id.empty()) {
            continue;
        }
        const auto oper_ptr = BattleData.find_oper_by_id(box_oper.id);
        if (!oper_ptr) {
            continue;
        }
        const std::string& name = oper_ptr->name;
        const battle::Role role = oper_ptr->role;
        if (role == battle::Role::Unknown) {
            continue;
        }
        const int rarity = oper_ptr->rarity > 0 ? oper_ptr->rarity : box_oper.rarity;
        const auto& recruit_info = RoguelikeRecruit.get_oper_info(theme, name);

        if (chars_map.contains(name)) {
            if (chars_map.at(name).elite >= 2) {
                continue;
            }
            if (recruit_info.is_alternate || box_oper.elite != 2) {
                continue;
            }
            int priority =
                team_full_without_rookie ? recruit_info.promote_priority_when_team_full : recruit_info.promote_priority;
            if (priority <= 0) {
                continue;
            }
            candidates.push_back(
                OperCandidate {
                    .name = name,
                    .role = role,
                    .priority = priority,
                    .hope_cost = promote_hope_cost(rarity, role, oper_ptr->sub_role),
                    .rarity = rarity,
                    .is_promotion = true,
                });
            Log.info(__FUNCTION__, "| Promotion candidate:", name, "priority:", priority, "rarity:", rarity);
            continue;
        }

        const bool level_ok = box_oper.elite == 2 || (box_oper.elite == 1 && box_oper.level >= 55);
        if (!level_ok) {
            continue;
        }
        if (recruit_info.skill == 3 && box_oper.elite < 2) {
            continue;
        }

        int priority = 0;
        if (box_oper.elite == 2) {
            priority = team_full_without_rookie
                           ? recruit_info.recruit_priority_when_team_full + recruit_info.promote_priority_when_team_full
                           : recruit_info.recruit_priority + recruit_info.promote_priority;
        }
        else {
            priority =
                team_full_without_rookie ? recruit_info.recruit_priority_when_team_full : recruit_info.recruit_priority;
        }

        if (!recruit_info.is_alternate) {
            for (const auto& priority_offset : recruit_info.recruit_priority_offsets) {
                std::unordered_set<std::string> opers = calculate_condition_oper(priority_offset, chars_map);
                if (priority_offset.is_less) {
                    if (int(opers.size()) <= priority_offset.threshold) {
                        priority += priority_offset.offset;
                    }
                }
                else {
                    if (int(opers.size()) >= priority_offset.threshold) {
                        priority += priority_offset.offset;
                    }
                }
            }
            for (const auto& priority_offset : recruit_info.collection_priority_offsets) {
                auto iter = std::find(owned_collection.begin(), owned_collection.end(), priority_offset.collection);
                if (iter != owned_collection.end()) {
                    priority += priority_offset.offset;
                }
            }
            if (!m_starts_complete) {
                if (!recruit_info.is_start) {
                    priority -= 1000;
                }
            }
            else if (!m_team_complete) {
                if (!recruit_info.is_key) {
                    priority -= 1000;
                }
            }
        }

        if (priority <= 0) {
            continue;
        }
        candidates.push_back(
            OperCandidate {
                .name = name,
                .role = role,
                .priority = priority,
                .hope_cost = recruit_hope_cost(rarity, role, oper_ptr->sub_role),
                .rarity = rarity,
                .is_promotion = false,
            });
        Log.info(
            __FUNCTION__,
            "| Recruit candidate:",
            name,
            "role:",
            static_cast<int>(role),
            "priority:",
            priority,
            "elite:",
            box_oper.elite,
            "level:",
            box_oper.level);
    }
    return candidates;
}

asst::RoguelikeRecruitTaskPlugin::VoucherPickPlan asst::RoguelikeRecruitTaskPlugin::pick_plan_for_voucher(
    const VoucherInfo& voucher,
    const std::vector<OperCandidate>& candidates,
    int hope) const
{
    VoucherPickPlan plan;
    if (!voucher.valid) {
        return plan;
    }
    if (voucher.random_temp) {
        plan.priority = 10'000;
        plan.hope_cost = 0;
        return plan;
    }

    const OperCandidate* best = nullptr;
    int best_cost = 0;
    for (const auto& candidate : candidates) {
        if (!voucher_accepts_candidate(voucher, candidate)) {
            continue;
        }
        const int cost = voucher_candidate_cost(voucher, candidate);
        if (cost > hope) {
            continue;
        }
        if (best == nullptr || candidate.priority > best->priority) {
            best = &candidate;
            best_cost = cost;
        }
    }
    if (best != nullptr) {
        plan.role = best->role;
        plan.target_name = best->name;
        plan.is_promotion = best->is_promotion;
        plan.fallback_reserve = false;
        plan.priority = best->priority;
        plan.hope_cost = best_cost;
        return plan;
    }

    if (!voucher.promotion_only && voucher.roles.size() == 1) {
        const battle::Role role = voucher.roles.front();
        const std::string reserve = reserve_name_for_role(role);
        const int cost = recruit_hope_cost(3, role);
        if (!reserve.empty() && cost <= hope) {
            plan.role = role;
            plan.target_name = reserve;
            plan.fallback_reserve = true;
            plan.hope_cost = cost;
        }
    }
    return plan;
}

void asst::RoguelikeRecruitTaskPlugin::click_like_click_self(
    const std::vector<VoucherOption>& options,
    std::optional<int> hope)
{
    m_pending_plan.reset();
    auto* process = dynamic_cast<ProcessTask*>(m_task_ptr);
    if (!process) {
        LogError << __FUNCTION__ << "| m_task_ptr is not ProcessTask";
        return;
    }
    const auto& hit = process->get_last_hit();
    if (!hit || !hit->task_ptr) {
        LogError << __FUNCTION__ << "| No last hit detail";
        return;
    }
    Rect rect = hit->rect;
    if (!hit->task_ptr->rect_move.empty()) {
        rect = rect.move(hit->task_ptr->rect_move);
    }
    if (!options.empty()) {
        std::vector<std::string> matched;
        for (const auto& option : options) {
            const auto& title = option.rect;
            if (title.y + title.height > rect.y || title.x + title.width <= rect.x || rect.x + rect.width <= title.x) {
                continue;
            }
            if (!matched.empty()) {
                matched.clear();
                break;
            }
            matched.emplace_back(option.voucher.name);
        }
        notify_recruit_context(matched, hope, {});
    }
    ctrler()->click(rect);
}

bool asst::RoguelikeRecruitTaskPlugin::click_voucher_button(
    const VoucherOption& option,
    const cv::Mat& image,
    int fallback_y_offset)
{
    auto* process = dynamic_cast<ProcessTask*>(m_task_ptr);
    if (!process) {
        Log.error(__FUNCTION__, "| m_task_ptr is not ProcessTask");
        return false;
    }
    const auto hit = process->get_last_hit();
    if (hit && hit->task_ptr) {
        const auto match_task = std::dynamic_pointer_cast<const MatchTaskInfo>(hit->task_ptr);
        const bool has_real_template =
            match_task != nullptr && !match_task->templ_names.empty() &&
            !(match_task->templ_names.size() == 1 && match_task->templ_names.front() == "empty.png");
        if (has_real_template) {
            Matcher analyzer(image);
            analyzer.set_task_info(hit->task_ptr->name);
            const int name_center_x = option.rect.x + option.rect.width / 2;
            const int search_x = std::clamp(name_center_x - 140, 0, std::max(0, image.cols - 1));
            const int search_y = std::clamp(option.rect.y + option.rect.height + 40, 0, std::max(0, image.rows - 1));
            const int search_w = std::clamp(280, 0, image.cols - search_x);
            const int search_h = std::clamp(image.rows - search_y, 0, 280);
            if (search_w > 0 && search_h > 0) {
                analyzer.set_roi(Rect(search_x, search_y, search_w, search_h));
                if (analyzer.analyze()) {
                    Rect rect = analyzer.get_result().rect;
                    if (!hit->task_ptr->rect_move.empty()) {
                        rect = rect.move(hit->task_ptr->rect_move);
                    }
                    Log.info(__FUNCTION__, "| Click voucher button for voucher:", option.voucher.name, rect);
                    ctrler()->click(rect);
                    return true;
                }
            }
        }
    }

    const int click_x = option.rect.x + option.rect.width / 2;
    const int click_y = option.rect.y + option.rect.height + fallback_y_offset;
    Log.warn(__FUNCTION__, "| Voucher button match failed, fallback click:", click_x, click_y);
    ctrler()->click(Point { click_x, click_y });
    return false;
}

bool asst::RoguelikeRecruitTaskPlugin::run_voucher_screen(VoucherScreenKind kind)
{
    LogTraceFunction;

    const auto image_ptr = get_hit_image();
    const cv::Mat image = (image_ptr && !image_ptr->empty()) ? *image_ptr : ctrler()->get_image();

    const bool operbox_enabled = m_config->get_use_operbox_recruit() && !m_config->get_start_with_elite_two() &&
                                 !m_config->get_only_start_with_elite_two();
    if (!operbox_enabled) {
        click_like_click_self();
        return true;
    }

    m_config->status().pending_recruit_voucher.clear();
    m_config->status().pending_recruit_hope.reset();

    return run_voucher_pick(kind, image);
}

bool asst::RoguelikeRecruitTaskPlugin::run_voucher_pick(VoucherScreenKind kind, const cv::Mat& image)
{
    const int fallback_y_offset = kind == VoucherScreenKind::GetDropSelectRecruit ? 158 : 175;
    auto options = detect_voucher_options(image);
    if (options.empty()) {
        LogWarn << __FUNCTION__ << "| No voucher recognized, use legacy click";
        click_like_click_self();
        return true;
    }

    const auto hope_opt = detect_current_hope(image);

    std::optional<battle::Role> preferred_role;
    std::string preferred_name;
    if (m_initail_recruit) {
        if (const RoguelikeStartOper* start_oper = m_config->get_current_start_oper(); start_oper != nullptr) {
            const battle::Role role = BattleData.get_first_role(start_oper->name);
            if (role != battle::Role::Unknown) {
                preferred_role = role;
                preferred_name = start_oper->name;
            }
        }
    }
    if (preferred_role.has_value()) {
        auto it = std::ranges::find_if(options, [&](const VoucherOption& option) {
            return !option.voucher.promotion_only &&
                   std::ranges::find(option.voucher.roles, *preferred_role) != option.voucher.roles.end();
        });
        if (it == options.end()) {
            it = std::ranges::find_if(options, [&](const VoucherOption& option) {
                return !option.voucher.promotion_only && voucher_allows_role(option.voucher, *preferred_role);
            });
        }
        if (it != options.end()) {
            Log.info(__FUNCTION__, "| Prefer voucher for role:", static_cast<int>(*preferred_role));
            notify_recruit_context({ it->voucher.name }, hope_opt, preferred_name);
            m_pending_plan.reset();
            click_voucher_button(*it, image, fallback_y_offset);
            return true;
        }
    }

    if (!hope_opt) {
        Log.warn(__FUNCTION__, "| Failed to detect hope, use legacy click");
        click_like_click_self(options, hope_opt);
        return true;
    }
    const int hope = *hope_opt;

    const auto candidates = collect_operbox_candidates(m_recruit_count + 1);
    std::optional<VoucherPickPlan> best_plan;
    std::optional<VoucherOption> best_option;
    for (const auto& option : options) {
        VoucherPickPlan plan = pick_plan_for_voucher(option.voucher, candidates, hope);
        if (!best_plan.has_value() || plan.priority > best_plan->priority ||
            (plan.priority == best_plan->priority && best_plan->target_name.empty() && !plan.target_name.empty())) {
            best_plan = plan;
            best_option = option;
        }
    }
    if (!best_plan.has_value() || !best_option.has_value()) {
        click_like_click_self(options, hope_opt);
        return true;
    }

    notify_recruit_context({ best_option->voucher.name }, hope_opt, best_plan->target_name);
    LogInfo << __FUNCTION__ << "| Voucher plan, voucher:" << best_option->voucher.name
            << "target:" << best_plan->target_name << "promotion:" << best_plan->is_promotion
            << "reserve:" << best_plan->fallback_reserve << "priority:" << best_plan->priority
            << "cost:" << best_plan->hope_cost << "hope:" << hope;
    if (best_plan->target_name.empty()) {
        m_pending_plan.reset();
    }
    else {
        m_pending_plan = best_plan;
    }
    click_voucher_button(*best_option, image, fallback_y_offset);
    return true;
}

void asst::RoguelikeRecruitTaskPlugin::select_oper(const battle::roguelike::Recruitment& oper)
{
    Log.info(__FUNCTION__, "| Choose oper:", oper.name, "( elite", oper.elite, "level", oper.level, ")");
    const bool is_new_recruit = !m_config->status().opers.contains(oper.name);

    ctrler()->click(oper.rect);

    m_config->status().opers[oper.name] = { .elite = oper.elite, .level = oper.level };
    if (is_new_recruit) {
        const auto consumed =
            RoguelikeRecruit.consume_once_collections(m_config->get_theme(), m_config->status().collections);
        if (!consumed.empty()) {
            LogInfo << __FUNCTION__ << "| Consumed once collections:" << consumed;
        }
    }
}

void asst::RoguelikeRecruitTaskPlugin::swipe_to_the_left_of_operlist(int loop_times)
{
    for (int i = 0; i != loop_times; ++i) {
        ProcessTask(*this, { "RoguelikeRecruitOperListSwipeToTheLeft" }).run();
    }
    ProcessTask(*this, { "SleepAfterOperListQuickSwipe" }).run();
}

void asst::RoguelikeRecruitTaskPlugin::slowly_swipe(bool to_left, int swipe_dist)
{
    std::string swipe_task_name =
        to_left ? "RoguelikeRecruitOperListSlowlySwipeToTheLeft" : "RoguelikeRecruitOperListSlowlySwipeToTheRight";
    if (!ControlFeat::support(
            ctrler()->support_features(),
            ControlFeat::PRECISE_SWIPE)) { // 不能精准滑动时不使用 swipe_dist 参数
        ProcessTask(*this, { swipe_task_name }).run();
        return;
    }

    if (!to_left) {
        swipe_dist = -swipe_dist;
    }
    auto swipe_task = Task.get(swipe_task_name);
    const Rect& StartPoint = swipe_task->specific_rect;
    ctrler()->swipe(
        StartPoint,
        { StartPoint.x + swipe_dist - StartPoint.width, StartPoint.y, StartPoint.width, StartPoint.height },
        swipe_task->special_params.empty() ? 0 : swipe_task->special_params.at(0),
        (swipe_task->special_params.size() < 2) ? SwipeExtraDirection::None
                                                : to_swipe_extra_direction(swipe_task->special_params.at(1)),
        (swipe_task->special_params.size() < 3) ? 1 : swipe_task->special_params.at(2) / 10.0,
        (swipe_task->special_params.size() < 4) ? 1 : swipe_task->special_params.at(3) / 10.0);
    sleep(swipe_task->post_delay);
}
