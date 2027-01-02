#ifdef __ANDROID__

#include "OnnxSessions.h"

#include <cstring>
#include <string_view>

#include <ncnn/net.h>

#include "Utils/Logger.hpp"
#include "Utils/NcnnHelper.hpp"
#include "Utils/Platform.hpp"

namespace asst::onnx_ncnn
{

std::string extract_model_name(const std::filesystem::path& path)
{
    const std::string filename = utils::path_to_utf8_string(path.filename());
    constexpr std::string_view kNcnnParamSuffix = ".ncnn.param";
    constexpr std::string_view kOnnxSuffix = ".onnx";
    if (filename.ends_with(kNcnnParamSuffix)) {
        return filename.substr(0, filename.size() - kNcnnParamSuffix.size());
    }
    if (filename.ends_with(kOnnxSuffix)) {
        return filename.substr(0, filename.size() - kOnnxSuffix.size());
    }
    return utils::path_to_utf8_string(path.stem());
}

std::pair<std::filesystem::path, std::filesystem::path> resolve_ncnn_paths(const std::filesystem::path& path)
{
    using namespace asst::utils::path_literals;

    std::filesystem::path param = path;
    if (param.extension() == ".onnx"_p) {
        const std::string stem = utils::path_to_utf8_string(param.stem());
        param = param.parent_path() / utils::path(stem + ".ncnn.param");
    }
    std::filesystem::path bin = param;
    bin.replace_extension(".bin"_p);
    return { std::move(param), std::move(bin) };
}

} // namespace asst::onnx_ncnn

namespace asst
{

using namespace asst::onnx_ncnn;

OnnxSessions::~OnnxSessions() = default;

bool OnnxSessions::load(const std::filesystem::path& path)
{
    LogTraceFunction;
    std::lock_guard lock(m_mutex);

    const auto [param_path, bin_path] = resolve_ncnn_paths(path);
    if (!std::filesystem::is_regular_file(param_path) || !std::filesystem::is_regular_file(bin_path)) {
        LogError << __FUNCTION__ << "ncnn model files missing:" << param_path << bin_path;
        return false;
    }

    const std::string name = extract_model_name(param_path);
    m_model_paths[name] = param_path;

    auto session_it = m_sessions.find(name);
    if (session_it == m_sessions.end()) {
        m_pending_reload.erase(name);
        LogInfo << __FUNCTION__ << "registered ncnn model:" << name << "->" << param_path;
        return true;
    }

    if (session_it->second.param_path == param_path) {
        // 内存中已加载的模型本身就是该路径（例如热更期间先切到 B 又切回 A），无需延迟销毁
        m_pending_reload.erase(name);
        return true;
    }

    if (auto users = m_session_users.find(name); users != m_session_users.end() && users->second > 0) {
        m_pending_reload.insert(name);
        LogWarn << __FUNCTION__ << "model path changed while session is in use, deferring reload:" << name;
        return true;
    }

    m_sessions.erase(session_it);
    m_pending_reload.erase(name);
    LogInfo << __FUNCTION__ << "re-registered ncnn model:" << name << "->" << param_path;
    return true;
}

std::shared_ptr<ncnn::Net> OnnxSessions::get_or_create(const std::string& name)
{
    if (auto it = m_sessions.find(name); it != m_sessions.end()) {
        return it->second.net;
    }

    auto path_it = m_model_paths.find(name);
    if (path_it == m_model_paths.end()) {
        LogError << __FUNCTION__ << "ncnn model not registered:" << name;
        return nullptr;
    }

    const auto [param_path, bin_path] = resolve_ncnn_paths(path_it->second);
    auto net = std::make_shared<ncnn::Net>();
    ncnn_helper::configure_cpu_fp32_options(net->opt, ncnn_helper::default_cpu_threads());

    if (net->load_param(utils::path_to_utf8_string(param_path).c_str()) != 0) {
        LogError << __FUNCTION__ << "load_param failed:" << param_path;
        return nullptr;
    }
    if (net->load_model(utils::path_to_utf8_string(bin_path).c_str()) != 0) {
        LogError << __FUNCTION__ << "load_model failed:" << bin_path;
        return nullptr;
    }

    LogInfo << __FUNCTION__ << "loaded ncnn model:" << name << "threads=" << net->opt.num_threads;
    m_sessions.emplace(name, LoadedSession { net, param_path });
    return net;
}

int OnnxSessions::recommended_threads() const noexcept
{
    return ncnn_helper::default_cpu_threads();
}

std::optional<OnnxSessions::NcnnOutput> OnnxSessions::run(const std::string& name, const NcnnInput& input)
{
    if (!input.chw_data || input.channels <= 0 || input.width <= 0 || input.height <= 0) {
        LogError << __FUNCTION__ << "invalid ncnn input shape for:" << name;
        return std::nullopt;
    }

    std::shared_ptr<ncnn::Net> net;
    {
        std::lock_guard lock(m_mutex);
        net = get_or_create(name);
    }
    if (!net) {
        return std::nullopt;
    }

    const auto& in_indexes = net->input_indexes();
    const auto& out_indexes = net->output_indexes();
    if (in_indexes.empty() || out_indexes.empty()) {
        LogError << __FUNCTION__ << "ncnn model has empty input/output blobs:" << name;
        return std::nullopt;
    }

    ncnn::Mat in(input.width, input.height, input.channels);
    const std::size_t plane = static_cast<std::size_t>(input.width) * static_cast<std::size_t>(input.height);
    for (int c = 0; c < input.channels; ++c) {
        std::memcpy(in.channel(c), input.chw_data + static_cast<std::size_t>(c) * plane, plane * sizeof(float));
    }

    ncnn::Mat out;
    {
        ncnn::Extractor ex = net->create_extractor();
        if (input.blob_alloc) {
            ex.set_blob_allocator(input.blob_alloc);
        }
        if (input.workspace_alloc) {
            ex.set_workspace_allocator(input.workspace_alloc);
        }
        if (ex.input(in_indexes[0], in) != 0) {
            LogError << __FUNCTION__ << "ncnn input failed:" << name;
            return std::nullopt;
        }
        if (ex.extract(out_indexes[0], out) != 0) {
            LogError << __FUNCTION__ << "ncnn extract failed:" << name;
            return std::nullopt;
        }
    }

    NcnnOutput res;
    if (out.dims == 1) {
        res.shape = { 1, static_cast<int64_t>(out.w) };
        res.data.resize(static_cast<std::size_t>(out.w));
        std::memcpy(res.data.data(), out.row(0), res.data.size() * sizeof(float));
    }
    else if (out.dims == 2) {
        res.shape = { 1, static_cast<int64_t>(out.h), static_cast<int64_t>(out.w) };
        res.data.resize(static_cast<std::size_t>(out.h) * static_cast<std::size_t>(out.w));
        for (int r = 0; r < out.h; ++r) {
            std::memcpy(
                res.data.data() + static_cast<std::size_t>(r) * static_cast<std::size_t>(out.w),
                out.row(r),
                static_cast<std::size_t>(out.w) * sizeof(float));
        }
    }
    else if (out.dims == 3) {
        res.shape = { 1, static_cast<int64_t>(out.c), static_cast<int64_t>(out.h), static_cast<int64_t>(out.w) };
        const std::size_t row_elems = static_cast<std::size_t>(out.w);
        const std::size_t ch_elems = static_cast<std::size_t>(out.h) * row_elems;
        res.data.resize(static_cast<std::size_t>(out.c) * ch_elems);
        for (int c = 0; c < out.c; ++c) {
            const ncnn::Mat ch = out.channel(c);
            for (int r = 0; r < out.h; ++r) {
                std::memcpy(
                    res.data.data() + static_cast<std::size_t>(c) * ch_elems + static_cast<std::size_t>(r) * row_elems,
                    ch.row(r),
                    row_elems * sizeof(float));
            }
        }
    }
    else {
        LogError << __FUNCTION__ << "ncnn unexpected output dims:" << out.dims;
        return std::nullopt;
    }

    return res;
}

bool OnnxSessions::acquire(const std::string& name)
{
    std::lock_guard lock(m_mutex);
    auto net = get_or_create(name);
    if (!net) {
        return false;
    }
    ++m_session_users[name];
    return true;
}

void OnnxSessions::release(const std::string& name)
{
    std::lock_guard lock(m_mutex);
    auto it = m_session_users.find(name);
    if (it == m_session_users.end() || it->second == 0) {
        return;
    }
    --it->second;
    if (it->second == 0) {
        m_session_users.erase(it);
        if (m_pending_reload.erase(name) > 0) {
            m_sessions.erase(name);
        }
    }
}

bool OnnxSessions::use_cpu()
{
    return true;
}

bool OnnxSessions::use_gpu(GpuDeviceSelector)
{
    LogInfo << __FUNCTION__ << "Android ncnn backend uses CPU; ignoring GPU selector";
    return false;
}

} // namespace asst

#endif // __ANDROID__
