#include "FightTask.h"

#include <algorithm>
#include <boost/regex.hpp>
#include <cctype>
#include <utility>

#include "Config/TaskData.h"
#include "Task/Fight/DrGrandetTaskPlugin.h"
#include "Task/Fight/FightTimesTaskPlugin.h"
#include "Task/Fight/MedicineCounterTaskPlugin.h"
#include "Task/Fight/SideStoryReopenTask.h"
#include "Task/Fight/StageDropsTaskPlugin.h"
#include "Task/Fight/StageNavigationTask.h"
#include "Task/Miscellaneous/ScreenshotTaskPlugin.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"

asst::FightTask::FightTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    m_start_up_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    m_stage_navigation_task_ptr(std::make_shared<StageNavigationTask>(m_callback, m_inst, TaskType)),
    m_fight_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    m_sidestory_reopen_task_ptr(std::make_shared<SideStoryReopenTask>(m_callback, m_inst, TaskType))
{
    LogTraceFunction;

    // 进入选关界面
    // 对于指定关卡，就是主界面的“终端”点进去
    // 对于当前/上次，就是点到 蓝色开始行动 为止。
    m_start_up_task_ptr->set_times_limit("StartButton1", 0)
        .set_times_limit("StartButton2", 0)
        .set_times_limit("StoneConfirm", 0)
        .set_times_limit("StageSNReturnFlag", 0)
        .set_times_limit("PRTS1", 0)
        .set_times_limit("PRTS2", 0)
        .set_times_limit("PRTS3", 0)
        .set_times_limit("EndOfAction", 0)
        .set_retry_times(5);
    m_start_up_task_ptr->register_plugin<ScreenshotTaskPlugin>();

    m_stage_navigation_task_ptr->set_fight_task_ptr(m_fight_task_ptr);
    m_stage_navigation_task_ptr->set_enable(false).set_retry_times(0);
    m_sidestory_reopen_task_ptr->set_enable(false).set_retry_times(0);

    // 开始战斗任务
    m_fight_task_ptr->set_tasks({ "FightBegin" })
        .set_times_limit("MedicineConfirm", 0)
        .set_times_limit("StoneConfirm", 0)
        .set_times_limit("StartButton1", INT_MAX)
        .set_times_limit("StartButton2", INT_MAX);

    m_stage_drops_plugin_ptr = m_fight_task_ptr->register_plugin<StageDropsTaskPlugin>();
    m_stage_drops_plugin_ptr->set_retry_times(0);
    m_dr_grandet_task_plugin_ptr = m_fight_task_ptr->register_plugin<DrGrandetTaskPlugin>();
    m_dr_grandet_task_plugin_ptr->set_enable(false);
    m_fight_times_prt = m_fight_task_ptr->register_plugin<FightTimesTaskPlugin>();
    m_fight_times_prt->set_retry_times(3);
    m_medicine_plugin = m_fight_task_ptr->register_plugin<MedicineCounterTaskPlugin>();

    m_subtasks.emplace_back(m_start_up_task_ptr);
    m_subtasks.emplace_back(m_stage_navigation_task_ptr);
    m_subtasks.emplace_back(m_fight_task_ptr);
    m_subtasks.emplace_back(m_sidestory_reopen_task_ptr);
}

bool asst::FightTask::set_params(const json::value& params)
{
    LogTraceFunction;

    const std::string stage = params.get("stage", "");
    const int medicine = params.get("medicine", 0);
    int medicine_expire_days = 0;
    if (auto expiring_day_opt = params.find<int>("medicine_expire_days"); !expiring_day_opt) {
        if (auto opt = params.find<int>("expiring_medicine"); opt) {
            medicine_expire_days = opt.value() == 0 ? 0 : 2;
            LogWarn << "================  DEPRECATED  ================";
            LogWarn << __FUNCTION__
                    << " 'expiring_medicine' is deprecated since v6.8.0, please use 'medicine_expire_days' instead.";
            LogWarn << "================  DEPRECATED  ================";
        }
    }
    else {
        medicine_expire_days = expiring_day_opt.value();
    }
    if (medicine_expire_days < 0) {
        LogError << __FUNCTION__ << "Invalid medicine_expire_days," << medicine_expire_days;
        return false;
    }

    const int stone = params.get("stone", 0);
    const int times = params.get("times", INT_MAX);
    const int series = params.get("series", 1);
    int min_series = params.get("min_series", 1);

    bool is_new_series_list = Task.get("FightSeries-OldMethodFlag") == nullptr;
    if (series < -1 || (series > 10 && is_new_series_list) || (series > 6 && !is_new_series_list)) {
        Log.error("Invalid series");
        return false;
    }
    if (min_series < 1 || min_series > 10) {
        LogWarn << __FUNCTION__ << "Invalid min_series," << min_series << ", fallback to 1";
        min_series = 1;
    }
    // 剿灭作战和未指定具体关卡（当前/上次）不检查最小倍率
    if (stage.empty() || stage.ends_with("Annihilation")) {
        min_series = 1;
    }

    bool enable_penguin = params.get("report_to_penguin", false);
    std::string penguin_id = params.get("penguin_id", "");
    bool enable_yituliu = params.get("report_to_yituliu", false);
    std::string yituliu_id = params.get("yituliu_id", "");
    std::string server = params.get("server", "CN");
    std::string client_type = params.get("client_type", std::string());
    bool is_dr_grandet = params.get("DrGrandet", false);

    std::unordered_map<std::string, int> drops;
    if (auto opt = params.find<json::object>("drops")) {
        for (const auto& [item_id, quantity] : opt.value()) {
            if (!quantity.is<int>()) {
                LogError << __FUNCTION__ << "| Invalid drop quantity for item:" << item_id;
                return false;
            }
            drops.insert_or_assign(item_id, quantity.as_integer());
        }
    }

    // 先校验并更新导航目标，失败时不修改子任务与插件的既有状态，
    // 避免排队中编辑非法关卡或外部传入无效参数时破坏原任务配置
    bool is_sidestory_reopen = false;
    std::string reopen_prefix;
    if (!m_running && !stage.empty()) {
        static const boost::regex sidestory_reopen_regex(R"(^SSReopen-([A-Za-z]{2})$)", boost::regex::icase);
        boost::smatch reopen_sm;
        if (boost::regex_match(stage, reopen_sm, sidestory_reopen_regex)) {
            reopen_prefix = reopen_sm[1].str();
            std::ranges::transform(reopen_prefix, reopen_prefix.begin(), [](const char ch) -> char {
                return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
            });
            if (Task.has(reopen_prefix + "-CustomStageNavFlag") ||
                !m_stage_navigation_task_ptr->set_stage_name(reopen_prefix + "-OpenOpt")) {
                LogError << __FUNCTION__ << "| StageNavigationTask not support sidestory reopen stage:" << stage;
                return false;
            }
            is_sidestory_reopen = true;
        }
        else if (!m_stage_navigation_task_ptr->set_stage_name(stage)) {
            LogError << __FUNCTION__ << "| Cannot set stage:" << stage;
            return false;
        }
    }

    if (!m_running) {
        m_fight_times_prt->reset_min_series_bypass();
    }
    m_fight_times_prt->set_fight_times(times);
    m_medicine_plugin->set_reduce_when_exceed(series == 0);
    m_fight_times_prt->set_series(series);
    m_fight_times_prt->set_min_series(min_series);
    m_stage_drops_plugin_ptr->set_specify_quantity(drops);

    if (!m_running) {
        if (stage.empty()) {
            m_start_up_task_ptr->set_tasks({ "LastOrCurBattleBegin" }).set_times_limit("GoLastBattle", INT_MAX);
            m_stage_navigation_task_ptr->set_enable(false);
            m_sidestory_reopen_task_ptr->set_enable(false);
        }
        else if (is_sidestory_reopen) {
            m_start_up_task_ptr->set_tasks({ "StageBegin" }).set_times_limit("GoLastBattle", 0);
            m_sidestory_reopen_task_ptr->set_sidestory_name(reopen_prefix);
            m_sidestory_reopen_task_ptr->set_enable(true);
            m_stage_navigation_task_ptr->set_enable(true);
        }
        else {
            m_start_up_task_ptr->set_tasks({ "StageBegin" }).set_times_limit("GoLastBattle", 0);
            m_sidestory_reopen_task_ptr->set_enable(false);
            m_stage_navigation_task_ptr->set_enable(true);
        }
        m_fight_task_ptr->set_enable(!m_sidestory_reopen_task_ptr->get_enable());
        m_stage_drops_plugin_ptr->set_server(server);
    }

    // times=0 视为跳过本任务（如库存保持判定无需进图）：禁用全部子任务。
    // 任务排队中则瞬间以成功结束；已开始则在当前子任务的节点边界优雅中断。
    if (times == 0) {
        m_start_up_task_ptr->set_enable(false);
        m_stage_navigation_task_ptr->set_enable(false);
        m_fight_task_ptr->set_enable(false);
        m_sidestory_reopen_task_ptr->set_enable(false);
    }
    else if (!m_running) {
        // times>0 重新下发时，恢复可能被 times=0 禁用的启动子任务，保证状态可逆；
        // 其余子任务的 enable 由上方 !m_running 块按最新参数重算
        m_start_up_task_ptr->set_enable(true);
    }

    m_stage_drops_plugin_ptr->set_target_stage(stage);
    m_fight_task_ptr->set_times_limit("MedicineConfirm", medicine)
        .set_times_limit("ExpiringMedicineConfirm", medicine_expire_days == 0 ? 0 : 9999)
        .set_times_limit("StoneConfirm", stone)
        .set_times_limit("StartButton1", times)
        .set_times_limit("StartButton2", times);
    m_medicine_plugin->set_count(medicine);
    m_medicine_plugin->set_expire_days(medicine_expire_days);
    m_medicine_plugin->set_dr_grandet(is_dr_grandet);
    m_dr_grandet_task_plugin_ptr->set_enable(is_dr_grandet);
    m_stage_drops_plugin_ptr->set_enable_penguin(enable_penguin);
    m_stage_drops_plugin_ptr->set_penguin_id(penguin_id);
    m_stage_drops_plugin_ptr->set_enable_yituliu(enable_yituliu);
    m_stage_drops_plugin_ptr->set_yituliu_id(penguin_id);

    m_sidestory_reopen_task_ptr->set_medicine(medicine);
    m_sidestory_reopen_task_ptr->set_expiring_medicine(medicine_expire_days == 0 ? 0 : 9999);
    m_sidestory_reopen_task_ptr->set_stone(stone);
    m_sidestory_reopen_task_ptr->set_enable_penguin(enable_penguin);
    m_sidestory_reopen_task_ptr->set_penguin_id(std::move(penguin_id));
    m_sidestory_reopen_task_ptr->set_enable_yituliu(enable_yituliu);
    m_sidestory_reopen_task_ptr->set_server(server);

    return true;
}
