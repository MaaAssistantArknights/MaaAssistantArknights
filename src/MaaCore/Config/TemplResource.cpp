#include "TemplResource.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "MaaUtils/ImageIo.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/Logger.hpp"

std::filesystem::path asst::TemplResource::to_extended_length_path(const std::filesystem::path& path)
{
#ifdef _WIN32
    if (path.empty()) {
        return path;
    }

    const std::wstring& raw_native = path.native();
    if (raw_native.starts_with(L"\\\\?\\") || raw_native.starts_with(L"\\\\.\\")) {
        return path;
    }

    std::filesystem::path normalized = path;
    if (!normalized.is_absolute()) {
        std::error_code ec;
        normalized = std::filesystem::absolute(normalized, ec);
        if (ec || !normalized.is_absolute()) {
            return path;
        }
    }
    normalized = normalized.lexically_normal().make_preferred();

    const std::wstring& native = normalized.native();
    if (native.starts_with(L"\\\\?\\") || native.starts_with(L"\\\\.\\")) {
        return normalized;
    }
    if (native.starts_with(L"\\\\")) {
        return utils::path(L"\\\\?\\UNC\\" + native.substr(2));
    }
    return utils::path(L"\\\\?\\" + native);
#else
    return path;
#endif
}

void asst::TemplResource::set_load_required(std::unordered_set<std::string> required) noexcept
{
    m_load_required = std::move(required);
}

bool asst::TemplResource::load(const std::filesystem::path& path)
{
    const auto start = std::chrono::steady_clock::now();

#ifdef ASST_DEBUG
    bool some_file_not_exists = false;
    bool file_dumplicate = false;
#endif

    const std::filesystem::path scan_root = to_extended_length_path(path);

    // 收集完再建立后缀索引，避免 vector 扩容使 string_view 和路径指针失效。
    std::vector<std::pair<std::string, std::filesystem::path>> relative_path_index;
    auto collect_file = [&](const std::filesystem::directory_entry& entry) {
        std::error_code ec;
        if (!entry.is_regular_file(ec)) {
            return;
        }
        auto rel_path_str = utils::path_to_utf8_string(entry.path().lexically_relative(scan_root));
        std::replace(rel_path_str.begin(), rel_path_str.end(), '\\', '/');
        relative_path_index.emplace_back(std::move(rel_path_str), entry.path());
    };
    for (const auto& entry : std::filesystem::recursive_directory_iterator(scan_root)) {
        std::error_code ec;
        // MSVC 对 junction 的 is_symlink 返回 false，改为比较跟随链接前后的类型，以同时识别 symlink 和 junction。
        if (entry.is_directory(ec) && !std::filesystem::is_directory(entry.symlink_status(ec))) {
            // 与旧版一致，只收集链接目录的直属文件，避免递归跟随循环链接。
            for (const auto& child : std::filesystem::directory_iterator(entry.path(), ec)) {
                collect_file(child);
            }
        }
        else {
            collect_file(entry);
        }
    }

    // 为所有路径边界后缀建立 O(1) 哈希索引，同时记录至多两个命中项以检测重复匹配
    struct SuffixHit
    {
        const std::filesystem::path* first = nullptr;
        const std::filesystem::path* second = nullptr;
    };

    std::unordered_map<std::string_view, SuffixHit> suffix_index;
    suffix_index.reserve(relative_path_index.size() * 3);
    for (const auto& [rel_path, full_path] : relative_path_index) {
        std::string_view sv(rel_path);
        while (true) {
            auto& slot = suffix_index[sv];
            if (!slot.first) {
                slot.first = &full_path;
            }
            else if (!slot.second) {
                slot.second = &full_path;
            }
            const size_t slash = sv.find('/');
            if (slash == std::string_view::npos) {
                break;
            }
            sv.remove_prefix(slash + 1);
        }
    }

    // 查找
    for (const std::string& name : m_load_required) {
        std::filesystem::path file_path(utils::path(name));
        if (!file_path.has_extension()) {
            file_path.replace_extension(asst::utils::path(".png"));
        }
        std::string search_name = utils::path_to_utf8_string(file_path);
        std::replace(search_name.begin(), search_name.end(), '\\', '/');

        if (auto hit_it = suffix_index.find(search_name); hit_it != suffix_index.end()) {
            const auto& slot = hit_it->second;
            if (slot.second != nullptr) {
                LogError << __FUNCTION__ << "Templ file exists in multiple paths:" << *slot.first << *slot.second;
#ifdef ASST_DEBUG
                file_dumplicate = true;
#else
                return false;
#endif
            }
            auto path_iter = m_templ_paths.find(name);
            if (path_iter == m_templ_paths.end() || path_iter->second != *slot.first) {
                m_templs.erase(name);
                m_templ_paths.insert_or_assign(name, *slot.first);
            }
            m_required_templ_keys.insert(name);
        }
        else if (!m_templ_paths.contains(name)) {
            Log.error("Templ load failed, file not exists:", name);
#ifdef ASST_DEBUG
            some_file_not_exists = true;
#else
            return false;
#endif
        }
    }
#ifdef ASST_DEBUG
    if (some_file_not_exists || file_dumplicate) {
        return false;
    }
#endif

    // 将所有图片按完整相对路径注册到索引，支持 C++ 代码动态引用（如活动关卡截图模板）；
    // 外服叠加加载时允许覆写非 m_load_required 绑定的动态模板，同时保护 m_load_required 已绑定的短名键
    for (const auto& [rel_path, full_path] : relative_path_index) {
        if (!rel_path.ends_with(".png")) {
            continue;
        }
        if (m_required_templ_keys.contains(rel_path)) {
            continue;
        }
        m_templ_paths.insert_or_assign(rel_path, full_path);
    }

    m_templs.clear();
    ++m_revision;
    const auto cost_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    LogInfo << __FUNCTION__ << "path:" << format_log_path(path) << "indexed:" << relative_path_index.size()
            << "required:" << m_load_required.size() << "cost:" << cost_ms << "ms";
    return true;
}

const cv::Mat& asst::TemplResource::get_templ(const std::string& name)
{
    if (m_templs.find(name) == m_templs.cend()) {
        // Log.info(__FUNCTION__, "lazy load", name);

        auto path_iter = m_templ_paths.find(name);
        if (path_iter == m_templ_paths.cend()) {
            Log.error(__FUNCTION__, "templ not found", name);

#ifdef ASST_DEBUG
            throw std::runtime_error("templ not found: " + name);
#else
            static cv::Mat empty;
            return empty;
#endif
        }

        cv::Mat templ = MAA_NS::imread(path_iter->second);
        if (templ.empty()) {
            LogError << __FUNCTION__ << "failed to load templ" << name << "path:" << path_iter->second;
#ifdef ASST_DEBUG
            throw std::runtime_error("failed to load templ: " + name);
#endif
        }
        m_templs.emplace(name, std::move(templ));
    }
    return m_templs.at(name);
}

bool asst::TemplResource::has_templ(std::string_view name) const
{
    return m_templ_paths.contains(std::string(name));
}

std::vector<std::string> asst::TemplResource::list_templs_with_prefix(std::string_view prefix) const
{
    std::vector<std::string> matched;
    for (const auto& [rel_path, _] : m_templ_paths) {
        if (rel_path.starts_with(prefix) && rel_path.ends_with(".png")) {
            matched.emplace_back(rel_path);
        }
    }
    std::ranges::sort(matched);
    return matched;
}
