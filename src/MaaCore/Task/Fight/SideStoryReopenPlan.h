#pragma once

#include <algorithm>
#include <charconv>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace asst
{
// 每个关卡和难度独立计数。手填作业优先，代理本身不占作业次数。
struct ReopenCopilotAttempts
{
    static constexpr size_t Limit = 3;
    std::vector<std::string> tried;

    bool next(const std::string& preferred, const auto& search)
    {
        if (tried.size() >= Limit) {
            return false;
        }
        auto filename = tried.empty() && !preferred.empty() ? preferred : search(tried);
        if (filename.empty() || std::ranges::find(tried, filename) != tried.end()) {
            return false;
        }
        tried.emplace_back(std::move(filename));
        return true;
    }
};

struct ReopenStage
{
    std::string prefix;
    int number;
    bool raid;

    std::string code() const { return prefix + "-" + std::to_string(number); }

    std::string key() const { return raid ? code() + "-Raid" : code(); }
};

// 只读取关卡索引，不加载地形。常规和突袭共用代号，按 stageId 区分。
inline std::vector<ReopenStage> make_reopen_plan(const std::string& prefix, const auto& levels)
{
    std::set<int> normal;
    std::set<int> ex;
    bool has_raid = false;
    const auto start = prefix + "-";
    for (const auto& [level, _] : levels) {
        std::string_view suffix = level.code;
        if (!suffix.starts_with(start)) {
            continue;
        }
        suffix.remove_prefix(start.size());
        const bool is_ex = suffix.starts_with("EX-");
        if (is_ex) {
            suffix.remove_prefix(3);
        }
        if (suffix.empty() || suffix.size() > 2 || suffix.front() == '0') {
            continue;
        }
        int number = 0;
        const auto end = suffix.data() + suffix.size();
        const auto result = std::from_chars(suffix.data(), end, number);
        if (result.ec != std::errc() || result.ptr != end || number < 1) {
            continue;
        }
        if (level.stageId.ends_with("#f#")) {
            has_raid |= is_ex && number == 8;
            continue;
        }
        (is_ex ? ex : normal).insert(number);
    }

    std::vector<ReopenStage> plan;
    for (int number : normal) {
        plan.push_back({ prefix, number, false });
    }
    for (int number : ex) {
        plan.push_back({ prefix + "-EX", number, false });
    }
    if (has_raid && ex.contains(8)) {
        plan.push_back({ prefix + "-EX", 8, true });
    }
    return plan;
}
} // namespace asst
