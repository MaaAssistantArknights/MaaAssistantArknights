#include "YellowTicketBalanceTaskPlugin.h"

#include "Config/GeneralConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/TemplDetOCRer.h"

bool asst::YellowTicketBalanceTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskCompleted || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    const std::string task = details.get("details", "task", "");
    return task == "MonthlyYellowTicketHeadhuntingPermitInStock" ||
           task == "MonthlyYellowTicketTenRollHeadhuntingPermitInStock" ||
           task == "MonthlyYellowTicketModuleDataBlockInStock";
}

bool asst::YellowTicketBalanceTaskPlugin::_run()
{
    LogTraceFunction;

    auto* process_task = dynamic_cast<ProcessTask*>(m_task_ptr);
    if (process_task == nullptr) {
        LogError << __FUNCTION__ << "not attached to a ProcessTask";
        return true;
    }

    const std::string& task_name = process_task->get_last_task_name();
    const auto& params = Task.get(task_name)->special_params;
    const auto balance = recognize_balance();
    if (!balance || params.empty()) {
        LogError << __FUNCTION__ << task_name << "unable to compare the yellow ticket balance with" << params;
        process_task->override_next(task_name, { "MonthlyYellowTicketBalanceUnrecognized" });
        return true;
    }

    const int cost = params.front();
    LogInfo << __FUNCTION__ << task_name << "balance:" << *balance << ", cost:" << cost;
    if (*balance < cost) {
        process_task->override_next(task_name, { "MonthlyYellowTicketUnderfunded" });
    }
    return true;
}

std::optional<int> asst::YellowTicketBalanceTaskPlugin::recognize_balance() const
{
    constexpr int MaxTimes = 5;

    std::optional<int> last;
    for (int i = 0; i < MaxTimes && !need_exit(); ++i) {
        const auto balance = analyze_balance(ctrler()->get_image());
        if (balance && balance == last) {
            return balance;
        }
        last = balance;
        sleep(Config.get_options().task_delay);
    }
    return std::nullopt;
}

std::optional<int> asst::YellowTicketBalanceTaskPlugin::analyze_balance(const cv::Mat& image)
{
    TemplDetOCRer analyzer(image);
    analyzer.set_task_info("MonthlyYellowTicketBalance", "MonthlyYellowTicketBalanceOcr");
    const auto result_opt = analyzer.analyze();
    if (!result_opt) {
        LogWarn << __FUNCTION__ << "yellow ticket balance not found";
        return std::nullopt;
    }

    const std::string& text = result_opt->front().text;
    int balance = 0;
    if (!utils::chars_to_number<int, true>(text, balance)) {
        LogWarn << __FUNCTION__ << "yellow ticket balance is not a number:" << text;
        return std::nullopt;
    }
    return balance;
}
