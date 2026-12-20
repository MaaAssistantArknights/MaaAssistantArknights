#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>

#include "Config/BackendPlugin.h"
#include "Config/GpuDeviceSelector.h"
#include "MaaBackendApi.h"

namespace asst
{

class OpenVinoPlugin final
{
public:
    enum class Status
    {
        NotChecked,
        NotInstalled,
        LoadFailed,
        Ready,
    };

    class OutputBuffer
    {
    public:
        OutputBuffer() = default;
        ~OutputBuffer();

        OutputBuffer(const OutputBuffer&) = delete;
        OutputBuffer& operator=(const OutputBuffer&) = delete;
        OutputBuffer(OutputBuffer&& other) noexcept;
        OutputBuffer& operator=(OutputBuffer&& other) noexcept;

        MaaBackendOutputBuffer* raw() noexcept { return &m_buf; }

        const MaaBackendOutputBuffer* raw() const noexcept { return &m_buf; }

    private:
        MaaBackendOutputBuffer m_buf {};
    };

    class NpuLockGuard
    {
    public:
        explicit NpuLockGuard(bool is_npu, uint32_t timeout_ms = 60'000);
        ~NpuLockGuard();

        NpuLockGuard(const NpuLockGuard&) = delete;
        NpuLockGuard& operator=(const NpuLockGuard&) = delete;
        NpuLockGuard(NpuLockGuard&& other) noexcept;
        NpuLockGuard& operator=(NpuLockGuard&& other) noexcept = delete;

        [[nodiscard]] bool timed_out() const noexcept { return m_timed_out; }

        [[nodiscard]] bool holds_lock() const noexcept { return m_locked; }

    private:
        bool m_locked = false;
        bool m_timed_out = false;
    };

    static OpenVinoPlugin& instance();

    static void notify_process_exit() noexcept { s_exiting.store(true, std::memory_order_relaxed); }

    static bool process_exiting() noexcept { return s_exiting.load(std::memory_order_relaxed); }

    Status status();
    bool is_installed();
    bool ensure_loaded();

    // 已加载扩展在 manifest 中声明、并在加载时与运行时校验一致的能力位。
    bool has_capability(MaaBackendCapabilities cap);

    bool probe(OpenVINODevice device, const std::filesystem::path& model_path);

    [[nodiscard]] uint32_t npu_driver_version() const;

    [[nodiscard]] std::string npu_device_name() const;

    [[nodiscard]] bool is_npu_driver_outdated() const;
    bool npu_unavailable();
    void mark_npu_unavailable(const char* reason);

    MaaBackendStatus compile_static(
        const std::filesystem::path& model_path,
        std::string_view device,
        std::string_view cache_subdir,
        std::span<const int64_t> input_shape,
        MaaBackendSessionHandle& out_handle,
        std::string& exec_device,
        std::string& error);

    MaaBackendStatus infer(
        MaaBackendSessionHandle handle,
        std::span<const float> input_data,
        std::span<const int64_t> input_shape,
        OutputBuffer& output_buf,
        bool caller_holds_npu_lock,
        std::string& error);

    void release_model(MaaBackendSessionHandle handle, bool abandon_if_npu);

    [[nodiscard]] static std::filesystem::path module_directory();

private:
    OpenVinoPlugin() = default;
    ~OpenVinoPlugin() = default;

    bool ensure_loaded_locked();
    [[nodiscard]] bool is_npu_driver_outdated_locked() const noexcept;

    inline static std::atomic_bool s_exiting { false };
    mutable std::mutex m_mutex;
    Status m_status = Status::NotChecked;
    uint32_t m_npu_driver_version = 0;
    std::string m_npu_device_name;

    std::unique_ptr<BackendPlugin> m_backend;
    BackendApi m_api;
};

} // namespace asst
