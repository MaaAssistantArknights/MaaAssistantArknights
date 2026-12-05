#include "Config/BackendPlugin.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#elif defined(__linux__) || defined(__APPLE__)
#include <dlfcn.h>
#endif

#include <meojson/json.hpp>

#include "Utils/Logger.hpp"

namespace asst
{
namespace backend_plugin_detail
{
#ifdef _WIN32
void* load_library(const std::filesystem::path& path)
{
    return LoadLibraryExW(
        path.wstring().c_str(),
        nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
}

void free_library(void* module)
{
    if (module) {
        FreeLibrary(static_cast<HMODULE>(module));
    }
}

template <typename Fn>
Fn load_symbol(void* module, const char* name)
{
    return reinterpret_cast<Fn>(GetProcAddress(static_cast<HMODULE>(module), name));
}
#elif defined(__linux__) || defined(__APPLE__)
void* load_library(const std::filesystem::path& path)
{
    return dlopen(path.c_str(), RTLD_LAZY | RTLD_LOCAL);
}

void free_library(void* module)
{
    if (module) {
        dlclose(module);
    }
}

template <typename Fn>
Fn load_symbol(void* module, const char* name)
{
    return reinterpret_cast<Fn>(dlsym(module, name));
}
#endif

std::string current_arch()
{
#if defined(_M_X64) || defined(__x86_64__)
    return "x64";
#elif defined(_M_ARM64) || defined(__aarch64__)
    return "arm64";
#else
    return "unknown";
#endif
}

bool is_valid_backend_id(std::string_view id)
{
    if (id.empty() || id.size() > MAA_BACKEND_DEVICE_ID_CAP) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](char ch) {
        return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-';
    });
}

bool is_safe_filename(std::string_view name)
{
    if (name.empty() || name == "." || name == "..") {
        return false;
    }
    return name.find_first_of("/\\:") == std::string_view::npos;
}

std::optional<MaaBackendCapabilities> capability_from_name(std::string_view name)
{
    constexpr std::array<std::pair<std::string_view, MaaBackendCapabilities>, 7> kTable { {
        { "onnx", MAA_BACKEND_CAP_ONNX },
        { "ocr_det", MAA_BACKEND_CAP_OCR_DET },
        { "ocr_rec", MAA_BACKEND_CAP_OCR_REC },
        { "dynamic_batch", MAA_BACKEND_CAP_DYNAMIC_BATCH },
        { "device_info", MAA_BACKEND_CAP_DEVICE_INFO },
        { "exclusive_lock", MAA_BACKEND_CAP_EXCLUSIVE_LOCK },
        { "model_introspection", MAA_BACKEND_CAP_MODEL_INTROSPECTION },
    } };
    for (const auto& [cap_name, cap_bit] : kTable) {
        if (cap_name == name) {
            return cap_bit;
        }
    }
    return std::nullopt;
}

void set_error(std::string& error, std::string message)
{
    error = std::move(message);
}
} // namespace backend_plugin_detail

using namespace backend_plugin_detail;

BackendPlugin::~BackendPlugin()
{
    shutdown();
    unload();
}

std::optional<BackendManifest> BackendPlugin::read_manifest(const std::filesystem::path& manifest_path)
{
    std::error_code ec;
    if (!std::filesystem::exists(manifest_path, ec)) {
        return std::nullopt;
    }
    std::ifstream ifs(manifest_path, std::ios::binary);
    if (!ifs) {
        return std::nullopt;
    }
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    auto parsed = json::parse(content);
    if (!parsed || !parsed->is_object()) {
        return std::nullopt;
    }

    BackendManifest manifest;
    if (parsed->contains("schema_version")) {
        if (!parsed->at("schema_version").is_number()) {
            return std::nullopt;
        }
        manifest.schema_version = parsed->at("schema_version").as_integer();
    }
    manifest.backend_id = parsed->get("backend_id", std::string {});
    manifest.library = parsed->get("library", std::string {});
    manifest.backend_abi_version = parsed->get("backend_abi_version", 0);
    manifest.arch = parsed->get("arch", std::string {});
    manifest.runtime_version = parsed->get("runtime_version", std::string {});

    if (parsed->contains("preload") && parsed->at("preload").is_array()) {
        for (const auto& item : parsed->at("preload").as_array()) {
            if (!item.is_string()) {
                return std::nullopt;
            }
            manifest.preloads.emplace_back(item.as_string());
        }
    }
    if (!parsed->contains("capabilities") || !parsed->at("capabilities").is_array()) {
        return std::nullopt;
    }
    for (const auto& item : parsed->at("capabilities").as_array()) {
        if (!item.is_string()) {
            return std::nullopt;
        }
        const auto capability = capability_from_name(item.as_string());
        if (!capability) {
            return std::nullopt;
        }
        manifest.capabilities |= *capability;
    }

    if (manifest.schema_version != 1 || manifest.backend_id.empty() || manifest.library.empty() ||
        manifest.backend_abi_version == 0) {
        return std::nullopt;
    }
    return manifest;
}

bool BackendPlugin::load(
    const std::filesystem::path& raw_extension_dir,
    std::string_view expected_backend_id,
    std::string& error)
{
    error.clear();
    if (m_ready) {
        return true;
    }

    std::error_code abs_ec;
    const auto canonical_dir = std::filesystem::weakly_canonical(raw_extension_dir, abs_ec);
    const auto& extension_dir = (!abs_ec && !canonical_dir.empty()) ? canonical_dir : raw_extension_dir;

    const auto manifest = read_manifest(extension_dir / "manifest.json");
    if (!manifest) {
        set_error(error, "manifest.json is missing generic backend metadata");
        return false;
    }
    if (std::string_view(manifest->backend_id) != expected_backend_id) {
        set_error(error, "manifest backend_id does not match expected backend");
        return false;
    }
    if (!is_valid_backend_id(manifest->backend_id)) {
        set_error(error, "manifest backend_id contains invalid characters");
        return false;
    }
    if (manifest->backend_abi_version != MAA_BACKEND_ABI_VERSION) {
        set_error(error, "manifest backend_abi_version mismatch");
        return false;
    }
    if (!is_safe_filename(manifest->library)) {
        set_error(error, "manifest library must be a bare filename");
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(extension_dir / manifest->library, ec)) {
        set_error(error, "backend library does not exist");
        return false;
    }
    const std::string arch = current_arch();
    if (!manifest->arch.empty() && manifest->arch != arch && arch != "unknown") {
        set_error(error, "manifest arch does not match the host");
        return false;
    }
    for (const auto& preload : manifest->preloads) {
        if (!is_safe_filename(preload)) {
            set_error(error, "manifest preload entries must be bare filenames");
            return false;
        }
    }

    for (const auto& preload : manifest->preloads) {
        const auto path = extension_dir / preload;
        if (!std::filesystem::exists(path, ec)) {
            LogWarn << __FUNCTION__ << "| preload not found" << path;
            continue;
        }
        if (auto* module = load_library(path); module) {
            m_preloaded_modules.emplace_back(module);
        }
        else {
            LogWarn << __FUNCTION__ << "| failed to preload" << path;
        }
    }

    m_module = load_library(extension_dir / manifest->library);
    if (!m_module) {
        set_error(error, "failed to load backend library");
        unload();
        return false;
    }

    using FnAbiVersion = uint32_t (*)();
    using FnId = const char* (*)();
    using FnCapabilities = MaaBackendCapabilities (*)();
    using FnInit = MaaBackendStatus (*)(const char*, const char*, char*, size_t);
    using FnShutdown = void (*)();
    using FnDevices = MaaBackendStatus (*)(MaaBackendDeviceList*, char*, size_t);
    using FnProbe = MaaBackendStatus (*)(const char*, const char*, char*, size_t);
    using FnDeviceInfo = MaaBackendStatus (*)(const char*, MaaBackendDeviceInfo*, char*, size_t);
    using FnDeviceUnavailable = int32_t (*)(const char*);
    using FnMarkDeviceUnavailable = void (*)(const char*, const char*);
    using FnLockAcquire = MaaBackendStatus (*)(const char*, uint32_t, char*, size_t);
    using FnLockRelease = void (*)(const char*);
    using FnSessionCreate = MaaBackendStatus (*)(
        const char*,
        const char*,
        const char*,
        const int64_t*,
        size_t,
        MaaBackendSessionHandle*,
        char*,
        size_t,
        char*,
        size_t);
    using FnSessionInfer = MaaBackendStatus (*)(
        MaaBackendSessionHandle,
        const MaaBackendTensorView*,
        MaaBackendOutputBuffer*,
        int32_t,
        char*,
        size_t);
    using FnSessionRelease = void (*)(MaaBackendSessionHandle, int32_t);
    using FnOutputFree = void (*)(MaaBackendOutputBuffer*);
    using FnSessionInputShape = MaaBackendStatus (*)(MaaBackendSessionHandle, int64_t*, size_t*, char*, size_t);
    using FnSessionMetadata = MaaBackendStatus (*)(MaaBackendSessionHandle, char*, size_t*, char*, size_t);

    m_api.abi_version = load_symbol<FnAbiVersion>(m_module, "maa_backend_abi_version");
    m_api.id = load_symbol<FnId>(m_module, "maa_backend_id");
    m_api.capabilities = load_symbol<FnCapabilities>(m_module, "maa_backend_capabilities");
    m_api.init = load_symbol<FnInit>(m_module, "maa_backend_init");
    m_api.shutdown = load_symbol<FnShutdown>(m_module, "maa_backend_shutdown");
    m_api.devices = load_symbol<FnDevices>(m_module, "maa_backend_devices");
    m_api.probe = load_symbol<FnProbe>(m_module, "maa_backend_probe");
    m_api.device_info = load_symbol<FnDeviceInfo>(m_module, "maa_backend_device_info");
    m_api.device_unavailable = load_symbol<FnDeviceUnavailable>(m_module, "maa_backend_device_unavailable");
    m_api.mark_device_unavailable =
        load_symbol<FnMarkDeviceUnavailable>(m_module, "maa_backend_mark_device_unavailable");
    m_api.lock_acquire = load_symbol<FnLockAcquire>(m_module, "maa_backend_lock_acquire");
    m_api.lock_release = load_symbol<FnLockRelease>(m_module, "maa_backend_lock_release");
    m_api.session_create = load_symbol<FnSessionCreate>(m_module, "maa_backend_session_create");
    m_api.session_infer = load_symbol<FnSessionInfer>(m_module, "maa_backend_session_infer");
    m_api.session_release = load_symbol<FnSessionRelease>(m_module, "maa_backend_session_release");
    m_api.output_free = load_symbol<FnOutputFree>(m_module, "maa_backend_output_free");
    m_api.session_input_shape = load_symbol<FnSessionInputShape>(m_module, "maa_backend_session_input_shape");
    m_api.session_metadata = load_symbol<FnSessionMetadata>(m_module, "maa_backend_session_metadata");

    if (!m_api.abi_version || !m_api.id || !m_api.capabilities || !m_api.init || !m_api.shutdown || !m_api.devices ||
        !m_api.probe || !m_api.device_info || !m_api.device_unavailable || !m_api.mark_device_unavailable ||
        !m_api.lock_acquire || !m_api.lock_release || !m_api.session_create || !m_api.session_infer ||
        !m_api.session_release || !m_api.output_free) {
        set_error(error, "backend is missing required maa_backend_* symbols");
        unload();
        return false;
    }

    if (m_api.abi_version() != MAA_BACKEND_ABI_VERSION) {
        set_error(error, "backend runtime ABI version mismatch");
        unload();
        return false;
    }
    const char* runtime_id = m_api.id();
    if (!runtime_id || std::string_view(runtime_id) != expected_backend_id) {
        set_error(error, "backend runtime id mismatch");
        unload();
        return false;
    }
    const MaaBackendCapabilities runtime_caps = m_api.capabilities();
    if (runtime_caps != manifest->capabilities) {
        set_error(error, "backend runtime capabilities mismatch");
        unload();
        return false;
    }
    if ((runtime_caps & MAA_BACKEND_CAP_MODEL_INTROSPECTION) != 0 &&
        (!m_api.session_input_shape || !m_api.session_metadata)) {
        set_error(error, "backend declares model_introspection without required exports");
        unload();
        return false;
    }

    m_manifest = *manifest;
    m_ready = true;
    LogInfo << __FUNCTION__ << "| loaded backend" << m_manifest.backend_id << "from" << extension_dir << "runtime"
            << m_manifest.runtime_version;
    return true;
}

void BackendPlugin::shutdown()
{
    if (!m_ready || m_shutdown_called) {
        return;
    }
    m_shutdown_called = true;
    if (m_api.shutdown) {
        try {
            m_api.shutdown();
        }
        catch (...) {
            // No exception may cross the host boundary.
        }
    }
}

void BackendPlugin::unload()
{
    m_api = {};
    if (m_module) {
        free_library(m_module);
        m_module = nullptr;
    }
    for (auto iter = m_preloaded_modules.rbegin(); iter != m_preloaded_modules.rend(); ++iter) {
        free_library(*iter);
    }
    m_preloaded_modules.clear();
    m_ready = false;
}

} // namespace asst
