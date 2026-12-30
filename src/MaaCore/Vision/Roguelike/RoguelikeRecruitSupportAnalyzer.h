#pragma once
#include "Vision/VisionHelper.h"

#include <optional>
#include <string>

#include "Common/AsstBattleDef.h"

namespace asst
{
class RoguelikeRecruitSupportAnalyzer final : public VisionHelper
{
public:
    using VisionHelper::VisionHelper;
    virtual ~RoguelikeRecruitSupportAnalyzer() noexcept override = default;

    bool analyze();

    void set_mode(battle::roguelike::SupportAnalyzeMode mode) noexcept { m_mode = mode; }

    void set_required(std::vector<std::string> required) noexcept { m_required = required; }

    const auto& get_result_choose_support() { return m_choose_support_result; }

    const auto& get_result_char() { return m_char_result; }

    const auto& get_result_refresh() { return m_refresh_result; }

    [[nodiscard]] battle::roguelike::SupportPageState detect_page() const;

private:
    std::optional<std::string> match_required_name(const std::string& name) const;
    bool match_choose_support_btn(Rect* out_rect = nullptr) const;
    std::optional<battle::roguelike::RefreshSupportInfo> analyze_refresh_btn() const;
    bool match_own_recruit_list() const;

    battle::roguelike::SupportAnalyzeMode m_mode = battle::roguelike::SupportAnalyzeMode::ChooseSupportBtn;
    Rect m_choose_support_result;
    battle::roguelike::RefreshSupportInfo m_refresh_result;
    std::vector<battle::roguelike::RecruitSupportCharInfo> m_char_result;
    std::vector<std::string> m_required;
};
}
