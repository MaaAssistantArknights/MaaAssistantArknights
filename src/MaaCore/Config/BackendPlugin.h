#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "MaaBackendApi.h"

namespace asst
{

struct BackendManifest
{
    int schema_version = 1;
    std::string backend_id;
    std::string library;
    uint32_t backend_abi_version = 0;
    MaaBackendCapabilities capabilities = 0;
    std::string arch;
    std::string runtime_version;
    std::vector<std::string> preloads;
};

// Uniform call surface used by the host. Generic plugins fill it with raw
// exported functions.
struct BackendApi
{
    std::function<uint32_t()> abi_version;
    std::function<const char*()> id;
    std::function<MaaBackendCapabilities()> capabilities;
    std::function<MaaBackendStatus(const char*, const char*, char*, size_t)> init;
    std::function<void()> shutdown;
    std::function<MaaBackendStatus(MaaBackendDeviceList*, char*, size_t)> devices;
    std::function<MaaBackendStatus(const char*, const char*, char*, size_t)> probe;
    std::function<MaaBackendStatus(const char*, MaaBackendDeviceInfo*, char*, size_t)> device_info;
    std::function<int32_t(const char*)> device_unavailable;
    std::function<void(const char*, const char*)> mark_device_unavailable;
    std::function<MaaBackendStatus(const char*, uint32_t, char*, size_t)> lock_acquire;
    std::function<void(const char*)> lock_release;
    std::function<MaaBackendStatus(
        const char*,
        const char*,
        const char*,
        const int64_t*,
        size_t,
        MaaBackendSessionHandle*,
        char*,
        size_t,
        char*,
        size_t)>
        session_create;
    std::function<MaaBackendStatus(
        MaaBackendSessionHandle,
        const MaaBackendTensorView*,
        MaaBackendOutputBuffer*,
        int32_t,
        char*,
        size_t)>
        session_infer;
    std::function<void(MaaBackendSessionHandle, int32_t)> session_release;
    std::function<void(MaaBackendOutputBuffer*)> output_free;
    std::function<MaaBackendStatus(MaaBackendSessionHandle, int64_t*, size_t*, char*, size_t)> session_input_shape;
    std::function<MaaBackendStatus(MaaBackendSessionHandle, char*, size_t*, char*, size_t)> session_metadata;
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
