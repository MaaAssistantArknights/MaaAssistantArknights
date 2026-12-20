#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "MaaBackendApi.h"

namespace asst
{

struct BackendManifest
{
    std::string backend_id;
    std::string library;
    MaaBackendCapabilities capabilities = 0;
    std::string arch;
    std::string runtime_version;
    std::vector<std::string> preloads;
};

// Derive all function pointers from the public C declarations.
struct BackendApi
{
    decltype(&maa_backend_abi_version) abi_version = nullptr;
    decltype(&maa_backend_id) id = nullptr;
    decltype(&maa_backend_capabilities) capabilities = nullptr;
    decltype(&maa_backend_init) init = nullptr;
    decltype(&maa_backend_shutdown) shutdown = nullptr;
    decltype(&maa_backend_devices) devices = nullptr;
    decltype(&maa_backend_probe) probe = nullptr;
    decltype(&maa_backend_device_info) device_info = nullptr;
    decltype(&maa_backend_device_unavailable) device_unavailable = nullptr;
    decltype(&maa_backend_mark_device_unavailable) mark_device_unavailable = nullptr;
    decltype(&maa_backend_lock_acquire) lock_acquire = nullptr;
    decltype(&maa_backend_lock_release) lock_release = nullptr;
    decltype(&maa_backend_session_create) session_create = nullptr;
    decltype(&maa_backend_session_infer) session_infer = nullptr;
    decltype(&maa_backend_session_release) session_release = nullptr;
    decltype(&maa_backend_output_free) output_free = nullptr;
    decltype(&maa_backend_session_input_shape) session_input_shape = nullptr;
    decltype(&maa_backend_session_metadata) session_metadata = nullptr;
};

class BackendPlugin final
{
public:
    BackendPlugin() = default;
    ~BackendPlugin();

    BackendPlugin(const BackendPlugin&) = delete;
    BackendPlugin& operator=(const BackendPlugin&) = delete;

    static std::optional<BackendManifest> read_manifest(const std::filesystem::path& manifest_path);

    // Loads <library> from extension_dir, validates the manifest and all
    // required ABI symbols. Does not call maa_backend_init.
    bool load(const std::filesystem::path& extension_dir, std::string_view expected_backend_id, std::string& error);

    [[nodiscard]] bool ready() const noexcept { return m_ready; }

    [[nodiscard]] const BackendManifest& manifest() const noexcept { return m_manifest; }

    [[nodiscard]] const BackendApi& api() const noexcept { return m_api; }

    void shutdown();

private:
    void unload();

    void* m_module = nullptr;
    std::vector<void*> m_preloaded_modules;
    BackendManifest m_manifest;
    BackendApi m_api;
    bool m_ready = false;
    bool m_shutdown_called = false;
};

} // namespace asst
