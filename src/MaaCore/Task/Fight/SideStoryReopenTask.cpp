#include "SideStoryReopenTask.h"

#include <algorithm>
#include <cctype>

#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/TilePack.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/Fight/FightTimesTaskPlugin.h"
#include "Task/Fight/MedicineCounterTaskPlugin.h"
#include "Task/Fight/SideStoryReopenMissions.h"
#include "Task/Fight/SideStoryStageNavigator.h"
#include "Task/Fight/StageQueueMissionCompletedTaskPlugin.h"
#include "Task/Interface/CopilotTask.h"
#include "Task/Miscellaneous/BattleFormationTask.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"

void asst::SideStoryReopenTask::set_sidestory_name(std::string sidestory_name)
{
    std::string upper_prefix = std::move(sidestory_name);
    std::ranges::transform(upper_prefix, upper_prefix.begin(), [](const char ch) -> char {
        return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
    });
    m_sidestory_name = std::move(upper_prefix);
}

void asst::SideStoryReopenTask::set_medicine(int medicine)
{
    m_medicine = medicine;
}

void asst::SideStoryReopenTask::set_expiring_medicine(int expiring_medicine)
{
    m_expiring_medicine = expiring_medicine;
}

void asst::SideStoryReopenTask::set_stone(int stone)
{
    m_stone = stone;
}

bool asst::SideStoryReopenTask::set_server(std::string server)
{
    m_server = std::move(server);
    return true;
}

bool asst::SideStoryReopenTask::set_enable_penguin(bool enable)
{
    m_enable_penguin = enable;
    return true;
}

bool asst::SideStoryReopenTask::set_penguin_id(std::string id)
{
    m_penguin_id = std::move(id);
    return true;
}

bool asst::SideStoryReopenTask::set_enable_yituliu(bool enable)
{
    // 暂时没用上，其他地方加了这里也加一个
    m_enable_yituliu = enable;
    return true;
}

bool asst::SideStoryReopenTask::_run()
{
    LogTraceFunction;

    if (need_exit()) {
        return false;
    }
    clear();

    if (m_sidestory_name.length() != 2) {
        Log.error(__FUNCTION__, "SideStory_name.len != 2");
        return false;
    }

    if (m_full_reopen) {
        return run_full_reopen();
    }

    // 选择关卡并依次配置Task信息
    constexpr int FallbackMaxStageIndex = 12;
    const auto make_stage_code = [this](int index) {
        return m_sidestory_name + "-" + std::to_string(index);
    };
    const auto has_stage_in_tile = [](const std::string& code) {
        return Tile.find(TilePack::LevelKey { .stageId = {}, .code = code, .levelId = {}, .name = {} }).has_value();
    };
    const bool has_tile_data = has_stage_in_tile(make_stage_code(1));
    if (!has_tile_data) {
        LogWarn << __FUNCTION__ << "TilePack does not contain" << make_stage_code(1)
                << ", fallback to bounded stage navigation";
    }

    bool need_close_detail = false;
    for (int stage_index = 1;; ++stage_index) {
        if (need_exit()) {
            return false;
        }

        const auto stage_code = make_stage_code(stage_index);

        if (stage_index > 1) {
            if (has_tile_data) {
                if (!has_stage_in_tile(stage_code)) {
                    break;
                }
            }
            else if (stage_index > FallbackMaxStageIndex) {
                LogWarn << __FUNCTION__ << "Reached fallback max stage index" << FallbackMaxStageIndex << "for"
                        << m_sidestory_name;
                break;
            }
        }

        // 上一关（无论跳过不可代理还是战斗结束）右侧详情面板仍处于展开状态，选下一关前先收起，
        // 避免遮挡右侧地图、命中残留 StartButton1 或因右上角旧关号静止而误判抵边界
        if (need_close_detail) {
            if (!close_stage_detail()) {
                return false;
            }
            need_close_detail = false;
        }

        // 如果无法选中则结束任务，如果不是第一关则认为已完成
        const auto select_result = select_stage(stage_index);
        if (select_result == SelectStageResult::Failed) {
            return false;
        }
        if (select_result == SelectStageResult::NotFound) {
            if (stage_index == 1) {
                json::value battle_info = basic_info_with_what("StageQueueStageNotFound");
                battle_info["details"]["stage_code"] = stage_code;

                callback(AsstMsg::SubTaskExtraInfo, battle_info);
                return false;
            }
            else {
                // 未在地图上找到后续关卡（如回退模式下已打完最后一关，或玩家尚未解锁该关）
                LogInfo << __FUNCTION__ << "Stage not found on map, stop before" << stage_code;
                return true;
            }
        }
        // 检查 / 激活代理，代不了则标记待收起详情面板再进下一关
        if (!activate_prts()) {
            if (need_exit()) {
                return false;
            }
            json::value battle_info = basic_info_with_what("StageQueueUnableToAgent");
            battle_info["details"]["stage_code"] = stage_code;
            callback(AsstMsg::SubTaskExtraInfo, battle_info);
            need_close_detail = true;
            continue;
        }

        auto result = fight(false, false);
        if (need_exit()) {
            return false;
        }
        if (!result) {
            if (m_sanity_not_enough) {
                if (m_medicine > m_cur_medicine) {
                    m_cur_medicine++;
                    result = fight(true, false);
                }
                else if (m_stone > m_cur_stone) {
                    m_cur_stone++;
                    result = fight(false, true);
                }
                else {
                    // 理智真不够了
                    return true;
                }
            }
        }
        if (!result || need_exit()) {
            // 遇到掉线、用户中断或其他意外情况，结束任务
            return false;
        }
        need_close_detail = true;
    }
    return true;
}

bool asst::SideStoryReopenTask::at_normal_page()
{
    std::vector<std::string> stage_name;
    for (int stage_index = 1; stage_index < 10; stage_index++) {
        stage_name.emplace_back(m_sidestory_name + "-" + std::to_string(stage_index));
    }
    Task.get<OcrTaskInfo>(m_sidestory_name + "@ClickStageName")->text = stage_name;
    Task.get<OcrTaskInfo>(m_sidestory_name + "@ClickedCorrectStage")->text = std::move(stage_name);
    Task.get<OcrTaskInfo>(m_sidestory_name + "@ClickedCorrectStageOrSwipe")->next = { m_sidestory_name +
                                                                                      "@ClickedCorrectStage" };

    return ProcessTask(*this, { m_sidestory_name + "@ClickStageName" }).set_retry_times(0).run();
}

/// <summary>
/// 从首页导航至普通关页面
/// </summary>
bool asst::SideStoryReopenTask::navigate_to_normal_page()
{
    LogTraceFunction;

    bool ret = ProcessTask(*this, { "StageBegin" }).set_times_limit("GoLastBattle", 0).run();
    ret = ret && sleep(Config.get_options().task_delay);
    ret = ret && ProcessTask(*this, { m_sidestory_name + "-OpenOpt" }).run();
    ret = ret && sleep(Config.get_options().task_delay);
    return ret;
}

/// <summary>
/// 点选关卡
/// </summary>
/// <param name="stage_index">第几关，从1开始</param>
asst::SideStoryReopenTask::SelectStageResult asst::SideStoryReopenTask::select_stage(int stage_index)
{
    LogTraceFunction;

    SideStoryStageNavigator navigator(m_callback, m_inst, m_task_chain);
    navigator.set_task_id(m_task_id);
    const auto res = navigator.select(m_sidestory_name, stage_index, false);
    switch (res) {
    case SideStoryStageNavigator::SelectResult::Selected:
        return SelectStageResult::Selected;
    case SideStoryStageNavigator::SelectResult::NotFound:
        return SelectStageResult::NotFound;
    case SideStoryStageNavigator::SelectResult::Failed:
    default:
        return SelectStageResult::Failed;
    }
}

bool asst::SideStoryReopenTask::close_stage_detail()
{
    LogTraceFunction;

    SideStoryStageNavigator navigator(m_callback, m_inst, m_task_chain);
    navigator.set_task_id(m_task_id);
    return navigator.close_stage_detail(m_sidestory_name);
}

/// <summary>
/// 检查 / 激活代理
/// </summary>
bool asst::SideStoryReopenTask::activate_prts()
{
    LogTraceFunction;
    return ProcessTask(*this, { "StageQueue@CheckPrts" }).run() && !need_exit();
}

bool asst::SideStoryReopenTask::fight(bool use_medicine, bool use_stone)
{
    LogTraceFunction;
    m_sanity_not_enough = false;

    auto fight_task = ProcessTask(*this, { "StageQueue@StartButton1" });

    // 配置药+源石
    fight_task.set_times_limit("StageQueue@StoneConfirm", use_stone ? 1 : 0)
        .set_times_limit("StageQueue@StartButton1", 1)
        .set_times_limit("StageQueue@StartButton2", 1);

    auto m_fight_times_prt = fight_task.register_plugin<FightTimesTaskPlugin>();
    m_fight_times_prt->set_series(1);

    auto medicine_plugin = fight_task.register_plugin<MedicineCounterTaskPlugin>();
    medicine_plugin->set_count(use_medicine ? 1 : 0);
    medicine_plugin->set_expire_days(m_expiring_medicine != 0 ? 2 : 0);

    // 每关新建插件，掉落统计只含本关
    auto plugin = fight_task.register_plugin<StageQueueMissionCompletedTaskPlugin>();
    plugin->set_enable_penguin(m_enable_penguin);
    plugin->set_enable_yituliu(m_enable_yituliu);
    plugin->set_server(m_server);
    plugin->set_penguin_id(m_penguin_id);
    auto result = fight_task.run();
    if (!result || need_exit()) {
        return false;
    }
    if (fight_task.get_last_task_name() == "StageQueue@CloseStonePage") {
        m_sanity_not_enough = true;
    }
    else {
        return true;
    }
    return false;
}

void asst::SideStoryReopenTask::clear()
{
    m_sanity_not_enough = false;
    m_cur_medicine = 0;
    m_cur_stone = 0;
}

void asst::SideStoryReopenTask::set_reopen_options(
    bool full,
    std::vector<std::string> completed,
    std::string mission_entry,
    std::string ex_entry,
    std::unordered_map<std::string, std::string> copilots,
    bool use_support,
    bool auto_search)
{
    m_auto_search = auto_search;
    m_roster.clear();
    m_full_reopen = full;
    m_completed = std::move(completed);
    m_mission_entry = std::move(mission_entry);
    m_ex_entry = std::move(ex_entry);
    m_copilots = std::move(copilots);
    m_use_support = use_support;
}

bool asst::SideStoryReopenTask::receive_search_result(
    const std::string& key,
    const std::string& request_id,
    std::string filename)
{
    std::lock_guard lock(m_search_mutex);
    if (key.empty() || key != m_search_stage || request_id != std::to_string(m_search_generation) || m_search_result) {
        return false;
    }
    m_search_result = std::move(filename);
    return true;
}

std::string asst::SideStoryReopenTask::search_copilot(const std::string& key, const std::vector<std::string>& excluded)
{
    if (!m_auto_search || m_roster.empty() || need_exit()) {
        return {};
    }
    auto info = basic_info_with_what("ReopenCopilotRequest");
    {
        std::lock_guard lock(m_search_mutex);
        info["details"]["request_id"] = std::to_string(++m_search_generation);
        m_search_stage = key;
        m_search_result.reset();
    }
    info["details"]["stage_code"] = key;
    info["details"]["use_support"] = m_use_support;
    info["details"]["own_opers"] = m_roster;
    json::array filenames;
    for (const auto& name : excluded) {
        filenames.emplace_back(name);
    }
    info["details"]["exclude_filenames"] = std::move(filenames);
    callback(AsstMsg::SubTaskExtraInfo, info);

    // 等待 UI 异步回复，停止时立即退出。超时后不接受迟到的结果。
    for (int i = 0; i < 200 && sleep(150); ++i) {
        std::lock_guard lock(m_search_mutex);
        if (m_search_result) {
            m_search_stage.clear();
            return std::move(*m_search_result);
        }
    }
    std::lock_guard lock(m_search_mutex);
    m_search_stage.clear();
    return {};
}

bool asst::SideStoryReopenTask::run_full_reopen()
{
    LogTraceFunction;
    SideStoryStageNavigator navigator(m_callback, m_inst, m_task_chain);
    navigator.set_task_id(m_task_id);

    auto report = [this](const std::string& what, const std::string& code) {
        if (need_exit()) {
            return;
        }
        auto info = basic_info_with_what(what);
        info["details"]["stage_code"] = code;
        callback(AsstMsg::SubTaskExtraInfo, info);
    };

    if (m_auto_search && m_roster.empty()) {
        report("ReopenRosterEmpty", m_sidestory_name);
    }
    const auto stages = make_reopen_plan(m_sidestory_name, Tile.levels());
    if (stages.empty()) {
        report("StageQueueStageNotFound", m_sidestory_name);
        return false;
    }

    std::vector<std::string> pending;
    if (!scan_missions(stages, pending)) {
        if (!need_exit()) {
            report("ReopenMissionFailed", m_sidestory_name);
        }
        return false;
    }
    bool from_lobby = true;
    bool detail_open = false;
    std::string current_region = m_sidestory_name;
    for (const auto& stage : stages) {
        if (need_exit()) {
            return false;
        }
        const auto key = stage.key();
        if (std::ranges::find(pending, key) == pending.end()) {
            continue;
        }
        if (detail_open && !navigator.close_stage_detail(current_region)) {
            return false;
        }
        if (from_lobby && stage.prefix == current_region) {
            const auto normal = m_sidestory_name + "-ReopenNormal";
            if (Task.has(normal) ? !ProcessTask(*this, { normal }).set_retry_times(5).run()
                                 : !navigate_to_normal_page()) {
                report("StageQueueStageNotFound", key);
                return false;
            }
        }
        if (stage.prefix != current_region) {
            if (!enter_ex(from_lobby)) {
                report("ReopenEXEntryMissing", stage.prefix);
                return false;
            }
            current_region = stage.prefix;
        }
        from_lobby = false;
        if (navigator.select(stage.prefix, stage.number, true) != SideStoryStageNavigator::SelectResult::Selected ||
            need_exit()) {
            report("StageQueueStageNotFound", key);
            return false;
        }
        detail_open = true;
        if (!confirm_reopen_difficulty(stage)) {
            report("ReopenBattleFailed", key);
            return false;
        }
        const auto job = m_copilots.find(key);
        const auto preferred = job == m_copilots.end() ? std::string() : job->second;
        bool use_copilot = stage.raid && !preferred.empty();
        if (!use_copilot) {
            ProcessTask prts(*this, { "StageQueue@CheckPrts" });
            use_copilot = !prts.set_retry_times(4).run() || !prts.get_last_task_name().ends_with("UsePrtsSuccessCheck");
        }
        const bool proxy_used = !use_copilot;
        ReopenCopilotAttempts attempts;
        std::string skipped = "ReopenNoProxy";
        while (!need_exit()) {
            m_sanity_not_enough = false;
            if (use_copilot) {
                if (!attempts.next(preferred, [&](const auto& tried) { return search_copilot(key, tried); })) {
                    report(skipped, key);
                    break;
                }
                if (need_exit()) {
                    return false;
                }
                if (proxy_used && attempts.tried.size() == 1) {
                    report("ReopenProxyRetry", key);
                }
                auto info = basic_info_with_what("ReopenCopilotStart");
                info["details"]["stage_code"] = key;
                info["details"]["attempt"] = static_cast<int>(attempts.tried.size());
                info["details"]["limit"] = m_auto_search ? static_cast<int>(ReopenCopilotAttempts::Limit) : 1;
                callback(AsstMsg::SubTaskExtraInfo, info);
            }
            bool missing = false;
            const bool ready = use_copilot ? run_reopen_copilot(stage, attempts.tried.back(), missing)
                                           : enter_formation(stage.code(), stage.raid, true);
            if (need_exit()) {
                return false;
            }
            const auto failed = use_copilot ? "ReopenCopilotFailed" : "ReopenBattleFailed";
            if (!ready && missing && m_auto_search) {
                // 仅处理开战前明确的缺员错误。退出快速编队并核对原关卡，不确认残缺阵容。
                if (!leave_failed_formation(stage)) {
                    report(failed, key);
                    return false;
                }
                skipped = "ReopenFormationSkipped";
                if (attempts.tried.size() < ReopenCopilotAttempts::Limit) {
                    report("ReopenFormationRetry", key);
                }
                continue;
            }
            if (!ready) {
                report(m_sanity_not_enough ? "ReopenSanityShort" : failed, key);
                return false;
            }

            // 作业已执行完动作，代理仍需点击编队页的开始按钮。两者共用结算和失败处理。
            ProcessTask battle(*this, { use_copilot ? "ReopenWait" : "ReopenTeam" });
            if (use_copilot) {
                battle.set_times_limit("ReopenWait", 50);
            }
            if (!battle.set_retry_times(4).run() || need_exit()) {
                report(failed, key);
                return false;
            }
            const auto& last = battle.get_last_task_name();
            if (last == "ReopenFailed" || (!use_copilot && last == "ReopenError")) {
                if (!leave_failed_battle(stage, last == "ReopenError")) {
                    report(failed, key);
                    return false;
                }
                if (m_auto_search && !need_exit()) {
                    use_copilot = true;
                    skipped = "ReopenDefeatSkipped";
                    continue;
                }
                report("ReopenDefeatSkipped", key);
                break;
            }
            const std::string stars = stage.raid ? "StageDrops-Stars-Adverse" : "StageDrops-Stars-3";
            if (last != "ReopenEnd" || !ProcessTask(*this, { stars }).set_retry_times(5).run() || need_exit()) {
                report(failed, key);
                return false;
            }
            report("ReopenStageCompleted", key);
            ProcessTask leave(*this, { "Copilot@ClickCornerUntilStartButton" });
            leave.set_times_limit("Copilot@ClickCornerUntilStartButton", 20);
            if (!leave.run() || need_exit()) {
                return false;
            }
            // 部分作业结算后直接回到地图，左上角返回按钮也是合法结束标志。
            const auto& flag = leave.get_last_task_name();
            if (flag.ends_with("BattleStartPreFlag-Return")) {
                detail_open = ProcessTask(*this, { "StageDetailOpened" }).set_retry_times(1).run();
            }
            else if (!flag.ends_with("BattleStartPreFlag")) {
                return false;
            }
            break;
        }
    }
    return !need_exit();
}

bool asst::SideStoryReopenTask::scan_missions(const std::vector<ReopenStage>& stages, std::vector<std::string>& pending)
{
    auto entry = m_sidestory_name + "-ReopenMission";
    if (!m_mission_entry.empty()) {
        entry = m_sidestory_name + "@ReopenMissionEntry";
        auto ocr = Task.get<OcrTaskInfo>(entry);
        if (!ocr) {
            return false;
        }
        ocr->text = { m_mission_entry };
    }
    // 旧活动的 OpenOpt 会直接进入普通区，先退回活动首页。
    if (!open_reopen_entry(entry, Task.has(m_sidestory_name + "-ReopenOpen"))) {
        return false;
    }

    // 无关任务页也可翻过。用识别到的文字区分不同的空页，截屏或 OCR 失败不能算作空页。
    struct MissionPage
    {
        ReopenMissions::Rows rows;
        std::vector<std::string> other_text;
        bool operator==(const MissionPage&) const = default;
    };

    auto read_stable_page = [&](int page) -> std::optional<MissionPage> {
        ReopenMissions observed;
        std::optional<MissionPage> last;
        for (int attempt = 0; attempt < 5 && !need_exit(); ++attempt) {
            if (attempt > 0 && !sleep(250)) {
                return std::nullopt;
            }
            const auto image = ctrler()->get_image();
            if (image.empty()) {
                last.reset();
                continue;
            }
            OCRer ocr(image);
            ocr.set_task_info("ReopenMissionRows");
            const auto words = ocr.analyze();
            if (!words) {
                last.reset();
                continue;
            }
            auto rows = ReopenMissions::parse(*words, stages);
            // 任务行增减可以重读，同一任务的完成状态冲突则必须停止。
            if (!rows || !observed.merge(*rows)) {
                LogWarn << __FUNCTION__ << "| Ambiguous or conflicting missions on page" << page;
                return std::nullopt;
            }
            MissionPage current { std::move(*rows), {} };
            if (current.rows.empty()) {
                for (const auto& word : *words) {
                    if (word.score >= 0.85 && !word.text.empty()) {
                        current.other_text.emplace_back(word.text);
                    }
                }
                if (current.other_text.empty()) {
                    last.reset();
                    continue;
                }
            }
            if (last && *last == current) {
                return current;
            }
            if (attempt > 0) {
                LogDebug << __FUNCTION__ << "| Waiting for stable missions on page" << page << "attempt" << attempt + 1;
            }
            last = std::move(current);
        }
        if (!need_exit()) {
            LogWarn << __FUNCTION__ << "| No stable mission rows on page" << page;
        }
        return std::nullopt;
    };

    ReopenMissions missions;
    const auto all_known = [&]() {
        return std::ranges::all_of(stages, [&](const auto& stage) {
            return missions.needs_run(stage.key()).has_value();
        });
    };
    // 翻页边缘可能只露出半行。到达底部后若仍有未知关卡，用较短的反向滑动补扫。
    for (const bool reverse : { false, true }) {
        if (reverse && all_known()) {
            break;
        }
        std::optional<MissionPage> previous;
        int repeats = 0;
        for (int page = 0; page < 24 && !need_exit(); ++page) {
            auto current = read_stable_page(page + 1);
            if (!current || need_exit()) {
                return false;
            }
            if (!missions.merge(current->rows)) {
                LogWarn << __FUNCTION__ << "| Conflicting mission state across pages on page" << page + 1;
                return false;
            }
            repeats = current == previous ? repeats + 1 : 0;
            if (repeats == 2 || (reverse && all_known())) {
                break;
            }
            previous = std::move(current);
            if (page == 23 || need_exit() ||
                !ProcessTask(*this, { reverse ? "ReopenMissionSwipeBack" : "ReopenMissionSwipe" }).run()) {
                return false;
            }
        }
    }
    if (missions.rows.empty() || need_exit() || !ProcessTask(*this, { "ReopenBack" }).set_retry_times(5).run()) {
        return false;
    }

    std::vector<std::string> completed;
    std::vector<std::string> unknown;
    for (const auto& stage : stages) {
        const auto key = stage.key();
        const auto required = missions.needs_run(key);
        if (!required) {
            unknown.emplace_back(key);
            LogWarn << __FUNCTION__ << "| Unverified mission, skipping:" << key;
            continue;
        }
        if (!*required) {
            completed.emplace_back(key);
        }
        else if (std::ranges::find(m_completed, key) == m_completed.end()) {
            pending.emplace_back(key);
        }
    }
    auto info = basic_info_with_what("ReopenMissionScanned");
    info["details"]["unknown"] = unknown;
    info["details"]["completed"] = completed;
    info["details"]["pending"] = pending;
    callback(AsstMsg::SubTaskExtraInfo, info);
    return !need_exit();
}

bool asst::SideStoryReopenTask::open_reopen_entry(const std::string& entry, bool from_lobby)
{
    if (need_exit() || !Task.has(entry)) {
        return false;
    }
    ProcessTask open(*this, { from_lobby ? entry : "ReopenBack" });
    if (!from_lobby && !open.override_next("ReopenBack", { entry })) {
        return false;
    }
    return open.set_retry_times(6).run() && !need_exit();
}

bool asst::SideStoryReopenTask::enter_ex(bool from_lobby)
{
    auto entry = m_sidestory_name + "-ReopenEX";
    if (!m_ex_entry.empty()) {
        entry = m_sidestory_name + "@ReopenEXEntry";
        auto ocr = Task.get<OcrTaskInfo>(entry);
        if (!ocr) {
            return false;
        }
        ocr->text = { m_ex_entry };
    }
    else if (!Task.has(entry)) {
        LogWarn << __FUNCTION__ << "| Missing EX entry:" << entry;
        return false;
    }
    return open_reopen_entry(entry, from_lobby);
}

bool asst::SideStoryReopenTask::enter_formation(const std::string& code, bool raid, bool proxy)
{
    m_sanity_not_enough = false;
    while (!need_exit()) {
        if (!ProcessTask(*this, { code + "@ClickedCorrectStage" }).set_retry_times(4).run() ||
            (raid && !ProcessTask(*this, { "RaidConfirm" }).set_retry_times(3).run())) {
            return false;
        }
        if (proxy) {
            ProcessTask prepare(*this, { "ReopenStartButton1" });
            auto times = prepare.register_plugin<FightTimesTaskPlugin>();
            times->set_retry_times(2);
            times->set_series(1);
            times->set_fight_times(1);
            if (!prepare.set_retry_times(3).run() || need_exit() || !times->confirmed_single_run() ||
                !ProcessTask(*this, { "UsePrtsSuccessCheck" }).set_retry_times(2).run()) {
                return false;
            }
        }

        // 在倍率调整后读取同一帧的理智与消耗。未确认理智不足时，即使出现补给弹窗也禁止确认。
        if (need_exit()) {
            return false;
        }
        const auto frame = ctrler()->get_image();
        if (frame.empty()) {
            return false;
        }
        const auto sanity = FightTimesTaskPlugin::analyze_sanity_remain(frame);
        const auto cost = FightTimesTaskPlugin::analyze_sanity_cost(frame);
        if (!sanity || !cost || *cost <= 0) {
            return false;
        }
        const bool insufficient = sanity->current < *cost;
        const int remaining = std::clamp(m_medicine, 0, 999) - m_cur_medicine;
        if (insufficient && remaining <= 0) {
            m_sanity_not_enough = true;
            return false;
        }
        // 插件失败不会阻断 ProcessTask，必须检查实际用量再决定是否重试同一关。
        ProcessTask start(*this, { proxy ? "ReopenStart" : "ReopenFormationStart" });
        auto medicine = start.register_plugin<MedicineCounterTaskPlugin>();
        medicine->set_retry_times(0);
        medicine->set_count(insufficient ? remaining : 0);
        if (need_exit() || !start.set_retry_times(8).run() || need_exit()) {
            return false;
        }
        const auto& last = start.get_last_task_name();
        if (proxy ? last == "ReopenReady" : last.ends_with("BattleQuickFormation")) {
            return true;
        }
        const auto used = medicine->get_used_count();
        if (last == "ReopenUseMedicine" && used > 0 && used <= remaining) {
            m_cur_medicine += used;
            continue;
        }
        m_sanity_not_enough = last == "ReopenUseMedicine" || last == "ReopenNoStone" || last == "ReopenStone";
        return false;
    }
    return false;
}

bool asst::SideStoryReopenTask::confirm_reopen_difficulty(const ReopenStage& stage)
{
    if (!stage.raid || need_exit()) {
        return !need_exit();
    }
    ProcessTask difficulty(*this, { "RaidConfirm", "ReopenUncheck", "ChangeToRaidDifficulty" });
    return difficulty.set_retry_times(5).run() && !need_exit() && difficulty.get_last_task_name() == "RaidConfirm" &&
           ProcessTask(*this, { stage.code() + "@ClickedCorrectStage" }).set_retry_times(3).run() && !need_exit();
}

bool asst::SideStoryReopenTask::restore_reopen_stage(const ReopenStage& stage, const std::string& screen)
{
    if (need_exit()) {
        return false;
    }
    const auto code = stage.code();
    if (screen == "StageDetailOpened") {
        return ProcessTask(*this, { code + "@ClickedCorrectStage" }).set_retry_times(3).run() &&
               confirm_reopen_difficulty(stage);
    }
    if (screen != "ReopenMapCheck") {
        return false;
    }

    // 返回按钮也存在于其他界面。必须先在地图上读到原关号，再选关并核对详情和难度。
    const auto target = code + "@ReopenMapTarget";
    auto ocr = Task.get<OcrTaskInfo>(target);
    if (!ocr) {
        return false;
    }
    ocr->text = { code };
    if (!ProcessTask(*this, { target }).set_retry_times(4).run() || need_exit()) {
        return false;
    }
    LogInfo << __FUNCTION__ << "| Returned to map, reopening" << stage.key();
    SideStoryStageNavigator navigator(m_callback, m_inst, m_task_chain);
    navigator.set_task_id(m_task_id);
    return navigator.select(stage.prefix, stage.number, true) == SideStoryStageNavigator::SelectResult::Selected &&
           confirm_reopen_difficulty(stage);
}

bool asst::SideStoryReopenTask::leave_failed_battle(const ReopenStage& stage, bool abandon)
{
    // 仅在已识别代理失误弹窗后匹配左侧放弃按钮，绝不点击右侧继续结算。
    if (need_exit() || (abandon && !ProcessTask(*this, { "ReopenAbandon" }).set_retry_times(3).run())) {
        return false;
    }
    ProcessTask leave(*this, { "StageDetailOpened", "ReopenDismissFailed", "ReopenExitFailure", "ReopenMapCheck" });
    return !need_exit() && leave.set_retry_times(20).run() && restore_reopen_stage(stage, leave.get_last_task_name());
}

bool asst::SideStoryReopenTask::leave_failed_formation(const ReopenStage& stage)
{
    ProcessTask leave(*this, { "ReopenQuickSelectionCheck" });
    return !need_exit() && leave.set_retry_times(4).run() && restore_reopen_stage(stage, leave.get_last_task_name());
}

bool asst::SideStoryReopenTask::run_reopen_copilot(const ReopenStage& stage, const std::string& filename, bool& missing)
{
    const auto code = stage.code();
    CopilotTask task(
        [this, &missing](AsstMsg msg, const json::value& info, Assistant* inst) {
            if (msg == AsstMsg::SubTaskError && info.get("subtask", "") == "BattleFormationTask" &&
                info.get("why", "") == "OperatorMissing") {
                missing = true;
            }
            if (m_callback) {
                m_callback(msg, info, inst);
            }
        },
        m_inst);
    task.set_task_id(m_task_id);
    using Support = BattleFormationTask::SupportUnitUsage;
    const auto support = m_use_support ? Support::WhenNeeded : Support::None;
    if (!task.set_params(
            json::object { { "filename", filename },
                           { "formation", true },
                           { "support_unit_usage", static_cast<int>(support) } })) {
        return false;
    }
    const auto map = Tile.find(task.get_stage_name());
    if (!map || map->first.code != code) {
        LogError << __FUNCTION__ << "| Copilot stage mismatch, expected:" << code;
        return false;
    }
    ProcessTask(*this, { "NotUsePrts" }).set_retry_times(0).run();
    if (need_exit() || ProcessTask(*this, { "UsePrtsSuccessCheck" }).set_retry_times(0).run() ||
        !enter_formation(code, stage.raid, false) || need_exit()) {
        return false;
    }
    task.start_from_formation();
    return task.run();
}
