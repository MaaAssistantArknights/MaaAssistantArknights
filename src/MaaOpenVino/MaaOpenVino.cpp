#include "MaaOpenVinoRuntime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <openvino/openvino.hpp>
#include <openvino/runtime/intel_npu/properties.hpp>

namespace maa_openvino_detail
{

constexpr size_t MaxAbandonedNpuModels = 64;
constexpr uint32_t DefaultNpuLockTimeoutMs = 60'000;
constexpr auto ProbeTimeout = std::chrono::seconds(5);

struct CompiledEntry
{
    std::mutex infer_mutex;
    ov::CompiledModel model;
    ov::InferRequest request;
    // Dynamic dimensions are allowed only on CPU; NPU compiles a fully static shape.
    ov::PartialShape input_shape;
    std::vector<int64_t> resolved_shape;
    std::string metadata_json = "{}";
    bool is_npu = false;
};

struct RuntimeState
{
    std::mutex init_mutex;
    uint32_t init_ref_count = 0;

    std::mutex core_mutex;
    std::unique_ptr<ov::Core> core;
    std::filesystem::path cache_root;
    std::filesystem::path plugins_xml;

    std::timed_mutex npu_mutex;
    std::mutex npu_owner_mutex;
    bool npu_explicit_locked = false;
    std::thread::id npu_lock_owner;
    std::atomic<bool> npu_unavailable { false };

    std::mutex models_mutex;
    uint64_t next_handle = 1;
    std::unordered_map<MaaBackendSessionHandle, std::shared_ptr<CompiledEntry>> models;

    std::mutex leak_mutex;
    std::vector<std::shared_ptr<CompiledEntry>> abandoned;

    std::mutex probe_cache_mutex;
    std::unordered_map<std::string, bool> probe_cache;
    std::mutex cpu_probe_mutex;
    std::mutex npu_probe_mutex;

    std::mutex probe_threads_mutex;
    std::vector<std::thread> probe_threads;

    bool npu_info_queried = false;
    uint32_t npu_driver_version = 0;
    std::string npu_device_name;
};

RuntimeState& state()
{
    // Allocate intentionally with non-destroying singleton storage so abandoned NPU handles
    // (when an NPU fault prevented teardown) never run OpenVINO/TBB destructors inside FreeLibrary Loader Lock.
    static auto* instance = new RuntimeState();
    return *instance;
}

std::filesystem::path path_from_utf8(const char* utf8)
{
    if (!utf8 || utf8[0] == '\0') {
        return {};
    }
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8)));
}

std::string utf8_from_path(const std::filesystem::path& path)
{
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool is_safe_cache_subdir(const char* utf8)
{
    if (!utf8 || utf8[0] == '\0') {
        return true;
    }
    const std::string_view raw(utf8);
    if (raw.starts_with('/') || raw.starts_with('\\')) {
        return false;
    }
    const auto path = path_from_utf8(utf8);
    if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory()) {
        return false;
    }
    for (const auto& component : path) {
        const std::string part = component.string();
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
    }
    return true;
}

std::string probe_cache_key(const std::string& device, const std::filesystem::path& model_path)
{
    return device + "|" + utf8_from_path(model_path.lexically_normal());
}

void write_cstr(char* buf, size_t cap, std::string_view text)
{
    if (!buf || cap == 0) {
        return;
    }
    const size_t copy_len = std::min(cap - 1, text.size());
    if (copy_len > 0) {
        std::memcpy(buf, text.data(), copy_len);
    }
    buf[copy_len] = '\0';
}

bool device_is_npu(std::string_view device) noexcept
{
    return device.starts_with("NPU");
}

std::string json_escape(std::string_view input)
{
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (ch < 0x20) {
                char buf[8] {};
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                out += buf;
            }
            else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

std::string extract_metadata_json(const ov::Model& model)
{
    if (!model.has_rt_info("framework")) {
        return "{}";
    }
    std::string json = "{";
    bool first = true;
    try {
        const auto& fw_map = model.get_rt_info<ov::AnyMap>("framework");
        for (const auto& [key, val] : fw_map) {
            std::string str_val;
            try {
                str_val = val.as<std::string>();
            }
            catch (...) {
                continue;
            }
            if (!first) {
                json += ',';
            }
            first = false;
            json += '"';
            json += json_escape(key);
            json += "\":\"";
            json += json_escape(str_val);
            json += '"';
        }
    }
    catch (...) {
        return "{}";
    }
    json += '}';
    return json;
}

ov::Core& ensure_core_locked(RuntimeState& st)
{
    if (!st.core) {
        std::error_code ec;
        if (!st.plugins_xml.empty() && std::filesystem::exists(st.plugins_xml, ec)) {
            st.core = std::make_unique<ov::Core>(utf8_from_path(st.plugins_xml));
        }
        else {
            st.core = std::make_unique<ov::Core>();
        }
    }
    return *st.core;
}

template <typename T>
bool read_property_opt(const ov::Core& core, const std::string& device, const char* key, T& out) noexcept
{
    try {
        out = core.get_property(device, key).as<T>();
        return true;
    }
    catch (...) {
        return false;
    }
}

void query_npu_info_locked(RuntimeState& st)
{
    if (st.npu_info_queried) {
        return;
    }
    st.npu_info_queried = true;
    try {
        auto& core = ensure_core_locked(st);
        const auto devices = core.get_available_devices();
        if (std::find_if(devices.begin(), devices.end(), [](const std::string& d) { return device_is_npu(d); }) ==
            devices.end()) {
            return;
        }
        if (!read_property_opt(core, "NPU", ov::device::full_name.name(), st.npu_device_name)) {
            st.npu_device_name.clear();
        }
        uint32_t ver_num = 0;
        if (read_property_opt(core, "NPU", ov::intel_npu::driver_version.name(), ver_num)) {
            st.npu_driver_version = ver_num;
            return;
        }
        std::string ver_str;
        if (read_property_opt(core, "NPU", ov::intel_npu::driver_version.name(), ver_str)) {
            st.npu_driver_version = static_cast<uint32_t>(std::strtoul(ver_str.c_str(), nullptr, 10));
        }
        else {
            st.npu_driver_version = 0;
        }
    }
    catch (...) {
        // Best-effort diagnostic query; keep default values if driver query fails.
    }
}

std::string any_to_string(const ov::Any& value)
{
    if (value.is<std::string>()) {
        return value.as<std::string>();
    }
    if (value.is<std::vector<std::string>>()) {
        std::string joined;
        for (const auto& item : value.as<std::vector<std::string>>()) {
            if (!joined.empty()) {
                joined += ",";
            }
            joined += item;
        }
        return joined;
    }
    try {
        return value.as<std::string>();
    }
    catch (...) {
        return "?";
    }
}

std::string query_exec_device_summary(ov::Core& core, const ov::CompiledModel& compiled, const std::string& device)
{
    std::string execution;
    try {
        execution = any_to_string(compiled.get_property("EXECUTION_DEVICES"));
    }
    catch (const std::exception& e) {
        execution = std::string("unknown: ") + e.what();
    }

    std::string full_name;
    if (!read_property_opt(core, device, "FULL_DEVICE_NAME", full_name)) {
        full_name = "?";
    }
    return execution + " [" + full_name + "]";
}

ov::AnyMap build_compile_props(const RuntimeState& st, const char* cache_subdir_utf8, [[maybe_unused]] bool npu)
{
    ov::AnyMap props;
    props.emplace(ov::hint::performance_mode(ov::hint::PerformanceMode::LATENCY));
#ifdef _WIN32
    // OpenVINO 2026.1 retains a handle per NPU cache import on Windows.
    // Leave caching to the driver, including for capability probes.
    if (npu) {
        return props;
    }
#endif
    if (!st.cache_root.empty() && cache_subdir_utf8 && cache_subdir_utf8[0] != '\0' &&
        is_safe_cache_subdir(cache_subdir_utf8)) {
        const auto subdir = st.cache_root / path_from_utf8(cache_subdir_utf8);
        std::error_code ec;
        std::filesystem::create_directories(subdir, ec);
        if (!ec) {
            props.emplace(ov::cache_dir(utf8_from_path(subdir)));
        }
    }
    return props;
}

void abandon_compiled_entry(RuntimeState& st, std::shared_ptr<CompiledEntry> entry)
{
    if (!entry) {
        return;
    }
    std::lock_guard lock(st.leak_mutex);
    if (st.abandoned.size() >= MaxAbandonedNpuModels) {
        st.npu_unavailable.store(true, std::memory_order_relaxed);
    }
    st.abandoned.push_back(std::move(entry));
}

bool run_probe_sync(RuntimeState& st, const std::string& device, const std::filesystem::path& model_path)
{
    const bool npu = device_is_npu(device);
    if (npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
        return false;
    }

    std::unique_lock<std::timed_mutex> npu_lock(st.npu_mutex, std::defer_lock);
    if (npu && !npu_lock.try_lock()) {
        return false;
    }

    try {
        std::filesystem::path plugins_xml;
        ov::AnyMap props;
        {
            std::lock_guard core_lock(st.core_mutex);
            plugins_xml = st.plugins_xml;
            props = build_compile_props(st, "onnx", npu);
        }

        // Use a standalone ov::Core for model compile probe so a timed-out probe never holds st.core_mutex.
        std::error_code ec;
        std::unique_ptr<ov::Core> probe_core;
        if (!plugins_xml.empty() && std::filesystem::exists(plugins_xml, ec)) {
            probe_core = std::make_unique<ov::Core>(utf8_from_path(plugins_xml));
        }
        else {
            probe_core = std::make_unique<ov::Core>();
        }

        const auto devices = probe_core->get_available_devices();
        const bool listed = std::any_of(devices.begin(), devices.end(), [&](const std::string& d) {
            return d == device || d.starts_with(device + ".");
        });
        if (!listed || model_path.empty()) {
            return listed;
        }

        auto model = probe_core->read_model(utf8_from_path(model_path));
        if (!model || model->inputs().empty()) {
            return false;
        }
        if (model->inputs().size() == 1) {
            const auto pshape = model->input(0).get_partial_shape();
            if (pshape.rank().is_static()) {
                const size_t nrank = static_cast<size_t>(pshape.rank().get_length());
                ov::PartialShape target;
                target.reserve(nrank);
                bool reshaped = false;
                for (size_t i = 0; i < nrank; ++i) {
                    if (pshape[static_cast<int64_t>(i)].is_static()) {
                        target.push_back(pshape[static_cast<int64_t>(i)]);
                    }
                    else if (i == 0) {
                        target.push_back(ov::Dimension(1));
                        reshaped = true;
                    }
                    else {
                        target.push_back(pshape[static_cast<int64_t>(i)]);
                    }
                }
                if (reshaped && target.is_static()) {
                    model->reshape({ { model->input(0).get_any_name(), target } });
                }
            }
        }

        auto compiled = probe_core->compile_model(model, device, props);
        auto request = compiled.create_infer_request();
        if (model->inputs().size() == 1) {
            const auto resolved = model->input(0).get_partial_shape();
            if (resolved.is_static()) {
                const ov::Shape shape = resolved.get_shape();
                size_t elems = 1;
                for (size_t d : shape) {
                    elems *= d;
                }
                if (elems > 0) {
                    std::vector<float> zeros(elems, 0.0F);
                    ov::Tensor input_tensor(ov::element::f32, shape, zeros.data());
                    request.set_input_tensor(input_tensor);
                    request.infer();
                }
            }
        }
        return true;
    }
    catch (...) {
        return false;
    }
}

} // namespace maa_openvino_detail

namespace maa_openvino_runtime
{

int32_t init(const char* cache_root_utf8, const char* plugins_xml_utf8)
{
    try {
        auto& st = maa_openvino_detail::state();
        std::lock_guard init_lock(st.init_mutex);
        std::lock_guard core_lock(st.core_mutex);
        if (cache_root_utf8 && cache_root_utf8[0] != '\0') {
            auto cache_dir = maa_openvino_detail::path_from_utf8(cache_root_utf8);
            std::error_code ec;
            std::filesystem::create_directories(cache_dir, ec);
            if (!ec && st.cache_root.empty()) {
                st.cache_root = std::move(cache_dir);
            }
        }
        if (plugins_xml_utf8 && plugins_xml_utf8[0] != '\0' && st.plugins_xml.empty()) {
            st.plugins_xml = maa_openvino_detail::path_from_utf8(plugins_xml_utf8);
        }
        (void)maa_openvino_detail::ensure_core_locked(st);
        ++st.init_ref_count;
        return 1;
    }
    catch (...) {
        return 0;
    }
}

void shutdown(void)
{
    try {
        auto& st = maa_openvino_detail::state();
        std::lock_guard init_lock(st.init_mutex);
        if (st.init_ref_count > 1) {
            --st.init_ref_count;
            return;
        }
        st.init_ref_count = 0;

        std::vector<std::thread> probe_threads;
        {
            std::lock_guard lock(st.probe_threads_mutex);
            probe_threads.swap(st.probe_threads);
        }
        for (auto& thread : probe_threads) {
            if (thread.joinable()) {
                thread.join();
            }
        }

        {
            std::lock_guard lock(st.models_mutex);
            st.models.clear();
            st.next_handle = 1;
        }

        bool has_abandoned = false;
        {
            std::lock_guard lock(st.leak_mutex);
            has_abandoned = !st.abandoned.empty();
        }
        {
            std::lock_guard lock(st.core_mutex);
            // If NPU handles were intentionally leaked after a hardware/driver fault, keep ov::Core alive
            // so plugin state is not destroyed underneath abandoned CompiledModel/InferRequest objects.
            if (!has_abandoned) {
                st.core.reset();
            }
            st.cache_root.clear();
            st.plugins_xml.clear();
            st.npu_info_queried = false;
            st.npu_driver_version = 0;
            st.npu_device_name.clear();
        }
        {
            std::lock_guard lock(st.probe_cache_mutex);
            st.probe_cache.clear();
        }
        if (!has_abandoned) {
            st.npu_unavailable.store(false, std::memory_order_relaxed);
        }
    }
    catch (...) {
        // No exception may cross the C ABI boundary.
    }
}

int32_t probe(const char* device_utf8, const char* probe_model_utf8)
{
    try {
        if (!device_utf8 || device_utf8[0] == '\0' || !probe_model_utf8 || probe_model_utf8[0] == '\0') {
            return 0;
        }

        auto& st = maa_openvino_detail::state();
        const std::string device(device_utf8);
        const bool npu = maa_openvino_detail::device_is_npu(device);
        if (npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
            return 0;
        }

        const auto model_path = maa_openvino_detail::path_from_utf8(probe_model_utf8);
        std::error_code ec;
        if (!std::filesystem::exists(model_path, ec)) {
            return 0;
        }
        const std::string cache_key = maa_openvino_detail::probe_cache_key(device, model_path);

        {
            std::lock_guard cache_lock(st.probe_cache_mutex);
            if (const auto iter = st.probe_cache.find(cache_key); iter != st.probe_cache.end()) {
                return iter->second ? 1 : 0;
            }
        }

        // Serialize probes per device only: the GUI probes CPU and NPU in parallel
        // with one shared deadline, so a slow CPU probe must not delay the NPU probe.
        std::mutex& device_probe_mutex = npu ? st.npu_probe_mutex : st.cpu_probe_mutex;
        std::lock_guard probe_guard(device_probe_mutex);
        {
            std::lock_guard cache_lock(st.probe_cache_mutex);
            if (const auto iter = st.probe_cache.find(cache_key); iter != st.probe_cache.end()) {
                return iter->second ? 1 : 0;
            }
        }

        // Run probe asynchronously under a bounded 5s deadline to prevent hung drivers from blocking startup.
        auto done = std::make_shared<std::promise<bool>>();
        auto fut = done->get_future();
        std::thread worker([done, &st, device, model_path]() {
            bool ok = false;
            try {
                ok = maa_openvino_detail::run_probe_sync(st, device, model_path);
            }
            catch (...) {
                ok = false;
            }
            try {
                done->set_value(ok);
            }
            catch (...) {
                // The future may already have been abandoned after a probe timeout.
            }
        });

        if (fut.wait_for(maa_openvino_detail::ProbeTimeout) == std::future_status::ready) {
            try {
                if (worker.joinable()) {
                    worker.join();
                }
            }
            catch (...) {
                if (worker.joinable()) {
                    std::lock_guard threads_lock(st.probe_threads_mutex);
                    st.probe_threads.emplace_back(std::move(worker));
                }
                return 0;
            }
            const bool result = fut.get();
            {
                std::lock_guard cache_lock(st.probe_cache_mutex);
                st.probe_cache[cache_key] = result;
            }
            return result ? 1 : 0;
        }

        // Worker timed out inside OpenVINO driver. Keep it joinable in RuntimeState
        // so shutdown can join before the library is unloaded; never detach.
        if (worker.joinable()) {
            std::lock_guard threads_lock(st.probe_threads_mutex);
            st.probe_threads.emplace_back(std::move(worker));
        }
        if (npu) {
            st.npu_unavailable.store(true, std::memory_order_relaxed);
        }
        {
            std::lock_guard cache_lock(st.probe_cache_mutex);
            st.probe_cache[cache_key] = false;
        }
        return 0;
    }
    catch (...) {
        return 0;
    }
}

int32_t npu_info(uint32_t* out_driver_version, char* name_buf, size_t name_cap)
{
    try {
        auto& st = maa_openvino_detail::state();
        std::lock_guard core_lock(st.core_mutex);
        maa_openvino_detail::query_npu_info_locked(st);
        if (out_driver_version) {
            *out_driver_version = st.npu_driver_version;
        }
        maa_openvino_detail::write_cstr(name_buf, name_cap, st.npu_device_name);
        return (st.npu_driver_version > 0 || !st.npu_device_name.empty()) ? 1 : 0;
    }
    catch (...) {
        if (out_driver_version) {
            *out_driver_version = 0;
        }
        maa_openvino_detail::write_cstr(name_buf, name_cap, "");
        return 0;
    }
}

int32_t npu_unavailable(void)
{
    try {
        return maa_openvino_detail::state().npu_unavailable.load(std::memory_order_relaxed) ? 1 : 0;
    }
    catch (...) {
        return 1;
    }
}

void mark_npu_unavailable(const char* /*reason_utf8*/)
{
    try {
        maa_openvino_detail::state().npu_unavailable.store(true, std::memory_order_relaxed);
    }
    catch (...) {
        // No exception may cross the C ABI boundary.
    }
}

MaaBackendStatus npu_lock_acquire(uint32_t timeout_ms)
{
    try {
        auto& st = maa_openvino_detail::state();
        if (st.npu_unavailable.load(std::memory_order_relaxed)) {
            return MAA_BACKEND_ERR_DEVICE_DISABLED;
        }
        const uint32_t wait_ms = timeout_ms > 0 ? timeout_ms : maa_openvino_detail::DefaultNpuLockTimeoutMs;
        if (!st.npu_mutex.try_lock_for(std::chrono::milliseconds(wait_ms))) {
            st.npu_unavailable.store(true, std::memory_order_relaxed);
            return MAA_BACKEND_ERR_LOCK_TIMEOUT;
        }
        {
            std::lock_guard owner_lock(st.npu_owner_mutex);
            st.npu_explicit_locked = true;
            st.npu_lock_owner = std::this_thread::get_id();
        }
        return MAA_BACKEND_OK;
    }
    catch (...) {
        return MAA_BACKEND_ERR_LOCK_TIMEOUT;
    }
}

void npu_lock_release(void)
{
    try {
        auto& st = maa_openvino_detail::state();
        bool should_unlock = false;
        {
            std::lock_guard owner_lock(st.npu_owner_mutex);
            if (st.npu_explicit_locked && st.npu_lock_owner == std::this_thread::get_id()) {
                st.npu_explicit_locked = false;
                st.npu_lock_owner = {};
                should_unlock = true;
            }
        }
        if (should_unlock) {
            st.npu_mutex.unlock();
        }
    }
    catch (...) {
        // No exception may cross the C ABI boundary.
    }
}

MaaBackendStatus compile_static(
    const char* model_path_utf8,
    const char* device_utf8,
    const char* cache_subdir_utf8,
    const int64_t* input_shape,
    size_t rank,
    MaaBackendSessionHandle* out_handle,
    char* exec_device_buf,
    size_t exec_device_cap,
    char* err_buf,
    size_t err_cap)
{
    try {
        if (!model_path_utf8 || !device_utf8 || !out_handle || ((input_shape == nullptr) != (rank == 0))) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "invalid arguments to OpenVINO compile_static");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        *out_handle = 0;
        if (!maa_openvino_detail::is_safe_cache_subdir(cache_subdir_utf8)) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "cache_subdir must be a relative path without traversal");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        auto& st = maa_openvino_detail::state();
        const std::string device(device_utf8);
        const bool is_npu = maa_openvino_detail::device_is_npu(device);

        if (is_npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "NPU is disabled for this process");
            return MAA_BACKEND_ERR_DEVICE_DISABLED;
        }

        ov::PartialShape explicit_shape;
        std::vector<int64_t> explicit_resolved;
        if (rank > 0) {
            explicit_shape.reserve(rank);
            explicit_resolved.reserve(rank);
            for (size_t i = 0; i < rank; ++i) {
                if (input_shape[i] < 0) {
                    maa_openvino_detail::write_cstr(err_buf, err_cap, "input shape dimensions must be non-negative");
                    return MAA_BACKEND_ERR_INVALID_ARG;
                }
                explicit_resolved.push_back(input_shape[i]);
                explicit_shape.push_back(
                    input_shape[i] == 0 ? ov::Dimension::dynamic() : ov::Dimension(input_shape[i]));
            }
        }

        std::unique_lock<std::timed_mutex> npu_lock(st.npu_mutex, std::defer_lock);
        if (is_npu) {
            if (!npu_lock.try_lock_for(std::chrono::milliseconds(maa_openvino_detail::DefaultNpuLockTimeoutMs))) {
                st.npu_unavailable.store(true, std::memory_order_relaxed);
                maa_openvino_detail::write_cstr(err_buf, err_cap, "timed out waiting for NPU lock during compile");
                return MAA_BACKEND_ERR_LOCK_TIMEOUT;
            }
        }

        auto entry = std::make_shared<maa_openvino_detail::CompiledEntry>();
        entry->is_npu = is_npu;

        try {
            std::string summary;
            {
                std::lock_guard core_lock(st.core_mutex);
                auto& core = maa_openvino_detail::ensure_core_locked(st);
                const auto props = maa_openvino_detail::build_compile_props(st, cache_subdir_utf8, is_npu);
                const auto model_path = maa_openvino_detail::path_from_utf8(model_path_utf8);
                auto model = core.read_model(maa_openvino_detail::utf8_from_path(model_path));
                if (!model || model->inputs().empty()) {
                    maa_openvino_detail::write_cstr(err_buf, err_cap, "model has no inputs");
                    return MAA_BACKEND_ERR_COMPILE_FAILED;
                }

                entry->metadata_json = maa_openvino_detail::extract_metadata_json(*model);
                const ov::PartialShape native_shape = model->input(0).get_partial_shape();

                if (rank > 0) {
                    entry->input_shape = std::move(explicit_shape);
                    entry->resolved_shape = std::move(explicit_resolved);
                    if (model->inputs().size() == 1 && native_shape != entry->input_shape) {
                        model->reshape({ { model->input(0).get_any_name(), entry->input_shape } });
                    }
                }
                else {
                    if (!native_shape.rank().is_static()) {
                        maa_openvino_detail::write_cstr(err_buf, err_cap, "model input rank is dynamic");
                        return MAA_BACKEND_ERR_COMPILE_FAILED;
                    }
                    const size_t nrank = static_cast<size_t>(native_shape.rank().get_length());
                    entry->input_shape.reserve(nrank);
                    entry->resolved_shape.reserve(nrank);
                    for (size_t i = 0; i < nrank; ++i) {
                        const auto& dim = native_shape[static_cast<int64_t>(i)];
                        if (dim.is_static()) {
                            entry->resolved_shape.push_back(dim.get_length());
                            entry->input_shape.push_back(dim);
                        }
                        else if (i == 0) {
                            entry->resolved_shape.push_back(1);
                            entry->input_shape.push_back(ov::Dimension(1));
                        }
                        else {
                            entry->resolved_shape.push_back(0);
                            entry->input_shape.push_back(ov::Dimension::dynamic());
                        }
                    }
                    if (model->inputs().size() == 1 && native_shape != entry->input_shape) {
                        model->reshape({ { model->input(0).get_any_name(), entry->input_shape } });
                    }
                }

                entry->model = core.compile_model(model, device, props);
                summary = maa_openvino_detail::query_exec_device_summary(core, entry->model, device);
            }
            entry->request = entry->model.create_infer_request();
            maa_openvino_detail::write_cstr(exec_device_buf, exec_device_cap, summary);

            std::lock_guard models_lock(st.models_mutex);
            const MaaBackendSessionHandle handle = st.next_handle++;
            st.models.emplace(handle, std::move(entry));
            *out_handle = handle;
            return MAA_BACKEND_OK;
        }
        catch (const std::exception& e) {
            if (is_npu && entry->model) {
                maa_openvino_detail::abandon_compiled_entry(st, std::move(entry));
            }
            maa_openvino_detail::write_cstr(err_buf, err_cap, e.what());
            return MAA_BACKEND_ERR_COMPILE_FAILED;
        }
        catch (...) {
            if (is_npu && entry->model) {
                maa_openvino_detail::abandon_compiled_entry(st, std::move(entry));
            }
            maa_openvino_detail::write_cstr(err_buf, err_cap, "unknown OpenVINO compile exception");
            return MAA_BACKEND_ERR_COMPILE_FAILED;
        }
    }
    catch (const std::exception& e) {
        if (out_handle) {
            *out_handle = 0;
        }
        maa_openvino_detail::write_cstr(err_buf, err_cap, e.what());
        return MAA_BACKEND_ERR_COMPILE_FAILED;
    }
    catch (...) {
        if (out_handle) {
            *out_handle = 0;
        }
        maa_openvino_detail::write_cstr(err_buf, err_cap, "unknown OpenVINO compile exception");
        return MAA_BACKEND_ERR_COMPILE_FAILED;
    }
}

MaaBackendStatus infer(
    MaaBackendSessionHandle handle,
    const MaaBackendTensorView* input,
    MaaBackendOutputBuffer* output,
    int32_t caller_holds_npu_lock,
    char* err_buf,
    size_t err_cap)
{
    try {
        if (handle == 0 || !input || !input->data || !input->shape || input->rank == 0 || !output) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "invalid arguments to OpenVINO infer");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        auto& st = maa_openvino_detail::state();
        std::shared_ptr<maa_openvino_detail::CompiledEntry> entry;
        {
            std::lock_guard models_lock(st.models_mutex);
            const auto iter = st.models.find(handle);
            if (iter == st.models.end()) {
                maa_openvino_detail::write_cstr(err_buf, err_cap, "invalid model handle");
                return MAA_BACKEND_ERR_INVALID_ARG;
            }
            entry = iter->second;
        }

        if (entry->is_npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "NPU is disabled for this process");
            return MAA_BACKEND_ERR_DEVICE_DISABLED;
        }

        if (input->rank != entry->input_shape.size()) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "input tensor rank mismatch");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        ov::Shape infer_shape;
        infer_shape.reserve(input->rank);
        size_t actual_elements = 1;
        for (size_t i = 0; i < input->rank; ++i) {
            if (input->shape[i] <= 0) {
                maa_openvino_detail::write_cstr(err_buf, err_cap, "input tensor dimensions must be positive");
                return MAA_BACKEND_ERR_INVALID_ARG;
            }
            const auto& expected_dim = entry->input_shape[static_cast<int64_t>(i)];
            if (expected_dim.is_static() && expected_dim.get_length() != input->shape[i]) {
                maa_openvino_detail::write_cstr(err_buf, err_cap, "input tensor dimension mismatch");
                return MAA_BACKEND_ERR_INVALID_ARG;
            }
            const auto dim = static_cast<size_t>(input->shape[i]);
            infer_shape.push_back(dim);
            // A host may report a shape whose product wraps; rejecting the overflow here keeps the comparison below
            // from matching by accident.
            if (actual_elements > SIZE_MAX / dim) {
                maa_openvino_detail::write_cstr(err_buf, err_cap, "input tensor element count overflows");
                return MAA_BACKEND_ERR_INVALID_ARG;
            }
            actual_elements *= dim;
        }
        if (actual_elements != input->element_count) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "input tensor element count mismatch");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        std::unique_lock<std::timed_mutex> npu_lock(st.npu_mutex, std::defer_lock);
        if (entry->is_npu && caller_holds_npu_lock == 0) {
            if (!npu_lock.try_lock_for(std::chrono::milliseconds(maa_openvino_detail::DefaultNpuLockTimeoutMs))) {
                st.npu_unavailable.store(true, std::memory_order_relaxed);
                maa_openvino_detail::write_cstr(err_buf, err_cap, "timed out waiting for NPU lock during infer");
                return MAA_BACKEND_ERR_LOCK_TIMEOUT;
            }
        }

        std::lock_guard infer_lock(entry->infer_mutex);
        try {
            ov::Tensor in_tensor(ov::element::f32, infer_shape, const_cast<float*>(input->data));
            entry->request.set_input_tensor(in_tensor);
            entry->request.infer();

            const auto out_tensor = entry->request.get_output_tensor(0);
            const auto& out_shape = out_tensor.get_shape();
            const size_t out_count = out_tensor.get_size();

            if (out_shape.size() > MAA_BACKEND_MAX_OUTPUT_RANK) {
                maa_openvino_detail::write_cstr(err_buf, err_cap, "output rank exceeds fixed buffer limit (8)");
                return MAA_BACKEND_ERR_INFER_FAILED;
            }

            if (out_tensor.get_element_type() != ov::element::f32 || out_count == 0 ||
                out_count > SIZE_MAX / sizeof(float)) {
                maa_openvino_detail::write_cstr(err_buf, err_cap, "expected a non-empty float32 output");
                return MAA_BACKEND_ERR_INFER_FAILED;
            }

            if (!output->data || output->capacity < out_count) {
                // Allocate first so a bad_alloc leaves the caller's previous buffer
                // intact and still owned/zeroed by the original allocation.
                float* new_data = new float[out_count];
                delete[] output->data;
                output->data = new_data;
                output->capacity = out_count;
            }

            const float* src = out_tensor.data<const float>();
            if (out_count > 0 && src != nullptr) {
                std::memcpy(output->data, src, out_count * sizeof(float));
            }
            output->element_count = out_count;
            output->rank = out_shape.size();
            for (size_t i = 0; i < out_shape.size(); ++i) {
                output->shape[i] = static_cast<int64_t>(out_shape[i]);
            }
            return MAA_BACKEND_OK;
        }
        catch (const std::exception& e) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, e.what());
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
        catch (...) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "unknown OpenVINO infer exception");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    }
    catch (const std::exception& e) {
        maa_openvino_detail::write_cstr(err_buf, err_cap, e.what());
        return MAA_BACKEND_ERR_INFER_FAILED;
    }
    catch (...) {
        maa_openvino_detail::write_cstr(err_buf, err_cap, "unknown OpenVINO infer exception");
        return MAA_BACKEND_ERR_INFER_FAILED;
    }
}

MaaBackendStatus get_session_input_shape(
    MaaBackendSessionHandle handle,
    int64_t* out_shape,
    size_t* in_out_rank,
    char* err_buf,
    size_t err_cap)
{
    try {
        if (handle == 0 || !in_out_rank) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "invalid arguments to session_input_shape");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        auto& st = maa_openvino_detail::state();
        std::shared_ptr<maa_openvino_detail::CompiledEntry> entry;
        {
            std::lock_guard models_lock(st.models_mutex);
            if (const auto iter = st.models.find(handle); iter != st.models.end()) {
                entry = iter->second;
            }
        }
        if (!entry) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "invalid session handle");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        const size_t required = entry->resolved_shape.size();
        const size_t provided = *in_out_rank;
        *in_out_rank = required;
        if (!out_shape || provided < required) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "input shape buffer too small");
            return MAA_BACKEND_ERR_BUFFER_TOO_SMALL;
        }

        if (required > 0) {
            std::memcpy(out_shape, entry->resolved_shape.data(), required * sizeof(int64_t));
        }
        return MAA_BACKEND_OK;
    }
    catch (...) {
        maa_openvino_detail::write_cstr(err_buf, err_cap, "unknown OpenVINO session_input_shape exception");
        return MAA_BACKEND_ERR_INFER_FAILED;
    }
}

MaaBackendStatus get_session_metadata_json(
    MaaBackendSessionHandle handle,
    char* out_json_utf8,
    size_t* in_out_size,
    char* err_buf,
    size_t err_cap)
{
    try {
        if (handle == 0 || !in_out_size) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "invalid arguments to session_metadata");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        auto& st = maa_openvino_detail::state();
        std::shared_ptr<maa_openvino_detail::CompiledEntry> entry;
        {
            std::lock_guard models_lock(st.models_mutex);
            if (const auto iter = st.models.find(handle); iter != st.models.end()) {
                entry = iter->second;
            }
        }
        if (!entry) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "invalid session handle");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        const size_t required = entry->metadata_json.size() + 1;
        const size_t provided = *in_out_size;
        *in_out_size = required;
        if (!out_json_utf8 || provided < required) {
            maa_openvino_detail::write_cstr(err_buf, err_cap, "metadata buffer too small");
            return MAA_BACKEND_ERR_BUFFER_TOO_SMALL;
        }

        std::memcpy(out_json_utf8, entry->metadata_json.c_str(), required);
        return MAA_BACKEND_OK;
    }
    catch (...) {
        maa_openvino_detail::write_cstr(err_buf, err_cap, "unknown OpenVINO session_metadata exception");
        return MAA_BACKEND_ERR_INFER_FAILED;
    }
}

void output_free(MaaBackendOutputBuffer* output)
{
    if (!output) {
        return;
    }
    delete[] output->data;
    output->data = nullptr;
    output->element_count = 0;
    output->capacity = 0;
    output->rank = 0;
    std::memset(output->shape, 0, sizeof(output->shape));
}

void release_model(MaaBackendSessionHandle handle, int32_t abandon_if_npu)
{
    if (handle == 0) {
        return;
    }

    try {
        auto& st = maa_openvino_detail::state();
        std::shared_ptr<maa_openvino_detail::CompiledEntry> entry;
        {
            std::lock_guard models_lock(st.models_mutex);
            const auto iter = st.models.find(handle);
            if (iter == st.models.end()) {
                return;
            }
            entry = std::move(iter->second);
            st.models.erase(iter);
        }

        if (entry && entry->is_npu && abandon_if_npu != 0) {
            maa_openvino_detail::abandon_compiled_entry(st, std::move(entry));
        }
    }
    catch (...) {
        // No exception may cross the C ABI boundary.
    }
}

} // namespace maa_openvino_runtime
