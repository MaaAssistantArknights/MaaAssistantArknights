#include "WebGpuDevice.h"

#include <atomic>
#include <cstdint>
#include <format>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "GpuDeviceError.h"
#include "Utils/Logger.hpp"

#if __has_include(<onnxruntime_c_api.h>)
#include <onnxruntime_c_api.h>
#elif __has_include(<onnxruntime/onnxruntime_c_api.h>)
#include <onnxruntime/onnxruntime_c_api.h>
#else
#include <onnxruntime/core/session/onnxruntime_c_api.h>
#endif

#ifdef ASST_WITH_WEBGPU
#ifdef _WIN32
#include <dawn/native/D3D12Backend.h>
#include <dawn/native/D3DBackend.h>
#endif // _WIN32
#include <dawn/native/DawnNative.h>
#define ASST_HAS_WEBGPU_DAWN 1
#endif

namespace asst
{
#ifdef ASST_HAS_WEBGPU_DAWN
namespace webgpu_detail
{
struct DawnLossState
{
    std::atomic<bool> lost { false };
    std::mutex mutex;
    std::string reason;
};

// Dawn 的 instance 与 device 都是引用计数的，这里持有一份并活到进程结束：
// ORT 的多个会话、FastDeploy 的 det/rec 会话共用同一份设备。
struct DawnContext
{
    // ORT 的 WebGpuContext::Wait() 是 instance_.WaitAny(future, UINT64_MAX)，而 Dawn 只要
    // timeoutNS > 0 就要求 instance 开了 TimedWaitAny（dawn/native/Instance.cpp: APIWaitAny），
    // 否则直接返回 WaitStatus::Error → ORT 报 "Failed to wait for the operation:3"。
    // ORT 自建默认 instance 时（WebGpuContextFactory::CreateContext）也是这么开的。
    DawnContext() :
        instance(instance_descriptor())
    {
    }

    static const WGPUInstanceDescriptor* instance_descriptor()
    {
        static const WGPUInstanceFeatureName kInstanceFeatures[] = { WGPUInstanceFeatureName_TimedWaitAny };
        static const WGPUInstanceDescriptor kDescriptor = [] {
            WGPUInstanceDescriptor descriptor {};
            descriptor.requiredFeatureCount = std::size(kInstanceFeatures);
            descriptor.requiredFeatures = kInstanceFeatures;
            return descriptor;
        }();
        return &kDescriptor;
    }

    dawn::native::Instance instance;
    WGPUDevice device = nullptr;
    std::shared_ptr<DawnLossState> loss_state;
#ifdef _WIN32
    Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device;
#endif
};

std::mutex s_context_mutex;

// 进程退出阶段不析构 Dawn 上下文与丢失状态，避免回调 userdata 悬空以及和 ORT 泄漏会话产生析构顺序冲突。
std::unordered_map<std::string, std::shared_ptr<DawnContext>>& context_map()
{
    static auto* contexts = new std::unordered_map<std::string, std::shared_ptr<DawnContext>>();
    return *contexts;
}

std::shared_ptr<DawnLossState> allocate_loss_state()
{
    static std::mutex states_mutex;
    static auto* states = new std::vector<std::shared_ptr<DawnLossState>>();
    std::lock_guard lock(states_mutex);
    auto state = std::make_shared<DawnLossState>();
    states->emplace_back(state);
    return state;
}

std::string_view to_string_view(WGPUStringView view) noexcept
{
    if (view.data == nullptr) {
        return {};
    }
    if (view.length == WGPU_STRLEN) {
        return std::string_view(view.data);
    }
    return std::string_view(view.data, view.length);
}

void record_device_lost(DawnLossState& state, std::string message) noexcept
{
    try {
        std::lock_guard lock(state.mutex);
        if (state.reason.empty()) {
            state.reason = std::move(message);
        }
    }
    catch (...) {
    }
    state.lost.store(true, std::memory_order_release);
}

std::string read_loss_reason(DawnLossState& state)
{
    std::lock_guard lock(state.mutex);
    return state.reason.empty() ? "WebGPU device lost" : state.reason;
}

void on_webgpu_device_lost(
    WGPUDevice const* /*device*/,
    WGPUDeviceLostReason reason,
    WGPUStringView message,
    void* userdata1,
    void* /*userdata2*/) noexcept
{
    if (userdata1 == nullptr || reason == WGPUDeviceLostReason_CallbackCancelled) {
        return;
    }

    auto* state = static_cast<DawnLossState*>(userdata1);
    const std::string_view detail = to_string_view(message);
    try {
        std::string formatted =
            detail.empty() ? std::format("WebGPU device lost (reason={})", static_cast<int>(reason))
                           : std::format("WebGPU device lost (reason={}): {}", static_cast<int>(reason), detail);
        record_device_lost(*state, std::move(formatted));
    }
    catch (...) {
        state->lost.store(true, std::memory_order_release);
    }
}

WGPUDeviceLostCallbackInfo make_device_lost_callback_info(const std::shared_ptr<DawnLossState>& loss_state) noexcept
{
    WGPUDeviceLostCallbackInfo info = WGPU_DEVICE_LOST_CALLBACK_INFO_INIT;
    info.mode = WGPUCallbackMode_AllowSpontaneous;
    info.callback = &on_webgpu_device_lost;
    info.userdata1 = loss_state.get();
    return info;
}

std::string context_key(const GpuDeviceSelector& selector, int device_id)
{
    if (selector.uses_adapter_luid()) {
        return std::format("luid:{:016X}", *selector.adapter_luid());
    }
    return std::format("index:{}", device_id);
}

std::shared_ptr<DawnContext> create_context(const GpuDeviceSelector& selector, int device_id)
{
    auto context = std::make_shared<DawnContext>();

    wgpu::RequestAdapterOptions adapter_options {};
    adapter_options.powerPreference = wgpu::PowerPreference::HighPerformance;

#ifdef _WIN32
    dawn::native::d3d::RequestAdapterOptionsLUID luid_options;
    if (selector.uses_adapter_luid()) {
        const uint64_t luid = *selector.adapter_luid();
        luid_options.adapterLUID.LowPart = static_cast<DWORD>(luid & 0xFFFFFFFFULL);
        luid_options.adapterLUID.HighPart = static_cast<LONG>(luid >> 32);
        adapter_options.nextInChain = &luid_options;
    }
#elif defined(__APPLE__)
    adapter_options.backendType = wgpu::BackendType::Metal;
#elif defined(__linux__)
    adapter_options.backendType = wgpu::BackendType::Vulkan;
#endif

    auto adapters = context->instance.EnumerateAdapters(&adapter_options);
    if (adapters.empty()) {
        LogError << "no WebGPU adapter found for" << context_key(selector, device_id);
        return nullptr;
    }

    std::size_t index = 0;
    if (!selector.uses_adapter_luid()) {
        if (device_id < 0 || static_cast<std::size_t>(device_id) >= adapters.size()) {
            LogError << "WebGPU adapter index out of range" << device_id << "of" << adapters.size();
            return nullptr;
        }
        index = static_cast<std::size_t>(device_id);
    }

    WGPUAdapter adapter = adapters.at(index).Get();
    wgpu::AdapterInfo adapter_info {};
    const bool has_adapter_info = wgpu::Adapter(adapter).GetInfo(&adapter_info) == wgpu::Status::Success;
    if (has_adapter_info) {
        LogInfo << "WebGPU adapter" << index << std::string_view(adapter_info.description) << "vendor"
                << std::format("{:#06x}", adapter_info.vendorID) << "device"
                << std::format("{:#06x}", adapter_info.deviceID);
    }

    // ORT 自建 device 时会按 adapter 请求一批特性和 limits（WebGpuContext::Initialize），
    // 但 device 由调用方提供时它不会补回来，所以这里照做，免得它的内核
    // （subgroups / subgroup matrix / f16 / timestamp query 等）编译不起来
    WGPUSupportedFeatures supported_features {};
    ::wgpuAdapterGetFeatures(adapter, &supported_features);
    std::vector<WGPUFeatureName> features(
        supported_features.features,
        supported_features.features + supported_features.featureCount);
    ::wgpuSupportedFeaturesFreeMembers(supported_features);

#ifdef __linux__
    // Vulkan exposes mutually exclusive fence types. ORT does not import
    // shared fences, so leave them out of its compute device.
    std::erase_if(features, [](WGPUFeatureName feature) {
        return feature == WGPUFeatureName_SharedFenceVkSemaphoreOpaqueFD ||
               feature == WGPUFeatureName_SharedFenceSyncFD ||
               feature == WGPUFeatureName_SharedFenceVkSemaphoreZirconHandle;
    });
#endif

    WGPULimits adapter_limits {};
    const bool has_limits = ::wgpuAdapterGetLimits(adapter, &adapter_limits) == WGPUStatus_Success;
    // 零初始化会把没从 adapter 抄过来的字段留成 0，其中 minUniformBufferOffsetAlignment /
    // minStorageBufferOffsetAlignment 会被 Dawn 当成非法对齐直接拒绝。于是带 feature 的
    // CreateDevice 失败，只能退回不带 subgroups / f16 的默认设备。未指定的字段要用
    // UNDEFINED 哨兵，表示沿用默认限制，而不是要求上限为 0。
    WGPULimits required_limits = WGPU_LIMITS_INIT;
    if (has_limits) {
        required_limits.maxBindGroups = adapter_limits.maxBindGroups;
        required_limits.maxComputeWorkgroupStorageSize = adapter_limits.maxComputeWorkgroupStorageSize;
        required_limits.maxComputeWorkgroupsPerDimension = adapter_limits.maxComputeWorkgroupsPerDimension;
        required_limits.maxStorageBuffersPerShaderStage = adapter_limits.maxStorageBuffersPerShaderStage;
        required_limits.maxStorageBufferBindingSize = adapter_limits.maxStorageBufferBindingSize;
        required_limits.maxBufferSize = adapter_limits.maxBufferSize;
        required_limits.maxComputeInvocationsPerWorkgroup = adapter_limits.maxComputeInvocationsPerWorkgroup;
        required_limits.maxComputeWorkgroupSizeX = adapter_limits.maxComputeWorkgroupSizeX;
        required_limits.maxComputeWorkgroupSizeY = adapter_limits.maxComputeWorkgroupSizeY;
        required_limits.maxComputeWorkgroupSizeZ = adapter_limits.maxComputeWorkgroupSizeZ;
    }

    auto loss_state = allocate_loss_state();
    WGPUDeviceDescriptor device_descriptor = WGPU_DEVICE_DESCRIPTOR_INIT;
    device_descriptor.requiredFeatureCount = features.size();
    device_descriptor.requiredFeatures = features.data();
    device_descriptor.requiredLimits = has_limits ? &required_limits : nullptr;
    device_descriptor.deviceLostCallbackInfo = make_device_lost_callback_info(loss_state);

    context->device = adapters.at(index).CreateDevice(&device_descriptor);
    if (context->device == nullptr) {
        LogWarn << "failed to create WebGPU device with" << features.size()
                << "feature(s), retrying with the default descriptor";
        // 重试使用独立状态，防止前一次失败触发的 FailedCreation 回调污染重试建出的设备状态。
        loss_state = allocate_loss_state();
        WGPUDeviceDescriptor fallback_descriptor = WGPU_DEVICE_DESCRIPTOR_INIT;
        fallback_descriptor.deviceLostCallbackInfo = make_device_lost_callback_info(loss_state);
        context->device = adapters.at(index).CreateDevice(&fallback_descriptor);
    }
    if (context->device == nullptr) {
        LogError << "failed to create WebGPU device for" << context_key(selector, device_id);
        return nullptr;
    }

    context->loss_state = std::move(loss_state);
#ifdef _WIN32
    // dawn::native::d3d12::GetD3D12Device 内部无运行时后端类型检查，仅对 D3D12 适配器调用。
    if (has_adapter_info && adapter_info.backendType == wgpu::BackendType::D3D12) {
        context->d3d12_device = dawn::native::d3d12::GetD3D12Device(context->device);
    }
#endif

    LogInfo << "created WebGPU device for" << context_key(selector, device_id) << "of" << adapters.size()
            << "adapter(s)," << features.size() << "feature(s)";
    return context;
}

std::optional<std::string> detect_context_loss(const DawnContext& context);

// 返回 nullptr 表示创建失败或缓存设备已失效，调用方应退回 CPU
std::shared_ptr<DawnContext> get_context(const GpuDeviceSelector& selector, int device_id)
{
    std::shared_ptr<DawnContext> cached;
    {
        std::lock_guard lock(s_context_mutex);
        auto& contexts = context_map();
        const auto key = context_key(selector, device_id);
        if (auto iter = contexts.find(key); iter != contexts.end()) {
            cached = iter->second;
        }
        else {
            auto context = create_context(selector, device_id);
            if (context) {
                contexts.emplace(key, context);
            }
            return context;
        }
    }

    if (const auto reason = detect_context_loss(*cached); reason) {
        LogError << "cached WebGPU context is already lost:" << *reason;
        return nullptr;
    }
    return cached;
}

std::vector<std::shared_ptr<DawnContext>> snapshot_contexts(const GpuDeviceSelector* selector)
{
    std::vector<std::shared_ptr<DawnContext>> result;
    std::lock_guard lock(s_context_mutex);

    auto& contexts = context_map();
    if (contexts.empty()) {
        return result;
    }

    if (selector != nullptr) {
        const auto key = context_key(*selector, selector->device_id());
        if (auto iter = contexts.find(key); iter != contexts.end()) {
            result.emplace_back(iter->second);
        }
        return result;
    }

    result.reserve(contexts.size());
    for (const auto& [key, context] : contexts) {
        result.emplace_back(context);
    }
    return result;
}

std::optional<std::string> detect_context_loss(const DawnContext& context)
{
    if (context.loss_state == nullptr || context.device == nullptr) {
        return std::nullopt;
    }

    if (context.loss_state->lost.load(std::memory_order_acquire)) {
        return read_loss_reason(*context.loss_state);
    }

#ifdef _WIN32
    if (context.d3d12_device) {
        const HRESULT hr = context.d3d12_device->GetDeviceRemovedReason();
        if (hr != S_OK) {
            std::string reason = std::format("WebGPU D3D12 device removed: 0x{:08X}", static_cast<uint32_t>(hr));
            record_device_lost(*context.loss_state, reason);
            return reason;
        }
    }
#endif

    const auto& procs = dawn::native::GetProcs();
    if (procs.deviceGetLostFuture != nullptr && procs.instanceWaitAny != nullptr) {
        WGPUFutureWaitInfo wait_info = WGPU_FUTURE_WAIT_INFO_INIT;
        wait_info.future = procs.deviceGetLostFuture(context.device);
        if (procs.instanceWaitAny(context.instance.Get(), 1, &wait_info, 0) == WGPUWaitStatus_Success &&
            wait_info.completed) {
            context.loss_state->lost.store(true, std::memory_order_release);
            return read_loss_reason(*context.loss_state);
        }
    }

    return std::nullopt;
}
} // namespace webgpu_detail
#endif // ASST_HAS_WEBGPU_DAWN

std::optional<std::unordered_map<std::string, std::string>>
    make_webgpu_provider_options(const GpuDeviceSelector& selector)
{
#ifdef ASST_HAS_WEBGPU_DAWN
    const OrtApi* api = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (api == nullptr) {
        LogError << "failed to get the onnxruntime C API";
        return std::nullopt;
    }

    char** providers = nullptr;
    int provider_count = 0;
    if (OrtStatus* status = api->GetAvailableProviders(&providers, &provider_count)) {
        LogError << "failed to query onnxruntime execution providers:" << api->GetErrorMessage(status);
        api->ReleaseStatus(status);
        return std::nullopt;
    }

    bool has_webgpu = false;
    for (int index = 0; index < provider_count; ++index) {
        if (std::string_view(providers[index]) == "WebGpuExecutionProvider") {
            has_webgpu = true;
            break;
        }
    }
    api->ReleaseStatus(api->ReleaseAvailableProviders(providers, provider_count));
    if (!has_webgpu) {
        LogWarn << "WebGPU execution provider is unavailable";
        return std::nullopt;
    }

    const auto device_id = selector.resolve_device_id();
    if (!device_id) {
        return std::nullopt;
    }

    const auto context = webgpu_detail::get_context(selector, *device_id);
    if (!context) {
        return std::nullopt;
    }

    const auto instance = context->instance.Get();
    const auto& procs = dawn::native::GetProcs();
    // ORT 自己也会持有传入的 instance/device（会话销毁时释放），这里额外自持一份，
    // 保证会话反复建/毁之后句柄依然有效
    procs.instanceAddRef(instance);
    procs.deviceAddRef(context->device);

    // 本进程只建一份 Dawn 设备，所有会话共用同一个自定义 context。
    // 不能把适配器序号写进 deviceId：序号 0 会被 ORT 当成默认 context，
    // 再带上自建 instance/device 会直接拒绝建会话。
    constexpr int kOrtWebGpuContextId = 1;
    std::unordered_map<std::string, std::string> options;
    options.emplace("deviceId", std::to_string(kOrtWebGpuContextId));
    options.emplace("webgpuInstance", std::to_string(reinterpret_cast<uintptr_t>(instance)));
    options.emplace("webgpuDevice", std::to_string(reinterpret_cast<uintptr_t>(context->device)));
    LogInfo << "WebGPU ORT context" << kOrtWebGpuContextId << "bound to adapter" << *device_id;
    return options;
#else
    (void)selector;
    LogError << "WebGPU backend is not available in this build";
    return std::nullopt;
#endif
}

bool configure_webgpu_session(OrtSessionOptions* session_options, void* user_data)
{
    if (session_options == nullptr || user_data == nullptr) {
        LogError << "invalid WebGPU session configure callback arguments";
        return false;
    }

    const auto& options = *static_cast<const std::unordered_map<std::string, std::string>*>(user_data);

    std::vector<const char*> keys;
    std::vector<const char*> values;
    keys.reserve(options.size());
    values.reserve(options.size());
    for (const auto& [key, value] : options) {
        keys.emplace_back(key.c_str());
        values.emplace_back(value.c_str());
    }

    const OrtApi* api = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (api == nullptr) {
        LogError << "failed to get the onnxruntime C API";
        return false;
    }

    // 这里的 key 不需要写全 "ep.webgpuexecutionprovider." 前缀，ORT 会自己补
    OrtStatus* status =
        api->SessionOptionsAppendExecutionProvider(session_options, "WebGPU", keys.data(), values.data(), keys.size());
    if (status != nullptr) {
        LogError << "failed to append WebGPU execution provider:" << api->GetErrorMessage(status);
        api->ReleaseStatus(status);
        return false;
    }

    LogInfo << "appended WebGPU execution provider to FastDeploy session options";
    return true;
}

void throw_if_webgpu_device_lost(const GpuDeviceSelector* selector)
{
#ifdef ASST_HAS_WEBGPU_DAWN
    const auto contexts = webgpu_detail::snapshot_contexts(selector);
    for (const auto& context : contexts) {
        if (const auto reason = webgpu_detail::detect_context_loss(*context); reason) {
            LogError << __FUNCTION__ << *reason;
            throw GpuDeviceRemovedException(*reason);
        }
    }
#else
    (void)selector;
#endif
}
} // namespace asst
