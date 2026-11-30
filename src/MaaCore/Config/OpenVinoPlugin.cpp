#include "OpenVinoPlugin.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#elif defined(__linux__)
#include <dlfcn.h>
#endif

#include <meojson/json.hpp>

#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Utils/WorkingDir.hpp"

namespace asst::ov_plugin_detail
{

#ifdef _WIN32
constexpr const wchar_t* PluginBinaryName = L"MaaOpenVino.dll";

bool preload_dir_dll(const std::filesystem::path& path, std::vector<void*>& handles)
{
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return false;
    }
    HMODULE mod = LoadLibraryExW(
        path.wstring().c_str(),
        nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!mod) {
        LogWarn << __FUNCTION__ << "| failed to preload" << path << "err" << GetLastError();
        return false;
    }
    handles.push_back(mod);
    return true;
}

template <typename Fn>
Fn load_symbol(void* module, const char* name)
{
    return reinterpret_cast<Fn>(GetProcAddress(static_cast<HMODULE>(module), name));
}
#elif defined(__linux__)
constexpr const char* PluginBinaryName = "libMaaOpenVino.so";

template <typename Fn>
Fn load_symbol(void* module, const char* name)
{
    return reinterpret_cast<Fn>(dlsym(module, name));
}
#endif

std::optional<int> read_manifest_abi(const std::filesystem::path& manifest_path)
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
    return parsed->get("abi_version", 0);
}

struct LegacyApi
{
    uint32_t (*abi_version)() = nullptr;
    int32_t (*init)(const char*, const char*) = nullptr;
    void (*shutdown)() = nullptr;
    int32_t (*probe)(const char*, const char*) = nullptr;
    int32_t (*npu_info)(uint32_t*, char*, size_t) = nullptr;
    int32_t (*npu_unavailable)() = nullptr;
    void (*mark_npu_unavailable)(const char*) = nullptr;
    MaaOvStatus (*npu_lock_acquire)(uint32_t) = nullptr;
    void (*npu_lock_release)() = nullptr;
    MaaOvStatus (*compile_static)(
        const char*,
        const char*,
        const char*,
        const int64_t*,
        size_t,
        MaaOvModelHandle*,
        char*,
        size_t,
        char*,
        size_t) = nullptr;
    MaaOvStatus (*infer)(MaaOvModelHandle, const MaaOvTensorView*, MaaOvOutputBuffer*, int32_t, char*, size_t) =
        nullptr;
    void (*output_free)(MaaOvOutputBuffer*) = nullptr;
    void (*release_model)(MaaOvModelHandle, int32_t) = nullptr;
};

constexpr MaaBackendCapabilities LegacyCapabilities = MAA_BACKEND_CAP_ONNX | MAA_BACKEND_CAP_OCR_DET |
                                                      MAA_BACKEND_CAP_OCR_REC | MAA_BACKEND_CAP_DYNAMIC_BATCH |
                                                      MAA_BACKEND_CAP_DEVICE_INFO | MAA_BACKEND_CAP_EXCLUSIVE_LOCK;

void write_error(char* buf, size_t cap, const char* message) noexcept
{
    if (!buf || cap == 0) {
        return;
    }
    std::snprintf(buf, cap, "%s", message ? message : "");
}

bool is_npu(const char* device)
{
    return device && std::string_view(device).starts_with("NPU");
}

bool is_cpu(const char* device)
{
    return device && std::string_view(device) == "CPU";
}

void fill_devices(MaaBackendDeviceList* out)
{
    std::memset(out, 0, sizeof(*out));
    std::snprintf(out->device_ids[0], MAA_BACKEND_DEVICE_ID_CAP, "%s", "CPU");
    std::snprintf(out->device_ids[1], MAA_BACKEND_DEVICE_ID_CAP, "%s", "NPU");
    out->count = 2;
}

BackendApi make_legacy_api(const LegacyApi& legacy)
{
    BackendApi api;

    api.abi_version = [] {
        return MAA_BACKEND_ABI_VERSION;
    };
    api.id = [] {
        return "openvino";
    };
    api.capabilities = [] {
        return LegacyCapabilities;
    };
    api.init = [legacy](const char* cache, const char* config, char* err, size_t cap) {
        if (!legacy.init) {
            write_error(err, cap, "legacy OpenVINO init symbol missing");
            return MAA_BACKEND_ERR_INIT_FAILED;
        }
        try {
            return legacy.init(cache, config) != 0 ? MAA_BACKEND_OK : MAA_BACKEND_ERR_INIT_FAILED;
        }
        catch (...) {
            write_error(err, cap, "legacy OpenVINO init threw an exception");
            return MAA_BACKEND_ERR_INIT_FAILED;
        }
    };
    api.shutdown = [legacy] {
        try {
            if (legacy.shutdown) {
                legacy.shutdown();
            }
        }
        catch (...) {
            // No exception may cross the host boundary.
        }
    };
    api.devices = [](MaaBackendDeviceList* out, char* err, size_t cap) {
        if (!out) {
            write_error(err, cap, "out_devices is null");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        fill_devices(out);
        return MAA_BACKEND_OK;
    };
    api.probe = [legacy](const char* device, const char* model, char* err, size_t cap) {
        if (!legacy.probe) {
            write_error(err, cap, "legacy OpenVINO probe symbol missing");
            return MAA_BACKEND_ERR_PROBE_FAILED;
        }
        if (is_npu(device) && legacy.npu_unavailable && legacy.npu_unavailable() != 0) {
            write_error(err, cap, "NPU is disabled for this process");
            return MAA_BACKEND_ERR_DEVICE_DISABLED;
        }
        try {
            return legacy.probe(device, model) != 0 ? MAA_BACKEND_OK : MAA_BACKEND_ERR_PROBE_FAILED;
        }
        catch (...) {
            write_error(err, cap, "legacy OpenVINO probe threw an exception");
            return MAA_BACKEND_ERR_PROBE_FAILED;
        }
    };
    api.device_info = [legacy](const char* device, MaaBackendDeviceInfo* out, char* err, size_t cap) {
        if (!out) {
            write_error(err, cap, "out_info is null");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        std::memset(out, 0, sizeof(*out));
        if (is_cpu(device)) {
            std::snprintf(out->name, sizeof(out->name), "%s", "CPU");
            out->available = 1;
            return MAA_BACKEND_OK;
        }
        if (!is_npu(device)) {
            write_error(err, cap, "unsupported OpenVINO device");
            return MAA_BACKEND_ERR_NOT_SUPPORTED;
        }
        if (legacy.npu_info) {
            try {
                legacy.npu_info(&out->driver_version, out->name, sizeof(out->name));
            }
            catch (...) {
                write_error(err, cap, "legacy OpenVINO NPU info threw an exception");
            }
        }
        out->available = legacy.npu_unavailable && legacy.npu_unavailable() != 0 ? 0 : 1;
        return MAA_BACKEND_OK;
    };
    api.device_unavailable = [legacy](const char* device) {
        try {
            return legacy.npu_unavailable && is_npu(device) && legacy.npu_unavailable() != 0 ? 1 : 0;
        }
        catch (...) {
            return 1;
        }
    };
    api.mark_device_unavailable = [legacy](const char* device, const char* reason) {
        try {
            if (legacy.mark_npu_unavailable && is_npu(device)) {
                legacy.mark_npu_unavailable(reason);
            }
        }
        catch (...) {
            // No exception may cross the host boundary.
        }
    };
    api.lock_acquire = [legacy](const char* device, uint32_t timeout_ms, char* err, size_t cap) {
        if (!device) {
            write_error(err, cap, "device is null");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        if (is_npu(device)) {
            if (!legacy.npu_lock_acquire) {
                write_error(err, cap, "legacy OpenVINO NPU lock symbol missing");
                return MAA_BACKEND_ERR_LOCK_TIMEOUT;
            }
            try {
                return static_cast<MaaBackendStatus>(legacy.npu_lock_acquire(timeout_ms));
            }
            catch (...) {
                write_error(err, cap, "legacy OpenVINO lock acquire threw an exception");
                return MAA_BACKEND_ERR_LOCK_TIMEOUT;
            }
        }
        if (is_cpu(device)) {
            return MAA_BACKEND_OK;
        }
        write_error(err, cap, "unsupported OpenVINO device");
        return MAA_BACKEND_ERR_NOT_SUPPORTED;
    };
    api.lock_release = [legacy](const char* device) {
        try {
            if (legacy.npu_lock_release && is_npu(device)) {
                legacy.npu_lock_release();
            }
        }
        catch (...) {
            // No exception may cross the host boundary.
        }
    };
    api.session_create = [legacy](
                             const char* model,
                             const char* device,
                             const char* cache,
                             const int64_t* shape,
                             size_t rank,
                             MaaBackendSessionHandle* handle,
                             char* exec_buf,
                             size_t exec_cap,
                             char* err,
                             size_t cap) {
        if (!legacy.compile_static) {
            write_error(err, cap, "legacy OpenVINO compile symbol missing");
            return MAA_BACKEND_ERR_COMPILE_FAILED;
        }
        try {
            return static_cast<MaaBackendStatus>(
                legacy.compile_static(model, device, cache, shape, rank, handle, exec_buf, exec_cap, err, cap));
        }
        catch (...) {
            write_error(err, cap, "legacy OpenVINO session create threw an exception");
            return MAA_BACKEND_ERR_COMPILE_FAILED;
        }
    };
    api.session_infer = [legacy](
                            MaaBackendSessionHandle handle,
                            const MaaBackendTensorView* input,
                            MaaBackendOutputBuffer* output,
                            int32_t caller_holds_lock,
                            char* err,
                            size_t cap) {
        if (!legacy.infer) {
            write_error(err, cap, "legacy OpenVINO infer symbol missing");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
        try {
            return static_cast<MaaBackendStatus>(legacy.infer(handle, input, output, caller_holds_lock, err, cap));
        }
        catch (...) {
            write_error(err, cap, "legacy OpenVINO inference threw an exception");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    };
    api.session_release = [legacy](MaaBackendSessionHandle handle, int32_t abandon) {
        try {
            if (legacy.release_model) {
                legacy.release_model(handle, abandon);
            }
        }
        catch (...) {
            // No exception may cross the host boundary.
        }
    };
    api.output_free = [legacy](MaaBackendOutputBuffer* output) {
        try {
            if (legacy.output_free) {
                legacy.output_free(output);
            }
        }
        catch (...) {
            // No exception may cross the host boundary.
        }
    };

    return api;
}

} // namespace asst::ov_plugin_detail

namespace asst
{

OpenVinoPlugin::OutputBuffer::~OutputBuffer()
{
    auto& plugin = OpenVinoPlugin::instance();
    if (plugin.m_api.output_free) {
        plugin.m_api.output_free(&m_buf);
    }
}

OpenVinoPlugin::OutputBuffer::OutputBuffer(OutputBuffer&& other) noexcept :
    m_buf(other.m_buf)
{
    other.m_buf = {};
}

OpenVinoPlugin::OutputBuffer& OpenVinoPlugin::OutputBuffer::operator=(OutputBuffer&& other) noexcept
{
    if (this != &other) {
        auto& plugin = OpenVinoPlugin::instance();
        if (plugin.m_api.output_free) {
            plugin.m_api.output_free(&m_buf);
        }
        m_buf = other.m_buf;
        other.m_buf = {};
    }
    return *this;
}

OpenVinoPlugin::NpuLockGuard::NpuLockGuard(bool is_npu, uint32_t timeout_ms)
{
    if (!is_npu) {
        return;
    }
    auto& plugin = OpenVinoPlugin::instance();
    if (!plugin.ensure_loaded() || !plugin.m_api.lock_acquire) {
        return;
    }
    std::array<char, 512> err_buf {};
    const MaaBackendStatus st = plugin.m_api.lock_acquire("NPU", timeout_ms, err_buf.data(), err_buf.size());
    if (st == MAA_BACKEND_OK) {
        m_locked = true;
    }
    else {
        m_timed_out = true;
        LogError << __FUNCTION__ << "| failed to acquire OpenVINO NPU lock, status" << static_cast<int>(st)
                 << err_buf.data();
    }
}

OpenVinoPlugin::NpuLockGuard::~NpuLockGuard()
{
    if (m_locked) {
        auto& plugin = OpenVinoPlugin::instance();
        if (plugin.m_api.lock_release) {
            plugin.m_api.lock_release("NPU");
        }
    }
}

OpenVinoPlugin::NpuLockGuard::NpuLockGuard(NpuLockGuard&& other) noexcept :
    m_locked(other.m_locked),
    m_timed_out(other.m_timed_out)
{
    other.m_locked = false;
    other.m_timed_out = false;
}

OpenVinoPlugin& OpenVinoPlugin::instance()
{
    static auto* plugin = new OpenVinoPlugin();
    return *plugin;
}

std::filesystem::path OpenVinoPlugin::module_directory()
{
#ifdef _WIN32
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&OpenVinoPlugin::instance),
            &self) ||
        !self) {
        return {};
    }
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(self, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            return std::filesystem::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2);
    }
#elif defined(__linux__)
    Dl_info info {};
    if (dladdr(reinterpret_cast<const void*>(&OpenVinoPlugin::instance), &info) && info.dli_fname) {
        return std::filesystem::path(info.dli_fname).parent_path();
    }
    return {};
#else
    return {};
#endif
}

OpenVinoPlugin::Status OpenVinoPlugin::status()
{
    std::lock_guard lock(m_mutex);
    if (m_status == Status::NotChecked || m_status == Status::NotInstalled) {
        (void)ensure_loaded_locked();
    }
    return m_status;
}

bool OpenVinoPlugin::is_installed()
{
    // A usable extension must pass manifest validation, load all dependencies
    // and expose the expected ABI, not merely have the plugin binary on disk.
    return status() == Status::Ready;
}

bool OpenVinoPlugin::ensure_loaded()
{
    std::lock_guard lock(m_mutex);
    const bool ok = ensure_loaded_locked();
    if (ok) {
        sync_init_paths_locked();
    }
    return ok;
}

void OpenVinoPlugin::sync_init_paths_locked()
{
    if (!m_api.init || m_cache_synced || UserDir.empty()) {
        return;
    }
    using namespace asst::utils::path_literals;
    const auto cache_root = UserDir.get() / "cache"_p / "openvino"_p;
    const auto plugins_xml = m_plugin_dir / "plugins.xml"_p;
    const std::string cache_utf8 = utils::path_to_utf8_string(cache_root);
    std::error_code ec;
    const std::string xml_utf8 =
        std::filesystem::exists(plugins_xml, ec) ? utils::path_to_utf8_string(plugins_xml) : "";
    std::array<char, 512> err_buf {};
    if (m_api.init(cache_utf8.c_str(), xml_utf8.c_str(), err_buf.data(), err_buf.size()) == MAA_BACKEND_OK) {
        m_cache_synced = true;
    }
    else {
        LogError << __FUNCTION__ << "| backend init failed:" << err_buf.data();
    }
}

bool OpenVinoPlugin::ensure_loaded_locked()
{
#if !defined(_WIN32) && !defined(__linux__)
    m_status = Status::NotInstalled;
    return false;
#else
    if (m_status == Status::Ready) {
        return true;
    }
    if (m_status == Status::AbiMismatch || m_status == Status::LoadFailed) {
        return false;
    }

    using namespace asst::utils::path_literals;
    std::filesystem::path plugin_dir;
    for (const auto& base : { module_directory(), UserDir.get() }) {
        if (base.empty()) {
            continue;
        }
        const auto candidate = base / "extensions"_p / "openvino"_p;
        std::error_code ec;
        if (std::filesystem::exists(candidate / ov_plugin_detail::PluginBinaryName, ec)) {
            plugin_dir = candidate;
            break;
        }
    }

    if (plugin_dir.empty()) {
        m_status = Status::NotInstalled;
        return false;
    }

    const auto manifest_path = plugin_dir / "manifest.json"_p;
    const auto generic_manifest = BackendPlugin::read_manifest(manifest_path);
    if (generic_manifest) {
        auto backend = std::make_unique<BackendPlugin>();
        std::string load_error;
        if (!backend->load(plugin_dir, "openvino", load_error)) {
            LogError << __FUNCTION__ << "| failed to load generic OpenVINO backend:" << load_error;
            m_status = Status::LoadFailed;
            return false;
        }

        m_backend = std::move(backend);
        m_api = m_backend->api();
        m_plugin_dir = plugin_dir;

        if (!UserDir.empty()) {
            const auto plugins_xml = plugin_dir / "plugins.xml"_p;
            std::error_code ec;
            const std::string xml_utf8 =
                std::filesystem::exists(plugins_xml, ec) ? utils::path_to_utf8_string(plugins_xml) : "";
            const std::string cache_utf8 = utils::path_to_utf8_string(UserDir.get() / "cache"_p / "openvino"_p);
            std::array<char, 512> err_buf {};
            if (m_api.init(cache_utf8.c_str(), xml_utf8.c_str(), err_buf.data(), err_buf.size()) != MAA_BACKEND_OK) {
                LogError << __FUNCTION__ << "| generic OpenVINO init failed:" << err_buf.data();
                m_status = Status::LoadFailed;
                return false;
            }
            m_cache_synced = true;
        }

        LogInfo << __FUNCTION__ << "| loaded generic OpenVINO backend from" << plugin_dir;
        m_status = Status::Ready;
        return true;
    }

    const auto manifest_abi = ov_plugin_detail::read_manifest_abi(manifest_path);
    if (!manifest_abi) {
        LogError << __FUNCTION__ << "| missing or invalid manifest.json in OpenVINO extension directory" << plugin_dir;
        m_status = Status::LoadFailed;
        return false;
    }
    if (*manifest_abi != static_cast<int>(MAA_OV_ABI_VERSION)) {
        LogError << __FUNCTION__ << "| OpenVINO extension ABI mismatch in manifest:" << *manifest_abi << "expected"
                 << MAA_OV_ABI_VERSION;
        m_status = Status::AbiMismatch;
        return false;
    }

    const auto plugin_bin = plugin_dir / ov_plugin_detail::PluginBinaryName;
#ifdef _WIN32
    // Legacy fallback. Generic extensions supply the same list in manifest.json
    // and are preloaded by BackendPlugin before the library is loaded.
    constexpr std::array<const wchar_t*, 7> kPreloadOrder {
        L"tbbbind_2_5.dll",
        L"tbb12.dll",
        L"openvino.dll",
        L"openvino_onnx_frontend.dll",
        L"openvino_intel_cpu_plugin.dll",
        L"openvino_intel_npu_compiler.dll",
        L"openvino_intel_npu_plugin.dll",
    };
    for (const wchar_t* dll : kPreloadOrder) {
        ov_plugin_detail::preload_dir_dll(plugin_dir / dll, m_preloaded_modules);
    }

    HMODULE mod = LoadLibraryExW(
        plugin_bin.wstring().c_str(),
        nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!mod) {
        LogError << __FUNCTION__ << "| failed to load" << plugin_bin << "err" << GetLastError();
        m_status = Status::LoadFailed;
        return false;
    }
    m_module = mod;
#elif defined(__linux__)
    void* mod = dlopen(plugin_bin.c_str(), RTLD_LAZY | RTLD_LOCAL);
    if (!mod) {
        LogError << __FUNCTION__ << "| failed to load" << plugin_bin << dlerror();
        m_status = Status::LoadFailed;
        return false;
    }
    m_module = mod;
#endif

    ov_plugin_detail::LegacyApi legacy;
    legacy.abi_version = ov_plugin_detail::load_symbol<decltype(legacy.abi_version)>(m_module, "maa_ov_abi_version");
    legacy.init = ov_plugin_detail::load_symbol<decltype(legacy.init)>(m_module, "maa_ov_init");
    legacy.shutdown = ov_plugin_detail::load_symbol<decltype(legacy.shutdown)>(m_module, "maa_ov_shutdown");
    legacy.probe = ov_plugin_detail::load_symbol<decltype(legacy.probe)>(m_module, "maa_ov_probe");
    legacy.npu_info = ov_plugin_detail::load_symbol<decltype(legacy.npu_info)>(m_module, "maa_ov_npu_info");
    legacy.npu_unavailable =
        ov_plugin_detail::load_symbol<decltype(legacy.npu_unavailable)>(m_module, "maa_ov_npu_unavailable");
    legacy.mark_npu_unavailable =
        ov_plugin_detail::load_symbol<decltype(legacy.mark_npu_unavailable)>(m_module, "maa_ov_mark_npu_unavailable");
    legacy.npu_lock_acquire =
        ov_plugin_detail::load_symbol<decltype(legacy.npu_lock_acquire)>(m_module, "maa_ov_npu_lock_acquire");
    legacy.npu_lock_release =
        ov_plugin_detail::load_symbol<decltype(legacy.npu_lock_release)>(m_module, "maa_ov_npu_lock_release");
    legacy.compile_static =
        ov_plugin_detail::load_symbol<decltype(legacy.compile_static)>(m_module, "maa_ov_compile_static");
    legacy.infer = ov_plugin_detail::load_symbol<decltype(legacy.infer)>(m_module, "maa_ov_infer");
    legacy.output_free = ov_plugin_detail::load_symbol<decltype(legacy.output_free)>(m_module, "maa_ov_output_free");
    legacy.release_model =
        ov_plugin_detail::load_symbol<decltype(legacy.release_model)>(m_module, "maa_ov_release_model");

    if (!legacy.abi_version || !legacy.init || !legacy.probe || !legacy.npu_unavailable ||
        !legacy.mark_npu_unavailable || !legacy.npu_lock_acquire || !legacy.npu_lock_release ||
        !legacy.compile_static || !legacy.infer || !legacy.output_free || !legacy.release_model) {
        LogError << __FUNCTION__ << "| missing required legacy C ABI symbols in" << plugin_bin;
        m_status = Status::LoadFailed;
        return false;
    }

    if (legacy.abi_version() != MAA_OV_ABI_VERSION) {
        LogError << __FUNCTION__ << "| OpenVINO extension ABI mismatch:" << legacy.abi_version() << "expected"
                 << MAA_OV_ABI_VERSION;
        m_status = Status::AbiMismatch;
        return false;
    }

    m_api = ov_plugin_detail::make_legacy_api(legacy);
    m_plugin_dir = plugin_dir;
    if (!UserDir.empty()) {
        const auto plugins_xml = plugin_dir / "plugins.xml"_p;
        std::error_code ec;
        const std::string xml_utf8 =
            std::filesystem::exists(plugins_xml, ec) ? utils::path_to_utf8_string(plugins_xml) : "";
        const std::string cache_utf8 = utils::path_to_utf8_string(UserDir.get() / "cache"_p / "openvino"_p);
        std::array<char, 512> err_buf {};
        if (m_api.init(cache_utf8.c_str(), xml_utf8.c_str(), err_buf.data(), err_buf.size()) != MAA_BACKEND_OK) {
            LogError << __FUNCTION__ << "| legacy maa_ov_init failed:" << err_buf.data();
            m_status = Status::LoadFailed;
            return false;
        }
        m_cache_synced = true;
    }

    LogInfo << __FUNCTION__ << "| loaded legacy OpenVINO extension from" << plugin_dir;
    m_status = Status::Ready;
    return true;
#endif
}

bool OpenVinoPlugin::is_npu_driver_outdated() const noexcept
{
#ifdef _WIN32
    // OpenVINO 2026.1 Windows NPU plugin recommends Intel NPU driver >= 32.0.100.4724 (packed 1004724).
    return m_npu_driver_version > 0 && m_npu_driver_version < 1'004'724;
#else
    return false;
#endif
}

bool OpenVinoPlugin::probe(OpenVINODevice device, const std::filesystem::path& model_path)
{
    if (!ensure_loaded() || !m_api.probe) {
        return false;
    }
    const char* dev_str = device == OpenVINODevice::NPU ? "NPU" : "CPU";
    const std::string model_utf8 = utils::path_to_utf8_string(model_path);
    std::array<char, 512> err_buf {};
    const bool ok = m_api.probe(dev_str, model_utf8.c_str(), err_buf.data(), err_buf.size()) == MAA_BACKEND_OK;
    if (ok) {
        if (device == OpenVINODevice::NPU && m_api.device_info) {
            MaaBackendDeviceInfo info {};
            std::array<char, 512> info_err {};
            if (m_api.device_info("NPU", &info, info_err.data(), info_err.size()) == MAA_BACKEND_OK) {
                std::lock_guard lock(m_mutex);
                m_npu_driver_version = info.driver_version;
                m_npu_device_name = info.name;
            }
            LogInfo << __FUNCTION__ << "| OpenVINO NPU available | device:" << m_npu_device_name
                    << "| driver_version:" << m_npu_driver_version;
            if (is_npu_driver_outdated()) {
                LogWarn << __FUNCTION__ << "| Intel NPU driver version" << m_npu_driver_version
                        << "is below recommended minimum 1004724 (32.0.100.4724) for OpenVINO 2026.1";
            }
        }
        else {
            LogInfo << __FUNCTION__ << "| OpenVINO" << dev_str << "available";
        }
    }
    else {
        LogWarn << __FUNCTION__ << "| OpenVINO" << dev_str << "unavailable |" << err_buf.data();
    }
    return ok;
}

bool OpenVinoPlugin::npu_unavailable()
{
    std::lock_guard lock(m_mutex);
    if (m_status != Status::Ready || !m_api.device_unavailable) {
        return false;
    }
    return m_api.device_unavailable("NPU") != 0;
}

void OpenVinoPlugin::mark_npu_unavailable(const char* reason)
{
    std::lock_guard lock(m_mutex);
    if (m_status == Status::Ready && m_api.mark_device_unavailable) {
        m_api.mark_device_unavailable("NPU", reason);
    }
    LogWarn << "OpenVINO NPU disabled for this process:" << (reason ? reason : "unknown");
}

MaaOvStatus OpenVinoPlugin::compile_static(
    const std::filesystem::path& model_path,
    std::string_view device,
    std::string_view cache_subdir,
    std::span<const int64_t> input_shape,
    MaaOvModelHandle& out_handle,
    std::string& exec_device,
    std::string& error)
{
    if (!ensure_loaded() || !m_api.session_create) {
        error = "OpenVINO extension not loaded";
        return MAA_OV_ERR_COMPILE_FAILED;
    }

    const std::string model_utf8 = utils::path_to_utf8_string(model_path);
    const std::string dev_str(device);
    const std::string subdir_str(cache_subdir);
    std::array<char, 256> exec_buf {};
    std::array<char, 512> err_buf {};

    const MaaBackendStatus st = m_api.session_create(
        model_utf8.c_str(),
        dev_str.c_str(),
        subdir_str.c_str(),
        input_shape.data(),
        input_shape.size(),
        &out_handle,
        exec_buf.data(),
        exec_buf.size(),
        err_buf.data(),
        err_buf.size());
    exec_device = exec_buf.data();
    error = err_buf.data();
    return st;
}

MaaOvStatus OpenVinoPlugin::infer(
    MaaOvModelHandle handle,
    std::span<const float> input_data,
    std::span<const int64_t> input_shape,
    OutputBuffer& output_buf,
    bool caller_holds_npu_lock,
    std::string& error)
{
    if (!ensure_loaded() || !m_api.session_infer) {
        error = "OpenVINO extension not loaded";
        return MAA_OV_ERR_INFER_FAILED;
    }

    const MaaOvTensorView in_view {
        .data = input_data.data(),
        .element_count = input_data.size(),
        .shape = input_shape.data(),
        .rank = input_shape.size(),
    };
    std::array<char, 512> err_buf {};
    const MaaBackendStatus st = m_api.session_infer(
        handle,
        &in_view,
        output_buf.raw(),
        caller_holds_npu_lock ? 1 : 0,
        err_buf.data(),
        err_buf.size());
    error = err_buf.data();
    return st;
}

void OpenVinoPlugin::release_model(MaaOvModelHandle handle, bool abandon_if_npu)
{
    if (handle == 0) {
        return;
    }
    if (m_api.session_release) {
        m_api.session_release(handle, abandon_if_npu ? 1 : 0);
    }
}

} // namespace asst
