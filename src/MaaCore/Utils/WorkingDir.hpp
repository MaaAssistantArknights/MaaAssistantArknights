#pragma once

#include "MaaUtils/SingletonHolder.hpp"
#include "Platform.hpp"

namespace asst
{
enum class WorkingDirType
{
    Res,
    User,
};

template <WorkingDirType type>
class WorkingDir : public MAA_NS::SingletonHolder<WorkingDir<type>>
{
public:
    bool empty() const noexcept { return dir_.empty(); }

    const std::filesystem::path& get() const noexcept { return dir_; }

    bool set(const std::filesystem::path& dir)
    {
        auto norm_dir = dir.lexically_normal();
        if (!std::filesystem::exists(norm_dir) || !std::filesystem::is_directory(norm_dir)) {
            return false;
        }
        dir_ = std::move(norm_dir);
        return true;
    }

private:
    std::filesystem::path dir_;
};

static auto& ResDir = WorkingDir<WorkingDirType::Res>::get_instance();
static auto& UserDir = WorkingDir<WorkingDirType::User>::get_instance();

// 优先显示相对 UserDir 的短路径；跨盘符或位于 UserDir 外时回退原路径，避免 lexically_relative 返回空串或冗长 ..
inline std::filesystem::path format_log_path(const std::filesystem::path& path)
{
    if (!UserDir.empty()) {
        auto rel = path.lexically_relative(UserDir.get());
        if (!rel.empty()) {
            const auto first = rel.begin();
            if (first != rel.end() && *first != "..") {
                return rel;
            }
        }
    }
    return path;
}
} // namespace asst
