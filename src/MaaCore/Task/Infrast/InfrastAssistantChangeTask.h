#pragma once

#include <functional>

#include "InfrastAbstractTask.h"
#include "Vision/Infrast/InfrastAssistantAnalyzer.h"

namespace asst
{
class InfrastAssistantChangeTask final : public InfrastAbstractTask
{
public:
    using InfrastAbstractTask::InfrastAbstractTask;
    virtual ~InfrastAssistantChangeTask() override = default;

    void set_prefer_high_rarity(bool enabled) { m_prefer_high_rarity = enabled; }

private:
    static constexpr int Slots = 5;

    struct Candidate
    {
        std::string name;
        int rarity;
        int trust;
        int slot = 0;
        bool keep = false;
    };

    using Plan = std::vector<Candidate>;
    using Card = InfrastAssistantAnalyzer::Card;

    bool apply_plan_slot(const Candidate& target, const std::string& entry);
    bool allocate_slots(Plan& plan, const std::string& current, const InfrastAssistantAnalyzer::EmptySlots& empty);
    bool build_plan(Plan& plan, std::string& current);
    bool assign_assistant(const Candidate& target);
    enum class PageResult
    {
        Next,
        Stop,
        Error
    };
    using PageVisitor = std::function<PageResult(const InfrastAssistantAnalyzer&, const std::vector<Card>&, bool)>;
    bool walk_pages(const PageVisitor& visit);
    std::optional<std::string> preview_card(const Card& card, int trust);

    bool m_prefer_high_rarity = false;

protected:
    virtual std::string facility_name() const override { return "Control"; }

    virtual bool _run() override;
};
}
