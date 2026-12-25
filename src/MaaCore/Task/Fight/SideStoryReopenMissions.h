#pragma once

#include "SideStoryReopenPlan.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace asst
{
// 同一关的通关、三星和突袭任务可同时出现。三星未达成时仍需补打一遍普通难度。
struct ReopenMissions
{
    using Rows = std::map<std::pair<std::string, bool>, bool>;
    Rows rows;

    bool merge(const Rows& page)
    {
        for (const auto& [id, pending] : page) {
            auto [it, inserted] = rows.emplace(id, pending);
            if (!inserted && it->second != pending) {
                return false;
            }
        }
        return true;
    }

    std::optional<bool> needs_run(const std::string& key) const
    {
        auto clear = rows.find({ key, false });
        auto stars = rows.find({ key, true });
        if (clear == rows.end() && stars == rows.end()) {
            return std::nullopt;
        }
        return (clear != rows.end() && clear->second) || (stars != rows.end() && stars->second);
    }

    // 只接受同一行内明确的单次任务进度。领取按钮、累计通关次数和掉落物数量均不能触发作战。
    static std::optional<Rows> parse(const auto& words, const std::vector<ReopenStage>& plan)
    {
        Rows result;
        for (const auto& label : words) {
            if (label.score < 0.85) {
                continue;
            }
            auto text = label.text;
            std::erase(text, ' ');
            const bool stars = text.starts_with("以3星评价完成") || text.starts_with("以三星评价完成");
            if (!stars && !text.starts_with("通关")) {
                continue;
            }
            for (const auto& stage : plan) {
                const auto code = stage.code();
                if (stage.raid ? text != "通关" + code + "突袭模式"
                               : (stars ? text != "以3星评价完成" + code && text != "以三星评价完成" + code
                                        : text != "通关" + code)) {
                    continue;
                }
                const auto y = label.rect.y + label.rect.height / 2;
                for (const auto& status : words) {
                    if (status.rect.x < label.rect.x + label.rect.width ||
                        std::abs(status.rect.y + status.rect.height / 2 - y) > 30 || status.score < 0.85) {
                        continue;
                    }
                    auto value = status.text;
                    std::erase(value, ' ');
                    const bool pending = value == "0/1" || value == "0／1";
                    if (!pending && value != "1/1" && value != "1／1" && value != "completed" && value != "已领取" &&
                        value != "已完成" && value != "可领取") {
                        continue;
                    }
                    // OCR 可能把突袭后缀拆成单独的文本框，不能据此误开 EX-8 常规。
                    if (pending && !stage.raid && std::ranges::any_of(words, [&](const auto& part) {
                            return part.text.find("突袭") != std::string::npos &&
                                   std::abs(part.rect.y + part.rect.height / 2 - y) <= 30;
                        })) {
                        return std::nullopt;
                    }
                    auto [it, inserted] = result.emplace(std::make_pair(stage.key(), stars), pending);
                    if (!inserted && it->second != pending) {
                        return std::nullopt;
                    }
                }
            }
        }
        return result;
    }
};
} // namespace asst
