#include "OnnxSessions.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "Utils/Logger.hpp"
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
struct ModelInput
{
    int64_t height;
    int64_t width;
    bool fixed_shape;
};

// 动态 batch 模型可以用单张图片预热，但不能据此限制实际推理时的 batch。
static const std::unordered_map<std::string, ModelInput> model_inputs = {
    { "operators_det", { 640, 640, true } },
    { "skill_ready_cls", { 64, 64, false } },
    { "deploy_direction_cls", { 96, 96, true } },
    { "BlackFlow_corridor_net", { 40, 160, false } },
};

static void warmup(Ort::Session& session, const ModelInput& model)
{
    const std::array<int64_t, 4> shape { 1, 3, model.height, model.width };
    std::vector<float> data(static_cast<std::size_t>(shape[0] * shape[1] * shape[2] * shape[3]), 0.0F);
    auto memory_info = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
    auto input = Ort::Value::CreateTensor<float>(memory_info, data.data(), data.size(), shape.data(), shape.size());
    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session.GetInputNameAllocated(0, allocator);
    const auto output_name = session.GetOutputNameAllocated(0, allocator);
    const char* input_names[] = { input_name.get() };
    const char* output_names[] = { output_name.get() };
    session.Run(Ort::RunOptions { nullptr }, input_names, &input, 1, output_names, 1);
}

struct NpuProvider
{
    std::string_view selector;
    std::string_view name;
    void (*append)(Ort::SessionOptions&);
};

static constexpr NpuProvider npu_providers[] = {
    { "npu:vitisai",
      "VitisAIExecutionProvider",
      [](Ort::SessionOptions& options) { options.AppendExecutionProvider_VitisAI({}); } },
    { "npu:openvino",
      "OpenVINOExecutionProvider",
      [](Ort::SessionOptions& options) { options.AppendExecutionProvider_OpenVINO_V2({ { "device_type", "NPU" } }); } },
};
} // namespace asst::onnx_session_detail

bool asst::OnnxSessions::load(const std::filesystem::path& path)
{
    LogInfo << __FUNCTION__ << "record path:" << format_log_path(path);

    std::string name = utils::path_to_utf8_string(path.stem());
    std::lock_guard lock(m_mutex);
    if (auto iter = m_model_paths.find(name); iter == m_model_paths.end() || iter->second != path) {
        m_model_paths.insert_or_assign(name, path);
        // 引用归零前不能销毁会话，持有者（如地图感知）还握着裸引用；挂起待 release 时销毁
        if (m_session_users.contains(name)) {
            m_pending_reload.insert(name);
        }
        else {
            m_sessions.erase(name);
            m_webgpu_sessions.erase(name);
            m_webgpu_active.store(!m_webgpu_sessions.empty(), std::memory_order_release);
        }
    }

    if (gpu_enabled && m_gpu_selector && m_gpu_selector->backend() == InferenceBackend::WebGPU &&
        !m_sessions.contains(name)) {
        warmup_locked(name);
    }

    return true;
}

void asst::OnnxSessions::warmup_locked(const std::string& name)
{
    const auto size = onnx_session_detail::model_inputs.find(name);
    if (size == onnx_session_detail::model_inputs.end()) {
        Log.debug(__FUNCTION__, "| no warmup size recorded for", name);
        return;
    }

    try {
        auto& session = get_or_create(name);
        if (m_webgpu_sessions.contains(name)) {
            throw_if_webgpu_device_lost(m_gpu_selector ? &*m_gpu_selector : nullptr);
        }
        onnx_session_detail::warmup(session, size->second);
        Log.info(__FUNCTION__, "| warmed up", name);
        return;
    }
    catch (const std::exception& e) {
        Log.warn(__FUNCTION__, "| warmup failed", name, e.what());
    }

    // 建 session 成功不代表设备能跑。预热是第一次真正推理，失败时拆掉 GPU 会话再按 CPU 建一次，
    // 否则这次会话会留在缓存里，后面的推理继续撞同一块坏设备。
    if (!gpu_enabled) {
        return;
    }

    Log.error(__FUNCTION__, "WebGPU warmup failed for", name, "; falling back to CPU mode");
    m_sessions.erase(name);
    m_webgpu_sessions.erase(name);
    reset_session_options();
    m_gpu_selector = std::nullopt;
    gpu_enabled = false;
    gpu_options_initialized = false;
    m_options_use_webgpu = false;
    // 若先前已有其他模型在 WebGPU 上建好会话，保留检测标志使这些会话仍受失效保护。
    m_webgpu_active.store(!m_webgpu_sessions.empty(), std::memory_order_release);

    try {
        const auto created = m_sessions.emplace(name, Ort::Session(m_env, m_model_paths.at(name).c_str(), m_options));
        onnx_session_detail::warmup(created.first->second, size->second);
        Log.info(__FUNCTION__, "| warmed up", name, "on CPU");
    }
    catch (const Ort::Exception& ex) {
        Log.error(__FUNCTION__, "Failed to recreate", name, "on CPU:", ex.what());
        m_sessions.erase(name);
        throw;
    }
    catch (const std::exception& e) {
        Log.warn(__FUNCTION__, "| CPU warmup failed", name, e.what());
    }
}

Ort::Session& asst::OnnxSessions::get_or_create(const std::string& name)
{
    if (m_sessions.contains(name)) {
        return m_sessions.at(name);
    }

    if (m_npu_options) {
        const auto model = onnx_session_detail::model_inputs.find(name);
        if (model != onnx_session_detail::model_inputs.end() && model->second.fixed_shape) {
            try {
                // 首次运行也可能触发编译。成功前不缓存会话，失败只影响当前模型。
                Ort::Session session(m_env, m_model_paths.at(name).c_str(), *m_npu_options);
                onnx_session_detail::warmup(session, model->second);
                LogInfo << __FUNCTION__ << "warmed up" << name << "with" << m_npu_provider;
                return m_sessions.emplace(name, std::move(session)).first->second;
            }
            catch (const Ort::Exception& ex) {
                LogWarn << __FUNCTION__ << m_npu_provider << name << ex.what() << "falling back to CPU";
            }
        }
    }

    if (gpu_enabled && !gpu_options_initialized && !initialize_gpu_options()) {
        Log.error(__FUNCTION__, "Failed to initialize configured GPU; falling back to CPU mode");
        use_cpu_locked();
    }

    Log.info(__FUNCTION__, "lazy load", name);
    try {
        m_sessions.emplace(name, Ort::Session(m_env, m_model_paths.at(name).c_str(), m_options));
        if (m_options_use_webgpu) {
            m_webgpu_sessions.insert(name);
            m_webgpu_active.store(true, std::memory_order_release);
        }
    }
    catch (const Ort::Exception& ex) {
        // GPU 后端的初始化错误（例如 WebGPU EP）可能到建 session 时才暴露，退回 CPU 重试一次
        Log.error(__FUNCTION__, "Failed to create", name, "session:", ex.what());
        if (!gpu_enabled) {
            throw;
        }

        Log.error(__FUNCTION__, "Falling back to CPU mode");
        reset_session_options();
        m_gpu_selector = std::nullopt;
        gpu_enabled = false;
        gpu_options_initialized = false;
        m_options_use_webgpu = false;
        m_webgpu_active.store(!m_webgpu_sessions.empty(), std::memory_order_release);
        m_sessions.emplace(name, Ort::Session(m_env, m_model_paths.at(name).c_str(), m_options));
    }

    return m_sessions.at(name);
}

void asst::OnnxSessions::check_device_ready(const std::string& name) const
{
    if (!m_webgpu_active.load(std::memory_order_acquire)) {
        return;
    }

    std::optional<GpuDeviceSelector> selector;
    {
        std::lock_guard lock(m_mutex);
        if (name.empty() ? m_webgpu_sessions.empty() : !m_webgpu_sessions.contains(name)) {
            return;
        }
        selector = m_gpu_selector;
    }
    throw_if_webgpu_device_lost(selector ? &*selector : nullptr);
}

Ort::Session& asst::OnnxSessions::get(const std::string& name)
{
    check_device_ready(name);
    std::lock_guard lock(m_mutex);
    return get_or_create(name);
}

Ort::Session& asst::OnnxSessions::acquire(const std::string& name)
{
    check_device_ready(name);
    std::lock_guard lock(m_mutex);
    Ort::Session& session = get_or_create(name);
    ++m_session_users[name];
    return session;
}

void asst::OnnxSessions::release(const std::string& name)
{
    std::lock_guard lock(m_mutex);
    const auto found = m_session_users.find(name);
    if (found == m_session_users.end()) {
        Log.error(__FUNCTION__, "session was not acquired", name);
        return;
    }
    if (--found->second == 0) {
        m_session_users.erase(found);
        if (m_pending_reload.erase(name) > 0) {
            // 持有期间模型路径变化过，最后一个引用释放后销毁旧会话，下次 acquire 按新路径重建
            m_sessions.erase(name);
            m_webgpu_sessions.erase(name);
            m_webgpu_active.store(!m_webgpu_sessions.empty(), std::memory_order_release);
            Log.info(__FUNCTION__, "stale session destroyed after last release", name);
        }
        Log.info(__FUNCTION__, "released", name);
    }
}

int asst::OnnxSessions::reset_session_options()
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

    // 设置执行模式为顺序执行，减少线程竞争
    m_options.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
    m_options.SetIntraOpNumThreads(cpu_threads);

    return cpu_threads;
}

bool asst::OnnxSessions::use_cpu()
{
    std::lock_guard lock(m_mutex);
    return use_cpu_locked();
}

bool asst::OnnxSessions::use_cpu_locked()
{
    if (!m_sessions.empty()) {
        return false;
    }

    const auto cpu_threads = reset_session_options();
    m_npu_options.reset();
    m_npu_provider = {};
    Log.info("CPU OCR enabled with", cpu_threads, "threads");

    m_gpu_selector = std::nullopt;
    gpu_enabled = false;
    gpu_options_initialized = false;
    m_options_use_webgpu = false;
    m_webgpu_sessions.clear();
    m_webgpu_active.store(false, std::memory_order_release);
    return true;
}

bool asst::OnnxSessions::use_npu(std::string_view selector)
{
    using namespace onnx_session_detail;
    const auto provider = std::ranges::find(npu_providers, selector, &NpuProvider::selector);
    if (provider == std::end(npu_providers)) {
        LogError << __FUNCTION__ << "invalid NPU selector" << selector;
        return false;
    }

    std::lock_guard lock(m_mutex);
    if (m_npu_provider == provider->name) {
        return true;
    }
    if (gpu_enabled || m_npu_options || !m_sessions.empty()) {
        LogError << __FUNCTION__ << "cannot change NPU provider after backend selection or session creation";
        return false;
    }

    reset_session_options();
    try {
        const auto available = Ort::GetAvailableProviders();
        if (std::ranges::find(available, provider->name) == available.end()) {
            LogWarn << __FUNCTION__ << provider->name << "unavailable, using CPU";
            return true;
        }
        auto options = m_options.Clone();
        provider->append(options);
        m_npu_options.emplace(std::move(options));
        m_npu_provider = provider->name;
        LogInfo << __FUNCTION__ << "registered" << m_npu_provider << "for fixed-shape models";
    }
    catch (const Ort::Exception& ex) {
        LogWarn << __FUNCTION__ << provider->name << ex.what() << "using CPU";
    }
    return true;
}

bool asst::OnnxSessions::use_gpu(GpuDeviceSelector selector)
{
    std::lock_guard lock(m_mutex);
    return use_gpu_locked(std::move(selector));
}

bool asst::OnnxSessions::use_gpu_locked(GpuDeviceSelector selector)
{
    if (m_npu_options) {
        LogError << __FUNCTION__ << "NPU provider already configured";
        return false;
    }
    if (gpu_enabled) {
        if (m_gpu_selector == selector) {
            return true;
        }

        Log.error(__FUNCTION__, "GPU OCR is already configured with a different device selector");
        return false;
    }
    if (!m_sessions.empty()) {
        Log.error(__FUNCTION__, "GPU OCR cannot be configured after ONNX sessions have been created");
        return false;
    }

    reset_session_options();
    m_gpu_selector = std::move(selector);
    gpu_enabled = true;
    gpu_options_initialized = false;
    m_options_use_webgpu = false;
    m_webgpu_sessions.clear();
    m_webgpu_active.store(false, std::memory_order_release);
    return true;
}

bool asst::OnnxSessions::initialize_gpu_options()
{
    if (!m_gpu_selector) {
        return false;
    }

    const auto device_id = m_gpu_selector->resolve_device_id();
    if (!device_id) {
        return false;
    }

    const auto backend = m_gpu_selector->backend();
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
            // SessionOptionsAppendExecutionProvider prefixes the key with
            // "ep.webgpuexecutionprovider." by itself, so a fully qualified key here would be ignored.
            // deviceId > 0 时 ORT 要求自带 WebGPU instance/device，由 make_webgpu_provider_options 一并给出。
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
        // Auto: 优先使用最成熟稳定的后端，跳过实验性的 WebGPU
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
    m_options_use_webgpu = backend == InferenceBackend::WebGPU;
    return true;
}

asst::OnnxSessions::~OnnxSessions()
{
    // FIXME: intentionally leak ort objects to avoid crash (double free?)
    // https://github.com/microsoft/onnxruntime/issues/15174
    auto leak_sessions = new decltype(m_sessions);
    *leak_sessions = std::move(m_sessions);

    auto leak_options = new Ort::SessionOptions(nullptr);
    *leak_options = std::move(m_options);
}
