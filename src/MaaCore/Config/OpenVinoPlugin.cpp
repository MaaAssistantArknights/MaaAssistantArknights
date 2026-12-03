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
#elif defined(__linux__)
constexpr const char* PluginBinaryName = "libMaaOpenVino.so";
#endif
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
            return asst::utils::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2);
    }
#elif defined(__linux__)
    Dl_info info {};
    if (dladdr(reinterpret_cast<const void*>(&OpenVinoPlugin::instance), &info) && info.dli_fname) {
        return asst::utils::path(std::string(info.dli_fname)).parent_path();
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

bool OpenVinoPlugin::has_capability(MaaBackendCapabilities cap)
{
    std::lock_guard lock(m_mutex);
    if (!ensure_loaded_locked() || !m_backend) {
        return false;
    }
    // BackendPlugin::load rejects a runtime capability set that differs from the manifest, so the manifest is
    // already the value maa_backend_capabilities() returned.
    return (m_backend->manifest().capabilities & cap) != 0;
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
    if (m_status == Status::LoadFailed) {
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

    auto backend = std::make_unique<BackendPlugin>();
    std::string load_error;
    if (!backend->load(plugin_dir, "openvino", load_error)) {
        LogError << __FUNCTION__ << "| failed to load OpenVINO backend:" << load_error;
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
            LogError << __FUNCTION__ << "| OpenVINO backend init failed:" << err_buf.data();
            m_status = Status::LoadFailed;
            return false;
        }
        m_cache_synced = true;
    }

    LogInfo << __FUNCTION__ << "| loaded OpenVINO backend from" << plugin_dir;
    m_status = Status::Ready;
    return true;
#endif
}

bool OpenVinoPlugin::is_npu_driver_outdated_locked() const noexcept
{
#ifdef _WIN32
    // OpenVINO 2026.1 Windows NPU plugin recommends Intel NPU driver >= 32.0.100.4724 (packed 1004724).
    return m_npu_driver_version > 0 && m_npu_driver_version < 1'004'724;
#else
    return false;
#endif
}

uint32_t OpenVinoPlugin::npu_driver_version() const
{
    std::lock_guard lock(m_mutex);
    return m_npu_driver_version;
}

std::string OpenVinoPlugin::npu_device_name() const
{
    std::lock_guard lock(m_mutex);
    return m_npu_device_name;
}

bool OpenVinoPlugin::is_npu_driver_outdated() const
{
    std::lock_guard lock(m_mutex);
    return is_npu_driver_outdated_locked();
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
            std::string npu_name;
            uint32_t npu_driver = 0;
            bool npu_outdated = false;
            if (m_api.device_info("NPU", &info, info_err.data(), info_err.size()) == MAA_BACKEND_OK) {
                std::lock_guard lock(m_mutex);
                m_npu_driver_version = info.driver_version;
                m_npu_device_name = info.name;
                npu_name = m_npu_device_name;
                npu_driver = m_npu_driver_version;
                npu_outdated = is_npu_driver_outdated_locked();
            }
            else {
                std::lock_guard lock(m_mutex);
                npu_name = m_npu_device_name;
                npu_driver = m_npu_driver_version;
                npu_outdated = is_npu_driver_outdated_locked();
            }
            LogInfo << __FUNCTION__ << "| OpenVINO NPU available | device:" << npu_name
                    << "| driver_version:" << npu_driver;
            if (npu_outdated) {
                LogWarn << __FUNCTION__ << "| Intel NPU driver version" << npu_driver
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

MaaBackendStatus OpenVinoPlugin::compile_static(
    const std::filesystem::path& model_path,
    std::string_view device,
    std::string_view cache_subdir,
    std::span<const int64_t> input_shape,
    MaaBackendSessionHandle& out_handle,
    std::string& exec_device,
    std::string& error)
{
    if (!ensure_loaded() || !m_api.session_create) {
        error = "OpenVINO extension not loaded";
        return MAA_BACKEND_ERR_COMPILE_FAILED;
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

MaaBackendStatus OpenVinoPlugin::infer(
    MaaBackendSessionHandle handle,
    std::span<const float> input_data,
    std::span<const int64_t> input_shape,
    OutputBuffer& output_buf,
    bool caller_holds_npu_lock,
    std::string& error)
{
    if (!ensure_loaded() || !m_api.session_infer) {
        error = "OpenVINO extension not loaded";
        return MAA_BACKEND_ERR_INFER_FAILED;
    }

    const MaaBackendTensorView in_view {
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

void OpenVinoPlugin::release_model(MaaBackendSessionHandle handle, bool abandon_if_npu)
{
    if (handle == 0) {
        return;
    }
    if (m_api.session_release) {
        m_api.session_release(handle, abandon_if_npu ? 1 : 0);
    }
}

} // namespace asst
