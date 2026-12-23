#include "AwardTask.h"

#include <utility>

#include "Config/TaskData.h"
#include "Task/Miscellaneous/ScreenshotTaskPlugin.h"
#include "Task/Miscellaneous/YellowTicketBalanceTaskPlugin.h"
#include "Task/ProcessTask.h"

#include "Utils/Logger.hpp"

asst::AwardTask::AwardTask(const AsstCallback& callback, Assistant* inst) :
    InterfaceTask(callback, inst, TaskType),
    award_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    mail_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    recruit_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    orundum_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    mining_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    specialaccess_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    signinevent_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    green_ticket_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    yellow_ticket_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType)),
    red_ticket_task_ptr(std::make_shared<ProcessTask>(m_callback, m_inst, TaskType))

{
    LogTraceFunction;

    award_task_ptr->set_tasks({ "AwardBegin" });
    mail_task_ptr->set_tasks({ "MailBegin" });
    recruit_task_ptr->set_tasks({ "RecruitingActivitiesBegin" });
    orundum_task_ptr->set_tasks({ "OrundumActivitiesBegin" });
    mining_task_ptr->set_tasks({ "MiningActivitiesBegin" });
    specialaccess_task_ptr->set_tasks({ "SpecialAccessActivitiesBegin" });
    signinevent_task_ptr->set_tasks({ "SignInEventBegin" });
    green_ticket_task_ptr->set_tasks({ "Monthly@GreenTicket@Store@Begin" });
    yellow_ticket_task_ptr->set_tasks({ "Monthly@YellowTicket@Store@Begin" });
    red_ticket_task_ptr->set_tasks({ "Monthly@RedTicket@Store@Begin" });

    award_task_ptr->register_plugin<ScreenshotTaskPlugin>();
    yellow_ticket_task_ptr->register_plugin<YellowTicketBalanceTaskPlugin>();

    m_subtasks.emplace_back(award_task_ptr);
    m_subtasks.emplace_back(mail_task_ptr);
    m_subtasks.emplace_back(recruit_task_ptr);
    m_subtasks.emplace_back(orundum_task_ptr);
    m_subtasks.emplace_back(mining_task_ptr);
    m_subtasks.emplace_back(specialaccess_task_ptr);
    m_subtasks.emplace_back(signinevent_task_ptr);
    m_subtasks.emplace_back(green_ticket_task_ptr);
    m_subtasks.emplace_back(yellow_ticket_task_ptr);
    m_subtasks.emplace_back(red_ticket_task_ptr);
}

bool asst::AwardTask::set_params(const json::value& params)
{
    LogTraceFunction;

    bool award = params.get("award", true);
    bool mail = params.get("mail", false);
    bool recruit = params.get("recruit", false);
    bool orundum = params.get("orundum", false);
    bool mining = params.get("mining", false);
    bool specialaccess = params.get("specialaccess", false);
    bool signinevent = params.get("signinevent", false);

    bool green_ticket_floor1 = params.get("green_ticket_floor1", false);
    bool green_ticket_floor2_headhunting_permit = params.get("green_ticket_floor2_headhunting_permit", false);
    bool green_ticket_floor2_recruitment_permit = params.get("green_ticket_floor2_recruitment_permit", false);
    const bool green_ticket_store =
        green_ticket_floor1 || green_ticket_floor2_headhunting_permit || green_ticket_floor2_recruitment_permit;
    bool yellow_ticket_headhunting_permit = params.get("yellow_ticket_headhunting_permit", false);
    bool yellow_ticket_module_data_block = params.get("yellow_ticket_module_data_block", false);
    const bool yellow_ticket_store = yellow_ticket_headhunting_permit || yellow_ticket_module_data_block;
    bool red_ticket_module_data_block = params.get("red_ticket_module_data_block", false);

    // 旧资源会将月度兑换入口隐式解析为已有的商店任务链（黄票会购买寻访凭证），缺少专用任务时不接受参数
    if (!m_running && ((green_ticket_store && Task.get("MonthlyGreenTicketFloor2") == nullptr) ||
                       (yellow_ticket_store && Task.get("MonthlyYellowTicketSelected") == nullptr) ||
                       (red_ticket_module_data_block && Task.get("MonthlyRedTicketYellowSelected") == nullptr))) {
        LogError << __FUNCTION__ << "Monthly ticket exchange requires updated resources";
        return false;
    }

    award_task_ptr->set_enable(award);
    mail_task_ptr->set_enable(mail);
    recruit_task_ptr->set_enable(recruit);
    orundum_task_ptr->set_enable(orundum);
    mining_task_ptr->set_enable(mining);
    specialaccess_task_ptr->set_enable(specialaccess);
    signinevent_task_ptr->set_enable(signinevent);

    // 月度兑换会花费凭证，进店后的流程不随参数改变，不支持运行中设置
    if (m_running) {
        return true;
    }

    green_ticket_task_ptr->set_enable(green_ticket_store);
    yellow_ticket_task_ptr->set_enable(yellow_ticket_store);
    red_ticket_task_ptr->set_enable(red_ticket_module_data_block);

    // 默认先买空寻访凭证，再兑换模组数据块；未勾选的商品直接跳过
    if (yellow_ticket_store) {
        constexpr std::string_view YellowTicketSelected = "MonthlyYellowTicketSelected";
        if (yellow_ticket_headhunting_permit) {
            yellow_ticket_task_ptr->remove_override_next(YellowTicketSelected);
        }
        else if (!yellow_ticket_task_ptr->override_next(
                     YellowTicketSelected,
                     { "MonthlyYellowTicketFindModuleDataBlock" })) {
            return false;
        }

        constexpr std::string_view YellowTicketPermitSoldOut = "MonthlyYellowTicketHeadhuntingPermitSoldOut";
        if (yellow_ticket_module_data_block) {
            yellow_ticket_task_ptr->remove_override_next(YellowTicketPermitSoldOut);
        }
        else if (!yellow_ticket_task_ptr->override_next(
                     YellowTicketPermitSoldOut,
                     { "MonthlyYellowTicketCompleted" })) {
            return false;
        }
    }

    if (!green_ticket_store) {
        return true;
    }

    // 不买第一层时直接去第二层；第二层每月需买空第一层才会解锁，未解锁时流程以未完成结束
    constexpr std::string_view GreenTicketChooseTicketType = "Monthly@GreenTicket@Store@ChooseTicketType";
    if (green_ticket_floor1) {
        green_ticket_task_ptr->remove_override_next(GreenTicketChooseTicketType);
    }
    else if (!green_ticket_task_ptr->override_next(
                 GreenTicketChooseTicketType,
                 { "Monthly@GreenTicket@Store@EnterTicketStore@LoadingIcon",
                   "Monthly@GreenTicket@Store@ClickSecondFloor" })) {
        return false;
    }

    // 第二层只查找勾选的商品，勾选的商品都识别到售罄才算买完；都不买时停在第二层即说明第一层已买空
    std::vector<std::string> floor2_next;
    if (green_ticket_floor2_headhunting_permit) {
        floor2_next.emplace_back("Monthly@GreenTicket@Store@ClickSecondFloorItem_Headhunting_Permit");
    }
    if (green_ticket_floor2_recruitment_permit) {
        floor2_next.emplace_back("Monthly@GreenTicket@Store@ClickSecondFloorItem_Recruitment_Permit");
    }
    if (green_ticket_floor2_headhunting_permit) {
        floor2_next.emplace_back("MonthlyGreenTicketHeadhuntingPermitSoldOut");
    }
    else if (green_ticket_floor2_recruitment_permit) {
        floor2_next.emplace_back("MonthlyGreenTicketRecruitmentPermitSoldOut");
    }
    floor2_next.emplace_back(floor2_next.empty() ? "MonthlyGreenTicketCompleted" : "MonthlyGreenTicketFloor2Swipe");
    if (!green_ticket_task_ptr->override_next("MonthlyGreenTicketFloor2", std::move(floor2_next))) {
        return false;
    }

    constexpr std::string_view HeadhuntingPermitSoldOut = "MonthlyGreenTicketHeadhuntingPermitSoldOut";
    if (green_ticket_floor2_recruitment_permit) {
        green_ticket_task_ptr->remove_override_next(HeadhuntingPermitSoldOut);
        return true;
    }
    return green_ticket_task_ptr->override_next(HeadhuntingPermitSoldOut, { "MonthlyGreenTicketCompleted" });
}
