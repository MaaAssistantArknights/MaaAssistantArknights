#pragma once

#include "Config/AbstractConfig.h"
#include "MaaUtils/SingletonHolder.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace asst
{
class RoguelikeCollectionConfig final : public MAA_NS::SingletonHolder<RoguelikeCollectionConfig>,
                                        public AbstractConfig
{
public:
    virtual ~RoguelikeCollectionConfig() override = default;

    // 去除空白字符后的藏品名称，用于 OCR 文本匹配
    static std::string normalize(std::string_view text);

    // 若 text 匹配指定主题的藏品名称，返回配置中的规范名称
    std::optional<std::string> find_collection(std::string_view theme, std::string_view text) const;
    std::vector<std::string> find_collections(std::string_view theme, std::string_view text) const;

    bool is_collection(std::string_view theme, std::string_view text) const;

protected:
    virtual bool parse(const json::value& json) override;

private:
    // <theme, <normalized_name, canonical_name>>
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m_collections;
};

inline static auto& RoguelikeCollection = RoguelikeCollectionConfig::get_instance();
}
