#include "OpenVinoPlugin.h"

#include <array>
#include <fstream>
#include <string>
#include <system_error>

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

} // namespace asst::ov_plugin_detail

namespace asst
{

OpenVinoPlugin::OutputBuffer::~OutputBuffer()
{
    auto& plugin = OpenVinoPlugin::instance();
    if (plugin.m_output_free != nullptr) {
        plugin.m_output_free(&m_buf);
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
        if (plugin.m_output_free != nullptr) {
            plugin.m_output_free(&m_buf);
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
    if (!plugin.ensure_loaded() || plugin.m_npu_lock_acquire == nullptr) {
        return;
    }
    const MaaOvStatus st = plugin.m_npu_lock_acquire(timeout_ms);
    if (st == MAA_OV_OK) {
        m_locked = true;
    }
    else {
        m_timed_out = true;
        LogError << __FUNCTION__ << "| failed to acquire OpenVINO NPU lock, status" << static_cast<int>(st);
    }
}

OpenVinoPlugin::NpuLockGuard::~NpuLockGuard()
{
    if (m_locked) {
        auto& plugin = OpenVinoPlugin::instance();
        if (plugin.m_npu_lock_release != nullptr) {
            plugin.m_npu_lock_release();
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
    if (m_init == nullptr || m_cache_synced || UserDir.empty()) {
        return;
    }
    using namespace asst::utils::path_literals;
    const auto cache_root = UserDir.get() / "cache"_p / "openvino"_p;
    const auto plugins_xml = m_plugin_dir / "plugins.xml"_p;
    const std::string cache_utf8 = utils::path_to_utf8_string(cache_root);
    std::error_code ec;
    const std::string xml_utf8 =
        std::filesystem::exists(plugins_xml, ec) ? utils::path_to_utf8_string(plugins_xml) : "";
    if (m_init(cache_utf8.c_str(), xml_utf8.c_str()) != 0) {
        m_cache_synced = true;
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

    const auto manifest_abi = ov_plugin_detail::read_manifest_abi(plugin_dir / "manifest.json"_p);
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
    // Preload OpenVINO runtime and plugin DLLs from extensions/openvino so
    // ov::Core finds the already-loaded handles without modifying BaseDir or
    // process-wide DLL search flags.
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

    m_abi_version = ov_plugin_detail::load_symbol<FnAbiVersion>(m_module, "maa_ov_abi_version");
    m_init = ov_plugin_detail::load_symbol<FnInit>(m_module, "maa_ov_init");
    m_shutdown = ov_plugin_detail::load_symbol<FnShutdown>(m_module, "maa_ov_shutdown");
    m_probe = ov_plugin_detail::load_symbol<FnProbe>(m_module, "maa_ov_probe");
    m_npu_info = ov_plugin_detail::load_symbol<FnNpuInfo>(m_module, "maa_ov_npu_info");
    m_npu_unavailable = ov_plugin_detail::load_symbol<FnNpuUnavailable>(m_module, "maa_ov_npu_unavailable");
    m_mark_npu_unavailable =
        ov_plugin_detail::load_symbol<FnMarkNpuUnavailable>(m_module, "maa_ov_mark_npu_unavailable");
    m_npu_lock_acquire = ov_plugin_detail::load_symbol<FnNpuLockAcquire>(m_module, "maa_ov_npu_lock_acquire");
    m_npu_lock_release = ov_plugin_detail::load_symbol<FnNpuLockRelease>(m_module, "maa_ov_npu_lock_release");
    m_compile_static = ov_plugin_detail::load_symbol<FnCompileStatic>(m_module, "maa_ov_compile_static");
    m_infer = ov_plugin_detail::load_symbol<FnInfer>(m_module, "maa_ov_infer");
    m_output_free = ov_plugin_detail::load_symbol<FnOutputFree>(m_module, "maa_ov_output_free");
    m_release_model = ov_plugin_detail::load_symbol<FnReleaseModel>(m_module, "maa_ov_release_model");

    if (!m_abi_version || !m_init || !m_probe || !m_npu_unavailable || !m_mark_npu_unavailable || !m_npu_lock_acquire ||
        !m_npu_lock_release || !m_compile_static || !m_infer || !m_output_free || !m_release_model) {
        LogError << __FUNCTION__ << "| missing required C ABI symbols in" << plugin_bin;
        m_status = Status::LoadFailed;
        return false;
    }

    const uint32_t loaded_abi = m_abi_version();
    if (loaded_abi != MAA_OV_ABI_VERSION) {
        LogError << __FUNCTION__ << "| OpenVINO extension ABI mismatch:" << loaded_abi << "expected"
                 << MAA_OV_ABI_VERSION;
        m_status = Status::AbiMismatch;
        return false;
    }

    m_plugin_dir = plugin_dir;
    const auto plugins_xml = plugin_dir / "plugins.xml"_p;
    std::error_code ec;
    const std::string xml_utf8 =
        std::filesystem::exists(plugins_xml, ec) ? utils::path_to_utf8_string(plugins_xml) : "";
    std::string cache_utf8;
    if (!UserDir.empty()) {
        cache_utf8 = utils::path_to_utf8_string(UserDir.get() / "cache"_p / "openvino"_p);
        m_cache_synced = true;
    }
    if (m_init(cache_utf8.c_str(), xml_utf8.c_str()) == 0) {
        LogError << __FUNCTION__ << "| maa_ov_init failed";
        m_status = Status::LoadFailed;
        return false;
    }

    LogInfo << __FUNCTION__ << "| loaded OpenVINO extension from" << plugin_dir;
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
    if (!ensure_loaded() || m_probe == nullptr) {
        return false;
    }
    const char* dev_str = device == OpenVINODevice::NPU ? "NPU" : "CPU";
    const std::string model_utf8 = utils::path_to_utf8_string(model_path);
    const bool ok = m_probe(dev_str, model_utf8.c_str()) != 0;
    if (ok) {
        if (device == OpenVINODevice::NPU && m_npu_info != nullptr) {
            uint32_t drv_ver = 0;
            std::array<char, 256> name_buf {};
            if (m_npu_info(&drv_ver, name_buf.data(), name_buf.size()) != 0) {
                std::lock_guard lock(m_mutex);
                m_npu_driver_version = drv_ver;
                m_npu_device_name = name_buf.data();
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
        LogWarn << __FUNCTION__ << "| OpenVINO" << dev_str << "unavailable";
    }
    return ok;
}

bool OpenVinoPlugin::npu_unavailable()
{
    std::lock_guard lock(m_mutex);
    if (m_status != Status::Ready || m_npu_unavailable == nullptr) {
        return false;
    }
    return m_npu_unavailable() != 0;
}

void OpenVinoPlugin::mark_npu_unavailable(const char* reason)
{
    std::lock_guard lock(m_mutex);
    if (m_status == Status::Ready && m_mark_npu_unavailable != nullptr) {
        m_mark_npu_unavailable(reason);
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
    if (!ensure_loaded() || m_compile_static == nullptr) {
        error = "OpenVINO extension not loaded";
        return MAA_OV_ERR_COMPILE_FAILED;
    }

    const std::string model_utf8 = utils::path_to_utf8_string(model_path);
    const std::string dev_str(device);
    const std::string subdir_str(cache_subdir);
    std::array<char, 256> exec_buf {};
    std::array<char, 512> err_buf {};

    const MaaOvStatus st = m_compile_static(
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
    if (!ensure_loaded() || m_infer == nullptr) {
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
    const MaaOvStatus st =
        m_infer(handle, &in_view, output_buf.raw(), caller_holds_npu_lock ? 1 : 0, err_buf.data(), err_buf.size());
    error = err_buf.data();
    return st;
}

void OpenVinoPlugin::release_model(MaaOvModelHandle handle, bool abandon_if_npu)
{
    if (handle == 0) {
        return;
    }
    if (m_release_model != nullptr) {
        m_release_model(handle, abandon_if_npu ? 1 : 0);
    }
}

} // namespace asst
