#pragma once

#include "AbstractResource.h"
#include "Config/GpuDeviceSelector.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if __has_include(<onnxruntime_cxx_api.h>)
#include <onnxruntime_cxx_api.h>
#elif __has_include(<onnxruntime/onnxruntime_cxx_api.h>)
#include <onnxruntime/onnxruntime_cxx_api.h>
#else
#include <onnxruntime/core/session/onnxruntime_cxx_api.h>
#endif

namespace asst
{
class OnnxSessions final : public MAA_NS::SingletonHolder<OnnxSessions>, public AbstractResource
{
public:
    // Core-owned inference result type. The OpenVINO extension exposes its own
    // C ABI buffer; conversion stays in OnnxSessions.cpp so public headers do
    // not depend on the plugin implementation.
    struct InferOutput
    {
        std::vector<float> data;
        std::vector<int64_t> shape;
    };

    virtual ~OnnxSessions();
    virtual bool load(const std::filesystem::path& path) override;

    // 长期持有会话（跨多次推理）时使用：持有期间 load() 不会销毁对应会话，
    // 模型路径变化会被挂起，待引用归零时才销毁旧会话、由下次 acquire 按新路径重建。
    void acquire(const std::string& name);
    void release(const std::string& name);

    // RAII 版本：持有期间会话不会被加速器回退销毁，析构时自动 release。
    class SessionLease
    {
    public:
        SessionLease(OnnxSessions* owner, std::string name) noexcept :
            m_owner(owner),
            m_name(std::move(name))
        {
        }

        SessionLease(SessionLease&& other) noexcept :
            m_owner(other.m_owner),
            m_name(std::move(other.m_name))
        {
            other.m_owner = nullptr;
        }

        SessionLease(const SessionLease&) = delete;
        SessionLease& operator=(const SessionLease&) = delete;
        SessionLease& operator=(SessionLease&&) = delete;

        ~SessionLease()
        {
            if (m_owner != nullptr) {
                m_owner->release(m_name);
            }
        }

        [[nodiscard]] bool
            infer(std::span<const float> input, std::span<const int64_t> input_shape, InferOutput& output) const;

    private:
        OnnxSessions* m_owner = nullptr;
        std::string m_name;
    };

    SessionLease acquire_lease(const std::string& name);
    [[nodiscard]] bool infer(
        const std::string& name,
        std::span<const float> input,
        std::span<const int64_t> input_shape,
        InferOutput& output);

    bool use_cpu();
    bool use_gpu(GpuDeviceSelector selector);

    // Pure capability query: delegates to the standalone MaaOpenVino extension if installed.
    static bool probe_openvino(OpenVINODevice device);
    static bool openvino_active() noexcept;
    // True when the named session accepts a variable batch dimension (ORT or OpenVINO CPU).
    bool supports_variable_batch(const std::string& name);

private:
    // Definition lives in OnnxSessions.cpp; keeps OpenVINO ABI types out of
    // this header.
    struct OvModelSlot;

    // 以下内部函数均要求调用方已持有 m_mutex
    void ensure_created_locked(const std::string& name);
    bool create_ov_model_locked(const std::string& name);
    std::shared_ptr<Ort::Session> create_ort_session_locked(const std::string& name);
    void warmup_locked(const std::string& name);
    // 仍被调用方持有时延迟到 release 归零后释放。
    void retire_ort_session_locked(const std::string& name, std::shared_ptr<Ort::Session> session, bool in_use);
    void retire_ov_slot_locked(
        const std::string& name,
        std::shared_ptr<OvModelSlot> slot,
        bool in_use,
        bool abandon_on_fault = false);
    // 关闭加速器、清空缓存并改用 ORT CPU 重建指定会话。
    void fallback_to_cpu_locked(const std::string& name);
    // 只把这一个模型退回 ORT CPU，保留加速器配置，其余模型与已编译的会话不受影响。
    bool fallback_model_to_cpu_locked(const std::string& name);
    bool use_cpu_locked();
    bool use_gpu_locked(GpuDeviceSelector selector);

    int reset_session_options();
    bool initialize_gpu_options();

    Ort::Env m_env;
    Ort::SessionOptions m_options;
    // 会话用 shared_ptr 保持地址稳定：缓存重建或回退期间不会破坏在途推理。
    std::unordered_map<std::string, std::shared_ptr<Ort::Session>> m_sessions;
    std::unordered_map<std::string, std::shared_ptr<OvModelSlot>> m_ov_models;
    std::unordered_map<std::string, std::filesystem::path> m_model_paths;
    std::unordered_map<std::string, std::size_t> m_session_users;
    std::unordered_set<std::string> m_pending_reload; // 持有期间路径变化、待归零后销毁的会话
    std::unordered_multimap<std::string, std::shared_ptr<Ort::Session>> m_retired_sessions;
    std::unordered_multimap<std::string, std::shared_ptr<OvModelSlot>> m_retired_ov_slots;
    std::optional<GpuDeviceSelector> m_gpu_selector;
    std::mutex m_mutex;
    bool gpu_enabled = false;
    bool gpu_options_initialized = false;
    std::atomic<bool> m_ov_active { false };
};
} // namespace asst
