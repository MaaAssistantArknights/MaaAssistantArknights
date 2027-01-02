#include "InfrastAssistantChangeTask.h"

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"

bool asst::InfrastAssistantChangeTask::_run()
{
    constexpr int ProcessRetryTimes = 20;

    swipe_to_the_left_of_main_ui();
    if (!enter_facility(0, false)) {
        swipe_to_right_of_main_ui();
        if (!enter_facility()) {
            return false;
        }
    }

    if (!ProcessTask(*this, { "InfrastAssistantChangeTask" }).set_retry_times(ProcessRetryTimes).run()) {
        return false;
    }

    InfrastAssistantAnalyzer::EmptySlots initial_empty;
    if (m_prefer_high_rarity) {
        const auto empty = InfrastAssistantAnalyzer(ctrler()->get_image()).empty_slots();
        if (!empty) {
            LogWarn << __FUNCTION__ << "Invalid assistant overview";
            click_return_button();
            return false;
        }
        initial_empty = *empty;
    }
    Plan plan;
    bool pin_unchecked = true;
    for (int i = 1; i <= Slots; ++i) {
        const std::string entry_task = "InfrastAssistantChangeEntry" + std::to_string(i);
        const bool entry_result = ProcessTask(*this, { entry_task }).set_retry_times(ProcessRetryTimes).run();
        if (need_exit() || !entry_result) {
            if (m_prefer_high_rarity) {
                return false;
            }
            break;
        }

        if (pin_unchecked) {
            pin_unchecked = false;
            ProcessTask(
                *this,
                { "BattleQuickFormationFilter-PinActivated", "BattleQuickFormationFilter-PinUnactivated" })
                .set_retry_times(3)
                .run();
        }

        if (m_prefer_high_rarity) {
            std::string current;
            if (!build_plan(plan, current) || !allocate_slots(plan, current, initial_empty)) {
                return false;
            }
            for (const auto& target : plan) {
                if (target.keep) {
                    LogInfo << __FUNCTION__ << "Keeping assistant" << target.name;
                    continue;
                }
                const auto entry = "InfrastAssistantChangeEntry" + std::to_string(target.slot);
                if (!ProcessTask(*this, { entry }).run() || !apply_plan_slot(target, entry)) {
                    LogWarn << __FUNCTION__ << "Failed to select assistant for slot" << target.slot;
                    if (!need_exit() &&
                        ProcessTask(*this, { "InfrastAssistantOperatorList" }).set_retry_times(0).run()) {
                        click_return_button();
                    }
                    return false;
                }
            }
            break;
        }

        if (!ProcessTask(*this, { "InfrastAssistantChangeOperator7" }).set_retry_times(ProcessRetryTimes).run() ||
            !ProcessTask(*this, { entry_task }).set_retry_times(ProcessRetryTimes).run() ||
            !ProcessTask(*this, { "InfrastAssistantChangeOperator" + std::to_string(i + 1) })
                 .set_retry_times(ProcessRetryTimes)
                 .run()) {
            return false;
        }
    }

    if (!ProcessTask(*this, { "InfrastAssistantFlag" }).set_retry_times(ProcessRetryTimes).run()) {
        return false;
    }

    if (m_prefer_high_rarity) {
        for (const auto& target : plan) {
            initial_empty.reset(target.slot - 1);
        }
        const auto remaining = InfrastAssistantAnalyzer(ctrler()->get_image()).empty_slots();
        if (!remaining || (*remaining & ~initial_empty).any()) {
            LogWarn << __FUNCTION__ << "Unexpected empty assistant slot after assignment";
            click_return_button();
            return false;
        }
    }
    callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("InfrastConfirmButton"));
    click_return_button();
    return true;
}

bool asst::InfrastAssistantChangeTask::apply_plan_slot(const Candidate& target, const std::string& entry)
{
    if (assign_assistant(target)) {
        return true;
    }
    // 仅在仍处于选人页时重试。先取消预选，避免误确认或沿用上一页坐标。
    if (need_exit() || !ProcessTask(*this, { "InfrastAssistantOperatorList" }).set_retry_times(0).run()) {
        return false;
    }
    LogWarn << __FUNCTION__ << "Retrying assistant selection" << target.slot;
    return ProcessTask(*this, { "Return" }).run() && ProcessTask(*this, { "InfrastAssistantFlag" }).run() &&
           ProcessTask(*this, { entry }).run() && assign_assistant(target);
}

bool asst::InfrastAssistantChangeTask::walk_pages(const PageVisitor& visit)
{
    auto image = ctrler()->get_image();
    if (!InfrastAssistantAnalyzer(image).is_descending()) {
        if (!ProcessTask(*this, { "InfrastAssistantTrustSort" }).run()) {
            return false;
        }
        image = ctrler()->get_image();
    }

    cv::Mat previous;
    int unchanged = 0;
    constexpr int MaxPages = 80;
    for (int page = 0; page < MaxPages && !need_exit(); ++page) {
        InfrastAssistantAnalyzer analyzer(image);
        if (!analyzer.is_descending()) {
            return false;
        }
        const auto cards = analyzer.cards();
        if (cards.empty()) {
            return false;
        }
        // 同时比较两排等级和信赖栏，避免同信赖值的相邻页被判为重复。首次未移动时等待回弹，仍未移动再补滑一次。
        cv::Mat strip;
        cv::vconcat(image(cv::Rect(370, 264, 900, 68)), image(cv::Rect(370, 541, 900, 68)), strip);
        if (!previous.empty() && cv::norm(previous, strip, cv::NORM_L1) / strip.total() < 2) {
            if (++unchanged == 1) {
                sleep(500);
                image = ctrler()->get_image();
                continue;
            }
            if (unchanged >= 3) {
                // 没有满信赖干员时不会出现 200% 分界，补滑后仍停在同一页才判定到底。
                LogInfo << __FUNCTION__ << "Assistant list unchanged after retry, assuming end of list";
                return true;
            }
        }
        else {
            unchanged = 0;
            previous = std::move(strip);
            switch (visit(analyzer, cards, page == 0)) {
            case PageResult::Stop:
                return true;
            case PageResult::Error:
                return false;
            case PageResult::Next:
                break;
            }
        }
        if (need_exit()) {
            return false;
        }
        if (unchanged == 2) {
            // 公共滑动任务不传递控制器返回值。补滑复用其起止区域，放慢手势并检查发送结果。
            const auto swipe = Task.get("InfrastOperListSlowlySwipeToTheRight");
            if (!swipe || !ctrler()->swipe(swipe->specific_rect, swipe->rect_move, 450)) {
                LogWarn << __FUNCTION__ << "Assistant list retry swipe failed";
                return false;
            }
            sleep(swipe->post_delay);
        }
        else if (!swipe_of_operlist()) {
            return false;
        }
        sleep(350);
        image = ctrler()->get_image();
    }
    return false;
}

std::optional<std::string> asst::InfrastAssistantChangeTask::preview_card(const Card& card, int trust)
{
    if (need_exit() || !ctrler()->click(Point(card.x + 60, card.bottom - 120))) {
        return std::nullopt;
    }
    sleep(450);
    InfrastAssistantAnalyzer preview(ctrler()->get_image());
    const auto selected = preview.cards();
    const auto highlighted = std::ranges::find_if(selected, [&](const auto& item) {
        return item.selected && std::abs(item.bottom - card.bottom) < 5 && std::abs(item.x - card.x) < 55;
    });
    if (highlighted == selected.end() || preview.trust(*highlighted) != trust) {
        LogWarn << __FUNCTION__ << "Assistant selection mismatch";
        return std::nullopt;
    }
    const auto name = preview.selected_name();
    const int rarity = BattleData.get_rarity(battle::Role::Unknown, name);
    LogInfo << __FUNCTION__ << "Assistant preview" << name << rarity << card.rarity << trust;
    // 允许尚未收录的新干员，已有数据的星级必须与卡片一致。
    if (name.empty() || (rarity > 0 && rarity != card.rarity)) {
        return std::nullopt;
    }
    return name;
}

bool asst::InfrastAssistantChangeTask::build_plan(Plan& plan, std::string& current)
{
    LogTraceFunction;
    auto rank = [](const Candidate& candidate) {
        return std::pair { candidate.rarity, candidate.trust };
    };
    int last_trust = 200;
    const bool ok = walk_pages([&](const auto& analyzer, const auto& cards, bool first) {
        // 首位现任副手独立置顶，必须与其他候选一起排序。其余卡片按信赖降序，满信赖在末尾。
        std::vector<std::pair<Card, int>> page;
        bool full = false;
        bool checked_boundary = false;
        for (const auto& card : cards) {
            if (!card.rarity || (card.selected && !first)) {
                continue;
            }
            if (card.selected) {
                current = analyzer.selected_name();
                const int rarity = BattleData.get_rarity(battle::Role::Unknown, current);
                if (rarity > 0 && rarity != card.rarity) {
                    LogWarn << __FUNCTION__ << "Incumbent rarity mismatch" << current;
                    return PageResult::Error;
                }
            }
            // 每页至少读一张普通卡片检查满信赖分界，其余只读可能入选的卡片。
            if (checked_boundary && plan.size() == Slots &&
                std::pair { card.rarity, last_trust } <= rank(plan.back())) {
                continue;
            }
            const auto trust = analyzer.trust(card);
            if (!trust) {
                LogWarn << __FUNCTION__ << "Unreadable trust" << card.x << card.bottom;
                return PageResult::Error;
            }
            if (*trust == 200) {
                if (!card.selected) {
                    full = true;
                    break;
                }
                continue;
            }
            if (!card.selected) {
                checked_boundary = true;
                last_trust = *trust;
            }
            page.emplace_back(card, *trust);
        }
        // 仅点选有机会进入前五的候选。同名重叠卡片不重复计入。
        std::ranges::stable_sort(page, std::greater {}, [](const auto& entry) {
            return std::pair { entry.first.rarity, entry.second };
        });
        for (const auto& [card, trust] : page) {
            if (plan.size() == Slots && std::pair { card.rarity, trust } <= rank(plan.back())) {
                break;
            }
            const auto name = card.selected ? std::optional { current } : preview_card(card, trust);
            if (!name || name->empty()) {
                return PageResult::Error;
            }
            if (std::ranges::find(plan, *name, &Candidate::name) != plan.end()) {
                continue;
            }
            plan.push_back({ *name, card.rarity, trust });
            std::ranges::stable_sort(plan, std::greater {}, rank);
            if (plan.size() > Slots) {
                plan.pop_back();
            }
        }
        return full || (plan.size() == Slots && plan.back().rarity == 6 && plan.back().trust >= last_trust)
                   ? PageResult::Stop
                   : PageResult::Next;
    });
    if (need_exit()) {
        return false;
    }
    if (!ok && !ProcessTask(*this, { "InfrastAssistantOperatorList" }).set_retry_times(0).run()) {
        return false;
    }
    return ProcessTask(*this, { "Return" }).run() && ProcessTask(*this, { "InfrastAssistantFlag" }).run() && ok;
}

bool asst::InfrastAssistantChangeTask::allocate_slots(
    Plan& plan,
    const std::string& current,
    const InfrastAssistantAnalyzer::EmptySlots& empty)
{
    // 名单不足五人时保留已在岗的候选，避免跨楼层调动后留下空位。
    std::vector<int> available;
    for (int slot = 1; slot <= Slots && !plan.empty(); ++slot) {
        if (plan.size() == Slots || empty[slot - 1]) {
            available.push_back(slot);
            continue;
        }
        std::string name = current;
        if (slot != 1) {
            if (!ProcessTask(*this, { "InfrastAssistantChangeEntry" + std::to_string(slot) }).run()) {
                return false;
            }
            name = InfrastAssistantAnalyzer(ctrler()->get_image()).selected_name();
            if (!ProcessTask(*this, { "Return" }).run() || !ProcessTask(*this, { "InfrastAssistantFlag" }).run()) {
                return false;
            }
        }
        auto match = std::ranges::find(plan, name, &Candidate::name);
        if (name.empty() || (match != plan.end() && match->keep)) {
            LogWarn << __FUNCTION__ << "Invalid incumbent in slot" << slot;
            return false;
        }
        if (match == plan.end()) {
            available.push_back(slot);
            continue;
        }
        match->slot = slot;
        match->keep = true;
    }
    if (plan.size() < Slots) {
        std::stable_partition(available.begin(), available.end(), [&](int slot) { return empty[slot - 1]; });
    }
    auto next = available.begin();
    for (auto& candidate : plan) {
        if (!candidate.keep) {
            candidate.slot = *next++;
            candidate.keep = candidate.slot == 1 && candidate.name == current;
        }
    }
    std::ranges::sort(plan, {}, &Candidate::slot);
    json::array assistants;
    for (const auto& candidate : plan) {
        assistants.emplace_back(
            json::object { { "slot", candidate.slot },
                           { "name", candidate.name },
                           { "rarity", candidate.rarity },
                           { "trust", candidate.trust } });
        LogInfo << __FUNCTION__ << "Planned assistant" << candidate.name << candidate.rarity << candidate.trust;
    }
    auto info = basic_info_with_what("InfrastAssistantPlan");
    info["details"]["assistants"] = std::move(assistants);
    callback(AsstMsg::SubTaskExtraInfo, info);
    return true;
}

bool asst::InfrastAssistantChangeTask::assign_assistant(const Candidate& target)
{
    InfrastAssistantAnalyzer current(ctrler()->get_image());
    const auto cards = current.cards();
    if (std::ranges::any_of(cards, &Card::selected) && current.selected_name() == target.name) {
        LogInfo << __FUNCTION__ << "Keeping assistant" << target.name;
        return ProcessTask(*this, { "Return" }).run() && ProcessTask(*this, { "InfrastAssistantFlag" }).run();
    }
    // 每次任命都会重排列表。只定位名单中的目标，星级和信赖相同的干员按姓名区分。
    bool found = false;
    const bool ok = walk_pages([&](const auto& analyzer, const auto& candidates, bool) {
        for (const auto& card : candidates) {
            if (card.selected || card.rarity != target.rarity) {
                continue;
            }
            const auto trust = analyzer.trust(card);
            if (!trust || *trust == 200 || *trust < target.trust) {
                return PageResult::Error;
            }
            if (*trust != target.trust) {
                continue;
            }
            const auto name = preview_card(card, *trust);
            if (!name) {
                return PageResult::Error;
            }
            if (*name == target.name) {
                found = true;
                return PageResult::Stop;
            }
        }
        return PageResult::Next;
    });
    return ok && found && !need_exit() && ProcessTask(*this, { "InfrastAssistantChangeConfirmButtonClick" }).run();
}
