#include "ParadoxRecognitionTask.h"

#include <algorithm>

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/CopilotConfig.h"
#include "Controller/Controller.h"
#include "Task/Miscellaneous/BattleProcessTask.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"

bool asst::ParadoxRecognitionTask::_run()
{
    LogTraceFunction;
    if (m_paradox_files.empty()) {
        LogError << __FUNCTION__ << "no paradox oper set";
        return false;
    }

    const auto& [id, raw_path] = m_paradox_files.front();
    const auto& path = utils::path(raw_path);
    std::string file_name;
    if (!Copilot.load(path)) {
        Log.error("CopilotConfig parse failed");
        return false;
    }
    file_name = utils::path_to_utf8_string(path);
    const auto& stage_name = Copilot.get_stage_name();
    if (!m_battle_task_ptr->set_stage_name(stage_name)) {
        Log.error("Not support stage");
        return false;
    }

    json::value info = basic_info_with_what("CopilotListLoadTaskFileSuccess");
    info["details"]["stage_name"] = Copilot.get_stage_name();
    info["details"]["file_name"] = file_name;
    info["details"]["id"] = id;
    callback(AsstMsg::SubTaskExtraInfo, info);

    m_navigate_name = standardize_name(stage_name);
    LogInfo << __FUNCTION__ << "navigate name:" << m_navigate_name;
    m_paradox_files.erase(m_paradox_files.begin());

    const auto& all_oper_names = BattleData.get_all_chars();
    const auto& it = std::find_if(all_oper_names.begin(), all_oper_names.end(), [&](const auto& pair) {
        if (!pair.first.starts_with("char_")) {
            return false;
        }
        const auto pos = pair.first.find('_', 5);
        return pos != std::string::npos && pair.first.compare(pos + 1, std::string::npos, m_navigate_name) == 0;
    });

    if (it != all_oper_names.end()) {
        m_oper_name = {
            it->second->role,    it->second->rarity,  it->second->name,    it->second->name_en,
            it->second->name_jp, it->second->name_kr, it->second->name_tw,
        };
    }

    // 设置技能
    m_skill_num = 1;
    auto* groups = &Copilot.get_data().groups;
    for (const auto& [_, __, ___, opers_vec] : *groups) {
        if (opers_vec.empty()) {
            continue;
        }
        for (const auto& oper : opers_vec) {
            if (match_oper(oper.name)) {
                // 作业文件的 skill 值可能非法（解析层将非法值归零），ParadoxChooseSkill 模板任务只定义了
                // 1-3，钳制到合法范围
                m_skill_num = std::clamp(oper.skill, 1, 3);
            }
        }
    }

    return_initial_oper(); // 回干员列表（默认在最左侧）
    if (!click_role_table(m_oper_name.role)) {
        return_initial_oper();
    }

    if (swipe_and_analyze()) {
        enter_paradox(m_skill_num, m_oper_name.rarity);
    }

    return true;
}

std::string asst::ParadoxRecognitionTask::standardize_name(const std::string& navigate_name)
{
    size_t length = navigate_name.length();
    return navigate_name.substr(4, length - 6);
}

void asst::ParadoxRecognitionTask::enter_paradox(const int skill_num, const int rarity) const
{
    ctrler()->click(m_navigate_rect);
    ProcessTask(*this, { "OperParadoxBegin" }).run();
    if (rarity > 2) {
        ProcessTask(*this, { "OperOpenParadoxChooseSkill" }).run();
        ProcessTask(*this, { "ParadoxChooseSkill" + std::to_string(skill_num) }).run();
    }
}

void asst::ParadoxRecognitionTask::add_file(int id, const std::string& navigate_name)
{
    m_paradox_files.emplace_back(id, navigate_name);
}

void asst::ParadoxRecognitionTask::swipe_page() const
{
    ProcessTask(*this, { "OperBoxSlowlySwipeToTheRight" }).run();
}

void asst::ParadoxRecognitionTask::return_initial_oper() const
{
    if (!ProcessTask(*this, { "ParadoxReturnOperListFlag" }).set_retry_times(0).run()) {
        ProcessTask(*this, { "ParadoxReturnUntilOperList" }).run();
    }
    ProcessTask(*this, { "BattleQuickFormationExpandRole" }).set_retry_times(3).run();
    ProcessTask(*this, { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" }).run();
    ProcessTask(
        *this,
        { "BattleQuickFormationRole-Pioneer",
          "BattleQuickFormationRole-Warrior",
          "BattleQuickFormationRole-Tank",
          "BattleQuickFormationRole-Caster",
          "BattleQuickFormationRole-Medic",
          "BattleQuickFormationRole-Sniper",
          "BattleQuickFormationRole-Special",
          "BattleQuickFormationRole-Support" })
        .run();
    ProcessTask(*this, { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" }).run();
}

bool asst::ParadoxRecognitionTask::click_role_table(const battle::Role role) const
{
    static const std::unordered_map<battle::Role, std::string> role_name_type = {
        { battle::Role::Caster, "Caster" }, { battle::Role::Medic, "Medic" },     { battle::Role::Pioneer, "Pioneer" },
        { battle::Role::Sniper, "Sniper" }, { battle::Role::Special, "Special" }, { battle::Role::Support, "Support" },
        { battle::Role::Tank, "Tank" },     { battle::Role::Warrior, "Warrior" },
    };

    const auto role_iter = role_name_type.find(role);

    if (role_iter == role_name_type.cend()) {
        return false;
    }

    ProcessTask(*this, { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" }).run();
    return ProcessTask(*this, { "BattleQuickFormationRole-" + role_iter->second }).set_retry_times(0).run();
}

bool asst::ParadoxRecognitionTask::swipe_and_analyze()
{
    LogTraceFunction;
    std::string pre_pre_last_oper;
    std::string pre_last_oper;

    while (!need_exit()) {
        OperBoxImageAnalyzer analyzer(ctrler()->get_image());

        if (!analyzer.analyze()) {
            break;
        }
        const auto& opers_result = analyzer.get_result();

        const std::string& last_oper = opers_result.back().name;
        if (last_oper == pre_last_oper && pre_last_oper == pre_pre_last_oper) {
            break;
        }
        pre_pre_last_oper = pre_last_oper;
        pre_last_oper = last_oper;

        if (auto rect = match_from_result(opers_result)) {
            // 页尾有回弹动画
            sleep(500);
            OperBoxImageAnalyzer confirm_analyzer(ctrler()->get_image());
            if (!confirm_analyzer.analyze()) {
                continue;
            }
            if (auto rect2 = match_from_result(confirm_analyzer.get_result())) {
                m_navigate_rect = *rect2;
                return true;
            }
        }

        swipe_page();
    }
    return false;
}

std::optional<asst::Rect> asst::ParadoxRecognitionTask::match_from_result(const std::vector<OperBoxInfo>& result) const
{
    for (const auto& box_info : result) {
        if (match_oper(box_info.name)) {
            return box_info.rect;
        }
    }
    return std::nullopt;
}

bool asst::ParadoxRecognitionTask::match_oper(const std::string& name) const
{
    return m_oper_name.name == name || m_oper_name.name_en == name || m_oper_name.name_jp == name ||
           m_oper_name.name_kr == name || m_oper_name.name_tw == name;
}
