#include "SSSEquipmentTaskPlugin.h"

#include <algorithm>
#include <array>
#include <string>

#include "Config/Miscellaneous/SSSCopilotConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Vision/OCRer.h"

bool asst::SSSEquipmentTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }
    std::string task = details.get("details", "task", std::string());
    if (size_t pos = task.rfind('@'); pos != std::string::npos) {
        task = task.substr(pos + 1);
    }
    return task == "SSSEquipmentConfirm";
}

bool asst::SSSEquipmentTaskPlugin::fail(const std::string& why, json::object details)
{
    m_failed = true;
    // 停用父 ProcessTask，避免失败后仍点击 ｢装备确认｣ 并继续后续流程
    if (m_task_ptr != nullptr) {
        m_task_ptr->set_enable(false);
    }
    if (!need_exit()) {
        json::value info = basic_info();
        info["why"] = why;
        if (!details.empty()) {
            info["details"] = std::move(details);
        }
        callback(AsstMsg::SubTaskError, info);
    }
    return false;
}

bool asst::SSSEquipmentTaskPlugin::is_option_selected(const cv::Mat& image, int index, bool option_a)
{
    static constexpr std::array<int, 2> RowY = { 146, 375 };
    static constexpr std::array<int, 4> ColX = { 17, 332, 647, 962 };
    if (index < 0 || index >= 8) {
        return false;
    }

    const int row = index / 4;
    const int col = index % 4;
    const Rect roi { ColX.at(col) + (option_a ? 0 : 150), RowY.at(row), 150, 20 };
    cv::Mat cropped = make_roi(image, roi);
    if (cropped.empty()) {
        return false;
    }
    cv::Mat mask;
    cv::inRange(cropped, cv::Scalar(170, 115, 0), cv::Scalar(255, 180, 100), mask);
    const double ratio = static_cast<double>(cv::countNonZero(mask)) / static_cast<double>(mask.total());
    LogDebug << __FUNCTION__ << "| Equipment option blue ratio:" << ratio << "index:" << index
             << "option:" << (option_a ? "A" : "B");
    return ratio > 0.5;
}

asst::SSSEquipmentTaskPlugin::StrategyType asst::SSSEquipmentTaskPlugin::recognize_current_strategy()
{
    OCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info("SSSStrategyCurrentOCR");
    auto result = analyzer.analyze();
    if (!result) {
        return StrategyType::Unknown;
    }
    const auto task_info = Task.get<OcrTaskInfo>("SSSStrategyCurrentOCR");
    if (!task_info || task_info->text.size() < 2) {
        LogError << __FUNCTION__ << "| Invalid SSSStrategyCurrentOCR task config";
        return StrategyType::Unknown;
    }
    const std::string& preferred_text = task_info->text.at(0);
    const std::string& free_text = task_info->text.at(1);
    for (const auto& res : *result) {
        if (res.text == preferred_text) {
            return StrategyType::Preferred;
        }
        if (res.text == free_text) {
            return StrategyType::Free;
        }
    }
    return StrategyType::Unknown;
}

asst::SSSEquipmentTaskPlugin::StrategyType
    asst::SSSEquipmentTaskPlugin::parse_target_strategy(const std::string& strategy) const
{
    std::string normalized = strategy;
    utils::string_trim(normalized);
    if (normalized == "优选策略") {
        return StrategyType::Preferred;
    }
    if (normalized == "自由策略") {
        return StrategyType::Free;
    }
    return StrategyType::Unknown;
}

asst::SSSEquipmentTaskPlugin::StrategySwitchResult asst::SSSEquipmentTaskPlugin::switch_strategy(StrategyType target)
{
    LogTraceFunction;

    bool ever_recognized = false;
    constexpr int MaxAttempts = 3;
    for (int attempt = 0; attempt < MaxAttempts && !need_exit(); ++attempt) {
        // 若弹窗因前一次关闭失败而残留，先关闭弹窗再识别当前策略
        {
            OCRer popup_analyzer(ctrler()->get_image());
            popup_analyzer.set_task_info("SSSStrategyPopupTitleOCR");
            if (popup_analyzer.analyze()) {
                LogWarn << __FUNCTION__ << "| Residual strategy popup detected, closing before retry";
                ProcessTask(*this, { "SSSCloseStrategyPopup" }).set_retry_times(0).run();
                sleep(500);
            }
        }
        if (need_exit()) {
            return StrategySwitchResult::Failed;
        }

        const StrategyType current = recognize_current_strategy();
        if (current == StrategyType::Unknown) {
            LogWarn << __FUNCTION__ << "| Cannot recognize current strategy, retry";
            sleep(200);
            continue;
        }
        ever_recognized = true;
        if (current == target) {
            LogInfo << __FUNCTION__ << "| Current strategy already matches target";
            return StrategySwitchResult::Success;
        }

        if (!ProcessTask(*this, { "SSSEquipmentChangeStrategy" }).set_retry_times(0).run()) {
            LogWarn << __FUNCTION__ << "| Failed to click change strategy button, retry";
            sleep(400);
            continue;
        }

        bool popup_found = false;
        for (int i = 0; i < 10 && !need_exit(); ++i) {
            OCRer analyzer(ctrler()->get_image());
            analyzer.set_task_info("SSSStrategyPopupTitleOCR");
            if (analyzer.analyze()) {
                popup_found = true;
                break;
            }
            sleep(200);
        }
        if (!popup_found) {
            LogWarn << __FUNCTION__ << "| Strategy popup not found, retry";
            sleep(200);
            continue;
        }

        const std::string card_task =
            target == StrategyType::Preferred ? "SSSStrategyCardPreferred" : "SSSStrategyCardFree";
        if (!ProcessTask(*this, { card_task }).set_retry_times(0).run()) {
            LogWarn << __FUNCTION__ << "| Failed to click strategy card, retry";
            sleep(300);
            continue;
        }
        sleep(300);

        if (!ProcessTask(*this, { "SSSCloseStrategyPopup" }).set_retry_times(0).run()) {
            LogWarn << __FUNCTION__ << "| Failed to close strategy popup, retry";
            sleep(300);
            continue;
        }
        sleep(500);

        if (recognize_current_strategy() == target) {
            LogInfo << __FUNCTION__ << "| Strategy switched successfully";
            return StrategySwitchResult::Success;
        }
        LogWarn << __FUNCTION__ << "| Strategy did not change as expected, retry";
    }
    if (need_exit()) {
        return StrategySwitchResult::Failed;
    }
    if (!ever_recognized) {
        LogWarn << __FUNCTION__ << "| Current strategy unrecognized after" << MaxAttempts
                << "attempts, skip strategy switch";
        return StrategySwitchResult::Unrecognized;
    }
    LogError << __FUNCTION__ << "| Failed to switch strategy after" << MaxAttempts << "attempts";
    return StrategySwitchResult::Failed;
}

bool asst::SSSEquipmentTaskPlugin::_run()
{
    LogTraceFunction;
    m_failed = false;

    const auto& data = SSSCopilot.get_data();

    if (!data.strategy.empty()) {
        const StrategyType target = parse_target_strategy(data.strategy);
        if (target == StrategyType::Unknown) {
            LogWarn << __FUNCTION__ << "| Unknown strategy:" << data.strategy << ", skip";
        }
        else {
            const auto switch_res = switch_strategy(target);
            if (need_exit()) {
                return false;
            }
            if (switch_res == StrategySwitchResult::Unrecognized) {
                LogWarn << __FUNCTION__ << "| Current strategy unrecognized, skip switching to" << data.strategy;
            }
            else if (switch_res == StrategySwitchResult::Failed) {
                LogError << __FUNCTION__ << "| Failed to switch strategy to" << data.strategy;
                return fail("SSSEquipmentStrategySwitchFailed", json::object { { "strategy", data.strategy } });
            }
        }
    }

    const auto& equipment = data.equipment;
    if (equipment.empty()) {
        return true;
    }

    const size_t count = std::min<size_t>(equipment.size(), 8);
    for (size_t i = 0; i != count && !need_exit(); ++i) {
        bool option_a = false;
        bool need_select = true;
        switch (equipment[i]) {
        case battle::sss::EquipmentType::A:
            option_a = true;
            break;
        case battle::sss::EquipmentType::B:
            option_a = false;
            break;
        case battle::sss::EquipmentType::NotChoose:
        default:
            need_select = false;
            break;
        }
        if (!need_select) {
            continue;
        }

        const std::string option_name = option_a ? "A" : "B";
        bool selected = is_option_selected(ctrler()->get_image(), static_cast<int>(i), option_a);
        if (selected) {
            LogInfo << __FUNCTION__ << "| Equipment" << i << "already selected as" << option_name;
            continue;
        }

        const std::string task_name = "SSSEquipment-" + option_name + "-" + std::to_string(i);
        constexpr int MaxSelectAttempts = 5;
        for (int attempt = 0; attempt < MaxSelectAttempts && !selected && !need_exit(); ++attempt) {
            if (!ProcessTask(*this, { task_name }).set_retry_times(0).run()) {
                LogWarn << __FUNCTION__ << "| Failed to click equipment" << i << option_name << ", retry";
                sleep(200);
                continue;
            }
            sleep(300);
            selected = is_option_selected(ctrler()->get_image(), static_cast<int>(i), option_a);
        }
        if (need_exit()) {
            return false;
        }
        if (!selected) {
            // 默认仅开放 A 类装备，通关任一区域全部阶段后才解锁 B 类；选 B 失败但同格 A 仍高亮时告警保留 A 继续
            if (!option_a && is_option_selected(ctrler()->get_image(), static_cast<int>(i), true)) {
                LogWarn << __FUNCTION__ << "| Equipment" << i
                        << "option B not selected while A remains active (B may be locked), keep A and continue";
                continue;
            }
            LogError << __FUNCTION__ << "| Equipment" << i << "not selected after" << MaxSelectAttempts << "attempts";
            return fail(
                "SSSEquipmentSelectFailed",
                json::object { { "index", static_cast<int>(i) }, { "option", option_name } });
        }
    }

    if (need_exit()) {
        return false;
    }
    sleep(300);
    return true;
}
