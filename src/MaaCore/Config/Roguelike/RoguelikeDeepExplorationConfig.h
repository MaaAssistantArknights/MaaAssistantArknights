#pragma once

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Common/AsstBattleDef.h"
#include "Config/AbstractConfig.h"
#include "MaaUtils/SingletonHolder.hpp"

namespace asst
{
struct DeepExplorationRecruit
{
    std::vector<battle::Role> roles;
    int min_rarity = 0;
    int count = 0;
};

struct DeepExplorationTask
{
    // 未限制分队时留空；有限制时第一项为用户所选分队不可用时的备选
    std::vector<std::string> squads;
    // 未指定时沿用用户配置，空字符串表示跳过初始招募
    std::optional<std::string> roles;
    // 仅覆盖普通层的选点策略，留空时沿用本层的默认策略
    std::string strategy;
    std::optional<DeepExplorationRecruit> recruit;
    bool spend_gold = false;
    bool use_dice = false;
    bool use_foldartal = false;
};

class RoguelikeDeepExplorationConfig final :
    public MAA_NS::SingletonHolder<RoguelikeDeepExplorationConfig>,
    public AbstractConfig
{
public:
    using Tasks = std::unordered_map<std::string, DeepExplorationTask>;

    const Tasks& get_tasks(const std::string& theme) const;

protected:
    virtual bool parse(const json::value& json) override;

private:
    static std::optional<DeepExplorationRecruit> parse_recruit(const json::value& value);

    std::unordered_map<std::string, Tasks> m_tasks;
};

inline static auto& RoguelikeDeepExploration = RoguelikeDeepExplorationConfig::get_instance();
} // namespace asst
