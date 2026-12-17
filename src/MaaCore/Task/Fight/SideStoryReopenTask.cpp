#include "SideStoryReopenTask.h"

#include <charconv>
#include <string>
#include <utility>

#include "Config/Miscellaneous/TilePack.h"
#include "Config/TaskData.h"
#include "Task/Fight/FightTimesTaskPlugin.h"
#include "Task/Fight/MedicineCounterTaskPlugin.h"
#include "Task/Fight/StageQueueMissionCompletedTaskPlugin.h"
#include "Task/ProcessTask.h"
#include "Task/StageNavigationHelper.h"
#include "Utils/Logger.hpp"

std::optional<asst::SideStoryReopenTask::ParsedStage> asst::SideStoryReopenTask::parse_stage(std::string_view stage)
{
    constexpr std::string_view prefix = "SSReopen-";
    if (!stage.starts_with(prefix)) {
        return std::nullopt;
    }
    const std::string_view rest = stage.substr(prefix.size());

    const auto bracket = rest.find('[');
    const std::string_view name = rest.substr(0, bracket);
    if (name.size() != 2) {
        LogError << __FUNCTION__ << "Invalid sidestory name in stage" << stage;
        return std::nullopt;
    }

    ParsedStage parsed { .name = std::string(name), .selection = StageSelection {} };
    if (bracket == std::string_view::npos) {
        return parsed;
    }

    // 方括号必须成对并位于末尾
    const std::string_view selection_text = rest.substr(bracket + 1);
    if (!selection_text.ends_with(']') || selection_text.find(']') != selection_text.size() - 1) {
        LogError << __FUNCTION__ << "Invalid stage selection in stage" << stage;
        return std::nullopt;
    }

    auto selection = parse_stage_selection(selection_text.substr(0, selection_text.size() - 1));
    if (!selection) {
        LogError << __FUNCTION__ << "Invalid stage selection in stage" << stage;
        return std::nullopt;
    }
    parsed.selection = std::move(*selection);
    return parsed;
}

std::optional<asst::SideStoryReopenTask::StageSelection>
    asst::SideStoryReopenTask::parse_stage_selection(std::string_view text)
{
    // 序号上限只用于限制区间展开的规模，活动的普通关数量远小于它
    constexpr int MaxStageIndex = 20;

    const auto parse_index = [](std::string_view part) -> std::optional<int> {
        int value = 0;
        const auto [end, ec] = std::from_chars(part.data(), part.data() + part.size(), value);
        if (ec != std::errc() || end != part.data() + part.size() || value < 1 || value > MaxStageIndex) {
            return std::nullopt;
        }
        return value;
    };

    const auto trim = [](std::string_view part) {
        constexpr std::string_view blank = " \t";
        const auto first = part.find_first_not_of(blank);
        if (first == std::string_view::npos) {
            return std::string_view {};
        }
        return part.substr(first, part.find_last_not_of(blank) - first + 1);
    };

    StageSelection selection { .indices = {}, .open_ended = false };
    int last = 0; // 前一段的终点

    for (size_t pos = 0;;) {
        const auto comma = text.find(',', pos);
        const bool is_last = comma == std::string_view::npos;
        const std::string_view part = trim(text.substr(pos, is_last ? std::string_view::npos : comma - pos));

        const auto dash = part.find('-');
        const auto begin = parse_index(trim(part.substr(0, dash)));
        if (!begin) {
            return std::nullopt;
        }
        // 序号须从小到大书写，重复与重叠同样视为乱序
        if (*begin <= last) {
            return std::nullopt;
        }
        const std::string_view right =
            dash == std::string_view::npos ? std::string_view {} : trim(part.substr(dash + 1));
        if (dash == std::string_view::npos) {
            selection.indices.push_back(*begin);
            last = *begin;
        }
        else if (right.empty()) {
            // 右端省略表示打到末尾，后面不能再接其他序号段
            if (!is_last) {
                return std::nullopt;
            }
            selection.open_ended = true;
            selection.indices.push_back(*begin);
            last = *begin;
        }
        else {
            const auto end = parse_index(right);
            if (!end || *end < *begin) {
                return std::nullopt;
            }
            for (int index = *begin; index <= *end; ++index) {
                selection.indices.push_back(index);
            }
            last = *end;
        }

        if (is_last) {
            break;
        }
        pos = comma + 1;
    }

    return selection;
}

void asst::SideStoryReopenTask::set_sidestory_name(std::string sidestory_name)
{
    std::string upper_prefix = std::move(sidestory_name);
    std::ranges::transform(upper_prefix, upper_prefix.begin(), [](char ch) -> char {
        return static_cast<char>(::toupper(ch));
    });
    m_sidestory_name = upper_prefix;
}

void asst::SideStoryReopenTask::set_stage_selection(StageSelection selection)
{
    m_stage_selection = std::move(selection);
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

    if (m_stage_selection.indices.empty()) {
        LogError << __FUNCTION__ << "No stage selected";
        return false;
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

    const auto& indices = m_stage_selection.indices;

    // 第一个要打的关卡就不可用，说明活动未开放或序号有误
    const auto report_first_stage_not_found = [this](const std::string& stage_code) {
        json::value battle_info = basic_info_with_what("StageQueueStageNotFound");
        battle_info["details"]["stage_code"] = stage_code;

        callback(AsstMsg::SubTaskExtraInfo, battle_info);
        return false;
    };

    for (size_t i = 0;; ++i) {
        if (need_exit()) {
            return false;
        }

        // 右端省略的区间在最后一个写明的序号之后继续递增
        int stage_index = 0;
        if (i < indices.size()) {
            stage_index = indices[i];
        }
        else if (m_stage_selection.open_ended) {
            stage_index = indices.back() + static_cast<int>(i - indices.size()) + 1;
        }
        else {
            break;
        }

        const auto stage_code = make_stage_code(stage_index);

        // 活动没有这一关时，前面的关卡已经打完
        const bool not_in_activity =
            has_tile_data ? !has_stage_in_tile(stage_code) : stage_index > FallbackMaxStageIndex;
        if (not_in_activity) {
            if (i == 0) {
                LogWarn << __FUNCTION__ << "First stage not in activity" << stage_code;
                return report_first_stage_not_found(stage_code);
            }
            LogInfo << __FUNCTION__ << "Stage not in activity, stop before" << stage_code;
            break;
        }
        const auto select_result = select_stage(stage_index);
        if (select_result == SelectStageResult::Failed) {
            return false;
        }
        if (select_result == SelectStageResult::NotFound) {
            if (i == 0) {
                return report_first_stage_not_found(stage_code);
            }
            // 开放段的关卡在地图上选不到，多半是尚未解锁，视为已到末尾
            if (i >= indices.size()) {
                LogInfo << __FUNCTION__ << "Stage not found on map, stop before" << stage_code;
                return true;
            }
            // 显式写出的关卡在地图上选不到，跳过继续
            LogInfo << __FUNCTION__ << "Stage not found on map, skip" << stage_code;
            continue;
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

/// <summary>
/// 点选关卡
/// </summary>
/// <param name="stage_index">第几关，从1开始</param>
asst::SideStoryReopenTask::SelectStageResult asst::SideStoryReopenTask::select_stage(int stage_index)
{
    LogTraceFunction;

    const auto m_stage_code = m_sidestory_name + "-" + std::to_string(stage_index);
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
        Log.info("Stage template found, using template matching for", m_stage_code, ", templ:", templ_path);
        Task.get<MatchTaskInfo>(m_stage_code + "@ClickStageByTemplate")->templ_names = { templ_path + ".png" };
        Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStageByTemplateOrSwipe")->text = { m_stage_code };
        return run_nav(m_stage_code + "@StageNavigationByTemplateMatchBegin");
    }

    Task.get<OcrTaskInfo>(m_stage_code + "@ClickStageName")->text = { m_stage_code };
    Task.get<OcrTaskInfo>(m_stage_code + "@ClickedCorrectStage")->text = { m_stage_code };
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
