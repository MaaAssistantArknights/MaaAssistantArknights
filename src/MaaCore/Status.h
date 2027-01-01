#pragma once

// #include <any>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

#include "Common/AsstTypes.h"

namespace asst
{
class Status
{
public:
    using RecruitBox = std::unordered_map<std::string, int>;
    std::optional<RecruitBox> latest_recruit_box() const
    {
        std::scoped_lock lock(m_recruit_box_mutex);
        return m_latest_recruit_box;
    }
    void set_latest_recruit_box(std::optional<RecruitBox> box)
    {
        std::scoped_lock lock(m_recruit_box_mutex);
        m_latest_recruit_box = std::move(box);
    }

    Status() = default;
    Status(const Status& rhs) = delete;
    Status(Status&& rhs) noexcept = delete;
    ~Status() = default;

    std::optional<int64_t> get_number(const std::string& key) const noexcept;
    void set_number(std::string key, int64_t value);
    void clear_number() noexcept;

    std::optional<Rect> get_rect(const std::string& key) const noexcept;
    void set_rect(std::string key, Rect rect);
    void clear_rect() noexcept;

    std::optional<std::string> get_str(const std::string& key) const noexcept;
    void set_str(std::string key, std::string value);
    void clear_str() noexcept;

    std::optional<std::string> get_properties(const std::string& key) const noexcept;
    void set_properties(std::string key, std::string value);
    void clear_properties() noexcept;

    Status& operator=(const Status& rhs) = delete;
    Status& operator=(Status&& rhs) noexcept = delete;

public:
    static inline const std::string InfrastAvailableOpersForGroup = "InfrastAvailableOpersForGroup";

    static inline const std::string ProcessTaskLastTimePrefix = "#LastTime#";

private:
    mutable std::mutex m_recruit_box_mutex;
    std::optional<RecruitBox> m_latest_recruit_box;
    std::unordered_map<std::string, int64_t> m_number;
    std::unordered_map<std::string, Rect> m_rect;
    std::unordered_map<std::string, std::string> m_string;     // 跨任务时会被清理的量
    std::unordered_map<std::string, std::string> m_properties; // 跨任务时不会清理的量
};
}
