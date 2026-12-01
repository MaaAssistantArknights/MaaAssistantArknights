#pragma once

#include "Config/AbstractConfig.h"

#include <vector>

#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"
#include "Task/Roguelike/RoguelikeConfig.h"

namespace asst
{
class RoguelikeStageEncounterConfig final :
    public MAA_NS::SingletonHolder<RoguelikeStageEncounterConfig>,
    public AbstractConfig
{
public:
    virtual ~RoguelikeStageEncounterConfig() override = default;

    const auto& get_events(const std::string& theme, const RoguelikeMode& mode) const noexcept
    {
        std::pair<std::string, int> key = std::make_pair(theme, static_cast<int>(mode));
        if (!m_events.contains(key)) {
            key.second = -1;
        }
        return m_events.at(key);
    }

    const auto& get_event_names(const std::string& theme) const noexcept { return m_event_names.at(theme); }

    enum class ComparisonType
    {
        GreaterThan,
        GreaterOrEqual,
        LessThan,
        LessOrEqual,
        Equal,
        NotEqual,
        Unsupported,
    };

    enum class RequirementType
    {
        Vision,
        OriginiumIngot,
        Idea,
        LivePoint,
        Relic,
        Unsupported,
    };

    struct Requirement
    {
        RequirementType type = RequirementType::Unsupported;
        ComparisonType comparison = ComparisonType::Unsupported;
        std::string value;
    };

    struct ChoiceRequire
    {
        std::string name;
        int choose = -1;
        size_t option_num = 0;
        std::vector<Requirement> requirements;
        std::vector<std::string> granted_relics;
    };

    struct RoguelikeEvent
    {
        std::string name;
        std::vector<std::string> option_text;
        size_t option_num = 0;
        size_t default_choose = 0;
        std::vector<ChoiceRequire> choice_require;
        std::string next_event;
        bool continue_single_option = false;
        std::unordered_map<std::string, std::string> option_tasks;

        std::vector<std::pair<size_t, size_t>>
            fallback_choices; // 备用选项，格式为 (选项数量，选择的选项)，有些事件的选项数量可变
    };

private:
    virtual bool parse(const json::value& json) override;

    static ComparisonType parse_comparison_type(const std::string& type_str);

    std::unordered_map<
        std::pair<std::string, int>,
        std::unordered_map<std::string, RoguelikeEvent>,
        std::pair_hash<std::string, int>>
        m_events;
    std::unordered_map<std::string, std::vector<std::string>> m_event_names;
};

inline static auto& RoguelikeStageEncounter = RoguelikeStageEncounterConfig::get_instance();
}
