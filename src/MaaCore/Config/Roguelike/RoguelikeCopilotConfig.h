#pragma once
#include "Config/AbstractConfig.h"

#include <optional>

#include "Common/AsstBattleDef.h"

namespace asst
{
class RoguelikeCopilotConfig final : public MAA_NS::SingletonHolder<RoguelikeCopilotConfig>, public AbstractConfig
{
public:
    virtual ~RoguelikeCopilotConfig() override = default;

    virtual bool load(const std::filesystem::path& path) override;

    std::size_t last_loaded_count() const noexcept { return m_last_loaded_count; }

    std::optional<battle::roguelike::CombatData> get_stage_data(const std::string& stage_name) const;

protected:
    virtual bool parse(const json::value& json) override;
    std::unordered_map<std::string, battle::roguelike::CombatData> m_stage_data;
    std::size_t m_last_loaded_count = 0;
};

inline static auto& RoguelikeCopilot = RoguelikeCopilotConfig::get_instance();
}
