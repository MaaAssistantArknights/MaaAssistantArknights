#include "SideStoryReopenTask.h"

#include <algorithm>
#include <cctype>

#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/TilePack.h"
#include "Config/TaskData.h"
#include "Task/Fight/FightTimesTaskPlugin.h"
#include "Task/Fight/MedicineCounterTaskPlugin.h"
#include "Task/Fight/StageQueueMissionCompletedTaskPlugin.h"
#include "Task/ProcessTask.h"
#include "Task/StageNavigationHelper.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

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

    ProcessTask(*this, { "ChapterSwipeToTheLeft" }).run();

    /*
    const auto& m_sidestory_reopen_task = m_sidestory_name + "ChapterTo" + m_sidestory_name;
    if (!Task.get(m_sidestory_reopen_task)) {
        Log.error(__FUNCTION__, m_sidestory_reopen_task, "task not exists");

        json::value task_not_exists = basic_info_with_what("SideStoryReopenTaskNotExists");
        callback(AsstMsg::SubTaskExtraInfo, task_not_exists);
        return false;
    }

    if (!at_normal_page() && !navigate_to_normal_page()) {
        Log.error(__FUNCTION__, "could not navigate to normal page");
        return false;
    }*/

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
        // 检查 / 激活代理，代不了就下一关
        if (!activate_prts()) {
            json::value battle_info = basic_info_with_what("StageQueueUnableToAgent");
            battle_info["details"]["stage_code"] = stage_code;
            callback(AsstMsg::SubTaskExtraInfo, battle_info);
            continue;
        }

        auto result = fight(false, false);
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
        if (!result) {
            // 遇到掉线、意外情况，结束任务
            return false;
        }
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

    const auto m_stage_code = m_sidestory_name + "-" + std::to_string(stage_index);
    std::string replace_m_stage_code = m_stage_code;
    utils::string_replace_all_in_place(replace_m_stage_code, { { "-", "" } });
    const auto expected_last_task = m_stage_code + "@ClickedCorrectStage";

    auto run_nav = [&](const std::string& entry_task) -> SelectStageResult {
        auto nav_task = ProcessTask(*this, { entry_task });
        if (!nav_task.run() || need_exit()) {
            return SelectStageResult::Failed;
        }
        return nav_task.get_last_task_name() == expected_last_task ? SelectStageResult::Selected
                                                                   : SelectStageResult::NotFound;
    };

    // 优先检查是否存在对应活动关卡名的模板资源，如果存在则走模板匹配
    std::string templ_path = StageNavigationHelper::get_stage_template_path(m_stage_code);
    if (!templ_path.empty()) {
        LogInfo << __FUNCTION__ << "| stage template found, using template matching for" << m_stage_code
                << "templ:" << templ_path;
        auto click_by_templ = Task.get<MatchTaskInfo>(m_stage_code + "@ClickStageByTemplate");
        auto clicked_correct = Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStage");
        if (!click_by_templ || !clicked_correct) {
            LogError << __FUNCTION__ << "| stage template navigation task not found for" << m_stage_code;
            return SelectStageResult::Failed;
        }
        click_by_templ->templ_names = { templ_path + ".png" };
        clicked_correct->text = { m_stage_code, replace_m_stage_code };
        return run_nav(m_stage_code + "@StageNavigationByTemplateMatchBegin");
    }

    auto click_stage_name = Task.get<OcrTaskInfo>(m_stage_code + "@ClickStageName");
    auto clicked_correct = Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStage");
    if (!click_stage_name || !clicked_correct) {
        LogError << __FUNCTION__ << "| stage ocr navigation task not found for" << m_stage_code;
        return SelectStageResult::Failed;
    }
    click_stage_name->text = { m_stage_code };
    clicked_correct->text = { m_stage_code, replace_m_stage_code };
    return run_nav(m_stage_code + "@StageNavigationBegin");
}

/// <summary>
/// 检查 / 激活代理
/// </summary>
bool asst::SideStoryReopenTask::activate_prts()
{
    LogTraceFunction;
    return ProcessTask(*this, { "StageQueue@CheckPrts" }).run();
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
    if (!result) {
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
    m_cur_medicine = 0;
    m_cur_stone = 0;
}
