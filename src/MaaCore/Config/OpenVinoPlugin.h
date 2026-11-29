#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Config/GpuDeviceSelector.h"
#include "MaaOpenVinoApi.h"

namespace asst
{

class OpenVinoPlugin final
{
public:
    enum class Status
    {
        NotChecked,
        NotInstalled,
        AbiMismatch,
        LoadFailed,
        Ready,
    };

    struct InferResult
    {
        std::vector<float> data;
        std::vector<int64_t> shape;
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

        MaaOvOutputBuffer* raw() noexcept { return &m_buf; }

        const MaaOvOutputBuffer* raw() const noexcept { return &m_buf; }

    private:
        MaaOvOutputBuffer m_buf {};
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

    Status status();
    bool is_installed();
    bool ensure_loaded();

    bool probe(OpenVINODevice device, const std::filesystem::path& model_path);

    [[nodiscard]] uint32_t npu_driver_version() const noexcept { return m_npu_driver_version; }

    [[nodiscard]] const std::string& npu_device_name() const noexcept { return m_npu_device_name; }

    [[nodiscard]] bool is_npu_driver_outdated() const noexcept;
    bool npu_unavailable();
    void mark_npu_unavailable(const char* reason);

    MaaOvStatus compile_static(
        const std::filesystem::path& model_path,
        std::string_view device,
        std::string_view cache_subdir,
        std::span<const int64_t> input_shape,
        MaaOvModelHandle& out_handle,
        std::string& exec_device,
        std::string& error);

    MaaOvStatus infer(
        MaaOvModelHandle handle,
        std::span<const float> input_data,
        std::span<const int64_t> input_shape,
        OutputBuffer& output_buf,
        bool caller_holds_npu_lock,
        std::string& error);

    void release_model(MaaOvModelHandle handle, bool abandon_if_npu);

    [[nodiscard]] static std::filesystem::path module_directory();

private:
    OpenVinoPlugin() = default;
    ~OpenVinoPlugin() = default;

    bool ensure_loaded_locked();
    void sync_init_paths_locked();

    std::mutex m_mutex;
    Status m_status = Status::NotChecked;
    std::filesystem::path m_plugin_dir;
    bool m_cache_synced = false;
    uint32_t m_npu_driver_version = 0;
    std::string m_npu_device_name;

    using FnAbiVersion = uint32_t (*)();
    using FnInit = int32_t (*)(const char*, const char*);
    using FnShutdown = void (*)();
    using FnProbe = int32_t (*)(const char*, const char*);
    using FnNpuInfo = int32_t (*)(uint32_t*, char*, size_t);
    using FnNpuUnavailable = int32_t (*)();
    using FnMarkNpuUnavailable = void (*)(const char*);
    using FnNpuLockAcquire = MaaOvStatus (*)(uint32_t);
    using FnNpuLockRelease = void (*)();
    using FnCompileStatic = MaaOvStatus (*)(
        const char*,
        const char*,
        const char*,
        const int64_t*,
        size_t,
        MaaOvModelHandle*,
        char*,
        size_t,
        char*,
        size_t);
    using FnInfer =
        MaaOvStatus (*)(MaaOvModelHandle, const MaaOvTensorView*, MaaOvOutputBuffer*, int32_t, char*, size_t);
    using FnOutputFree = void (*)(MaaOvOutputBuffer*);
    using FnReleaseModel = void (*)(MaaOvModelHandle, int32_t);

    FnAbiVersion m_abi_version = nullptr;
    FnInit m_init = nullptr;
    FnShutdown m_shutdown = nullptr;
    FnProbe m_probe = nullptr;
    FnNpuInfo m_npu_info = nullptr;
    FnNpuUnavailable m_npu_unavailable = nullptr;
    FnMarkNpuUnavailable m_mark_npu_unavailable = nullptr;
    FnNpuLockAcquire m_npu_lock_acquire = nullptr;
    FnNpuLockRelease m_npu_lock_release = nullptr;
    FnCompileStatic m_compile_static = nullptr;
    FnInfer m_infer = nullptr;
    FnOutputFree m_output_free = nullptr;
    FnReleaseModel m_release_model = nullptr;

    void* m_module = nullptr;
    std::vector<void*> m_preloaded_modules;
};

} // namespace asst
