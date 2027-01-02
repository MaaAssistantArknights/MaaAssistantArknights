#pragma once

#include "AbstractResource.h"
#include "GpuDeviceSelector.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef __ANDROID__
namespace ncnn
{
class Allocator;
class Net;
}
#else
#if __has_include(<onnxruntime_cxx_api.h>)
#include <onnxruntime_cxx_api.h>
#elif __has_include(<onnxruntime/onnxruntime_cxx_api.h>)
#include <onnxruntime/onnxruntime_cxx_api.h>
#else
#include <onnxruntime/core/session/onnxruntime_cxx_api.h>
#endif
#endif

namespace asst
{
class OnnxSessions final : public MAA_NS::SingletonHolder<OnnxSessions>, public AbstractResource
{
public:
    virtual ~OnnxSessions();
    virtual bool load(const std::filesystem::path& path) override;

#ifdef __ANDROID__
    struct NcnnInput
    {
        const float* chw_data = nullptr;
        int channels = 0;
        int width = 0;
        int height = 0;
        ncnn::Allocator* blob_alloc = nullptr;
        ncnn::Allocator* workspace_alloc = nullptr;
    };

    struct NcnnOutput
    {
        std::vector<float> data;
        std::vector<int64_t> shape;
    };

    // 单输入单输出 CHW FP32 推理，返回展平后的输出与形状（含 batch=1 维，对齐 ORT）
    std::optional<NcnnOutput> run(const std::string& name, const NcnnInput& input);
    int recommended_threads() const noexcept;

    // 长期持有会话（跨多次推理）时使用，保持与桌面端一致的引用计数与延迟重载语义
    bool acquire(const std::string& name);
    void release(const std::string& name);
    void check_device_ready(const std::string& = {}) const noexcept {}
    bool use_cpu();
    bool use_gpu(GpuDeviceSelector selector);

private:
    struct LoadedSession
    {
        std::shared_ptr<ncnn::Net> net;
        std::filesystem::path param_path;
    };

    std::shared_ptr<ncnn::Net> get_or_create(const std::string& name);

    std::unordered_map<std::string, LoadedSession> m_sessions;
    std::unordered_map<std::string, std::filesystem::path> m_model_paths;
    std::unordered_map<std::string, std::size_t> m_session_users;
    std::unordered_set<std::string> m_pending_reload;
    std::mutex m_mutex;
#else
    Ort::Session& get(const std::string& name);

    // 长期持有会话（跨多次推理）时使用：持有期间 load() 不会销毁对应会话，
    // 模型路径变化会被挂起，待引用归零时才销毁旧会话、由下次 acquire 按新路径重建。
    Ort::Session& acquire(const std::string& name);
    void release(const std::string& name);
    // 检查指定会话（空名表示任意活跃 WebGPU 会话）对应的 WebGPU 设备状态，失效时抛出 GpuDeviceRemovedException。
    // 内部会对 m_mutex 加锁，不可在已持有 m_mutex 时调用。
    void check_device_ready(const std::string& name = {}) const;
    bool use_cpu();
    bool use_gpu(GpuDeviceSelector selector);

private:
    // 以下内部函数均要求调用方已持有 m_mutex
    Ort::Session& get_or_create(const std::string& name);
    void warmup_locked(const std::string& name);
    bool use_cpu_locked();
    bool use_gpu_locked(GpuDeviceSelector selector);

    int reset_session_options();
    bool initialize_gpu_options();

    Ort::Env m_env;
    Ort::SessionOptions m_options;
    std::unordered_map<std::string, Ort::Session> m_sessions;
    std::unordered_map<std::string, std::filesystem::path> m_model_paths;
    std::unordered_map<std::string, std::size_t> m_session_users;
    std::unordered_set<std::string> m_pending_reload; // 持有期间路径变化、待归零后销毁的会话
    std::unordered_set<std::string> m_webgpu_sessions;
    std::optional<GpuDeviceSelector> m_gpu_selector;
    mutable std::mutex m_mutex;
    bool gpu_enabled = false;
    bool gpu_options_initialized = false;
    bool m_options_use_webgpu = false;
    std::atomic<bool> m_webgpu_active { false };
#endif
};
} // namespace asst
