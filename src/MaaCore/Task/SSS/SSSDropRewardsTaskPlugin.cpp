#include "SSSDropRewardsTaskPlugin.h"

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/SSSCopilotConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Task/SSS/SSSBattleProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"
#include "Vision/RegionOCRer.h"

bool asst::SSSDropRewardsTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    const std::string& task = details.get("details", "task", "");
    return task == "SSSDropRecruitmentOperatorFlag" || task == "SSSDropRecruitmentEquipmentFlag";
}

bool asst::SSSDropRewardsTaskPlugin::_run()
{
    using namespace battle;
    LogTraceFunction;

    const cv::Mat image = ctrler()->get_image();

    const bool is_operator_screen = [&]() {
        if (auto ptr = dynamic_cast<ProcessTask*>(m_task_ptr); ptr != nullptr) {
            return ptr->get_last_task_name() == "SSSDropRecruitmentOperatorFlag";
        }
        return false;
    }();

    OCRer analyzer(image);
    analyzer.set_task_info("SSSDropRecruitmentOCR");
    if (!analyzer.analyze()) {
        LogWarn << __FUNCTION__ << "| OCR failed to analyze drop candidates";
    }

    const auto& ocr_results = analyzer.get_result();
    if (ocr_results.empty()) {
        LogError << __FUNCTION__ << "| OCR result is empty";
        return false;
    }

    struct DropRecruitment
    {
        TextRect ocr_res;
        std::unordered_set<Role> roles;
        std::string sub_profession_id;
    };

    // 仅匹配简中，外服文本由 ocr_replace 统一映射
    auto is_no_recruit = [](const std::string& text) {
        return text.find("无需增调") != std::string::npos;
    };

    std::vector<DropRecruitment> opers;
    for (const auto& result : ocr_results) {
        if (SSSCopilot.is_blacklisted(Role::Unknown, result.text)) {
            LogInfo << __FUNCTION__ << "| Operator is blacklisted:" << result.text;
            continue;
        }
        const auto oper = BattleData.find_first_oper(Role::Unknown, result.text, true);
        opers.emplace_back(
            DropRecruitment {
                .ocr_res = result,
                .roles = BattleData.get_roles(result.text, true),
                .sub_profession_id = oper != nullptr ? oper->sub_profession_id : std::string(),
            });
    }

    bool oper_select = false;
    for (const std::string& name : SSSCopilot.get_data().order_of_drops) {
        // 选择干员界面只匹配边界之前的条目，装备选择界面沿用完整列表
        if (is_operator_screen && is_no_recruit(name)) {
            break;
        }
        const Role role = get_role_type(name);
        const std::string sub_profession_id =
            role == Role::Unknown ? BattleData.find_sub_profession_id(name) : std::string();
        auto iter = std::ranges::find_if(opers, [&](const auto& props) {
            if (role != Role::Unknown && !props.roles.empty()) {
                return props.roles.contains(role);
            }
            if (!sub_profession_id.empty()) {
                return props.sub_profession_id == sub_profession_id;
            }
            return props.ocr_res.text == name;
        });
        if (iter != opers.cend()) {
            ctrler()->click(iter->ocr_res.rect);
            sleep(Task.get("SSSDropRecruitmentOCR")->post_delay);
            oper_select = true;
            break;
        }
    }
    if (!oper_select) {
        if (is_operator_screen) {
            LogInfo << __FUNCTION__ << "| No matched operator, fallback to the last no-recruit option";
            // 最右侧卡片固定为无需增调选项，不依赖 OCR 是否识别出文本
            ctrler()->click(Task.get("SSSDropRecruitmentNoRecruit")->specific_rect);
        }
        else if (!opers.empty()) {
            LogInfo << __FUNCTION__ << "| No matched drop, fallback to the first candidate";
            ctrler()->click(opers.front().ocr_res.rect);
        }
        else {
            LogWarn << __FUNCTION__ << "| All candidates are blacklisted, bypassing blacklist with first OCR result";
            ctrler()->click(ocr_results.front().rect);
        }
        sleep(Task.get("SSSDropRecruitmentOCR")->post_delay);
    }

    return ProcessTask(*this, { "SSSDropRecruitmentConfirm" }).set_retry_times(5).run();
}
