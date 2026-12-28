#include "AvatarCacheManager.h"

#include <chrono>

#include "../TaskData.h"
#include "BattleDataConfig.h"
#include "MaaUtils/ImageIo.h"
#include "Utils/Logger.hpp"

bool asst::AvatarCacheManager::load(const std::filesystem::path& path)
{
    if (path == m_save_path) {
        LogInfo << __FUNCTION__ << "already loaded:" << format_log_path(path);
        return true;
    }

    m_save_path = path;

    LoadItem waiting_to_load;
    std::size_t queued_count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(path)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::filesystem::path& filepath = entry.path();
        std::string id = utils::path_to_utf8_string(filepath.stem());

        const auto& oper_ptr = BattleData.find_oper_by_id(id);
        if (!oper_ptr) {
            Log.warn("unknown oper", id);
            continue;
        }

        if (waiting_to_load[oper_ptr->role].emplace(oper_ptr->name, filepath).second) {
            ++queued_count;
        }
    }

    LogInfo << __FUNCTION__ << "dir:" << format_log_path(path) << "queued:" << queued_count;
    if (queued_count == 0) {
        return true;
    }

    m_load_future = std::async(std::launch::async, &AvatarCacheManager::_load, this, std::move(waiting_to_load));

    return true;
}

const asst::AvatarCacheManager::AvatarsMap& asst::AvatarCacheManager::get_avatars(battle::Role role)
{
    return m_avatars[role];
}

void asst::AvatarCacheManager::remove_confusing_avatars()
{
    for (const auto& name : BattleData.get_drones_confusing()) {
        m_avatars[battle::Role::Drone].erase(name);
    }
}

void asst::AvatarCacheManager::set_avatar(
    const std::string& name,
    battle::Role role,
    const cv::Mat& avatar,
    bool overlay)
{
    LogTraceFunction;
    Log.info(__FUNCTION__, name, ", overlay:", overlay);

    if (overlay) {
        m_avatars[role].insert_or_assign(name, avatar);
    }
    else {
        m_avatars[role].try_emplace(name, avatar);
        return;
    }

    const auto& oper_ptr = BattleData.find_first_oper(role, name);
    if (!oper_ptr) {
        Log.error("invalid name", name);
        return;
    }

    auto path = m_save_path / utils::path(oper_ptr->id + CacheExtension);
    Log.info(format_log_path(path));

    MAA_NS::imwrite(path, avatar);
}

void asst::AvatarCacheManager::_load(LoadItem waiting_to_load)
{
    if (waiting_to_load.empty()) {
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(m_load_mutex);
    // const auto [_1, _2, w, h] = Task.get("BattleOperAvatar")->rect_move;
    constexpr int w = 60;
    constexpr int h = 60;

    std::size_t loaded_count = 0;
    std::size_t failed_count = 0;
    for (const auto& [role, name_and_paths] : waiting_to_load) {
        for (const auto& [name, filepath] : name_and_paths) {
            auto avatar = MAA_NS::imread(filepath);

            if (avatar.empty()) {
                Log.error("load failed", format_log_path(filepath));
                ++failed_count;
                continue;
            }
            if (avatar.cols != w || avatar.rows != h) {
                Log.error("size mismatch", format_log_path(filepath), avatar.cols, avatar.rows);
                ++failed_count;
                continue;
            }

            m_avatars[role].insert_or_assign(name, std::move(avatar));
            ++loaded_count;
        }
    }

    const auto cost_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    LogInfo << __FUNCTION__ << "loaded:" << loaded_count << "failed:" << failed_count << "cost:" << cost_ms << "ms";
}
