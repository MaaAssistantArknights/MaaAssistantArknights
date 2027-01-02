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
    return task == "SSSDropRecruitmentFlag";
}

bool asst::SSSDropRewardsTaskPlugin::_run()
{
    using namespace battle;
    LogTraceFunction;

    OCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info("SSSDropRecruitmentOCR");
    if (!analyzer.analyze()) {
        Log.error(__FUNCTION__, "OCR failed to analyze");
        return false;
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
    };

    std::vector<DropRecruitment> opers;
    for (const auto& result : ocr_results) {
        if (SSSCopilot.is_blacklisted(Role::Unknown, result.text)) {
            LogInfo << __FUNCTION__ << "| Operator is blacklisted:" << result.text;
            continue;
        }
        opers.emplace_back(DropRecruitment { .ocr_res = result, .roles = BattleData.get_roles(result.text, true) });
    }

    bool operSelect = false;
    for (const std::string& name : SSSCopilot.get_data().order_of_drops) {
        const Role role = get_role_type(name);
        auto iter = std::ranges::find_if(opers, [&](const auto& props) {
            return (role != Role::Unknown && !props.roles.empty()) ? props.roles.contains(role)
                                                                   : props.ocr_res.text == name;
        });
        if (iter != opers.cend()) {
            ctrler()->click(iter->ocr_res.rect);
            sleep(Task.get("SSSDropRecruitmentOCR")->post_delay);
            operSelect = true;
            break;
        }
    }
    if (!operSelect) {
        if (!opers.empty()) {
            LogWarn << __FUNCTION__
                    << "| No operator matched order_of_drops, selecting first non-blacklisted candidate";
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
