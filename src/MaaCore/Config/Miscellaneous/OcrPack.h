#pragma once

#include "Common/AsstTypes.h"
#include "Config/AbstractResource.h"
#include "Config/GpuDeviceSelector.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cv
{
class Mat;
}

namespace asst
{
enum class OcrRuntimeBackend
{
    Uninitialized = 0,
    Cpu,
    DirectML,
    WebGPU,
    NcnnCpu,
};

struct OcrRuntimeStatus
{
    OcrRuntimeBackend active_backend = OcrRuntimeBackend::Uninitialized;
    bool fell_back_to_cpu = false;
    std::string fallback_reason;
};

constexpr std::string_view ocr_runtime_backend_name(OcrRuntimeBackend backend) noexcept
{
    switch (backend) {
    case OcrRuntimeBackend::Cpu:
        return "cpu";
    case OcrRuntimeBackend::DirectML:
        return "directml";
    case OcrRuntimeBackend::WebGPU:
        return "webgpu";
    case OcrRuntimeBackend::NcnnCpu:
        return "ncnn_cpu";
    case OcrRuntimeBackend::Uninitialized:
    default:
        return "uninitialized";
    }
}

class OcrPack : public AbstractResource
{
public:
    using Result = TextRect;
    using ResultsVec = std::vector<Result>;

public:
    OcrPack();
    virtual ~OcrPack() override;

    virtual bool load(const std::filesystem::path& path) override;
    bool load_with_override(const std::filesystem::path& base_path, const std::filesystem::path& override_path);

    void use_cpu();
    void use_gpu(GpuDeviceSelector selector);

    [[nodiscard]] const std::optional<GpuDeviceSelector>& gpu_selector() const noexcept { return m_gpu_selector; }

    [[nodiscard]] const OcrRuntimeStatus& runtime_status() const noexcept { return m_runtime_status; }

    [[nodiscard]] bool last_recognize_ok() const noexcept { return m_last_recognize_ok; }

    [[nodiscard]] const std::string& last_recognize_error() const noexcept { return m_last_recognize_error; }

    ResultsVec recognize(const cv::Mat& image, bool without_det = false, const std::optional<Rect>& base_roi = {});

protected:
    bool apply_model_paths(const std::filesystem::path& path);
    bool finalize_load();
    bool check_and_load();
    [[nodiscard]] bool pipeline_ready() const;
    void release_models();
    bool create_pipeline(bool force_cpu);
    bool warmup();

    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::optional<GpuDeviceSelector> m_gpu_selector = std::nullopt;
    bool m_gpu_active = false;
    OcrRuntimeStatus m_runtime_status;
    bool m_last_recognize_ok = true;
    std::string m_last_recognize_error;
};

class WordOcr final : public MAA_NS::SingletonHolder<WordOcr>, public OcrPack
{
    friend class MAA_NS::SingletonHolder<WordOcr>;
};

class CharOcr final : public MAA_NS::SingletonHolder<CharOcr>, public OcrPack
{
    friend class MAA_NS::SingletonHolder<CharOcr>;
};
}
