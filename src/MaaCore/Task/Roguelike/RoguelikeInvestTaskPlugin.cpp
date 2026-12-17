#include "RoguelikeInvestTaskPlugin.h"

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Task/Roguelike/RoguelikeControlTaskPlugin.h"
#include "Utils/Logger.hpp"
#include "Vision/RegionOCRer.h"

bool asst::RoguelikeInvestTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    if (m_invset_error) {
        return false;
    }

    const auto& task_name = details.get("details", "task", "");
    if (task_name.ends_with("Roguelike@StageTraderInvestConfirm")) {
        return m_invest_count < m_maximum;
    }
    else {
        return false;
    }
}

bool asst::RoguelikeInvestTaskPlugin::load_params(const json::value& params)
{
    m_maximum = params.get("investments_count", INT_MAX);
    m_stop_when_full = params.get("stop_when_investment_full", false);

    return true;
}

bool asst::RoguelikeInvestTaskPlugin::_run()
{
    LogTraceFunction;

    auto image = ctrler()->get_image();
    int count = 0;                     // 当次已投资的个数
    int retry = 0;                     // 重试次数
    auto deposit = get_deposit(image); // 当前的存款
    // auto wallet = get_wallet(image); // 当前的钱包余额
    int count_limit = m_maximum - m_invest_count; // 可用投资次数
    const auto& settlement = [&](auto& image) {
        int retry = 0;
        while (!need_exit()) {
            if (auto ocr = get_deposit(image); ocr) {
                if (*ocr >= 0 && *ocr <= 999 && *ocr >= *deposit) {
                    count += *ocr - *deposit;
                    deposit = *ocr;
                    break;
                }
            }
            if (retry++ > 5) {
                Log.error(__FUNCTION__, "failed to get deposit in investable state");
                save_img(utils::path("debug") / utils::path("roguelike") / utils::path("invest_system"));
                break;
            }
            sleep(500);
            image = ctrler()->get_image();
        }
    };
    // 投资确认按钮
    const auto& click_rect = Task.get("Roguelike@StageTraderInvest-Confirm")->specific_rect;
    LogInfo << __FUNCTION__ << "start investing, deposit: " << deposit.value_or(-1)
            << ", investable count: " << count_limit;
    while (!need_exit() && deposit && *deposit < 999 && count_limit - count > 0) {
        int times = std::min(15, count_limit - count);
        while (!need_exit() && times > 0) {
            ctrler()->click(click_rect);
            sleep(100);
            times--;
        }
        if (count_limit - count < 5) {
            sleep(500);
        }
        image = ctrler()->get_image();
        if (is_investment_available(image)) {          // 检查是否处于可投资状态
            const auto& wallet_ = get_wallet(image);   // 获取当前钱包余额
            const auto& deposit_ = get_deposit(image); // 获取当前存款
            if (!wallet_) {
                Log.error(__FUNCTION__, "failed to get wallet balance");
            }
            if (wallet_ && *wallet_ == 0) { // 手头没钱了
                Log.info(__FUNCTION__, "no money left, exit investing");
                settlement(image);
                break;
            }
            else if (!deposit_ || *deposit_ < 0 || *deposit_ > 999 || deposit.value_or(-1) == *deposit_) {
                Log.warn(__FUNCTION__, "abnormal deposit, retry: ", ++retry);
            }
            else if (deposit_) {
                count += *deposit_ - *deposit;
                deposit = *deposit_;
                retry = 0;
            }
            if (retry == 0) {
                continue;
            }
            else if (retry > 20) {
                Log.error(__FUNCTION__, "invest failed after too many retries, exit investing");
                save_img(utils::path("debug") / utils::path("roguelike") / utils::path("invest_system"));
                break;
            }
            else {
                sleep(200);
            }
        }
        else if (is_investment_error(image)) {
            m_invset_error = true;
            Log.info(__FUNCTION__, "invest system error, exit investing");

            sleep(500); // 此处UI有一个从左往右的移动，等待后重新截图，防止UI错位
            auto ocr = get_deposit_when_error(ctrler()->get_image());
            if (ocr) {
                // 可继续投资 / 到达投资上限999
                count += *ocr - deposit.value_or(0);
                deposit = *ocr;
            }
            else {
                Log.error(__FUNCTION__, "failed to get deposit in error state");
                save_img(utils::path("debug") / utils::path("roguelike") / utils::path("invest_system"));
            }

            break;
        }
        else {
            Log.error(__FUNCTION__, "unknown state, investing aborted");
            return false;
        }
    }

    const auto total = count + m_invest_count;

    auto info = basic_info_with_what("RoguelikeInvestment");
    info["details"]["count"] = count;
    info["details"]["total"] = total;
    info["details"]["deposit"] = deposit ? *deposit : -1;
    callback(AsstMsg::SubTaskExtraInfo, info);

    LogInfo << __FUNCTION__ << "invest round finished, count: " << count << ", total: " << total
            << "; deposit: " << (deposit ? *deposit : -1);
    m_invest_count = total;

    if (count >= 0 && count_limit <= count) {
        Log.info(__FUNCTION__, "investment reached the configured limit: ", m_maximum);
        auto cb = basic_info_with_what("RoguelikeInvestmentReachLimit");
        cb["details"]["limit"] = m_maximum;
        callback(AsstMsg::SubTaskExtraInfo, cb);
        stop_roguelike();
        return true;
    }
    if (deposit.value_or(0) < 999) {
    }
    else if (m_stop_when_full) {
        Log.info(__FUNCTION__, "deposit is full");
        auto cb = basic_info_with_what("RoguelikeInvestmentReachFull");
        cb["details"]["deposit"] = 999;
        callback(AsstMsg::SubTaskExtraInfo, cb);
        // Opening mode is a manual handover, not the normal investment grind.
        // Keep the investment screen and the current exploration intact.
        if (m_config->get_mode() == RoguelikeMode::BlackFlowStartRun) {
            m_task_ptr->set_enable(false);
        }
        else {
            stop_roguelike();
        }
        return true;
    }
    else if (auto ptr = dynamic_cast<ProcessTask*>(m_task_ptr)) {
        ptr->set_times_limit("Roguelike@StageTraderInvestSystem", 0);
        return true;
    }
    else {
        LogError << __FUNCTION__ << "Could not cast m_task_ptr to ProcessTask, unable to set times limit";
    }

    return true;
}

std::optional<int> asst::RoguelikeInvestTaskPlugin::ocr_count(const auto& img, const auto& task_name) const
{
    const auto& number_replace = Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map;
    auto task_replace = Task.get<OcrTaskInfo>(task_name)->replace_map;
    auto merge_map = std::vector(number_replace);
    std::ranges::copy(task_replace, std::back_inserter(merge_map));

    RegionOCRer ocr(img);
    ocr.set_task_info(task_name);
    ocr.set_use_raw(false);
    ocr.set_replace(merge_map);
    if (!ocr.analyze()) {
        Log.error(__FUNCTION__, "unable to analyze current investment count. task:", task_name);
        return std::nullopt;
    }
    int count = 0;
    if (!utils::chars_to_number(ocr.get_result().text, count)) {
        LogError << __FUNCTION__ << "unable to convert current investment count<" << ocr.get_result().text
                 << "> to number.";
        return std::nullopt;
    }
    return count;
}

bool asst::RoguelikeInvestTaskPlugin::is_investment_available(const cv::Mat& image) const
{
    auto task = ProcessTask(*this, { "Roguelike@StageTraderInvest-Arrow" });
    task.set_reusable_image(image).set_task_delay(0).set_retry_times(0);
    return task.run();
}

bool asst::RoguelikeInvestTaskPlugin::is_investment_error(const cv::Mat& image) const
{
    auto task = ProcessTask(*this, { "Roguelike@StageTraderInvestSystemError" });
    task.set_reusable_image(image)
        .set_task_delay(0)
        .set_times_limit("Roguelike@StageTraderInvestSystemError", 0)
        .set_retry_times(0);
    return task.run();
}

std::optional<int> asst::RoguelikeInvestTaskPlugin::get_deposit(const cv::Mat& image) const
{
    return ocr_count(image, "Roguelike@StageTraderInvest-Deposit");
}

std::optional<int> asst::RoguelikeInvestTaskPlugin::get_deposit_when_error(const cv::Mat& image) const
{
    return ocr_count(image, "Roguelike@StageTraderInvestError-Count");
}

std::optional<int> asst::RoguelikeInvestTaskPlugin::get_wallet(const cv::Mat& image) const
{
    const std::string themed_task = m_config->get_theme() + "@Roguelike@StageTraderInvest-Wallet";
    return ocr_count(image, Task.get(themed_task) != nullptr ? themed_task : "Roguelike@StageTraderInvest-Wallet");
}

void asst::RoguelikeInvestTaskPlugin::stop_roguelike() const
{
    m_control_ptr->exit_then_stop(true);
    m_task_ptr->set_enable(false);
}
