#pragma once
#include "Common/AsstBattleDef.h"
#include "Config/AbstractConfig.h"

namespace asst
{
class SSSCopilotConfig : public MAA_NS::SingletonHolder<SSSCopilotConfig>, public AbstractConfig
{
public:
    virtual ~SSSCopilotConfig() override = default;

    const battle::sss::CompleteData& get_data() const noexcept { return m_data; }

    bool contains(const std::string& name) const noexcept { return m_data.stages_data.contains(name); }

    const battle::sss::CombatData& get_data(const std::string& name) const noexcept
    {
        return m_data.stages_data.at(name);
    }

    // 黑名单支持干员名、职业名、子职业分支名（各语言本地化名称或英文 subProfessionId），命中任意一项即视为黑名单
    bool is_blacklisted(battle::Role role, const std::string& name) const;

    void clear();

protected:
    virtual bool parse(const json::value& json) override;

    battle::sss::CompleteData m_data;
};

inline static auto& SSSCopilot = SSSCopilotConfig::get_instance();
}
