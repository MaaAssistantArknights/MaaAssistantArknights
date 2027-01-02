#include "RoguelikeCollectionConfig.h"

#include <cctype>
#include <utility>

#include "Utils/Logger.hpp"

std::string asst::RoguelikeCollectionConfig::normalize(std::string_view text)
{
    static constexpr std::string_view ignored_tokens[] = {
        "\xE3\x80\x80", // U+3000 全角空格
        "\xE2\x80\x9C", // “
        "\xE2\x80\x9D", // ”
        "\xE2\x80\x98", // ‘
        "\xE2\x80\x99", // ’
        "\xE3\x80\x8C", // 「
        "\xE3\x80\x8D", // 」
        "\xE3\x80\x8E", // 『
        "\xE3\x80\x8F", // 』
        "\xE3\x80\x8A", // 《
        "\xE3\x80\x8B", // 》
    };

    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (std::isspace(c) || c == '"' || c == '\'') {
            continue;
        }
        bool ignored = false;
        for (const auto& token : ignored_tokens) {
            if (text.substr(i, token.size()) == token) {
                i += token.size() - 1;
                ignored = true;
                break;
            }
        }
        if (ignored) {
            continue;
        }
        result.push_back(text[i]);
    }
    return result;
}

std::optional<std::string> asst::RoguelikeCollectionConfig::find_collection(
    std::string_view theme,
    std::string_view text) const
{
    const std::string normalized = normalize(text);
    if (normalized.empty()) {
        return std::nullopt;
    }
    const auto theme_it = m_collections.find(std::string(theme));
    if (theme_it == m_collections.end()) {
        return std::nullopt;
    }
    if (const auto found = theme_it->second.find(normalized); found != theme_it->second.end()) {
        return found->second;
    }

    if (normalized.size() <= 32) {
        const std::string* best_key = nullptr;
        for (const auto& [key, canonical] : theme_it->second) {
            if (key.size() < 4 || normalized.find(key) == std::string::npos) {
                continue;
            }
            if (best_key == nullptr || key.size() > best_key->size()) {
                best_key = &key;
            }
        }
        if (best_key != nullptr) {
            return theme_it->second.at(*best_key);
        }
    }
    return std::nullopt;
}

std::vector<std::string> asst::RoguelikeCollectionConfig::find_collections(
    std::string_view theme,
    std::string_view text) const
{
    std::vector<std::string> result;
    const std::string normalized = normalize(text);
    if (normalized.empty()) {
        return result;
    }
    const auto theme_it = m_collections.find(std::string(theme));
    if (theme_it == m_collections.end()) {
        return result;
    }

    std::size_t pos = 0;
    while (pos < normalized.size()) {
        const std::string* best_key = nullptr;
        for (const auto& [key, canonical] : theme_it->second) {
            if (key.size() < 4 || key.size() > normalized.size() - pos) {
                continue;
            }
            if (normalized.compare(pos, key.size(), key) == 0 &&
                (best_key == nullptr || key.size() > best_key->size())) {
                best_key = &key;
            }
        }
        if (best_key != nullptr) {
            result.emplace_back(theme_it->second.at(*best_key));
            pos += best_key->size();
        }
        else {
            ++pos;
        }
    }
    return result;
}

bool asst::RoguelikeCollectionConfig::is_collection(std::string_view theme, std::string_view text) const
{
    return find_collection(theme, text).has_value();
}

bool asst::RoguelikeCollectionConfig::parse(const json::value& json)
{
    const std::string theme = json.at("theme").as_string();
    if (theme.empty()) {
        LogError << __FUNCTION__ << "| theme is empty";
        return false;
    }

    const auto collections_opt = json.find<json::array>("collections");
    if (!collections_opt) {
        LogError << __FUNCTION__ << "| collections is missing, theme:" << theme;
        return false;
    }

    std::unordered_map<std::string, std::string> collections;
    for (const auto& item : collections_opt.value()) {
        if (!item.is_string()) {
            LogError << __FUNCTION__ << "| collection name must be string, theme:" << theme;
            return false;
        }
        const std::string name = item.as_string();
        const std::string normalized = normalize(name);
        if (normalized.empty()) {
            LogWarn << __FUNCTION__ << "| ignore empty collection name, theme:" << theme;
            continue;
        }
        collections.insert_or_assign(normalized, name);
    }

    m_collections.insert_or_assign(theme, std::move(collections));
    return true;
}
