#include "BattleFormationTask.h"

#include <algorithm>
#include <ranges>
#include <set>
#include <unordered_set>

#include "Config/GeneralConfig.h"
#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/CopilotConfig.h"
#include "Config/Miscellaneous/OperBoxDataConfig.h"
#include "Config/Miscellaneous/SSSCopilotConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/ImageIo.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/Miscellaneous/PipelineAnalyzer.h"
#include "Vision/MultiMatcher.h"
#include "Vision/Oper/OperNameAnalyzer.h"
#include "Vision/RegionOCRer.h"

asst::BattleFormationTask::BattleFormationTask(
    const AsstCallback& callback,
    Assistant* inst,
    std::string_view task_chain) :
    AbstractTask(callback, inst, task_chain),
    m_quick_formation_ui(callback, inst, task_chain)
{
}

bool asst::BattleFormationTask::set_specific_support_unit(const std::string& name)
{
    LogTraceFunction;

    if (m_support_unit_usage != SupportUnitUsage::Specific) {
        Log.error(__FUNCTION__, "| Current support unit usage is not SupportUnitUsage::Specific");
        return false;
    }

    const battle::Role role = (m_specific_support_unit.role = BattleData.get_first_role(name));
    if (role == battle::Role::Unknown) {
        // 无法根据干员名称获取其职业
        Log.error(__FUNCTION__, "| Invalid specific support unit");
        return false;
    }
    m_specific_support_unit.name = name; // 此处可能需要对阿米娅进行特殊处理
    // 之后在 parse_formation 中，如果发现这名助战干员，则将其技能设定为对应的所需技能
    m_specific_support_unit.skill = 0;
    return true;
};

bool asst::BattleFormationTask::_run()
{
    LogTraceFunction;

    if (m_data_resource == DataResource::SSSCopilot && m_sss_formed) {
        LogInfo << __FUNCTION__ << "| SSS formation already completed in this run, skip";
        return true;
    }

    auto img = ctrler()->get_image();
    if (m_data_resource == DataResource::SSSCopilot) {
        const auto screen = wait_sss_formation_screen(img);
        if (screen == SssFormationScreen::InDeployment) {
            return true;
        }
        if (screen != SssFormationScreen::Ready) {
            return false;
        }
    }
    else if (!is_formation_valid(img)) {
        return true; // 编队不可用，直接返回，常见于TR关卡
    }

    m_used_support_unit = false;
    if (!parse_formation()) {
        return false;
    }
    if (m_data_resource != DataResource::SSSCopilot && compare_formation()) { // 与上一个作业的编队进行对比，相同则跳过
        Log.info(__FUNCTION__, "| Formation is the same as last time, skip");
        for (auto& [name, _, __, opers] : m_formation | std::views::values | std::views::join) {
            const auto& pair_it =
                std::ranges::find_if(*m_opers_in_formation, [&](const auto& pair) { return pair.second == name; });
            if (pair_it == m_opers_in_formation->end()) {
                continue;
            }

            auto oper_it = std::ranges::find_if(opers, [&](const battle::OperUsage& oper) {
                return oper.role == pair_it->first.role && oper.name == pair_it->first.name;
            });
            if (oper_it == opers.end()) {
                Log.error(__FUNCTION__, "| Cannot find oper ", pair_it->first, " in m_formation");
            }
            else {
                oper_it->status = battle::OperStatus::Selected; // 更新编队情况
            }
        }
        return true; // 编队未变更，跳过
    }

    if (m_select_formation_index > 0 && !select_formation(m_select_formation_index, img)) {
        return false;
    }

    if (!enter_selection_page(img)) {
        save_img(utils::path("debug") / utils::path("other"));
        return false;
    }
    formation_with_last_opers();
    for (auto& [role, oper_groups] : m_formation) {
        bool need_check =
            std::ranges::any_of(oper_groups, [&](const OperGroup& group) { return has_oper_unchecked(group.opers); });
        if (!need_check) {
            continue; // 干员已编入, 跳过
        }
        std::vector<OperGroup*> groups;
        for (auto& oper_group : oper_groups) {
            if (has_oper_unchecked(oper_group.opers)) {
                groups.emplace_back(&oper_group);
            }
        }
        add_formation(role, groups);
    }

    // 记录缺失干员组的数量
    auto missing_groups = std::ranges::views::filter(
        m_formation | std::views::values /* 剔除职业 */ | std::views::join,
        [&](const OperGroup& group) { return !has_oper_selected(group.opers); }); // 拿到缺干员的组

    int missing_numbers = (int)std::ranges::distance(missing_groups);
    // 在有且仅有一个缺失干员组时尝试寻找助战干员补齐编队
    if (use_suppprt_unit_when_needed() && missing_numbers == 1 && !m_used_support_unit) {
        // 之后再重构数据结构，先凑合用
        std::vector<battle::RequiredOper> required_opers;
        const auto& missing_group = missing_groups.begin(); // 只有一个缺失干员组，直接取第一个
        for (const battle::OperUsage& oper :
             missing_group->opers | std::views::filter([&](const battle::OperUsage& oper) {
                 return oper.status == battle::OperStatus::Missing || oper.status == battle::OperStatus::Unavailable;
             })) {
            // 如果指定助战干员正好可以补齐编队，则只招募指定助战干员就好了，记得再次确认一下 skill
            // 如果编队里正好有【艾雅法拉 - 2】和 【艾雅法拉 - 3】呢？
            if (oper.name == m_specific_support_unit.name) {
                m_specific_support_unit.skill = oper.skill;
                required_opers.clear();
                required_opers.emplace_back(m_specific_support_unit);
                break;
            }
            required_opers.emplace_back(
                RequiredOper { .role = BattleData.get_first_role(oper.name), .name = oper.name, .skill = oper.skill });
        }

        // 先退出去招募助战再回来，好蠢
        confirm_selection();
        Log.info(__FUNCTION__, "| Left quick formation scene");
        if (auto opt = add_support_unit(required_opers)) {
            m_used_support_unit = true;
            m_opers_in_formation->emplace(*opt, missing_group->name);
        }
        // 再到快速编队页面
        if (!ProcessTask(*this, { "Formation-EnterQuickFormation" }).set_retry_times(3).run()) {
            save_img(utils::path("debug") / utils::path("other"));
            return false;
        }
        Log.info(__FUNCTION__, "| Returned to quick formation scene");
    }

    if (need_exit()) {
        return false;
    }

    // 在尝试补齐编队后依然有缺失干员，自动编队失败
    bool has_missing = std::ranges::any_of(missing_groups, [&](const auto& pair) {
        // 缺失组未被助战补齐干员
        return std::ranges::find_if(*m_opers_in_formation, [&](const auto& p) { return p.second == pair.name; }) ==
               m_opers_in_formation->end();
    });
    if (has_missing) {
        report_missing_operators();
        return false;
    }

    std::unordered_map<battle::OperNameTag, std::string> sss_core_formation;
    if (m_data_resource == DataResource::SSSCopilot) {
        sss_core_formation = *m_opers_in_formation;
        if (!add_sss_tool_men() || need_exit()) {
            return false;
        }
    }

    // 对于有在干员组中存在的自定干员，无法提前得知是否成功编入，故不提前加入编队
    if (!m_user_additional.empty()) {
        std::unordered_map<battle::Role, std::vector<OperGroup>> user_formation; // 解析后用户自定编队
        auto limit = 12 + m_used_support_unit - (int)m_opers_in_formation->size();
        for (const auto& [name, skill] : m_user_additional) {
            auto has_oper = std::ranges::any_of(
                *m_opers_in_formation,
                [&](const std::pair<battle::OperNameTag, std::string>& pair) { return pair.first.name == name; });
            if (has_oper) {
                continue;
            }
            if (--limit < 0) {
                break;
            }
            asst::battle::OperUsage oper;
            oper.name = name;
            oper.skill = skill;
            std::vector<asst::battle::OperUsage> usage { std::move(oper) };
            user_formation[BattleData.get_first_role(name)].emplace_back(name, 0, 0, std::move(usage));
        }
        click_role_table(battle::Role::Unknown);
        for (auto& [role, oper_groups] : user_formation) {
            std::vector<OperGroup*> groups;
            for (auto& oper_group : oper_groups) {
                if (has_oper_unchecked(oper_group.opers)) {
                    groups.emplace_back(&oper_group);
                }
            }
            add_formation(role, groups);
        }
    }

    // add_additional();
    if (m_add_trust) {
        add_trust_operators();
    }
    const bool confirmed = confirm_selection();
    if (m_data_resource == DataResource::SSSCopilot) {
        if (!confirmed || need_exit()) {
            return false;
        }
        // 恢复工具人编入前的核心编组映射，避免工具人条目参与战斗内编组解析或与同名编组冲突
        *m_opers_in_formation = std::move(sss_core_formation);
        m_sss_formed = true;
        return true;
    }

    if (m_support_unit_usage == SupportUnitUsage::Specific && !m_used_support_unit) { // 使用指定助战干员
        m_used_support_unit = add_support_unit({ m_specific_support_unit }).has_value();
    }
    else if (m_support_unit_usage == SupportUnitUsage::Random && !m_used_support_unit) { // 使用随机助战干员
        m_used_support_unit = add_support_unit().has_value();
    }

    return true;
}

void asst::BattleFormationTask::formation_with_last_opers()
{
    if (m_opers_in_formation->empty()) {
        return;
    }
    std::unordered_map<battle::OperNameTag, std::string> last_formation; // 上次作业的干员-组映射
    m_opers_in_formation->swap(last_formation);

    // 此时的oper_in_formation是根据上次编队结果复用的, 但是task此时已清空, 重新选一下
    const auto& opers_result = analyzer_opers(ctrler()->get_image());
    if (opers_result.empty()) {
        return;
    }

    // 展平的干员组
    std::unordered_map<std::string, std::vector<asst::battle::OperUsage>*> formation_view;
    for (auto& group : m_formation | std::views::values | std::views::join) {
        formation_view.emplace(group.name, &group.opers);
    }
    const int delay = Task.get("BattleQuickFormationOCR")->post_delay;
    for (auto it = last_formation.begin(); !need_exit() && it != last_formation.end();) {
        const battle::OperNameTag& oper_tag = it->first;
        const std::string& group_name = it->second;
        const auto& oper_in_page_it = std::ranges::find_if(opers_result, [&](const QuickFormationOper& op) {
            return !op.is_selected && op.role == oper_tag.role && op.text == oper_tag.name;
        }); // 编队页中的干员
        if (oper_in_page_it == opers_result.end()) [[unlikely]] {
            LogWarn << __FUNCTION__ << "| Oper" << oper_tag.name
                    << "was selected last time, but not found in current page";
            ++it;
            continue; // 该干员找不到, 一页只能放下10个干员, 可能被右侧挡住. 打回到正常编队逻辑
        }

        // 直接通过组名从展平的映射中查找
        auto group_it = formation_view.find(group_name);
        if (group_it == formation_view.end()) {
            LogError << __FUNCTION__ << "| Group" << group_name << " not found in formation";
            ++it;
            continue;
        }

        // 在找到的组中查找具体的干员
        auto oper_it = std::ranges::find_if(*(group_it->second), [&](battle::OperUsage& op) {
            return op.name == oper_tag.name && op.role == oper_tag.role;
        });
        if (oper_it == group_it->second->end()) {
            LogError << __FUNCTION__ << "| Group" << group_name << ",Oper" << oper_tag
                     << "was selected last time, but not found in current pair";
            ++it;
            continue; // 很怪, 按理说不会找不到, 有组相同但是找不到干员
        }

        ctrler()->click(oper_in_page_it->flag_rect);
        sleep(delay);

        oper_it->status = battle::OperStatus::Selected;
        json::value info = basic_info_with_what("BattleFormationSelected");
        auto& details = info["details"];
        details["selected"] = oper_tag.name;
        details["group_name"] = group_name;
        callback(AsstMsg::SubTaskExtraInfo, info);
        m_opers_in_formation->emplace(oper_tag, group_name);
        it = last_formation.erase(it);
    }
}

bool asst::BattleFormationTask::add_formation(battle::Role role, const std::vector<OperGroup*>& oper_group)
{
    LogTraceFunction;

    click_role_table(battle::Role::Unknown);
    click_role_table(role);
    bool has_error = false;
    int swipe_times = 0;
    int overall_swipe_times = 0; // 完整从左到右滑动的次数
    while (!need_exit()) {
        if (select_opers_in_cur_page(oper_group)) {
            has_error = false;
            bool exit =
                std::ranges::all_of(oper_group, [&](OperGroup* group) { return !has_oper_unchecked(group->opers); });
            if (exit) {
                break;
            }
            swipe_page();
            ++swipe_times;
        }
        else if (has_error) {
            swipe_to_the_left(swipe_times);
            // reset page
            click_role_table(role == battle::Role::Unknown ? battle::Role::Pioneer : battle::Role::Unknown);
            click_role_table(role);
            swipe_to_the_left(swipe_times);
            swipe_times = 0;
            has_error = false;
        }
        else {
            if (overall_swipe_times >= m_missing_retry_times) {
                for (auto& group : oper_group) {
                    if (has_oper_selected(group->opers)) {
                        continue;
                    }
                    for (auto& oper : group->opers) {
                        if (oper.status == battle::OperStatus::Unchecked &&
                            !m_opers_in_formation->contains(battle::OperNameTag { role, oper.name })) {
                            oper.status = battle::OperStatus::Missing;
                        }
                    }
                }
                return true;
            }

            ++overall_swipe_times;

            has_error = true;
            swipe_to_the_left(swipe_times);
            swipe_times = 0;
        }
    }
    return true;
}

bool asst::BattleFormationTask::add_additional()
{
    // （但是干员名在除开获取时间的情况下都会被遮挡，so ?
    LogTraceFunction;

    if (m_additional.empty()) {
        return false;
    }

    for (const auto& addition : m_additional) {
        std::string filter_name;
        switch (addition.filter) {
        case Filter::Cost:
            filter_name = "BattleQuickFormationFilter-Cost";
            break;
        case Filter::Trust:
            // TODO
            break;
        default:
            break;
        }
        if (!filter_name.empty()) {
            ProcessTask(*this, { "BattleQuickFormationFilter" }).run();
            ProcessTask(*this, { filter_name }).run();
            if (addition.double_click_filter) {
                ProcessTask(*this, { filter_name }).run();
            }
            ProcessTask(*this, { "BattleQuickFormationFilterClose" }).run();
        }
        for (const auto& [role, number] : addition.role_counts) {
            // unknown role means "all"
            click_role_table(role);

            auto opers_result = analyzer_opers(ctrler()->get_image());

            // TODO 这里要识别一下干员之前有没有被选中过
            for (size_t i = 0; i < static_cast<size_t>(number) && i < opers_result.size(); ++i) {
                const auto& oper = opers_result.at(i);
                ctrler()->click(oper.flag_rect);
            }
        }
    }

    return true;
}

bool asst::BattleFormationTask::add_trust_operators()
{
    LogTraceFunction;

    if (need_exit()) {
        return false;
    }

    // 需要追加的信赖干员数量
    int append_count = 12 + m_used_support_unit - (int)m_opers_in_formation->size();
    if (append_count == 0) {
        return true;
    }

    bool ret = ProcessTask(*this, { "BattleQuickFormationFilter" }).set_retry_times(3).run();
    if (!ret) {
        return false; // 无法打开筛选界面
    }
    // 双击信赖
    ProcessTask(*this, { "BattleQuickFormationFilter-Trust" }).run();
    ProcessTask(*this, { "BattleQuickFormationFilterClose" }).run();
    // 检查特关是否开启
    ProcessTask(*this, { "BattleQuickFormationFilter-PinUnactivated", "BattleQuickFormationFilter-PinActivated" })
        .run();

    // 重置职业选择，保证处于最左
    click_role_table(battle::Role::Caster);
    click_role_table(battle::Role::Unknown);
    int failed_count = 0;
    while (!need_exit() && append_count > 0 && failed_count < 3) {
        MultiMatcher matcher(ctrler()->get_image());
        matcher.set_task_info("BattleQuickFormationTrustIcon");
        if (!matcher.analyze() || matcher.get_result().size() == 0) {
            failed_count++;
        }
        else {
            failed_count = 0;
            std::vector<MatchRect> result = matcher.get_result();
            // 按先上下后左右排个序
            sort_by_vertical_(result);
            for (const auto& trust_icon : result) {
                // 匹配完干员左下角信赖表，将roi偏移到整个干员标
                ctrler()->click(trust_icon.rect.move({ 20, -225, 110, 250 }));
                --append_count;
                if (append_count <= 0 || need_exit()) {
                    break;
                }
            }
        }
        if (!need_exit() && append_count > 0) {
            swipe_page();
        }
    }

    return append_count == 0;
}

bool asst::BattleFormationTask::select_random_support_unit()
{
    return ProcessTask(*this, { "BattleSupportUnitFormation" }).run();
}

void asst::BattleFormationTask::report_missing_operators()
{
    auto info = basic_info();

    std::map<std::string, json::array> oper_names;
    for (const auto& [_, groups] : m_formation) {
        for (const auto& group : groups) {
            if (has_oper_selected(group.opers)) {
                continue; // 该干员组中有干员已被选中
            }
            json::array opers_array;
            for (const auto& oper : group.opers) {
                json::object json { { "name", oper.name } };
                switch (oper.status) {
                case battle::OperStatus::Selected: // 理论上这里就不该进这case
                    break;
                case battle::OperStatus::Unchecked:
                    json["reason"] = "Unchecked";
                    opers_array.emplace_back(std::move(json));
                    break;
                case battle::OperStatus::Unavailable:
                    json["reason"] = "Unavailable";
                    opers_array.emplace_back(std::move(json));
                    break;
                case battle::OperStatus::Missing:
                    json["reason"] = "Missing";
                    opers_array.emplace_back(std::move(json));
                    break;
                }
            }
            oper_names.emplace(group.name, std::move(opers_array));
        }
    }

    info["why"] = "OperatorMissing";

    info["details"] = json::object { { "opers", json::object(oper_names) } };
    callback(AsstMsg::SubTaskError, info);
}

namespace asst::sss_formation_detail
{
constexpr int kConsecutiveIneligibleCutoff = 3;

bool is_tool_man_eligible(int elite, int level) noexcept
{
    return elite >= 2 || (elite == 1 && level >= 55);
}

std::string build_page_signature(const std::vector<BattleFormationTask::QuickFormationOper>& opers)
{
    std::string sig;
    for (const auto& op : opers) {
        sig.append(op.text);
        sig.push_back('|');
    }
    return sig;
}
} // namespace asst::sss_formation_detail

asst::battle::LocationType
    asst::BattleFormationTask::SssRoleQuota::normalize_location(battle::LocationType location) const noexcept
{
    if (location == battle::LocationType::Melee || location == battle::LocationType::Ranged ||
        location == battle::LocationType::All) {
        return location;
    }
    return battle::get_role_usual_location(role) == battle::LocationType::Ranged ? battle::LocationType::Ranged
                                                                                 : battle::LocationType::Melee;
}

bool asst::BattleFormationTask::SssRoleQuota::can_add(battle::LocationType location) const noexcept
{
    if (total_used() >= required.total()) {
        return false;
    }
    int m = used_melee;
    int r = used_ranged;
    int a = used_all;
    switch (normalize_location(location)) {
    case battle::LocationType::Melee:
        ++m;
        break;
    case battle::LocationType::Ranged:
        ++r;
        break;
    case battle::LocationType::All:
        ++a;
        break;
    default:
        return false;
    }
    // 地面/高台溢出部分均只能消耗 any 名额，双部署位干员可填任意剩余槽位
    const int overflow_m = std::max(0, m - required.ground);
    const int overflow_r = std::max(0, r - required.high);
    return overflow_m + overflow_r <= required.any && (m + r + a) <= required.total();
}

bool asst::BattleFormationTask::SssRoleQuota::add(battle::LocationType location) noexcept
{
    if (!can_add(location)) {
        return false;
    }
    switch (normalize_location(location)) {
    case battle::LocationType::Melee:
        ++used_melee;
        return true;
    case battle::LocationType::Ranged:
        ++used_ranged;
        return true;
    case battle::LocationType::All:
        ++used_all;
        return true;
    default:
        return false;
    }
}

asst::battle::sss::ToolMenCount asst::BattleFormationTask::SssRoleQuota::allocated_counts() const noexcept
{
    battle::sss::ToolMenCount found;
    found.ground = std::min(used_melee, required.ground);
    found.high = std::min(used_ranged, required.high);
    const int overflow_m = std::max(0, used_melee - required.ground);
    const int overflow_r = std::max(0, used_ranged - required.high);
    found.any = std::min(required.any, overflow_m + overflow_r);

    int left_all = used_all;
    auto fill = [&left_all](int& slot_found, int slot_req) {
        const int take = std::min(left_all, std::max(0, slot_req - slot_found));
        slot_found += take;
        left_all -= take;
    };
    if (battle::get_role_usual_location(role) == battle::LocationType::Ranged) {
        fill(found.high, required.high);
        fill(found.ground, required.ground);
    }
    else {
        fill(found.ground, required.ground);
        fill(found.high, required.high);
    }
    fill(found.any, required.any);
    return found;
}

bool asst::BattleFormationTask::is_oper_card_selected(const cv::Mat& image, const Rect& flag_rect)
{
    cv::Mat selected_image = make_roi(image, flag_rect.move({ 0, -10, 5, 4 }));
    if (selected_image.empty()) {
        return false;
    }
    cv::inRange(selected_image, cv::Scalar(170, 115, 0), cv::Scalar(255, 180, 100), selected_image);
    return cv::hasNonZero(selected_image);
}

std::optional<asst::BattleFormationTask::OperInfo>
    asst::BattleFormationTask::get_or_analyze_oper_info(const cv::Mat& image, const QuickFormationOper& res)
{
    auto is_valid_level_info = [](int elite, int level) noexcept {
        // 精零上限为 50 级，elite == 0 且 level > 50 说明精英化图标漏识
        return elite >= 0 && level > 0 && !(elite == 0 && level > 50);
    };

    const battle::OperNameTag tag { res.role, res.text };
    if (auto oper_cache_it = m_opers.find(tag); oper_cache_it != m_opers.end()) {
        if (is_valid_level_info(oper_cache_it->second.elite, oper_cache_it->second.level)) {
            return oper_cache_it->second;
        }
    }
    auto [elite, level] = m_quick_formation_ui.analyze_oper_level(image, res.flag_rect);
    if (!is_valid_level_info(elite, level)) {
        LogWarn << __FUNCTION__ << "| Invalid level recognition for oper" << res.text << "elite:" << elite
                << "level:" << level << ", skip";
        return std::nullopt;
    }
    auto [it, _] = m_opers.insert_or_assign(tag, OperInfo { res.role, res.text, elite, level, std::nullopt });
    return it->second;
}

bool asst::BattleFormationTask::can_select_sss_tool_men_skill(
    battle::Role role,
    const std::string& name,
    int elite,
    int skill) const
{
    if (skill <= 0) {
        return true; // 不选择技能，使用游戏默认
    }
    if (skill > 3) {
        return false;
    }
    // 技能解锁与精英化阶段相关：精一解锁二技能，精二解锁三技能
    if (elite < skill - 1) {
        return false;
    }
    const int rarity = BattleData.get_rarity(role, name);
    if (rarity > 0) {
        const std::optional<std::string> id = BattleData.get_first_id(role, name, true);
        const bool is_amiya = id.has_value() && *id == "char_002_amiya";
        if (skill == 3 && rarity < 6 && !is_amiya) {
            return false;
        }
        if (skill == 2 && rarity < 4) {
            return false;
        }
        if (skill == 1 && rarity < 3) {
            return false;
        }
    }
    return true;
}

void asst::BattleFormationTask::report_sss_tool_men_unavailable(
    const std::string& oper_name,
    const std::string& requirement_type)
{
    json::value info = basic_info_with_what("BattleFormationOperUnavailable");
    info["details"]["oper_name"] = oper_name;
    info["details"]["requirement_type"] = requirement_type;
    callback(AsstMsg::SubTaskExtraInfo, info);
}

void asst::BattleFormationTask::report_sss_tool_men_missing(
    const std::string& group_name,
    const std::string& oper_name,
    const std::string& reason)
{
    auto info = basic_info();
    std::map<std::string, json::array> oper_names;
    json::array opers_array;
    opers_array.emplace_back(json::object { { "name", oper_name }, { "reason", reason } });
    oper_names.emplace(group_name, std::move(opers_array));

    info["why"] = "OperatorMissing";
    info["details"] = json::object { { "opers", json::object(oper_names) } };
    callback(AsstMsg::SubTaskError, info);
}

void asst::BattleFormationTask::report_sss_tool_men_insufficient(
    battle::Role role,
    const std::string& location,
    int required,
    int found)
{
    auto info = basic_info();
    info["why"] = "SSSToolMenInsufficient";
    info["details"] = json::object {
        { "role", enum_to_string(role, true) },
        { "location", location },
        { "required", required },
        { "found", found },
    };
    callback(AsstMsg::SubTaskError, info);
}

void asst::BattleFormationTask::report_sss_role_insufficient(
    battle::Role role,
    const SssRoleQuota& quota,
    const std::optional<SssToolMenCandidate>& cutoff)
{
    if (need_exit()) {
        return;
    }
    const battle::sss::ToolMenCount found = quota.allocated_counts();
    LogWarn << __FUNCTION__ << "| Not enough eligible tool men for role" << enum_to_string(role)
            << ", required ground:" << quota.required.ground << "high:" << quota.required.high
            << "any:" << quota.required.any << ", found ground:" << found.ground << "high:" << found.high
            << "any:" << found.any;
    if (cutoff.has_value()) {
        const std::string requirement_type = cutoff->elite <= 0 ? "elite" : "level";
        report_sss_tool_men_unavailable(cutoff->name, requirement_type);
    }
    if (found.ground < quota.required.ground) {
        report_sss_tool_men_insufficient(role, "ground", quota.required.ground, found.ground);
    }
    if (found.high < quota.required.high) {
        report_sss_tool_men_insufficient(role, "high", quota.required.high, found.high);
    }
    if (found.any < quota.required.any) {
        report_sss_tool_men_insufficient(role, "any", quota.required.any, found.any);
    }
}

bool asst::BattleFormationTask::add_sss_tool_men()
{
    LogTraceFunction;

    const auto& sss_data = SSSCopilot.get_data();
    const auto& tool_men = sss_data.tool_men;
    std::vector<battle::Role> roles;
    roles.reserve(tool_men.size());
    for (const auto& [role, count] : tool_men) {
        if (count.total() <= 0) {
            continue;
        }
        if (role == battle::Role::Unknown || role == battle::Role::Drone) {
            LogWarn << __FUNCTION__ << "| Unsupported tool men role:" << enum_to_string(role);
            continue;
        }
        roles.emplace_back(role);
    }
    if (roles.empty()) {
        return true;
    }

    std::unordered_map<battle::Role, SssRoleScanState> scan_states;
    for (battle::Role role : roles) {
        scan_states.emplace(role, SssRoleScanState {});
    }

    auto is_in_formation = [this](const std::string& name) {
        return std::ranges::any_of(*m_opers_in_formation, [&name](const auto& pair) {
            return pair.first.name == name;
        });
    };

    if (m_use_operbox) {
        collect_sss_tool_men_from_operbox(roles, scan_states);
    }
    else {
        auto get_member_valid_roles = [&](const battle::sss::ToolMenPriority& member) {
            std::vector<battle::Role> valid_roles;
            if (member.name.empty()) {
                return valid_roles;
            }
            const auto member_roles = BattleData.get_roles(member.name, true);
            for (battle::Role r : roles) {
                if (!member_roles.contains(r)) {
                    continue;
                }
                if (SSSCopilot.is_blacklisted(r, member.name)) {
                    continue;
                }
                if (!can_select_sss_tool_men_skill(r, member.name, 2, member.skill)) {
                    continue;
                }
                valid_roles.emplace_back(r);
            }
            return valid_roles;
        };

        auto find_usable_scanned = [&](battle::Role role,
                                       const std::string& name,
                                       int skill,
                                       const std::unordered_set<std::string>& taken) -> const SssToolMenCandidate* {
            const auto& scanned = scan_states.at(role).scanned;
            auto it = std::ranges::find_if(scanned, [&name](const SssToolMenCandidate& c) { return c.name == name; });
            if (it == scanned.end() || it->selected || is_in_formation(it->name) || taken.contains(it->name)) {
                return nullptr;
            }
            if (SSSCopilot.is_blacklisted(role, it->name)) {
                return nullptr;
            }
            if (!sss_formation_detail::is_tool_man_eligible(it->elite, it->level)) {
                return nullptr;
            }
            if (!can_select_sss_tool_men_skill(role, it->name, it->elite, skill)) {
                return nullptr;
            }
            return &(*it);
        };

        enum class ComboState
        {
            Pending,
            Locked,
            Eliminated,
        };

        std::vector<ComboState> combo_states(sss_data.tool_men_combos.size(), ComboState::Pending);
        std::unordered_map<battle::Role, SssRoleQuota> locked_quotas;
        for (battle::Role role : roles) {
            locked_quotas.emplace(role, SssRoleQuota { role, tool_men.at(role) });
        }
        std::unordered_set<std::string> locked_names;

        // 某成员在单职业内是否已确定：该职业已完整扫描，或该成员已在当前扫描结果中出现过
        auto is_member_resolved_in_role = [&](battle::Role r, const std::string& name) -> bool {
            const auto& st = scan_states.at(r);
            return st.fully_scanned || st.seen_names.contains(name);
        };

        // 判定某成员在当前扫描进度下是否已确定不可用（无合法职业，或所有合法职业均已确定且未找到可用候选）
        auto is_member_definitely_unavailable = [&](const battle::sss::ToolMenPriority& member,
                                                    const std::unordered_set<std::string>& taken) -> bool {
            if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                return false;
            }
            const auto valid_roles = get_member_valid_roles(member);
            if (valid_roles.empty()) {
                return true;
            }
            for (battle::Role r : valid_roles) {
                if (scan_states.at(r).direct_selected) {
                    continue;
                }
                if (!is_member_resolved_in_role(r, member.name)) {
                    return false;
                }
                if (find_usable_scanned(r, member.name, member.skill, taken) != nullptr) {
                    return false;
                }
            }
            return true;
        };

        // 判断某成员是否还可能在未扫描完成的合法职业中出现并装入给定配额
        auto has_unresolved_fittable_role = [&](const battle::sss::ToolMenPriority& member,
                                                const std::unordered_map<battle::Role, SssRoleQuota>& quotas) -> bool {
            for (battle::Role r : get_member_valid_roles(member)) {
                if (scan_states.at(r).direct_selected || is_member_resolved_in_role(r, member.name)) {
                    continue;
                }
                const battle::LocationType loc = BattleData.get_deploy_location_type(r, member.name);
                if (quotas.at(r).can_add(loc)) {
                    return true;
                }
            }
            return false;
        };

        // 尝试用当前已扫到候选与核心干员锁定指定 combo，成功时写入 locked_quotas 与 locked_names
        auto try_lock_combo = [&](size_t idx) -> bool {
            const auto& combo = sss_data.tool_men_combos[idx];
            if (combo.count <= 0 || static_cast<int>(combo.required.size()) > combo.count) {
                return false;
            }
            auto trial_quotas = locked_quotas;
            std::unordered_set<std::string> combo_names;
            std::vector<std::string> new_names;
            int filled = 0;

            auto try_pick = [&](const battle::sss::ToolMenPriority& member) -> bool {
                if (member.name.empty() || !combo_names.emplace(member.name).second) {
                    return false;
                }
                if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                    return true;
                }
                for (battle::Role r : get_member_valid_roles(member)) {
                    if (scan_states.at(r).direct_selected) {
                        continue;
                    }
                    const SssToolMenCandidate* cand = find_usable_scanned(r, member.name, member.skill, locked_names);
                    if (cand != nullptr && trial_quotas.at(r).add(cand->location)) {
                        new_names.emplace_back(cand->name);
                        return true;
                    }
                }
                return false;
            };

            for (const auto& member : combo.required) {
                if (!try_pick(member)) {
                    return false;
                }
                ++filled;
            }

            if (combo.ordered) {
                for (const auto& member : combo.optional) {
                    if (filled >= combo.count) {
                        break;
                    }
                    if (member.name.empty() || combo_names.contains(member.name)) {
                        continue;
                    }
                    if (try_pick(member)) {
                        ++filled;
                    }
                    else if (has_unresolved_fittable_role(member, trial_quotas)) {
                        // 有序模式下靠前成员在仍有空槽的职业里尚未扫描确定，不能提前越过它锁定靠后成员
                        return false;
                    }
                }
            }
            else {
                // 无序模式先免费计入已在核心或已锁定的成员
                for (const auto& member : combo.optional) {
                    if (filled >= combo.count) {
                        break;
                    }
                    if (member.name.empty() || combo_names.contains(member.name)) {
                        continue;
                    }
                    if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                        combo_names.emplace(member.name);
                        ++filled;
                    }
                }
                if (filled < combo.count) {
                    // 先计入各职业已扫到的可用 optional 成员，仅在仍存在空槽需要跨职业候选时继续等待
                    auto opt_check_quotas = trial_quotas;
                    std::unordered_set<std::string> opt_check_names = combo_names;
                    for (const auto& member : combo.optional) {
                        if (member.name.empty() || opt_check_names.contains(member.name)) {
                            continue;
                        }
                        for (battle::Role r : get_member_valid_roles(member)) {
                            if (scan_states.at(r).direct_selected) {
                                continue;
                            }
                            if (const SssToolMenCandidate* cand =
                                    find_usable_scanned(r, member.name, member.skill, locked_names)) {
                                if (opt_check_quotas.at(r).add(cand->location)) {
                                    opt_check_names.emplace(member.name);
                                }
                                break;
                            }
                        }
                    }
                    // 仍需从工具人补足时，若还有未扫描确定且有空槽可装的 optional 成员，暂不锁定以保留跨职业高练度竞争
                    for (const auto& member : combo.optional) {
                        if (member.name.empty() || combo_names.contains(member.name)) {
                            continue;
                        }
                        if (has_unresolved_fittable_role(member, opt_check_quotas)) {
                            return false;
                        }
                    }

                    struct FoundOpt
                    {
                        const battle::sss::ToolMenPriority* member = nullptr;
                        battle::Role role = battle::Role::Unknown;
                        const SssToolMenCandidate* cand = nullptr;
                        size_t order_idx = 0;
                    };
                    std::vector<FoundOpt> found_opts;
                    for (size_t oi = 0; oi < combo.optional.size(); ++oi) {
                        const auto& member = combo.optional[oi];
                        if (member.name.empty() || combo_names.contains(member.name)) {
                            continue;
                        }
                        for (battle::Role r : get_member_valid_roles(member)) {
                            if (scan_states.at(r).direct_selected) {
                                continue;
                            }
                            if (const SssToolMenCandidate* cand =
                                    find_usable_scanned(r, member.name, member.skill, locked_names)) {
                                found_opts.emplace_back(FoundOpt { &member, r, cand, oi });
                                break;
                            }
                        }
                    }
                    std::ranges::sort(found_opts, [](const FoundOpt& lhs, const FoundOpt& rhs) {
                        if (lhs.cand->elite != rhs.cand->elite) {
                            return lhs.cand->elite > rhs.cand->elite;
                        }
                        if (lhs.cand->level != rhs.cand->level) {
                            return lhs.cand->level > rhs.cand->level;
                        }
                        return lhs.order_idx < rhs.order_idx;
                    });
                    for (const auto& opt : found_opts) {
                        if (filled >= combo.count) {
                            break;
                        }
                        if (combo_names.contains(opt.member->name)) {
                            continue;
                        }
                        if (trial_quotas.at(opt.role).add(opt.cand->location)) {
                            combo_names.emplace(opt.member->name);
                            new_names.emplace_back(opt.cand->name);
                            ++filled;
                        }
                    }
                }
            }

            if (filled < combo.count) {
                return false;
            }
            locked_quotas = std::move(trial_quotas);
            for (const auto& name : new_names) {
                locked_names.emplace(name);
            }
            return true;
        };

        // 静态/动态淘汰必不可能成立的 combo，并按顺位锁定已满足的最高顺位 combo
        auto refresh_combo_states = [&]() {
            for (size_t ci = 0; ci < sss_data.tool_men_combos.size(); ++ci) {
                if (combo_states[ci] != ComboState::Pending) {
                    continue;
                }
                const auto& combo = sss_data.tool_men_combos[ci];
                if (combo.count <= 0 || static_cast<int>(combo.required.size()) > combo.count) {
                    combo_states[ci] = ComboState::Eliminated;
                    continue;
                }

                // 检查 required 成员是否全部理论可达且不超出当前剩余配额
                bool possible = true;
                std::unordered_set<std::string> seen_combo_names;
                auto req_quotas = locked_quotas;
                int max_possible = 0;
                for (const auto& member : combo.required) {
                    if (member.name.empty() || !seen_combo_names.emplace(member.name).second) {
                        possible = false;
                        break;
                    }
                    if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                        ++max_possible;
                        continue;
                    }
                    if (is_member_definitely_unavailable(member, locked_names)) {
                        possible = false;
                        break;
                    }
                    bool slot_ok = false;
                    for (battle::Role r : get_member_valid_roles(member)) {
                        if (scan_states.at(r).direct_selected) {
                            continue;
                        }
                        if (is_member_resolved_in_role(r, member.name)) {
                            if (const SssToolMenCandidate* cand =
                                    find_usable_scanned(r, member.name, member.skill, locked_names)) {
                                if (req_quotas.at(r).add(cand->location)) {
                                    slot_ok = true;
                                    break;
                                }
                            }
                        }
                        else {
                            const battle::LocationType loc = BattleData.get_deploy_location_type(r, member.name);
                            if (req_quotas.at(r).add(loc)) {
                                slot_ok = true;
                                break;
                            }
                        }
                    }
                    if (!slot_ok) {
                        possible = false;
                        break;
                    }
                    ++max_possible;
                }

                if (possible) {
                    // 估算 optional 在剩余配额下的理论最大贡献人数
                    std::unordered_map<battle::Role, int> role_opt_slots;
                    for (battle::Role r : roles) {
                        role_opt_slots[r] = scan_states.at(r).direct_selected ? 0 : req_quotas.at(r).remaining_total();
                    }
                    for (const auto& member : combo.optional) {
                        if (member.name.empty() || !seen_combo_names.emplace(member.name).second) {
                            continue;
                        }
                        if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                            ++max_possible;
                            continue;
                        }
                        if (is_member_definitely_unavailable(member, locked_names)) {
                            continue;
                        }
                        bool can_contribute = false;
                        for (battle::Role r : get_member_valid_roles(member)) {
                            if (role_opt_slots[r] <= 0) {
                                continue;
                            }
                            if (is_member_resolved_in_role(r, member.name)) {
                                if (const SssToolMenCandidate* cand =
                                        find_usable_scanned(r, member.name, member.skill, locked_names)) {
                                    if (req_quotas.at(r).can_add(cand->location)) {
                                        --role_opt_slots[r];
                                        can_contribute = true;
                                        break;
                                    }
                                }
                            }
                            else {
                                const battle::LocationType loc = BattleData.get_deploy_location_type(r, member.name);
                                if (req_quotas.at(r).can_add(loc)) {
                                    --role_opt_slots[r];
                                    can_contribute = true;
                                    break;
                                }
                            }
                        }
                        if (can_contribute) {
                            ++max_possible;
                        }
                    }
                    if (max_possible < combo.count) {
                        possible = false;
                    }
                }

                if (!possible) {
                    LogInfo << __FUNCTION__ << "| Combo" << combo.name << "eliminated early";
                    combo_states[ci] = ComboState::Eliminated;
                }
            }

            // 仅按顺位锁定队首已满足的 Pending combo，避免低顺位抢占高顺位名额
            for (size_t ci = 0; ci < sss_data.tool_men_combos.size(); ++ci) {
                if (combo_states[ci] != ComboState::Pending) {
                    continue;
                }
                if (try_lock_combo(ci)) {
                    LogInfo << __FUNCTION__ << "| Combo" << sss_data.tool_men_combos[ci].name << "locked early";
                    combo_states[ci] = ComboState::Locked;
                }
                else {
                    break;
                }
            }
        };

        refresh_combo_states();

        auto role_involves_pending_combo = [&](battle::Role role, bool* in_required = nullptr) -> bool {
            bool involved = false;
            if (in_required != nullptr) {
                *in_required = false;
            }
            for (size_t ci = 0; ci < sss_data.tool_men_combos.size(); ++ci) {
                if (combo_states[ci] != ComboState::Pending) {
                    continue;
                }
                const auto& combo = sss_data.tool_men_combos[ci];
                for (const auto& member : combo.required) {
                    if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                        continue;
                    }
                    const auto valid_roles = get_member_valid_roles(member);
                    if (std::ranges::find(valid_roles, role) != valid_roles.end()) {
                        involved = true;
                        if (in_required != nullptr) {
                            *in_required = true;
                        }
                    }
                }
                for (const auto& member : combo.optional) {
                    if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                        continue;
                    }
                    const auto valid_roles = get_member_valid_roles(member);
                    if (std::ranges::find(valid_roles, role) != valid_roles.end()) {
                        involved = true;
                    }
                }
            }
            return involved;
        };

        auto has_role_priority = [&](battle::Role role) -> bool {
            auto it = sss_data.tool_men_priority.find(role);
            return it != sss_data.tool_men_priority.end() && !it->second.empty();
        };

        // 按 ｢涉及存活 combo required -> 涉及存活 combo optional -> 仅含本职业 priority -> 纯快路径｣ 排序
        std::ranges::stable_sort(roles, [&](battle::Role lhs, battle::Role rhs) {
            auto rank_of = [&](battle::Role r) -> int {
                bool in_req = false;
                const bool in_combo = role_involves_pending_combo(r, &in_req);
                if (in_req) {
                    return 0;
                }
                if (in_combo) {
                    return 1;
                }
                if (has_role_priority(r)) {
                    return 2;
                }
                return 3;
            };
            return rank_of(lhs) < rank_of(rhs);
        });

        // 判定当前慢路径职业是否可无损早停
        auto can_early_stop_role = [&](battle::Role role) -> bool {
            const auto& state = scan_states.at(role);
            const auto& base_quota = locked_quotas.at(role);

            // 1. 校验所有涉及本职业的 Pending combo
            bool seen_higher_pending_on_role = false;
            for (size_t ci = 0; ci < sss_data.tool_men_combos.size(); ++ci) {
                if (combo_states[ci] != ComboState::Pending) {
                    continue;
                }
                const auto& combo = sss_data.tool_men_combos[ci];
                bool touches_role = false;

                // required 中可能归属本职业且尚未找到的成员必须在场，否则不能早停
                for (const auto& member : combo.required) {
                    if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                        continue;
                    }
                    const auto valid_roles = get_member_valid_roles(member);
                    if (std::ranges::find(valid_roles, role) == valid_roles.end()) {
                        continue;
                    }
                    touches_role = true;
                    if (!state.seen_names.contains(member.name)) {
                        return false;
                    }
                }

                // optional 检查
                bool has_unseen_opt_in_role = false;
                std::vector<const battle::sss::ToolMenPriority*> unseen_opts;
                SssRoleQuota combo_role_quota = base_quota;
                std::unordered_set<std::string> combo_seen_in_role;
                for (const auto& member : combo.required) {
                    if (is_in_formation(member.name) || locked_names.contains(member.name)) {
                        continue;
                    }
                    const auto valid_roles = get_member_valid_roles(member);
                    if (std::ranges::find(valid_roles, role) == valid_roles.end()) {
                        continue;
                    }
                    if (const SssToolMenCandidate* cand =
                            find_usable_scanned(role, member.name, member.skill, locked_names)) {
                        combo_role_quota.add(cand->location);
                        combo_seen_in_role.emplace(member.name);
                    }
                }
                for (const auto& member : combo.optional) {
                    if (is_in_formation(member.name) || locked_names.contains(member.name) ||
                        combo_seen_in_role.contains(member.name)) {
                        continue;
                    }
                    const auto valid_roles = get_member_valid_roles(member);
                    if (std::ranges::find(valid_roles, role) == valid_roles.end()) {
                        continue;
                    }
                    touches_role = true;
                    if (state.seen_names.contains(member.name)) {
                        if (const SssToolMenCandidate* cand =
                                find_usable_scanned(role, member.name, member.skill, locked_names)) {
                            combo_role_quota.add(cand->location);
                            combo_seen_in_role.emplace(member.name);
                        }
                    }
                    else {
                        has_unseen_opt_in_role = true;
                        unseen_opts.emplace_back(&member);
                    }
                }

                if (!touches_role) {
                    continue;
                }
                if (has_unseen_opt_in_role) {
                    if (combo.ordered || seen_higher_pending_on_role) {
                        return false;
                    }
                    // 无序且无更高顺位同职业 Pending combo 竞争：若未扫到的成员仍可能装入本职业配额，则不能停
                    bool any_unseen_can_fit = std::ranges::any_of(unseen_opts, [&](const auto* member) {
                        const battle::LocationType loc = BattleData.get_deploy_location_type(role, member->name);
                        return combo_role_quota.can_add(loc);
                    });
                    if (any_unseen_can_fit) {
                        return false;
                    }
                }
                seen_higher_pending_on_role = true;
            }

            // 2. 校验本职业 tool_men_priority 与兜底普通工具人：按未扣 Pending combo 的全额剩余配额试算
            SssRoleQuota sim_quota = base_quota;
            std::unordered_set<std::string> sim_names = locked_names;

            if (auto prio_it = sss_data.tool_men_priority.find(role); prio_it != sss_data.tool_men_priority.end()) {
                for (const auto& prio : prio_it->second) {
                    if (sim_quota.is_full()) {
                        break;
                    }
                    if (prio.name.empty()) {
                        continue;
                    }
                    const std::string sub_profession_id = BattleData.find_sub_profession_id(prio.name);
                    const bool is_sub_profession =
                        !sub_profession_id.empty() && BattleData.find_opers(role, prio.name).empty();
                    if (is_sub_profession) {
                        const bool sub_blacklisted =
                            SSSCopilot.is_blacklisted(role, prio.name) ||
                            std::ranges::any_of(sss_data.blacklist, [&](const std::string& black) {
                                return battle::get_role_type(black) == role ||
                                       BattleData.find_sub_profession_id(black) == sub_profession_id;
                            });
                        if (sub_blacklisted) {
                            continue;
                        }
                        for (const auto& cand : state.scanned) {
                            if (sim_quota.is_full()) {
                                break;
                            }
                            if (cand.selected || is_in_formation(cand.name) || sim_names.contains(cand.name) ||
                                cand.sub_profession_id != sub_profession_id ||
                                SSSCopilot.is_blacklisted(role, cand.name) ||
                                !sss_formation_detail::is_tool_man_eligible(cand.elite, cand.level)) {
                                continue;
                            }
                            if (sim_quota.add(cand.location)) {
                                sim_names.emplace(cand.name);
                            }
                        }
                        // 若该子职业对应部署位仍有空槽，后面可能还有同子职业干员，不能早停
                        const battle::SubRole sub_role = BattleData.get_subrole_type(sub_profession_id);
                        battle::LocationType sub_loc = battle::get_subrole_deploy_location(sub_role);
                        if (sub_loc == battle::LocationType::Invalid) {
                            sub_loc = battle::LocationType::All;
                        }
                        if (sim_quota.can_add(sub_loc)) {
                            return false;
                        }
                        continue;
                    }

                    if (sim_names.contains(prio.name) || is_in_formation(prio.name) ||
                        SSSCopilot.is_blacklisted(role, prio.name)) {
                        continue;
                    }
                    if (BattleData.find_first_oper(role, prio.name) == nullptr ||
                        !can_select_sss_tool_men_skill(role, prio.name, 2, prio.skill)) {
                        continue;
                    }
                    if (state.seen_names.contains(prio.name)) {
                        if (const SssToolMenCandidate* cand =
                                find_usable_scanned(role, prio.name, prio.skill, sim_names)) {
                            if (sim_quota.add(cand->location)) {
                                sim_names.emplace(cand->name);
                            }
                        }
                    }
                    else {
                        const battle::LocationType p_loc = BattleData.get_deploy_location_type(role, prio.name);
                        if (sim_quota.can_add(p_loc)) {
                            // 优先级更高的指定干员尚未扫到且仍有对应空槽，必须继续往后扫描
                            return false;
                        }
                    }
                }
            }

            // 3. 兜底普通工具人：当前已扫到的候选须已足以填满剩余配额
            for (const auto& cand : state.scanned) {
                if (sim_quota.is_full()) {
                    break;
                }
                if (cand.selected || is_in_formation(cand.name) || sim_names.contains(cand.name) ||
                    SSSCopilot.is_blacklisted(role, cand.name) ||
                    !sss_formation_detail::is_tool_man_eligible(cand.elite, cand.level)) {
                    continue;
                }
                if (sim_quota.add(cand.location)) {
                    sim_names.emplace(cand.name);
                }
            }
            return sim_quota.is_full();
        };

        for (battle::Role role : roles) {
            if (need_exit()) {
                return false;
            }
            auto& state = scan_states.at(role);
            const bool need_slow_scan =
                role_involves_pending_combo(role) || has_role_priority(role) || locked_quotas.at(role).total_used() > 0;
            if (!need_slow_scan) {
                SssRoleQuota direct_quota { role, tool_men.at(role) };
                if (!direct_select_sss_tool_men_role(role, direct_quota, state)) {
                    return false;
                }
                state.direct_selected = true;
            }
            else {
                scan_sss_tool_men_role(role, state, [&]() { return can_early_stop_role(role); });
                if (need_exit()) {
                    return false;
                }
                refresh_combo_states();
            }
        }
    }

    if (need_exit()) {
        return false;
    }

    std::unordered_set<std::string> excluded_names;
    std::unordered_map<battle::Role, std::vector<SssPlannedOper>> planned_by_role;
    if (!plan_sss_tool_men(roles, scan_states, excluded_names, planned_by_role)) {
        return false;
    }

    for (battle::Role role : roles) {
        if (need_exit()) {
            return false;
        }
        auto& state = scan_states.at(role);
        if (state.direct_selected) {
            continue;
        }
        auto planned_iter = planned_by_role.find(role);
        std::vector<SssPlannedOper> planned =
            planned_iter == planned_by_role.end() ? std::vector<SssPlannedOper> {} : planned_iter->second;
        if (planned.empty()) {
            continue;
        }
        if (!select_sss_tool_men_with_fallback(role, std::move(planned), state, excluded_names)) {
            return false;
        }
    }
    return !need_exit();
}

void asst::BattleFormationTask::collect_sss_tool_men_from_operbox(
    const std::vector<battle::Role>& roles,
    std::unordered_map<battle::Role, SssRoleScanState>& scan_states) const
{
    LogTraceFunction;

    const std::unordered_set<battle::Role> role_set(roles.begin(), roles.end());
    for (const auto& info : OperBoxData.get_data()) {
        if (!info.own) {
            continue;
        }
        const auto props = BattleData.find_oper_by_id(info.id);
        if (props == nullptr || !role_set.contains(props->role)) {
            continue;
        }
        const battle::Role role = props->role;
        const std::string& name = props->name;
        const bool selected =
            std::ranges::any_of(*m_opers_in_formation, [&name](const auto& pair) { return pair.first.name == name; });
        if (!selected && !sss_formation_detail::is_tool_man_eligible(info.elite, info.level)) {
            continue;
        }
        auto& state = scan_states[role];
        if (!state.seen_names.emplace(name).second) {
            continue;
        }
        state.scanned.emplace_back(
            SssToolMenCandidate {
                role,
                name,
                info.elite,
                info.level,
                selected,
                BattleData.get_deploy_location_type(role, name),
                props->sub_profession_id,
            });
    }

    for (battle::Role role : roles) {
        auto& state = scan_states[role];
        // 一图流数据同样按练度降序排列，与游戏编队列表默认排序一致
        std::ranges::stable_sort(state.scanned, [](const SssToolMenCandidate& lhs, const SssToolMenCandidate& rhs) {
            if (lhs.elite != rhs.elite) {
                return lhs.elite > rhs.elite;
            }
            return lhs.level > rhs.level;
        });
        state.fully_scanned = true;
    }
}

void asst::BattleFormationTask::scan_sss_tool_men_role(
    battle::Role role,
    SssRoleScanState& state,
    const std::function<bool()>& should_early_stop)
{
    LogTraceFunction;

    if (state.fully_scanned) {
        return;
    }

    // 预先扫描该职业干员列表（默认按等级降序），了解有哪些干员及其练度
    click_role_table(battle::Role::Unknown);
    click_role_table(role);

    std::string last_page_sig;
    constexpr int MaxScanPages = 50;
    constexpr int MaxTotalIterations = 120;
    constexpr int MaxEmptyRetries = 2;
    constexpr int MaxSamePageRetries = 2;
    int empty_retries = 0;
    int same_page_retries = 0;
    int scanned_pages = 0;
    bool reached_end = false;
    for (int iter = 0; iter < MaxTotalIterations && scanned_pages < MaxScanPages && !need_exit(); ++iter) {
        cv::Mat image = ctrler()->get_image();
        auto opers_result = analyzer_opers(image);
        if (opers_result.empty()) {
            if (empty_retries < MaxEmptyRetries) {
                ++empty_retries;
                LogWarn << __FUNCTION__ << "| No oper found when scanning role" << enum_to_string(role) << ", retry"
                        << empty_retries << "/" << MaxEmptyRetries;
                sleep(300);
                continue;
            }
            LogInfo << __FUNCTION__ << "| No oper found when scanning role" << enum_to_string(role);
            reached_end = true;
            break;
        }
        empty_retries = 0;

        const std::string page_sig = sss_formation_detail::build_page_signature(opers_result);
        if (page_sig == last_page_sig) {
            if (same_page_retries < MaxSamePageRetries) {
                ++same_page_retries;
                LogWarn << __FUNCTION__ << "| Page unchanged after swipe for role" << enum_to_string(role)
                        << ", retry swipe" << same_page_retries << "/" << MaxSamePageRetries;
                swipe_page();
                continue;
            }
            reached_end = true;
            break;
        }
        same_page_retries = 0;
        last_page_sig = page_sig;
        const int page = scanned_pages++;

        bool stopped_by_cutoff = false;
        for (const auto& res : opers_result) {
            if (need_exit()) {
                return;
            }
            if (res.role != role) {
                continue;
            }
            // 翻页存在重叠列，已记录过的干员直接跳过，避免重复计入或重复累计不合格计数
            if (state.seen_names.contains(res.text)) {
                continue;
            }
            const std::optional<OperInfo> oper_info = get_or_analyze_oper_info(image, res);
            if (!oper_info.has_value()) {
                continue;
            }
            const auto oper_props = BattleData.find_first_oper(role, res.text);
            SssToolMenCandidate oper {
                role,
                res.text,
                oper_info->elite,
                oper_info->level,
                res.is_selected,
                BattleData.get_deploy_location_type(role, res.text),
                oper_props != nullptr ? oper_props->sub_profession_id : std::string(),
            };
            state.seen_names.emplace(oper.name);
            const bool already_in_formation = std::ranges::any_of(*m_opers_in_formation, [&oper](const auto& pair) {
                return pair.first.name == oper.name;
            });
            if (res.is_selected || already_in_formation) {
                oper.selected = true;
                state.scanned.emplace_back(std::move(oper));
                continue;
            }
            if (!sss_formation_detail::is_tool_man_eligible(oper.elite, oper.level)) {
                if (!state.first_ineligible.has_value()) {
                    state.first_ineligible = oper;
                }
                ++state.consecutive_ineligible;
                if (state.consecutive_ineligible >= sss_formation_detail::kConsecutiveIneligibleCutoff) {
                    // 连续多名低于精一 55 级再截断，避免单次精英化漏识提前停扫
                    state.cutoff = state.first_ineligible;
                    stopped_by_cutoff = true;
                    break;
                }
                continue;
            }
            state.consecutive_ineligible = 0;
            state.first_ineligible.reset();
            state.scanned.emplace_back(std::move(oper));
        }
        if (stopped_by_cutoff) {
            reached_end = true;
            break;
        }
        if (should_early_stop && should_early_stop()) {
            LogInfo << __FUNCTION__ << "| Lossless early-stop triggered for role" << enum_to_string(role) << "at page"
                    << page + 1;
            return;
        }
        swipe_page();
    }

    if (!need_exit() && (reached_end || state.cutoff.has_value())) {
        if (!state.cutoff.has_value() && state.first_ineligible.has_value()) {
            state.cutoff = state.first_ineligible;
        }
        state.fully_scanned = true;
    }
}

bool asst::BattleFormationTask::direct_select_sss_tool_men_role(
    battle::Role role,
    SssRoleQuota& quota,
    SssRoleScanState& state)
{
    LogTraceFunction;

    click_role_table(battle::Role::Unknown);
    click_role_table(role);

    const int delay = Task.get("BattleQuickFormationOCR")->post_delay;
    std::string last_page_sig;
    constexpr int MaxScanPages = 50;
    constexpr int MaxTotalIterations = 120;
    constexpr int MaxEmptyRetries = 2;
    constexpr int MaxSamePageRetries = 2;
    int empty_retries = 0;
    int same_page_retries = 0;
    int scanned_pages = 0;
    for (int iter = 0; iter < MaxTotalIterations && scanned_pages < MaxScanPages && !need_exit() && !quota.is_full();
         ++iter) {
        cv::Mat image = ctrler()->get_image();
        auto opers_result = analyzer_opers(image);
        if (opers_result.empty()) {
            if (empty_retries < MaxEmptyRetries) {
                ++empty_retries;
                LogWarn << __FUNCTION__ << "| No oper found when direct selecting role" << enum_to_string(role)
                        << ", retry" << empty_retries << "/" << MaxEmptyRetries;
                sleep(300);
                continue;
            }
            LogInfo << __FUNCTION__ << "| No oper found when direct selecting role" << enum_to_string(role);
            break;
        }
        empty_retries = 0;

        const std::string page_sig = sss_formation_detail::build_page_signature(opers_result);
        if (page_sig == last_page_sig) {
            if (same_page_retries < MaxSamePageRetries) {
                ++same_page_retries;
                LogWarn << __FUNCTION__ << "| Page unchanged after swipe when direct selecting role"
                        << enum_to_string(role) << ", retry swipe" << same_page_retries << "/" << MaxSamePageRetries;
                swipe_page();
                continue;
            }
            break;
        }
        same_page_retries = 0;
        last_page_sig = page_sig;
        ++scanned_pages;

        bool stopped_by_cutoff = false;
        for (const auto& res : opers_result) {
            if (need_exit() || quota.is_full()) {
                break;
            }
            if (res.role != role || state.seen_names.contains(res.text)) {
                continue;
            }
            const std::optional<OperInfo> oper_info = get_or_analyze_oper_info(image, res);
            if (!oper_info.has_value()) {
                continue;
            }
            const auto oper_props = BattleData.find_first_oper(role, res.text);
            SssToolMenCandidate oper {
                role,
                res.text,
                oper_info->elite,
                oper_info->level,
                res.is_selected,
                BattleData.get_deploy_location_type(role, res.text),
                oper_props != nullptr ? oper_props->sub_profession_id : std::string(),
            };
            state.seen_names.emplace(oper.name);
            const bool already_in_formation = std::ranges::any_of(*m_opers_in_formation, [&oper](const auto& pair) {
                return pair.first.name == oper.name;
            });
            if (res.is_selected || already_in_formation) {
                oper.selected = true;
                state.scanned.emplace_back(std::move(oper));
                continue;
            }
            if (!sss_formation_detail::is_tool_man_eligible(oper.elite, oper.level)) {
                if (!state.first_ineligible.has_value()) {
                    state.first_ineligible = oper;
                }
                ++state.consecutive_ineligible;
                if (state.consecutive_ineligible >= sss_formation_detail::kConsecutiveIneligibleCutoff) {
                    state.cutoff = state.first_ineligible;
                    stopped_by_cutoff = true;
                    break;
                }
                continue;
            }
            state.consecutive_ineligible = 0;
            state.first_ineligible.reset();

            if (SSSCopilot.is_blacklisted(role, oper.name) || !quota.can_add(oper.location)) {
                state.scanned.emplace_back(std::move(oper));
                continue;
            }

            // 边扫边选并核验选中状态；点选失败则跳过该名干员继续向后选替补
            bool picked = false;
            for (int attempt = 0; attempt < 2 && !need_exit(); ++attempt) {
                ctrler()->click(res.flag_rect);
                sleep(delay);
                if (is_oper_card_selected(ctrler()->get_image(), res.flag_rect)) {
                    picked = true;
                    break;
                }
            }
            if (!picked) {
                LogWarn << __FUNCTION__ << "| Failed to click tool men" << oper.name << ", skip to next candidate";
                state.scanned.emplace_back(std::move(oper));
                continue;
            }

            quota.add(oper.location);
            oper.selected = true;
            m_opers_in_formation->emplace(battle::OperNameTag { role, oper.name }, oper.name);
            json::value info = basic_info_with_what("BattleFormationSelected");
            info["details"]["selected"] = oper.name;
            info["details"]["group_name"] = oper.name;
            callback(AsstMsg::SubTaskExtraInfo, info);
            state.scanned.emplace_back(std::move(oper));
        }

        if (stopped_by_cutoff || quota.is_full()) {
            break;
        }
        swipe_page();
    }

    if (need_exit()) {
        return false;
    }
    if (!quota.is_full()) {
        if (!state.cutoff.has_value() && state.first_ineligible.has_value()) {
            state.cutoff = state.first_ineligible;
        }
        state.fully_scanned = true;
        report_sss_role_insufficient(role, quota, state.cutoff);
        return false;
    }
    return true;
}

bool asst::BattleFormationTask::plan_sss_role_fill(
    battle::Role role,
    const SssRoleScanState& state,
    const std::unordered_set<std::string>& excluded_names,
    const std::unordered_set<std::string>& already_planned,
    SssRoleQuota& quota,
    std::vector<SssPlannedOper>& placed) const
{
    const auto& sss_data = SSSCopilot.get_data();
    const auto& scanned = state.scanned;

    auto is_in_formation = [this](const std::string& name) {
        return std::ranges::any_of(*m_opers_in_formation, [&name](const auto& pair) {
            return pair.first.name == name;
        });
    };

    auto find_scanned = [&scanned](const std::string& name) -> const SssToolMenCandidate* {
        auto it = std::ranges::find_if(scanned, [&name](const SssToolMenCandidate& oper) { return oper.name == name; });
        return it == scanned.end() ? nullptr : &(*it);
    };

    std::unordered_set<std::string> local_planned = already_planned;
    if (auto priority_iter = sss_data.tool_men_priority.find(role); priority_iter != sss_data.tool_men_priority.end()) {
        for (const auto& priority : priority_iter->second) {
            if (quota.is_full()) {
                LogInfo << __FUNCTION__ << "| Too many priority tool men for role" << enum_to_string(role);
                break;
            }
            const std::string sub_profession_id = BattleData.find_sub_profession_id(priority.name);
            const bool is_sub_profession =
                !sub_profession_id.empty() && BattleData.find_opers(role, priority.name).empty();
            if (is_sub_profession) {
                if (priority.skill > 0) {
                    LogWarn << __FUNCTION__ << "| Sub-profession priority" << priority.name
                            << "does not support skill, use default skill";
                }
                for (const auto& oper : scanned) {
                    if (quota.is_full()) {
                        break;
                    }
                    if (oper.selected || is_in_formation(oper.name) || excluded_names.contains(oper.name) ||
                        local_planned.contains(oper.name)) {
                        continue;
                    }
                    if (oper.sub_profession_id != sub_profession_id) {
                        continue;
                    }
                    if (SSSCopilot.is_blacklisted(role, oper.name)) {
                        LogInfo << __FUNCTION__ << "| Skip blacklisted tool men" << oper.name;
                        continue;
                    }
                    if (!quota.add(oper.location)) {
                        continue;
                    }
                    placed.emplace_back(SssPlannedOper { oper.name, 0 });
                    local_planned.emplace(oper.name);
                }
                continue;
            }
            if (local_planned.contains(priority.name) || excluded_names.contains(priority.name)) {
                continue;
            }
            if (is_in_formation(priority.name)) {
                LogInfo << __FUNCTION__ << "| Priority tool men" << priority.name << "already selected as core, skip";
                continue;
            }
            if (SSSCopilot.is_blacklisted(role, priority.name)) {
                LogInfo << __FUNCTION__ << "| Skip blacklisted priority tool men" << priority.name;
                continue;
            }
            const SssToolMenCandidate* scanned_oper = find_scanned(priority.name);
            if (scanned_oper == nullptr || scanned_oper->selected) {
                if (scanned_oper != nullptr && scanned_oper->selected) {
                    LogInfo << __FUNCTION__ << "| Priority tool men" << priority.name << "already selected, skip";
                    continue;
                }
                LogInfo << __FUNCTION__ << "| Priority tool men" << priority.name
                        << "not found or level insufficient, fallback to other tool men";
                continue;
            }
            if (!can_select_sss_tool_men_skill(role, scanned_oper->name, scanned_oper->elite, priority.skill)) {
                LogInfo << __FUNCTION__ << "| Priority tool men" << priority.name << "cannot select skill"
                        << priority.skill << "with elite" << scanned_oper->elite << ", fallback to other tool men";
                continue;
            }
            if (!quota.add(scanned_oper->location)) {
                LogInfo << __FUNCTION__ << "| No remaining tool men quota for priority" << priority.name << "in role"
                        << enum_to_string(role);
                continue;
            }
            placed.emplace_back(SssPlannedOper { priority.name, priority.skill });
            local_planned.emplace(priority.name);
        }
    }

    for (const auto& oper : scanned) {
        if (quota.is_full()) {
            break;
        }
        if (oper.selected || is_in_formation(oper.name) || excluded_names.contains(oper.name) ||
            local_planned.contains(oper.name)) {
            continue;
        }
        if (SSSCopilot.is_blacklisted(role, oper.name)) {
            LogInfo << __FUNCTION__ << "| Skip blacklisted tool men" << oper.name;
            continue;
        }
        if (!quota.add(oper.location)) {
            continue;
        }
        placed.emplace_back(SssPlannedOper { oper.name, 0 });
        local_planned.emplace(oper.name);
    }

    return quota.is_full();
}

bool asst::BattleFormationTask::plan_sss_tool_men(
    const std::vector<battle::Role>& roles,
    const std::unordered_map<battle::Role, SssRoleScanState>& scan_states,
    const std::unordered_set<std::string>& excluded_names,
    std::unordered_map<battle::Role, std::vector<SssPlannedOper>>& planned_by_role)
{
    LogTraceFunction;

    const auto& sss_data = SSSCopilot.get_data();
    const auto& tool_men = sss_data.tool_men;

    std::unordered_map<battle::Role, SssRoleQuota> quotas;
    for (battle::Role role : roles) {
        if (scan_states.at(role).direct_selected) {
            continue;
        }
        if (auto iter = tool_men.find(role); iter != tool_men.end()) {
            quotas.emplace(role, SssRoleQuota { role, iter->second });
        }
    }

    auto find_scanned = [&scan_states](battle::Role role, const std::string& name) -> const SssToolMenCandidate* {
        auto role_iter = scan_states.find(role);
        if (role_iter == scan_states.end() || role_iter->second.direct_selected) {
            return nullptr;
        }
        const auto& scanned = role_iter->second.scanned;
        auto oper_iter =
            std::ranges::find_if(scanned, [&name](const SssToolMenCandidate& oper) { return oper.name == name; });
        return oper_iter == scanned.end() ? nullptr : &(*oper_iter);
    };

    auto is_in_formation = [this](const std::string& name) {
        return std::ranges::any_of(*m_opers_in_formation, [&name](const auto& pair) {
            return pair.first.name == name;
        });
    };

    std::unordered_set<std::string> planned_names;

    // 先尝试干员组合优先级：在满足职业数量与练度限制的前提下整体预留
    for (const auto& combo : sss_data.tool_men_combos) {
        if (combo.count <= 0 || static_cast<int>(combo.required.size()) > combo.count) {
            continue;
        }
        auto trial_quotas = quotas;
        std::vector<std::pair<battle::Role, SssPlannedOper>> new_members;
        std::unordered_set<std::string> combo_names;
        int filled = 0;

        auto find_member_candidate = [&](const battle::sss::ToolMenPriority& member,
                                         battle::Role& out_role) -> const SssToolMenCandidate* {
            const auto member_roles = BattleData.get_roles(member.name, true);
            for (battle::Role r : roles) {
                if (!member_roles.contains(r) || !trial_quotas.contains(r)) {
                    continue;
                }
                if (excluded_names.contains(member.name) || SSSCopilot.is_blacklisted(r, member.name)) {
                    continue;
                }
                const SssToolMenCandidate* cand = find_scanned(r, member.name);
                if (cand == nullptr || cand->selected) {
                    continue;
                }
                if (!sss_formation_detail::is_tool_man_eligible(cand->elite, cand->level)) {
                    continue;
                }
                if (!can_select_sss_tool_men_skill(r, cand->name, cand->elite, member.skill)) {
                    continue;
                }
                if (!trial_quotas.at(r).can_add(cand->location)) {
                    continue;
                }
                out_role = r;
                return cand;
            }
            return nullptr;
        };

        auto try_member = [&](const battle::sss::ToolMenPriority& member) -> bool {
            if (member.name.empty() || !combo_names.emplace(member.name).second) {
                return false;
            }
            if (is_in_formation(member.name) || planned_names.contains(member.name)) {
                // 已在核心干员或前面组合中，直接计入组合人数
                return true;
            }
            battle::Role member_role = battle::Role::Unknown;
            const SssToolMenCandidate* candidate = find_member_candidate(member, member_role);
            if (candidate == nullptr) {
                LogInfo << __FUNCTION__ << "| Combo" << combo.name << "member" << member.name << "unavailable";
                return false;
            }
            trial_quotas.at(member_role).add(candidate->location);
            new_members.emplace_back(member_role, SssPlannedOper { candidate->name, member.skill });
            return true;
        };

        bool ok = true;
        for (const auto& member : combo.required) {
            if (!try_member(member)) {
                ok = false;
                break;
            }
            ++filled;
        }
        if (ok) {
            if (combo.ordered) {
                for (const auto& member : combo.optional) {
                    if (filled >= combo.count) {
                        break;
                    }
                    if (try_member(member)) {
                        ++filled;
                    }
                }
            }
            else {
                // 无序模式先免费计入已在核心或已规划的 optional 成员，剩余按练度降序补足
                for (const auto& member : combo.optional) {
                    if (filled >= combo.count) {
                        break;
                    }
                    if (member.name.empty() || combo_names.contains(member.name)) {
                        continue;
                    }
                    if (is_in_formation(member.name) || planned_names.contains(member.name)) {
                        combo_names.emplace(member.name);
                        ++filled;
                    }
                }
                if (filled < combo.count) {
                    struct OptCandidate
                    {
                        const battle::sss::ToolMenPriority* member = nullptr;
                        battle::Role role = battle::Role::Unknown;
                        const SssToolMenCandidate* cand = nullptr;
                        size_t order_idx = 0;
                    };

                    std::vector<OptCandidate> opts;
                    for (size_t oi = 0; oi < combo.optional.size(); ++oi) {
                        const auto& member = combo.optional[oi];
                        if (member.name.empty() || combo_names.contains(member.name)) {
                            continue;
                        }
                        battle::Role member_role = battle::Role::Unknown;
                        if (const SssToolMenCandidate* cand = find_member_candidate(member, member_role)) {
                            opts.emplace_back(OptCandidate { &member, member_role, cand, oi });
                        }
                    }
                    std::ranges::sort(opts, [](const OptCandidate& lhs, const OptCandidate& rhs) {
                        if (lhs.cand->elite != rhs.cand->elite) {
                            return lhs.cand->elite > rhs.cand->elite;
                        }
                        if (lhs.cand->level != rhs.cand->level) {
                            return lhs.cand->level > rhs.cand->level;
                        }
                        return lhs.order_idx < rhs.order_idx;
                    });
                    for (const auto& opt : opts) {
                        if (filled >= combo.count) {
                            break;
                        }
                        if (combo_names.contains(opt.member->name)) {
                            continue;
                        }
                        if (trial_quotas.at(opt.role).add(opt.cand->location)) {
                            combo_names.emplace(opt.member->name);
                            new_members.emplace_back(opt.role, SssPlannedOper { opt.cand->name, opt.member->skill });
                            ++filled;
                        }
                    }
                }
            }
        }
        if (!ok || filled < combo.count) {
            LogInfo << __FUNCTION__ << "| Combo" << combo.name << "not satisfied, skip";
            continue;
        }

        quotas = std::move(trial_quotas);
        for (auto& [member_role, member] : new_members) {
            planned_by_role[member_role].emplace_back(member);
            planned_names.emplace(member.name);
        }
        LogInfo << __FUNCTION__ << "| Combo" << combo.name << "selected" << new_members.size() << "tool men";
    }

    for (battle::Role role : roles) {
        if (!quotas.contains(role)) {
            continue;
        }
        const auto& state = scan_states.at(role);
        auto& quota = quotas.at(role);
        auto& placed = planned_by_role[role];

        if (!plan_sss_role_fill(role, state, excluded_names, planned_names, quota, placed)) {
            report_sss_role_insufficient(role, quota, state.cutoff);
            return false;
        }
        for (const auto& oper : placed) {
            planned_names.emplace(oper.name);
        }
    }

    return true;
}

asst::BattleFormationTask::SssSelectAttemptResult
    asst::BattleFormationTask::try_select_sss_tool_men(battle::Role role, const std::vector<SssPlannedOper>& planned)
{
    LogTraceFunction;

    SssSelectAttemptResult result;
    if (planned.empty() || need_exit()) {
        return result;
    }

    // 使用统一编队流程选择已确定的工具人：技能按优先级选择，模组使用默认
    std::vector<OperGroup> groups;
    groups.reserve(planned.size());
    for (const auto& oper : planned) {
        battle::OperUsage usage;
        usage.role = role;
        usage.name = oper.name;
        usage.skill = oper.skill;
        usage.requirements.elite = 1;
        usage.requirements.level = 55;
        usage.requirements.skill_level = 0; // 不检查技能等级
        usage.requirements.module = -1;     // 不选择也不检测模组
        groups.emplace_back(OperGroup { oper.name, 1, 55, std::vector<battle::OperUsage> { std::move(usage) } });
    }
    std::vector<OperGroup*> group_ptrs;
    group_ptrs.reserve(groups.size());
    for (auto& group : groups) {
        group_ptrs.emplace_back(&group);
    }

    // 工具人始终按精一 55 级的要求校验，不受 ｢忽略干员属性要求｣ 影响
    const bool ignore_requirements = m_ignore_requirements;
    m_ignore_requirements = false;
    add_formation(role, group_ptrs);
    m_ignore_requirements = ignore_requirements;

    for (size_t i = 0; i < groups.size(); ++i) {
        if (has_oper_selected(groups[i].opers)) {
            result.selected.emplace_back(planned[i]);
        }
        else {
            result.failed.emplace_back(groups[i].opers.front());
        }
    }
    return result;
}

bool asst::BattleFormationTask::select_sss_tool_men_with_fallback(
    battle::Role role,
    std::vector<SssPlannedOper> planned,
    SssRoleScanState& state,
    std::unordered_set<std::string>& excluded_names)
{
    LogTraceFunction;

    const auto& tool_men = SSSCopilot.get_data().tool_men;
    auto req_iter = tool_men.find(role);
    if (req_iter == tool_men.end()) {
        return true;
    }

    SssRoleQuota confirmed_quota { role, req_iter->second };
    std::unordered_set<std::string> confirmed_names;
    std::vector<SssPlannedOper> pending = std::move(planned);

    while (!pending.empty() && !need_exit()) {
        auto attempt = try_select_sss_tool_men(role, pending);
        if (need_exit()) {
            return false;
        }

        for (const auto& ok_oper : attempt.selected) {
            confirmed_names.emplace(ok_oper.name);
            const battle::LocationType loc = BattleData.get_deploy_location_type(role, ok_oper.name);
            confirmed_quota.add(loc);
        }

        if (attempt.failed.empty()) {
            return true;
        }

        for (const auto& failed_oper : attempt.failed) {
            LogWarn << __FUNCTION__ << "| Failed to select tool men" << failed_oper.name
                    << ", exclude and try fallback in role" << enum_to_string(role);
            excluded_names.emplace(failed_oper.name);
        }

        // 在当前职业剩余缺口上就地重规划替补；若此前早停则按需补扫剩余页
        SssRoleQuota refill_quota = confirmed_quota;
        std::vector<SssPlannedOper> replacements;
        bool filled = plan_sss_role_fill(role, state, excluded_names, confirmed_names, refill_quota, replacements);
        if (!filled && !m_use_operbox && !state.fully_scanned) {
            LogInfo << __FUNCTION__ << "| Continuing scan for role" << enum_to_string(role)
                    << "to find fallback tool men";
            scan_sss_tool_men_role(role, state);
            if (need_exit()) {
                return false;
            }
            refill_quota = confirmed_quota;
            replacements.clear();
            filled = plan_sss_role_fill(role, state, excluded_names, confirmed_names, refill_quota, replacements);
        }

        if (!filled || replacements.empty()) {
            for (const auto& failed_oper : attempt.failed) {
                std::string reason = "Unchecked";
                switch (failed_oper.status) {
                case battle::OperStatus::Missing:
                    reason = "Missing";
                    break;
                case battle::OperStatus::Unavailable:
                    reason = "Unavailable";
                    break;
                default:
                    break;
                }
                LogError << __FUNCTION__ << "| Failed to select tool men" << failed_oper.name << "reason:" << reason;
                report_sss_tool_men_missing(failed_oper.name, failed_oper.name, reason);
            }
            if (!confirmed_quota.is_full()) {
                report_sss_role_insufficient(role, confirmed_quota, state.cutoff);
            }
            return false;
        }

        pending = std::move(replacements);
    }

    return !need_exit() && confirmed_quota.is_full();
}

bool asst::BattleFormationTask::has_oper_selected(const std::vector<asst::battle::OperUsage>& opers) const
{
    return std::ranges::any_of(opers, [](const battle::OperUsage& op) {
        return op.status == battle::OperStatus::Selected;
    });
}

bool asst::BattleFormationTask::has_oper_unchecked(const std::vector<asst::battle::OperUsage>& opers) const
{
    return !has_oper_selected(opers) && std::ranges::any_of(opers, [](const battle::OperUsage& op) {
        return op.status == battle::OperStatus::Unchecked;
    });
}

std::vector<asst::BattleFormationTask::QuickFormationOper>
    asst::BattleFormationTask::analyzer_opers(const cv::Mat& image)
{
    const auto& ocr_replace = Task.get<OcrTaskInfo>("CharsNameOcrReplace");
    std::vector<asst::BattleFormationTask::QuickFormationOper> opers_result;
    for (int i = 0; i < 8; ++i) {
        std::string task_name = "BattleQuickFormation-OperNameFlag" + std::to_string(i);

        const auto& ocr_task = Task.get("BattleQuickFormationOCR");
        MultiMatcher multi(image);
        multi.set_task_info(task_name);
        if (!multi.analyze()) [[unlikely]] {
            continue;
        }
        const auto& multi_result = multi.get_result();
        for (const auto& flag : multi_result) {
            OperNameAnalyzer region(image);
            region.set_task_info(ocr_task);
            region.set_roi(flag.rect.move(ocr_task->rect_move));
            region.set_bin_threshold(ocr_task->special_params[0]);
            region.set_bin_expansion(ocr_task->special_params[1]);
            region.set_bin_trim_threshold(ocr_task->special_params[2], ocr_task->special_params[3]);
            region.set_bottom_line_height(ocr_task->special_params[4]);
            region.set_width_threshold(ocr_task->special_params[5]);
            region.set_replace(ocr_replace->replace_map, ocr_replace->replace_full);
            region.set_use_raw(true);
            if (!region.analyze()) [[unlikely]] {
                continue;
            }

            const auto& ocr_result = region.get_result();
            asst::BattleFormationTask::QuickFormationOper res;
            res.text = ocr_result.text;
            res.rect = ocr_result.rect;
            res.score = ocr_result.score;
            res.flag_rect = flag.rect;
            res.flag_score = flag.score;
            res.role = Roles[i];

            constexpr int kMinDistance = 5;
            auto find_it =
                std::ranges::find_if(opers_result, [&res](const asst::BattleFormationTask::QuickFormationOper& pre) {
                    return std::abs(pre.flag_rect.x - res.flag_rect.x) < kMinDistance &&
                           std::abs(pre.flag_rect.y - res.flag_rect.y) < kMinDistance;
                });
            if (find_it != opers_result.end() || res.text.empty()) {
                continue;
            }

            res.is_selected = is_oper_card_selected(image, res.flag_rect);

            opers_result.emplace_back(std::move(res));
        }
    }
    if (opers_result.empty()) {
        Log.error("BattleFormationTask: no oper found");
        return {};
    }
    sort_by_vertical_(opers_result);

    Log.info(opers_result);
    return opers_result;
}

bool asst::BattleFormationTask::enter_selection_page(const cv::Mat& img)
{
    bool ret = ProcessTask(*this, { "BattleQuickFormation" }).set_reusable_image(img).set_retry_times(3).run();
    if (!ret) {
        LogError << __FUNCTION__ << "| Cannot enter quick formation page";
        return false;
    }

    auto opers_result = analyzer_opers(ctrler()->get_image());
    int retry = 3;
    while (!need_exit() &&
           std::ranges::any_of(opers_result, [](const QuickFormationOper& op) { return op.is_selected; })) {
        if (ProcessTask(*this, { "BattleQuickFormationClear" }).set_retry_times(3).run()) {
            opers_result = analyzer_opers(ctrler()->get_image());
        }
        if (--retry <= 0) {
            LogError << __FUNCTION__ << "| Failed to clear quick formation page";
            return false;
        }
    }
    return !need_exit();
}

bool asst::BattleFormationTask::select_opers_in_cur_page(const std::vector<OperGroup*>& groups)
{
    const auto& image = ctrler()->get_image();
    const auto& opers_result = analyzer_opers(image);

    if (!opers_result.empty()) {
        if (m_last_oper_name == opers_result.back().text) {
            Log.info("last oper name is same as current, skip");
            return false;
        }
        m_last_oper_name = opers_result.back().text;
    }

    const int delay = Task.get("BattleQuickFormationOCR")->post_delay;
    battle::OperUsage* oper = nullptr;
    std::optional<int> elite_last = std::nullopt, level_last = std::nullopt;
    bool ret = true;
    for (const auto& res :
         opers_result | std::views::filter([](const QuickFormationOper& op) { return !op.is_selected; })) {
        auto is_selectable = [&](const battle::OperUsage& op) {
            return (op.role == battle::Role::Unknown || op.role == res.role) && op.name == res.text &&
                   op.status != battle::OperStatus::Unavailable;
        };
        auto oper_cache_it = m_opers.find({ res.role, res.text });
        if (oper_cache_it == m_opers.end()) {
            auto [_elite, _level] = m_quick_formation_ui.analyze_oper_level(image, res.flag_rect);
            if (_elite == -1 || _level == -1) {
                LogWarn << __FUNCTION__ << "| Cannot recognize oper" << res.text << "level info, reset to 0,0";
                _elite = 0;
                _level = 0;
            }
            auto tag_insert = m_opers.emplace(
                battle::OperNameTag { res.role, res.text },
                OperInfo { res.role, res.text, _elite, _level });
            if (tag_insert.second) {
                oper_cache_it = tag_insert.first;
            }
            else {
                LogError << __FUNCTION__ << "| Failed to add oper" << res.text << "to m_opers";
                continue;
            }
        }
        if (oper_cache_it->second.level != 0) { // 识别错误不写入
            elite_last = oper_cache_it->second.elite;
            level_last = oper_cache_it->second.level;
        }
        const auto& iter = std::ranges::find_if(groups, [&](OperGroup* group) {
            if (!has_oper_unchecked(group->opers)) { // 干员组没有干员已选中且存在可用干员
                return false;
            }
            auto it = std::ranges::find_if(group->opers, is_selectable);
            if (it != group->opers.cend()) {
                oper = &(*it);
                return true; // 找到干员
            }
            return false;
        });

        if (iter == groups.end()) {
            continue;
        }
        else if (!oper) {
            LogError << __FUNCTION__ << "| Oper was founded, but pointer is null";
            continue;
        }

        if (!check_oper_level(oper_cache_it->second, *oper, m_ignore_requirements)) {
            // 继续检查同组其他干员
            oper->status = battle::OperStatus::Unavailable;
            continue;
        }
        ctrler()->click(res.flag_rect);
        sleep(delay);
        ret = ProcessTask(*this, { "BattleQuickFormationSkillPage" }).run(); // 矢量突破S2不会自动重置回技能页
        if (!check_and_select_skill(oper_cache_it->second, *oper, m_ignore_requirements, delay)) {
            ctrler()->click(res.flag_rect);                                  // 选择技能失败时反选干员
            sleep(delay);
            // 继续检查同组其他干员
            oper->status = battle::OperStatus::Unavailable;
            continue;
        }

        if (oper->requirements.module >= 0 && oper->requirements.module <= 5) {
            ret = ProcessTask(*this, { "BattleQuickFormationModulePage" }).run();
            ret =
                ret &&
                ProcessTask(*this, { "BattleQuickFormationModule-" + std::to_string(oper->requirements.module) }).run();
            if (!ret) {
                LogWarn << __FUNCTION__ << "| Module " << oper->requirements.module
                        << "not found, please check the module number";

                json::value info = basic_info_with_what("BattleFormationOperUnavailable");
                info["details"]["oper_name"] = res.text;
                info["details"]["requirement_type"] = "module";
                callback(AsstMsg::SubTaskExtraInfo, info);
                if (m_ignore_requirements) {
                    // 模组不满足时选择默认模组
                    LogInfo << __FUNCTION__ << "| Module " << oper->requirements.module
                            << " not satisfied, skip module selection";
                }
                else {
                    ctrler()->click(res.flag_rect); // 选择模组失败时反选干员
                    sleep(delay);
                    // 继续检查同组其他干员
                    oper->status = battle::OperStatus::Unavailable;
                    continue;
                }
            }
            sleep(delay);
        }
        oper->status = battle::OperStatus::Selected;
        m_opers_in_formation->emplace(battle::OperNameTag { oper->role, oper->name }, (*iter)->name);
        json::value info = basic_info_with_what("BattleFormationSelected");
        auto& details = info["details"];
        details["selected"] = oper->name;
        details["group_name"] = (*iter)->name;
        callback(AsstMsg::SubTaskExtraInfo, info);
        oper = nullptr; // reset oper pointer
    }
    if (elite_last.has_value() && level_last.has_value()) {
        bool has_group_unmatched = false;
        bool is_any_group_could_match = std::ranges::any_of(groups, [&](OperGroup* group) {
            if (has_oper_selected(group->opers)) { // 干员组已选中干员
                return false;
            }
            has_group_unmatched = true;
            if (elite_last > group->elite_min) {
                return true;
            }
            else if (elite_last == group->elite_min && (level_last >= group->level_min || m_ignore_requirements)) {
                return true;
            }

            return false;
        });
        if (has_group_unmatched && !is_any_group_could_match) {
            LogInfo << __FUNCTION__ << "| Last oper elite:" << *elite_last << ", level:" << *level_last
                    << "lower than any group requirement, stop match";
            return false;
        }
    }

    return true;
}

bool asst::BattleFormationTask::check_oper_level(const OperInfo& oper_info, const battle::OperUsage& oper, bool ignore)
{
    if (oper.requirements.elite <= 0 && oper.requirements.level <= 0) {
        return true; // 无等级要求
    }

    if (oper_info.elite < oper.requirements.elite) {
        LogWarn << __FUNCTION__ << "| Elite" << oper_info.elite << ", require:" << oper.requirements.elite;
        json::value info = basic_info_with_what("BattleFormationOperUnavailable");
        info["details"]["oper_name"] = oper.name;
        info["details"]["requirement_type"] = "elite";
        callback(AsstMsg::SubTaskExtraInfo, info);
        return false;
    }

    if (oper_info.elite == oper.requirements.elite && oper_info.level < oper.requirements.level) {
        LogWarn << __FUNCTION__ << "| Elite" << oper_info.elite << "level" << oper_info.level
                << ", require:" << oper.requirements.elite << oper.requirements.level;
        json::value info = basic_info_with_what("BattleFormationOperUnavailable");
        info["details"]["oper_name"] = oper.name;
        info["details"]["requirement_type"] = "level";
        callback(AsstMsg::SubTaskExtraInfo, info);
        if (!ignore) {
            return false;
        }
    }
    return true;
}

bool asst::BattleFormationTask::check_and_select_skill(
    OperInfo& oper_info,
    const battle::OperUsage& oper,
    bool ignore,
    int delay)
{
    if (oper.skill < 1 || oper.skill > 3) {
        return true;
    }

    /* 外服技能描述过长, 无法盲点
    static const std::array<Rect, 3> SkillRectArray = {
        Task.get("BattleQuickFormationSkill1")->specific_rect,
        Task.get("BattleQuickFormationSkill2")->specific_rect,
        Task.get("BattleQuickFormationSkill3")->specific_rect,
    };

    if (level_required <= 0 || level_required > 10) { // skill level 不需要检查
        if (skill == 3) {
            ProcessTask(*this, { "BattleQuickFormationSkill-SwipeToTheDown" }).run();
        }
        ctrler()->click(SkillRectArray.at(skill - 1ULL));
        sleep(delay);
        return true;
    }*/

    auto result = m_quick_formation_ui.find_oper_skill(oper.skill, oper.requirements.skill_level == 0);
    if (!result) {
        LogError << __FUNCTION__ << "| Skill" << oper.skill << "not found in quick detection";
        return false;
    }
    oper_info.skill_level = result->level;
    if (result->level < oper.requirements.skill_level) {
        LogWarn << __FUNCTION__ << "| Skill" << oper.skill << "level" << result->level
                << ", require:" << oper.requirements.skill_level;
        json::value info = basic_info_with_what("BattleFormationOperUnavailable");
        info["details"]["oper_name"] = oper.name;
        info["details"]["requirement_type"] = "skill_level";
        callback(AsstMsg::SubTaskExtraInfo, info);
        if (!ignore) {
            return false;
        }
    }

    ctrler()->click(result->rect);
    sleep(delay);
    return true;
}

void asst::BattleFormationTask::swipe_page()
{
    ProcessTask(*this, { "BattleFormationOperListSlowlySwipeToTheRight" }).run();
}

void asst::BattleFormationTask::swipe_to_the_left(int times)
{
    for (int i = 0; i < times; ++i) {
        ProcessTask(*this, { "BattleFormationOperListSwipeToTheLeft" }).run();
    }
    sleep(Config.get_options().task_delay); // 可能有界面回弹，睡一会儿
}

bool asst::BattleFormationTask::confirm_selection()
{
    return ProcessTask(*this, { "BattleQuickFormationConfirm" })
        .set_retry_times(m_retry_times > 3 ? m_retry_times : 3)
        .run();
}

bool asst::BattleFormationTask::click_role_table(battle::Role role)
{
    static const std::unordered_map<battle::Role, std::string> RoleNameType = {
        { battle::Role::Caster, "Caster" }, { battle::Role::Medic, "Medic" },     { battle::Role::Pioneer, "Pioneer" },
        { battle::Role::Sniper, "Sniper" }, { battle::Role::Special, "Special" }, { battle::Role::Support, "Support" },
        { battle::Role::Tank, "Tank" },     { battle::Role::Warrior, "Warrior" },
    };
    m_last_oper_name.clear();

    auto role_iter = RoleNameType.find(role);

    std::vector<std::string> tasks;
    if (role_iter == RoleNameType.cend()) {
        tasks = { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" };
    }
    else {
        tasks = { "BattleQuickFormationRole-" + role_iter->second,
                  "BattleQuickFormationRole-All",
                  "BattleQuickFormationRole-All-OCR" };
    }
    return ProcessTask(*this, tasks).set_retry_times(0).run();
}

bool asst::BattleFormationTask::parse_formation()
{
    std::set<std::string> group_names;
    json::value info = basic_info_with_what("BattleFormation");
    auto& details = info["details"];
    auto& formation = details["formation"];

    auto* groups = &Copilot.get_data().groups;
    if (m_data_resource == DataResource::SSSCopilot) {
        groups = &SSSCopilot.get_data().groups;
    }
    if (m_assigned_groups) {
        groups = &m_assigned_groups.value();
    }

    std::swap(m_formation, m_formation_last);
    m_formation.clear();
    m_opers_in_formation->clear();
    m_last_oper_name = std::string();
    for (const auto& [name, elite_min, level_min, opers_vec] : *groups) {
        if (opers_vec.empty()) {
            continue;
        }
        formation.emplace(name);
        if (!group_names.emplace(name).second) {
            callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("BattleFormationParseFailed"));
            return false;
        }

        // 判断干员/干员组的职业，放进对应的分组
        bool same_role = true;
        battle::Role role = BattleData.get_first_role(opers_vec.front().name);
        for (const auto& oper : opers_vec) {
            same_role &= BattleData.get_first_role(oper.name) == role;

            // （仅一次）如果发现这名助战干员，则将其技能设定为对应的所需技能
            if (oper.name == m_specific_support_unit.name && m_specific_support_unit.skill == 0) {
                m_specific_support_unit.skill = oper.skill;
            }
        }

        // for unknown, will use { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" }
        m_formation[same_role ? role : battle::Role::Unknown].emplace_back(name, elite_min, level_min, opers_vec);
    }
    callback(AsstMsg::SubTaskExtraInfo, info);
    return true;
}

bool asst::BattleFormationTask::compare_formation()
{
    for (auto& [role, groups_] : m_formation) {
        const auto& role_it = m_formation_last.find(role);
        if (role_it == m_formation_last.cend()) {
            continue;
        }

        auto& last_groups = role_it->second;
        for (auto& group : groups_) {
            auto last_group_it = std::ranges::find_if(last_groups, [&](const OperGroup& g) {
                return g.name == group.name && g.opers == group.opers;
            });
            if (last_group_it == last_groups.end()) { // fallback to only opers equal
                last_group_it =
                    std::ranges::find_if(last_groups, [&](const OperGroup& g) { return g.opers == group.opers; });
            }
            if (last_group_it == last_groups.end()) {
                continue; // not find the same group in last formation
            }

            const auto& oper_last_it = std::ranges::find_if(last_group_it->opers, [&](const battle::OperUsage& op) {
                return op.status == battle::OperStatus::Selected;
            });
            if (oper_last_it == last_group_it->opers.cend()) [[unlikely]] {
                LogError << __FUNCTION__ << "| Group" << last_group_it->name
                         << "was selected last time, but no oper was selected";
                continue; // 旧编队中该干员组有干员被选中，但找不到被选中的干员
            }
            m_opers_in_formation->emplace(battle::OperNameTag { oper_last_it->role, oper_last_it->name }, group.name);
            last_groups.erase(last_group_it); // 移除已匹配的干员组
        }
    }

    auto formation_size =
        static_cast<size_t>(std::ranges::distance(m_formation | std::views::values | std::views::join));

    return formation_size == m_opers_in_formation->size() &&
           std::ranges::distance(m_formation_last | std::views::values | std::views::join) == 0;
}

bool asst::BattleFormationTask::select_formation(int select_index, const cv::Mat& img)
{
    // 编队不会触发改名的区域有两组
    // 一组是上面的黑长条 260*9
    // 第二组是名字最左边和最右边的一块区域
    // 右边比左边窄，暂定为左边 10*58

    static const std::array<std::string, 4> select_formation_task { "BattleSelectFormation1",
                                                                    "BattleSelectFormation2",
                                                                    "BattleSelectFormation3",
                                                                    "BattleSelectFormation4" };

    return ProcessTask { *this, { select_formation_task[select_index - 1] } }.set_reusable_image(img).run();
}

bool asst::BattleFormationTask::is_formation_valid(cv::Mat& img) const
{
    const static auto start_task = Task.get("BattleStartAll");
    static const std::string valid_task = "BattleStartPre@BattleQuickFormation";
    static const std::string invalid_task = "BattleFormationInvalid";
    TaskList tasks { invalid_task, valid_task };
    std::ranges::copy(start_task->next, std::back_inserter(tasks));
    // 「编成页是否已经出现」的判据：右上角 <快捷编队> 按钮。只有它命中时，画面才真的在编成页上。
    static const TaskList ready_tasks { valid_task };

    // 转场（关卡详情 -> 编成页）期间画面既不是编成页也不是开始按钮，BattleFormationInvalid 在这个阶段
    // 会出现假阳性（实测 0.99）：它只是一个 DoNothing 的宽松模板，一旦先命中就会把「还没进编成页」
    // 误判成「编队不可用」，于是自动编队被静默跳过、随后用错误阵容直接开战。
    // 因此 invalid 必须叠加「编成页已就绪」才作数，否则继续重试等待画面稳定。
    PipelineAnalyzer::ResultOpt result;
    {
        PipelineAnalyzer analyzer(img);
        analyzer.set_tasks(tasks);
        result = analyzer.analyze();
    }
    int retry = 20;
    while (retry >= 0 && !need_exit()) {
        if (result) {
            const std::string& hit = result->task_ptr->name;
            if (hit != invalid_task) {
                return true; // 开始按钮 / 编成页按钮命中 => 编队有效
            }
            PipelineAnalyzer ready_analyzer(img);
            ready_analyzer.set_tasks(ready_tasks);
            if (ready_analyzer.analyze()) {
                return false; // 编成页已就绪且确实「编队不可用」（如 TR 关卡）
            }
            LogInfo << __FUNCTION__ << "| BattleFormationInvalid hit while squad page not ready, keep waiting";
        }
        --retry;
        sleep(500);

        img = ctrler()->get_image();
        PipelineAnalyzer analyzer(img);
        analyzer.set_tasks(tasks);
        result = analyzer.analyze();
    }
    return false;
}

asst::BattleFormationTask::SssFormationScreen asst::BattleFormationTask::wait_sss_formation_screen(cv::Mat& img) const
{
    LogTraceFunction;

    static const TaskList confirm_tasks { "SSSTeamConfirm" };
    static const TaskList deployment_tasks { "SSSStartFighting" };
    constexpr int MaxRetries = 20;
    for (int retry = 0; retry <= MaxRetries && !need_exit(); ++retry) {
        {
            PipelineAnalyzer analyzer(img);
            analyzer.set_tasks(confirm_tasks);
            if (analyzer.analyze()) {
                return SssFormationScreen::Ready;
            }
        }
        {
            PipelineAnalyzer analyzer(img);
            analyzer.set_tasks(deployment_tasks);
            if (analyzer.analyze()) {
                LogInfo << __FUNCTION__ << "| Deployment screen detected, skip auto formation";
                return SssFormationScreen::InDeployment;
            }
        }
        if (retry < MaxRetries) {
            sleep(500);
            img = ctrler()->get_image();
        }
    }
    if (!need_exit()) {
        LogError << __FUNCTION__ << "| Timed out waiting for SSS team confirm screen";
    }
    return SssFormationScreen::Timeout;
}

std::optional<asst::battle::OperNameTag> asst::BattleFormationTask::add_support_unit(
    const std::vector<RequiredOper>& required_opers,
    const size_t max_refresh_times,
    const Friendship friendship)
{
    LogTraceFunction;

    // 通过点击编队界面右上角 <助战单位> 文字左边的 Icon 进入助战干员选择界面
    if (!ProcessTask(*this, { "Formation-AddSupportUnit-EnterSupportList" }).set_retry_times(20).run()) {
        return std::nullopt;
    }

    SupportList support_list(m_callback, m_inst, m_task_chain);

    if (required_opers.empty()) { // 随机模式
        for (size_t refresh_times = 0; refresh_times <= max_refresh_times && !need_exit(); ++refresh_times) {
            if (auto opt = add_support_unit_from_support_list(support_list, required_opers, friendship)) {
                return battle::OperNameTag { BattleData.get_first_role(*opt), *opt };
            }
            if (refresh_times < max_refresh_times) {
                support_list.refresh_list();
            }
        }
    }
    else { // 非随机模式
        Role last_selected_role = Role::Unknown;
        for (size_t i = 0; i < 3; ++i) {
            if (i >= required_opers.size()) {
                break;
            }
            const Role role = required_opers[i].role;
            if (role != last_selected_role) {
                support_list.select_role(role);
            }
            else {
                support_list.refresh_list();
            }
            last_selected_role = role;

            auto filtered_view =
                required_opers | std::views::take(i + 1) |
                std::views::filter([role](const RequiredOper& required_oper) { return required_oper.role == role; });
            const std::vector<RequiredOper> filtered_required_opers(filtered_view.begin(), filtered_view.end());

            for (size_t refresh_times = 0; refresh_times <= max_refresh_times && !need_exit(); ++refresh_times) {
                if (auto opt = add_support_unit_from_support_list(support_list, filtered_required_opers, friendship)) {
                    return battle::OperNameTag { role, *opt };
                }
                if (refresh_times < max_refresh_times) {
                    support_list.refresh_list();
                }
            }
        }
    }

    // 未找到符合要求的助战干员，手动退出助战列表
    Log.info(__FUNCTION__, "| Fail to find any qualified support operator");
    ProcessTask(*this, { "Formation-AddSupportUnit-LeaveSupportList" }).run();
    return std::nullopt;
}

std::optional<std::string> asst::BattleFormationTask::add_support_unit_from_support_list(
    SupportList& support_list,
    const std::vector<RequiredOper>& required_opers,
    const Friendship friendship)
{
    LogTraceFunction;

    using SupportUnit = battle::SupportUnit;

    support_list.update();
    const std::vector<SupportUnit> support_units = support_list.get_list();

    if (required_opers.empty()) {
        auto it = std::ranges::find_if(support_units, [friendship](const SupportUnit& support_unit) {
            return static_cast<int>(support_unit.friendship) >= static_cast<int>(friendship);
        });
        if (it == support_units.end()) {
            return std::nullopt;
        }

        const size_t support_unit_index = std::distance(support_units.begin(), it);
        if (!support_list.select_support_unit(support_unit_index)) {
            return std::nullopt;
        }

        if (!support_list.confirm_to_use_support_unit()) {
            support_list.leave_support_unit_detail_panel();
            return std::nullopt;
        }

        return it->name;
    }

    for (const RequiredOper& required_oper : required_opers) {
        auto it = std::ranges::find_if(support_units, [friendship, &required_oper](const SupportUnit& support_unit) {
            return support_unit.role == required_oper.role && support_unit.name == required_oper.name &&
                   (support_unit.elite > required_oper.elite ||
                    (support_unit.elite == required_oper.elite && support_unit.level >= required_oper.level)) &&
                   support_unit.potential >= required_oper.potential &&
                   (required_oper.module == OperModule::Unspecified || required_oper.module == OperModule::Original ||
                    support_unit.module_enabled) &&
                   static_cast<int>(support_unit.friendship) >= static_cast<int>(friendship);
        });
        if (it != support_units.end()) {
            const size_t support_unit_index = std::distance(support_units.begin(), it);
            const SupportUnit& support_unit = *it;
            if (!support_list.select_support_unit(support_unit_index)) {
                continue;
            }
            if (required_oper.skill != 0 &&
                !support_list.select_skill(required_oper.skill, required_oper.skill_level)) {
                support_list.leave_support_unit_detail_panel();
                continue;
            }
            if (required_oper.module != OperModule::Unspecified && support_unit.module_enabled &&
                !support_list.select_module(required_oper.module, required_oper.module_level)) {
                support_list.leave_support_unit_detail_panel();
                continue;
            }
            if (!support_list.confirm_to_use_support_unit()) {
                support_list.leave_support_unit_detail_panel();
                continue;
            }

            return it->name;
        }
    }

    return std::nullopt;
}
