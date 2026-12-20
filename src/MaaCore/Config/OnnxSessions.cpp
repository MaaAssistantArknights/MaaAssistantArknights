#include "OnnxSessions.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "Config/BackendTensorCheck.h"
#include "Config/OpenVinoPlugin.h"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"
#include "Utils/WorkingDir.hpp"
#include "WebGpuDevice.h"

#if __has_include(<onnxruntime/dml_provider_factory.h>)
#define WITH_DML
#include <onnxruntime/dml_provider_factory.h>
#endif

#if defined(__APPLE__) && __has_include(<onnxruntime/coreml_provider_factory.h>)
#define WITH_COREML
#include <onnxruntime/coreml_provider_factory.h>
#endif

namespace asst::onnx_session_detail
{

std::optional<std::vector<int64_t>> known_input_shape(const std::string& name)
{
    static const std::unordered_map<std::string, std::pair<int64_t, int64_t>> kInputSizes {
        { "operators_det", { 640, 640 } },
        { "skill_ready_cls", { 64, 64 } },
        { "deploy_direction_cls", { 96, 96 } },
        { "BlackFlow_corridor_net", { 40, 160 } },
    };

    const auto iter = kInputSizes.find(name);
    if (iter == kInputSizes.end()) {
        return std::nullopt;
    }
    return std::vector<int64_t> { 1, 3, iter->second.first, iter->second.second };
}

bool supports_dynamic_batch(const std::string& name)
{
    // Only CorridorNet has a multi-candidate caller; keep other models static for cache reuse.
    return name == "BlackFlow_corridor_net";
}

bool run_ort_session(
    Ort::Session& session,
    std::span<const float> input,
    std::span<const int64_t> input_shape,
    OnnxSessions::InferOutput& output)
{
    static thread_local Ort::MemoryInfo memory_info = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeCPU);

    Ort::Value input_tensor = Ort::Value::CreateTensor<float>(
        memory_info,
        const_cast<float*>(input.data()),
        input.size(),
        input_shape.data(),
        input_shape.size());

    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session.GetInputNameAllocated(0, allocator);
    const auto output_name = session.GetOutputNameAllocated(0, allocator);
    const char* input_names[] = { input_name.get() };
    const char* output_names[] = { output_name.get() };

    auto output_tensors = session.Run(Ort::RunOptions { nullptr }, input_names, &input_tensor, 1, output_names, 1);
    if (output_tensors.empty() || !output_tensors.front().IsTensor()) {
        return false;
    }

    const auto info = output_tensors.front().GetTensorTypeAndShapeInfo();
    const size_t count = info.GetElementCount();
    const float* raw = output_tensors.front().GetTensorData<float>();

    output.shape = info.GetShape();
    output.data.assign(raw, raw + count);
    return true;
}

} // namespace asst::onnx_session_detail

namespace asst
{

struct OnnxSessions::OvModelSlot
{
    MaaBackendSessionHandle handle = 0;
    std::vector<int64_t> input_shape;
    bool is_npu = false;
    bool abandon_on_release = false;
};

bool OnnxSessions::SessionLease::infer(
    std::span<const float> input,
    std::span<const int64_t> input_shape,
    InferOutput& output) const
{
    if (m_owner == nullptr) {
        return false;
    }
    return m_owner->infer(m_name, input, input_shape, output);
}

void
    OnnxSessions::retire_ort_session_locked(const std::string& name, std::shared_ptr<Ort::Session> session, bool in_use)
{
    if (in_use && session) {
        // 调用方仍持有引用时，待 release 归零后再释放。
        m_retired_sessions.emplace(name, std::move(session));
    }
}

void OnnxSessions::retire_ov_slot_locked(
    const std::string& name,
    std::shared_ptr<OvModelSlot> slot,
    bool in_use,
    bool abandon_on_fault)
{
    if (!slot) {
        return;
    }
    const bool abandon = abandon_on_fault && slot->is_npu;
    if (in_use) {
        slot->abandon_on_release = abandon;
        m_retired_ov_slots.emplace(name, std::move(slot));
        return;
    }
    OpenVinoPlugin::instance().release_model(slot->handle, abandon);
}

bool OnnxSessions::load(const std::filesystem::path& path)
{
    LogTraceFunction;
    LogInfo << "record path" << path.lexically_relative(UserDir.get());

    std::string name = utils::path_to_utf8_string(path.stem());
    std::lock_guard lock(m_mutex);
    if (auto iter = m_model_paths.find(name); iter == m_model_paths.end() || iter->second != path) {
        m_model_paths.insert_or_assign(name, path);
        if (m_session_users.contains(name)) {
            m_pending_reload.insert(name);
        }
        else {
            if (auto session = m_sessions.find(name); session != m_sessions.end()) {
                retire_ort_session_locked(session->first, std::move(session->second), false);
                m_sessions.erase(session);
            }
            if (auto ov_slot = m_ov_models.find(name); ov_slot != m_ov_models.end()) {
                retire_ov_slot_locked(ov_slot->first, std::move(ov_slot->second), false);
                m_ov_models.erase(ov_slot);
            }
        }
    }

    if (gpu_enabled && m_gpu_selector &&
        (m_gpu_selector->backend() == InferenceBackend::WebGPU ||
         m_gpu_selector->backend() == InferenceBackend::OpenVINO) &&
        !m_sessions.contains(name) && !m_ov_models.contains(name)) {
        warmup_locked(name);
    }

    return true;
}

void OnnxSessions::warmup_locked(const std::string& name)
{
    const auto shape = onnx_session_detail::known_input_shape(name);
    if (!shape) {
        LogDebug << __FUNCTION__ << "| no warmup size recorded for" << name;
        return;
    }

    const size_t elem_count = static_cast<size_t>((*shape)[0] * (*shape)[1] * (*shape)[2] * (*shape)[3]);
    std::vector<float> data(elem_count, 0.0F);
    InferOutput dummy_out;

    ensure_created_locked(name);

    if (auto ov_iter = m_ov_models.find(name); ov_iter != m_ov_models.end()) {
        auto slot = ov_iter->second;
        thread_local OpenVinoPlugin::OutputBuffer ov_buf;
        std::string err;
        const MaaBackendStatus st = OpenVinoPlugin::instance().infer(slot->handle, data, *shape, ov_buf, false, err);
        if (st == MAA_BACKEND_OK) {
            LogInfo << __FUNCTION__ << "| warmed up" << name << "on OpenVINO";
            return;
        }
        LogWarn << __FUNCTION__ << "| OpenVINO warmup failed" << name << err;
        if (slot->is_npu && backend_status_is_device_health(st)) {
            // Only a device fault justifies the process-wide flag; a model the NPU cannot serve is that model's
            // problem and must not move every unrelated session off the accelerator.
            OpenVinoPlugin::instance().mark_npu_unavailable(err.c_str());
        }
        fallback_model_to_cpu_locked(name);
    }

    if (auto ort_iter = m_sessions.find(name); ort_iter != m_sessions.end()) {
        try {
            if (onnx_session_detail::run_ort_session(*ort_iter->second, data, *shape, dummy_out)) {
                LogInfo << __FUNCTION__ << "| warmed up" << name;
                return;
            }
        }
        catch (const std::exception& e) {
            LogWarn << __FUNCTION__ << "| warmup failed" << name << e.what();
        }

        if (!gpu_enabled) {
            return;
        }

        LogError << __FUNCTION__ << "| accelerator warmup failed for" << name << "; falling back to CPU mode";
        fallback_to_cpu_locked(name);
        try {
            if (auto cpu_iter = m_sessions.find(name); cpu_iter != m_sessions.end()) {
                onnx_session_detail::run_ort_session(*cpu_iter->second, data, *shape, dummy_out);
                LogInfo << __FUNCTION__ << "| warmed up" << name << "on CPU";
            }
        }
        catch (const std::exception& e) {
            LogWarn << __FUNCTION__ << "| CPU warmup failed" << name << e.what();
        }
    }
}

void OnnxSessions::fallback_to_cpu_locked(const std::string& name)
{
    reset_session_options();
    m_gpu_selector = std::nullopt;
    gpu_enabled = false;
    gpu_options_initialized = false;
    m_ov_active.store(false, std::memory_order_relaxed);

    for (auto iter = m_ov_models.begin(); iter != m_ov_models.end();) {
        retire_ov_slot_locked(iter->first, std::move(iter->second), m_session_users.contains(iter->first), true);
        iter = m_ov_models.erase(iter);
    }

    for (auto iter = m_sessions.begin(); iter != m_sessions.end();) {
        retire_ort_session_locked(iter->first, std::move(iter->second), m_session_users.contains(iter->first));
        iter = m_sessions.erase(iter);
    }
    m_sessions.emplace(name, std::make_shared<Ort::Session>(m_env, m_model_paths.at(name).c_str(), m_options));
}

bool OnnxSessions::fallback_model_to_cpu_locked(const std::string& name)
{
    // Narrower sibling of fallback_to_cpu_locked: only this model loses its accelerator slot. The configured device
    // stays, so models loaded later, and the ones already compiled, keep running on it.
    const auto path_iter = m_model_paths.find(name);
    if (path_iter == m_model_paths.end()) {
        LogError << __FUNCTION__ << "| no recorded model path for" << name;
        return false;
    }

    if (auto ov_iter = m_ov_models.find(name); ov_iter != m_ov_models.end()) {
        retire_ov_slot_locked(
            name,
            std::move(ov_iter->second),
            m_session_users.contains(name),
            OpenVinoPlugin::instance().npu_unavailable());
        m_ov_models.erase(ov_iter);
    }

    if (auto session_iter = m_sessions.find(name); session_iter != m_sessions.end()) {
        return true;
    }

    reset_session_options();
    try {
        // Called from the OpenVINO paths only, where initialize_gpu_options never appends an execution provider to
        // m_options, so the rebuilt options are the plain CPU ones; gpu_enabled and m_gpu_selector stay untouched.
        m_sessions.emplace(name, std::make_shared<Ort::Session>(m_env, path_iter->second.c_str(), m_options));
        LogInfo << __FUNCTION__ << "| running" << name << "on ORT CPU, accelerator kept for the other models";
        return true;
    }
    catch (const Ort::Exception& e) {
        LogError << __FUNCTION__ << "| failed to create the CPU session for" << name << e.what();
        return false;
    }
}

bool OnnxSessions::create_ov_model_locked(const std::string& name)
{
    auto& plugin = OpenVinoPlugin::instance();
    if (!plugin.ensure_loaded()) {
        LogWarn << __FUNCTION__ << "| OpenVINO extension unavailable; falling back to ORT CPU";
        return false;
    }

    const auto shape = onnx_session_detail::known_input_shape(name);
    if (!shape) {
        LogWarn << __FUNCTION__ << "| unknown static input shape for OpenVINO model" << name;
        return false;
    }

    // These are .onnx files; a backend that does not declare the onnx capability cannot compile any of them, and
    // refusing here keeps that from looking like a device fault and taking the accelerator away from the models the
    // extension does serve.
    if (!plugin.has_capability(MAA_BACKEND_CAP_ONNX)) {
        LogWarn << __FUNCTION__ << "| backend declares no onnx support; running" << name << "on ORT CPU";
        return false;
    }

    const bool requested_npu = m_gpu_selector && m_gpu_selector->openvino_device() == OpenVINODevice::NPU;
    std::string device = (requested_npu && !plugin.npu_unavailable()) ? "NPU" : "CPU";
    if (requested_npu && device == "CPU") {
        LogWarn << __FUNCTION__ << "| OpenVINO NPU disabled; compiling" << name << "on OpenVINO CPU";
    }
    if (const auto device_id = m_gpu_selector ? m_gpu_selector->resolve_device_id() : std::nullopt;
        device_id && *device_id > 0) {
        device += "." + std::to_string(*device_id);
    }

    // OpenVINO CPU accepts a dynamic batch dimension so CorridorNet can run all
    // candidate crops in one request; NPU keeps a static batch of one. A backend that does not advertise
    // dynamic_batch keeps the static batch and EdgeDetector runs the crops one by one.
    std::vector<int64_t> compile_shape = *shape;
    const bool dynamic_batch_ok =
        onnx_session_detail::supports_dynamic_batch(name) && plugin.has_capability(MAA_BACKEND_CAP_DYNAMIC_BATCH);
    const bool dynamic_batch = !device.starts_with("NPU") && dynamic_batch_ok;
    if (dynamic_batch) {
        compile_shape.front() = 0;
    }

    const auto& model_path = m_model_paths.at(name);
    MaaBackendSessionHandle handle = 0;
    std::string exec_dev;
    std::string err;

    LogInfo << __FUNCTION__ << "| lazy load OpenVINO" << name << "on" << device;
    MaaBackendStatus st = plugin.compile_static(model_path, device, "onnx", compile_shape, handle, exec_dev, err);
    if (st != MAA_BACKEND_OK && device.starts_with("NPU")) {
        LogWarn << __FUNCTION__ << "| OpenVINO NPU compile failed for" << name << ":" << err;
        if (backend_status_is_device_health(st)) {
            plugin.mark_npu_unavailable(err.c_str());
        }
        device = "CPU";
        compile_shape = *shape;
        if (dynamic_batch_ok) {
            compile_shape.front() = 0;
        }
        handle = 0;
        exec_dev.clear();
        err.clear();
        st = plugin.compile_static(model_path, device, "onnx", compile_shape, handle, exec_dev, err);
    }

    if (st != MAA_BACKEND_OK || handle == 0) {
        LogError << __FUNCTION__ << "| OpenVINO compile failed for" << name << ":" << err;
        return false;
    }

    auto slot = std::make_shared<OvModelSlot>();
    slot->handle = handle;
    slot->input_shape = compile_shape;
    slot->is_npu = device.starts_with("NPU");
    m_ov_models.insert_or_assign(name, std::move(slot));
    m_ov_active.store(true, std::memory_order_relaxed);
    LogInfo << __FUNCTION__ << "| OpenVINO" << name << "execution devices" << exec_dev;
    return true;
}

std::shared_ptr<Ort::Session> OnnxSessions::create_ort_session_locked(const std::string& name)
{
    if (auto iter = m_sessions.find(name); iter != m_sessions.end()) {
        return iter->second;
    }

    if (gpu_enabled && !gpu_options_initialized && !initialize_gpu_options()) {
        LogError << __FUNCTION__ << "| Failed to initialize configured GPU; falling back to CPU mode";
        use_cpu_locked();
    }

    LogInfo << __FUNCTION__ << "| lazy load" << name;
    try {
        auto session = std::make_shared<Ort::Session>(m_env, m_model_paths.at(name).c_str(), m_options);
        m_sessions.emplace(name, session);
        return session;
    }
    catch (const Ort::Exception& ex) {
        LogError << __FUNCTION__ << "| Failed to create" << name << "session:" << ex.what();
        if (!gpu_enabled) {
            throw;
        }
        LogError << __FUNCTION__ << "| Falling back to CPU mode";
        fallback_to_cpu_locked(name);
        return m_sessions.at(name);
    }
}

void OnnxSessions::ensure_created_locked(const std::string& name)
{
    if (m_ov_models.contains(name)) {
        const auto& slot = m_ov_models.at(name);
        if (slot->is_npu && OpenVinoPlugin::instance().npu_unavailable()) {
            retire_ov_slot_locked(name, slot, m_session_users.contains(name), true);
            m_ov_models.erase(name);
        }
        else {
            return;
        }
    }

    if (m_sessions.contains(name)) {
        return;
    }

    if (gpu_enabled && m_gpu_selector && m_gpu_selector->backend() == InferenceBackend::OpenVINO) {
        if (create_ov_model_locked(name)) {
            return;
        }
        // This model could not be compiled; the accelerator stays configured for the others.
        fallback_model_to_cpu_locked(name);
        return;
    }

    (void)create_ort_session_locked(name);
}

void OnnxSessions::acquire(const std::string& name)
{
    std::lock_guard lock(m_mutex);
    ensure_created_locked(name);
    ++m_session_users[name];
}

OnnxSessions::SessionLease OnnxSessions::acquire_lease(const std::string& name)
{
    acquire(name);
    return SessionLease(this, name);
}

void OnnxSessions::release(const std::string& name)
{
    std::lock_guard lock(m_mutex);
    const auto found = m_session_users.find(name);
    if (found == m_session_users.end()) {
        LogError << __FUNCTION__ << "| session was not acquired" << name;
        return;
    }
    if (--found->second == 0) {
        m_session_users.erase(found);
        if (m_pending_reload.erase(name) > 0) {
            if (auto iter = m_sessions.find(name); iter != m_sessions.end()) {
                retire_ort_session_locked(iter->first, std::move(iter->second), false);
                m_sessions.erase(iter);
            }
            if (auto ov_iter = m_ov_models.find(name); ov_iter != m_ov_models.end()) {
                retire_ov_slot_locked(ov_iter->first, std::move(ov_iter->second), false);
                m_ov_models.erase(ov_iter);
            }
            LogInfo << __FUNCTION__ << "| stale session destroyed after last release" << name;
        }
        const auto [retired_ort_begin, retired_ort_end] = m_retired_sessions.equal_range(name);
        m_retired_sessions.erase(retired_ort_begin, retired_ort_end);

        const auto [retired_ov_begin, retired_ov_end] = m_retired_ov_slots.equal_range(name);
        for (auto it = retired_ov_begin; it != retired_ov_end; ++it) {
            OpenVinoPlugin::instance().release_model(it->second->handle, it->second->abandon_on_release);
        }
        m_retired_ov_slots.erase(retired_ov_begin, retired_ov_end);

        LogTrace << __FUNCTION__ << "released" << name;
    }
}

bool OnnxSessions::infer(
    const std::string& name,
    std::span<const float> input,
    std::span<const int64_t> input_shape,
    InferOutput& output)
{
    std::shared_ptr<OvModelSlot> ov_slot;
    std::shared_ptr<Ort::Session> ort_session;

    {
        std::lock_guard lock(m_mutex);
        ensure_created_locked(name);
        if (auto ov_iter = m_ov_models.find(name); ov_iter != m_ov_models.end()) {
            ov_slot = ov_iter->second;
        }
        else if (auto ort_iter = m_sessions.find(name); ort_iter != m_sessions.end()) {
            ort_session = ort_iter->second;
        }
    }

    if (ov_slot) {
        thread_local OpenVinoPlugin::OutputBuffer ov_buf;
        std::string err;
        const MaaBackendStatus st =
            OpenVinoPlugin::instance().infer(ov_slot->handle, input, input_shape, ov_buf, false, err);
        if (st == MAA_BACKEND_OK) {
            const auto* raw = ov_buf.raw();
            // rank, every dimension and element_count come from in-process plugin code; the caller sizes a copy and,
            // for the OCR consumers, a cv::Mat header or a CTC loop from them.
            size_t out_elements = 0;
            if (raw && backend_output_consistent(*raw, out_elements)) {
                output.shape.assign(raw->shape, raw->shape + raw->rank);
                output.data.assign(raw->data, raw->data + out_elements);
                return true;
            }
            LogError << __FUNCTION__ << "| OpenVINO returned an inconsistent output for" << name << "rank"
                     << (raw ? raw->rank : 0) << "elements" << (raw ? raw->element_count : 0);
        }
        else {
            LogError << __FUNCTION__ << "| OpenVINO inference failed for" << name << ":" << err;
            if (ov_slot->is_npu && backend_status_is_device_health(st)) {
                OpenVinoPlugin::instance().mark_npu_unavailable(err.c_str());
            }
        }

        {
            std::lock_guard lock(m_mutex);
            // A reload may have replaced this session while inference was in flight.
            if (auto current = m_ov_models.find(name); current != m_ov_models.end() && current->second == ov_slot) {
                fallback_model_to_cpu_locked(name);
            }
            if (auto ort_iter = m_sessions.find(name); ort_iter != m_sessions.end()) {
                ort_session = ort_iter->second;
            }
        }
    }

    if (!ort_session) {
        LogError << __FUNCTION__ << "| no session available for" << name;
        return false;
    }

    return onnx_session_detail::run_ort_session(*ort_session, input, input_shape, output);
}

int OnnxSessions::reset_session_options()
{
    m_options = Ort::SessionOptions();

    const int logical = std::max(1u, std::thread::hardware_concurrency());
    int cpu_threads;
    if (logical <= 2) {
        cpu_threads = 1;
    }
    else if (logical <= 4) {
        cpu_threads = 2;
    }
    else if (logical <= 12) {
        cpu_threads = 3;
    }
    else {
        cpu_threads = 4;
    }

    m_options.SetIntraOpNumThreads(cpu_threads);
    m_options.SetInterOpNumThreads(1);
    m_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    return cpu_threads;
}

bool OnnxSessions::use_cpu()
{
    std::lock_guard lock(m_mutex);
    return use_cpu_locked();
}

bool OnnxSessions::use_cpu_locked()
{
    if (!m_sessions.empty() || !m_ov_models.empty()) {
        LogError << __FUNCTION__ << "| CPU OCR cannot be configured after ONNX sessions have been created";
        return false;
    }

    const auto cpu_threads = reset_session_options();
    LogInfo << "CPU OCR enabled with" << cpu_threads << "threads";

    m_gpu_selector = std::nullopt;
    gpu_enabled = false;
    gpu_options_initialized = false;
    m_ov_active.store(false, std::memory_order_relaxed);
    return true;
}

bool OnnxSessions::use_gpu(GpuDeviceSelector selector)
{
    std::lock_guard lock(m_mutex);
    return use_gpu_locked(std::move(selector));
}

bool OnnxSessions::use_gpu_locked(GpuDeviceSelector selector)
{
    if (gpu_enabled) {
        if (m_gpu_selector == selector) {
            return true;
        }

        LogError << __FUNCTION__ << "| GPU OCR is already configured with a different device selector";
        return false;
    }
    if (!m_sessions.empty() || !m_ov_models.empty()) {
        LogError << __FUNCTION__ << "| GPU OCR cannot be configured after ONNX sessions have been created";
        return false;
    }

    reset_session_options();
    m_gpu_selector = std::move(selector);
    gpu_enabled = true;
    gpu_options_initialized = false;
    return true;
}

bool OnnxSessions::initialize_gpu_options()
{
    if (!m_gpu_selector) {
        return false;
    }

    const auto backend = m_gpu_selector->backend();
    if (backend == InferenceBackend::OpenVINO) {
        return OpenVinoPlugin::instance().ensure_loaded();
    }

    const auto device_id = m_gpu_selector->resolve_device_id();
    if (!device_id) {
        return false;
    }

    auto all_providers = Ort::GetAvailableProviders();
    bool support_cuda = false;
#ifdef WITH_DML
    bool support_dml = false;
#endif
#ifdef WITH_COREML
    bool support_coreml = false;
#endif
    bool support_webgpu = false;
    for (const auto& provider : all_providers) {
        if (provider == "CUDAExecutionProvider") {
            support_cuda = true;
        }
#ifdef WITH_DML
        else if (provider == "DmlExecutionProvider") {
            support_dml = true;
        }
#endif
#ifdef WITH_COREML
        else if (provider == "CoreMLExecutionProvider") {
            support_coreml = true;
        }
#endif
        else if (provider == "WebGpuExecutionProvider") {
            support_webgpu = true;
        }
    }

    bool provider_configured = false;

    if (backend == InferenceBackend::WebGPU) {
        if (support_webgpu) {
            const auto ep_options = make_webgpu_provider_options(*m_gpu_selector);
            if (!ep_options) {
                LogError << "Failed to create the WebGPU device for device" << *device_id;
                return false;
            }

            try {
                m_options.AppendExecutionProvider("WebGPU", *ep_options);
                provider_configured = true;
                LogInfo << "WebGPU execution provider enabled for device" << *device_id;
            }
            catch (const Ort::Exception& ex) {
                LogError << "Failed to append WebGPU execution provider:" << ex.what();
                return false;
            }
        }
        else {
            LogError << "WebGPU execution provider requested but not available in this build";
            return false;
        }
    }
    else if (backend == InferenceBackend::DirectML) {
#ifdef WITH_DML
        if (support_dml) {
            if (!Ort::Status(OrtSessionOptionsAppendExecutionProvider_DML(m_options, *device_id)).IsOK()) {
                LogError << "Failed to append DirectML execution provider for device" << *device_id;
                return false;
            }
            provider_configured = true;
            LogInfo << "DirectML execution provider enabled for device" << *device_id;
        }
        else
#endif
        {
            LogError << "DirectML execution provider requested but not available in this build";
            return false;
        }
    }
    else {
        if (support_cuda) {
            OrtCUDAProviderOptions cuda_options {};
            cuda_options.device_id = *device_id;
            m_options.AppendExecutionProvider_CUDA(cuda_options);
            provider_configured = true;
            LogInfo << "CUDA execution provider enabled for device" << *device_id;
        }
#ifdef WITH_DML
        else if (support_dml) {
            if (!Ort::Status(OrtSessionOptionsAppendExecutionProvider_DML(m_options, *device_id)).IsOK()) {
                return false;
            }
            provider_configured = true;
            LogInfo << "DirectML execution provider enabled for device" << *device_id;
        }
#endif
#ifdef WITH_COREML
        else if (support_coreml) {
            if (!Ort::Status(OrtSessionOptionsAppendExecutionProvider_CoreML((OrtSessionOptions*)m_options, 0))
                     .IsOK()) {
                return false;
            }
            provider_configured = true;
            LogInfo << "CoreML execution provider enabled";
        }
#endif
    }

    if (!provider_configured) {
        LogError << "No GPU execution provider available";
        return false;
    }

    gpu_options_initialized = true;
    return true;
}

bool OnnxSessions::probe_openvino(OpenVINODevice device)
{
    using namespace asst::utils::path_literals;
    std::filesystem::path model_path;
    {
        auto& instance = get_instance();
        const std::lock_guard lock(instance.m_mutex);
        if (auto iter = instance.m_model_paths.find("deploy_direction_cls"); iter != instance.m_model_paths.end()) {
            model_path = iter->second;
        }
    }

    std::error_code ec;
    if (model_path.empty() && !ResDir.empty()) {
        const auto candidate = ResDir.get() / "onnx"_p / "deploy_direction_cls.onnx"_p;
        if (std::filesystem::exists(candidate, ec)) {
            model_path = candidate;
        }
    }
    if (model_path.empty() && !UserDir.empty()) {
        const auto candidate = UserDir.get() / "resource"_p / "onnx"_p / "deploy_direction_cls.onnx"_p;
        if (std::filesystem::exists(candidate, ec)) {
            model_path = candidate;
        }
    }
    if (model_path.empty()) {
        const auto mod_dir = OpenVinoPlugin::module_directory();
        if (!mod_dir.empty()) {
            const auto candidate = mod_dir / "resource"_p / "onnx"_p / "deploy_direction_cls.onnx"_p;
            if (std::filesystem::exists(candidate, ec)) {
                model_path = candidate;
            }
        }
    }

    if (model_path.empty()) {
        LogWarn << __FUNCTION__ << "| probe model deploy_direction_cls.onnx not found";
        return false;
    }
    return OpenVinoPlugin::instance().probe(device, model_path);
}

bool OnnxSessions::openvino_active() noexcept
{
    return get_instance().m_ov_active.load(std::memory_order_relaxed);
}

bool OnnxSessions::supports_variable_batch(const std::string& name)
{
    std::lock_guard lock(m_mutex);
    const auto iter = m_ov_models.find(name);
    // ORT and OpenVINO CPU sessions with a dynamic batch accept multiple inputs;
    // OpenVINO NPU and static-shape CPU sessions do not.
    return iter == m_ov_models.end() || (!iter->second->input_shape.empty() && iter->second->input_shape.front() == 0);
}

OnnxSessions::~OnnxSessions()
{
    // FIXME: intentionally leak ort/ov objects to avoid teardown crash
    auto leak_sessions = new decltype(m_sessions);
    *leak_sessions = std::move(m_sessions);

    auto leak_ov = new decltype(m_ov_models);
    *leak_ov = std::move(m_ov_models);

    auto leak_options = new Ort::SessionOptions(nullptr);
    *leak_options = std::move(m_options);
}

} // namespace asst
