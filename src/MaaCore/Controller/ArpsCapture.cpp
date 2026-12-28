#include "ArpsCapture.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <fstream>

#include <boost/uuid/detail/sha1.hpp>

#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

asst::ArpsCapture::~ArpsCapture()
{
    uninit();
}

bool asst::ArpsCapture::init(
    const std::filesystem::path& apk_path,
    Commands commands,
    Config config,
    PlatformIO* platform_io,
    std::function<bool()> should_stop)
{
    LogTraceFunction;

    uninit();
    {
        std::lock_guard lock(m_mutex);
        m_stopping = false;
    }
    if (!platform_io) {
        LogError << __FUNCTION__ << "| platform_io is null";
        return false;
    }

    m_commands = std::move(commands);
    m_config = std::move(config);
    m_platform_io = platform_io;
    m_should_stop = std::move(should_stop);
    if (is_stopping()) {
        m_platform_io = nullptr;
        m_should_stop = {};
        return false;
    }
    if (!device_apk_matches(apk_path) && !run_command(m_commands.push, 60'000)) {
        LogError << __FUNCTION__ << "| failed to push device apk";
        m_platform_io = nullptr;
        m_should_stop = {};
        return false;
    }

    m_idle_thread = std::thread(&ArpsCapture::idle_proc, this);
    m_inited = true;
    return true;
}

bool asst::ArpsCapture::device_apk_matches(const std::filesystem::path& apk_path) const
{
    std::ifstream file(apk_path, std::ios::binary);
    if (!file || m_commands.hash.empty()) {
        return false;
    }

    boost::uuids::detail::sha1 hash;
    std::array<char, 8192> buffer;
    while (file.read(buffer.data(), buffer.size()) || file.gcount() > 0) {
        hash.process_bytes(buffer.data(), static_cast<size_t>(file.gcount()));
    }
    if (file.bad() || !file.eof()) {
        return false;
    }
    boost::uuids::detail::sha1::digest_type digest;
    hash.get_digest(digest);
    std::string local_hash;
    for (auto part : digest) {
        local_hash += std::format("{:0{}x}", part, sizeof(part) * 2);
    }

    std::string output;
    std::string socket_output;
    const auto status =
        m_platform_io
            ->call_command(m_commands.hash, false, output, socket_output, 5000, std::chrono::steady_clock::now());
    return status && *status == 0 && output.substr(0, output.find_first_of(" \t\r\n")) == local_hash;
}

void asst::ArpsCapture::uninit() noexcept
{
    m_inited = false;
    try {
        {
            std::lock_guard lock(m_mutex);
            m_stopping = true;
        }
        m_idle_cv.notify_all();
        if (m_idle_thread.joinable()) {
            m_idle_thread.join();
        }

        std::lock_guard lock(m_mutex);
        close_session("host_uninit");
        m_verified = false;
        m_platform_io = nullptr;
        m_should_stop = {};
    }
    catch (const std::exception& e) {
        LogError << __FUNCTION__ << "| exception:" << e.what();
    }
}

bool asst::ArpsCapture::ensure_session()
{
    std::lock_guard lock(m_mutex);
    if (!m_inited) {
        return false;
    }
    if (m_receiver) {
        return true;
    }
    if (!open_session()) {
        on_failure("failed to open session");
        return false;
    }
    return true;
}

std::optional<cv::Mat> asst::ArpsCapture::screencap()
{
    std::lock_guard lock(m_mutex);

    // 会话中途失效（设备端被杀、连接断开）时重建一次
    for (int attempt = 0; attempt < 2 && m_inited; ++attempt) {
        if (!m_receiver && !open_session()) {
            on_failure("failed to open session");
            return std::nullopt;
        }
        if (m_idle && !resume_power()) {
            close_session("resume_power_failed");
            continue;
        }
        if (auto image = request_frame()) {
            m_verified = true;
            m_last_capture = std::chrono::steady_clock::now();
            m_idle_cv.notify_all();
            return image;
        }
        close_session("request_frame_failed");
    }
    if (m_inited) {
        on_failure("failed to capture frame after retry");
    }
    return std::nullopt;
}

void asst::ArpsCapture::on_failure(const std::string& what)
{
    if (m_verified) {
        LogWarn << __FUNCTION__ << "|" << what << ", keep ARPS for later retry";
        return;
    }
    LogError << __FUNCTION__ << "|" << what << ", ARPS is disabled for this connection";
    m_inited = false;
}

bool asst::ArpsCapture::open_session()
{
    LogTraceFunction;

    std::string error;
    auto receiver = std::make_unique<arps::ArpsReceiver>();
    if (!receiver->Listen("127.0.0.1", 0, &error)) {
        LogError << __FUNCTION__ << "| listen failed:" << error;
        return false;
    }
    m_port = receiver->listen_port();
    m_token = arps::GenerateSessionToken();
    receiver->SetExpectedSessionToken(m_token);
    m_receiver = std::move(receiver);

    if (is_stopping()) {
        close_session("cancelled");
        return false;
    }
    auto reverse_output = run_command(session_command(m_commands.reverse), 10'000);
    if (!reverse_output) {
        close_session("reverse_failed");
        return false;
    }
    utils::string_trim(*reverse_output, [](char c) { return !std::isspace(static_cast<unsigned char>(c)); });
    if (!utils::chars_to_number<std::uint16_t, true>(*reverse_output, m_device_port) || m_device_port == 0) {
        LogError << __FUNCTION__ << "| unexpected reverse output:" << *reverse_output;
        m_device_port = 0;
        close_session("reverse_failed");
        return false;
    }
    m_reverse_added = true;
    if (is_stopping()) {
        close_session("cancelled");
        return false;
    }
    // 设备端在 shell 的 stdin 关闭后被 kill，m_device_process 析构即结束设备端
    m_device_process = m_platform_io->interactive_shell(session_command(m_commands.call));
    if (!m_device_process) {
        LogError << __FUNCTION__ << "| failed to start device process";
        close_session("start_device_failed");
        return false;
    }
    const auto accept_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kAcceptTimeoutMs);
    while (true) {
        if (is_stopping()) {
            close_session("cancelled");
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(accept_deadline - std::chrono::steady_clock::now())
                .count();
        if (remaining <= 0) {
            LogError << __FUNCTION__ << "| accept failed: accept timeout";
            close_session("accept_failed");
            return false;
        }
        const int slice_ms = static_cast<int>(std::min<int64_t>(remaining, kAcceptSliceMs));
        const auto accept_status = m_receiver->AcceptOnce(slice_ms, &error);
        if (accept_status == arps::ArpsAcceptStatus::Connected) {
            break;
        }
        if (accept_status == arps::ArpsAcceptStatus::Error) {
            LogError << __FUNCTION__ << "| accept failed:" << error;
            close_session("accept_failed");
            return false;
        }
    }

    const auto hello = m_receiver->ReadNext(kReplyTimeoutMs);
    if (hello.status != arps::ArpsReadStatus::Hello || !check_protocol(hello)) {
        LogError << __FUNCTION__ << "| invalid HELLO, status:" << static_cast<int>(hello.status) << hello.message;
        close_session("hello_failed");
        return false;
    }
    LogInfo << __FUNCTION__ << "| HELLO:" << hello.json;

    arps::ArpsStartOptions options;
    options.display_id = m_config.display_id;
    options.compression = m_config.compression;
    options.max_packet_len = m_config.max_packet_len;
    options.power_on_if_screen_off = m_config.power_on_if_screen_off;
    options.keep_screen_on = m_config.keep_screen_on;
    options.capture_mode = m_config.capture_mode;
    options.exit_power_mode = m_config.exit_power_mode;
    options.stream_mode = "pull";
    if (!m_receiver->SendStart(options, &error)) {
        LogError << __FUNCTION__ << "| send START failed:" << error;
        close_session("start_failed");
        return false;
    }

    // READY 在设备端完成首帧预热后才返回，首次采集可能接近 1 秒
    const auto ready = m_receiver->ReadNext(kReadyTimeoutMs);
    if (ready.status != arps::ArpsReadStatus::Ready || !check_protocol(ready)) {
        LogError << __FUNCTION__ << "| invalid READY, status:" << static_cast<int>(ready.status) << ready.message
                 << ready.json;
        close_session("ready_failed");
        return false;
    }
    LogInfo << __FUNCTION__ << "| READY:" << ready.json;

    m_last_capture = std::chrono::steady_clock::now();
    m_idle = false;
    m_idle_cv.notify_all();
    return true;
}

void asst::ArpsCapture::close_session(const std::string& reason)
{
    if (!m_receiver) {
        return;
    }
    LogInfo << __FUNCTION__ << "| reason:" << reason;

    std::string error;
    if (m_receiver->client_socket() != arps::kInvalidArpsSocket) {
        if (m_receiver->SendStop(reason, &error)) {
            // 留出短暂窗口等待设备端收到 STOP 并主动断开，避免立刻关 socket / kill 打断 exit_power_mode
            const auto ack = m_receiver->ReadNext(kStopAckTimeoutMs);
            if (ack.status != arps::ArpsReadStatus::Closed && ack.status != arps::ArpsReadStatus::Stop) {
                LogDebug << __FUNCTION__ << "| STOP ack wait ended with status:" << static_cast<int>(ack.status);
            }
        }
        else {
            LogWarn << __FUNCTION__ << "| send STOP failed:" << error;
        }
    }
    m_receiver->Close();
    m_receiver.reset();
    m_device_process.reset();
    if (m_reverse_added) {
        m_reverse_added = false;
        run_command(session_command(m_commands.remove_reverse), 5000);
    }

    m_port = 0;
    m_device_port = 0;
    m_token.clear();
    m_idle = false;
}

bool asst::ArpsCapture::resume_power()
{
    m_idle = false;
    if (!m_config.keep_screen_on && !m_config.power_on_if_screen_off) {
        return true;
    }

    std::optional<bool> keep_screen_on;
    if (m_config.keep_screen_on) {
        keep_screen_on = true;
    }
    return send_power_control("screencap_resume", keep_screen_on, m_config.power_on_if_screen_off, true);
}

bool asst::ArpsCapture::send_power_control(
    const std::string& reason,
    std::optional<bool> keep_screen_on,
    bool power_on_if_screen_off,
    bool wait_reply)
{
    arps::ArpsPowerControlOptions options;
    options.display_id = m_config.display_id;
    options.request_id = reason + "-" + std::to_string(++m_request_seq);
    options.reason = reason;
    options.keep_screen_on = keep_screen_on;
    if (power_on_if_screen_off) {
        options.power_on_if_screen_off = true;
    }

    std::string error;
    if (!m_receiver->SendPowerControl(options, &error)) {
        LogWarn << __FUNCTION__ << "| send POWER_CONTROL failed:" << error;
        return false;
    }
    if (!wait_reply) {
        LogInfo << __FUNCTION__ << "| reason:" << reason << "sent without waiting for reply";
        return true;
    }

    const auto result = read_reply(arps::ArpsReadStatus::PowerState, options.request_id, kReplyTimeoutMs);
    if (result.status != arps::ArpsReadStatus::PowerState) {
        LogWarn << __FUNCTION__ << "| no POWER_STATE for" << options.request_id;
        return false;
    }
    const auto& state = result.power_state;
    if (!state.ok) {
        LogWarn << __FUNCTION__ << "| POWER_CONTROL rejected:" << state.error;
        return false;
    }
    LogInfo << __FUNCTION__ << "| reason:" << reason << "screen_on:" << state.screen_on
            << "wake_lock:" << state.wake_lock_held_by_arps;
    return true;
}

std::optional<cv::Mat> asst::ArpsCapture::request_frame()
{
    const auto request_id = "frame-" + std::to_string(++m_request_seq);
    std::string error;
    if (!m_receiver->RequestFrame(request_id, &error)) {
        LogWarn << __FUNCTION__ << "| send FRAME_REQUEST failed:" << error;
        return std::nullopt;
    }

    const auto result = read_reply(arps::ArpsReadStatus::Frame, request_id, kReplyTimeoutMs);
    if (result.status == arps::ArpsReadStatus::Frame) {
        return to_bgr(result.frame);
    }
    return std::nullopt;
}

arps::ArpsReadResult
    asst::ArpsCapture::read_reply(arps::ArpsReadStatus expected, const std::string& request_id, int timeout_ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0) {
            arps::ArpsReadResult timeout;
            timeout.status = arps::ArpsReadStatus::Timeout;
            return timeout;
        }

        auto result = m_receiver->ReadNext(static_cast<int>(remaining));
        switch (result.status) {
        case arps::ArpsReadStatus::Frame:
            if (expected == arps::ArpsReadStatus::Frame && result.frame.request_id == request_id) {
                return result;
            }
            LogInfo << __FUNCTION__ << "| drop stale FRAME:" << result.frame.request_id;
            break;
        case arps::ArpsReadStatus::PowerState:
            if (expected == arps::ArpsReadStatus::PowerState && result.power_state.request_id == request_id) {
                return result;
            }
            LogInfo << __FUNCTION__ << "| drop stale POWER_STATE:" << result.power_state.request_id;
            break;
        case arps::ArpsReadStatus::Hello:
        case arps::ArpsReadStatus::Ready:
            LogWarn << __FUNCTION__ << "| unexpected packet:" << result.json;
            break;
        case arps::ArpsReadStatus::Timeout:
            return result;
        default:
            LogWarn << __FUNCTION__ << "| read failed, status:" << static_cast<int>(result.status) << result.message
                    << result.json;
            return result;
        }
    }
}

std::optional<std::string> asst::ArpsCapture::run_command(const std::string& cmd, int64_t timeout_ms)
{
    if (!m_platform_io) {
        return std::nullopt;
    }

    std::string pipe_data;
    std::string sock_data;
    const auto ret =
        m_platform_io->call_command(cmd, false, pipe_data, sock_data, timeout_ms, std::chrono::steady_clock::now());
    if (!ret || *ret != 0) {
        LogWarn << __FUNCTION__ << "| command failed:" << cmd << "output:" << pipe_data;
        return std::nullopt;
    }
    return pipe_data;
}

std::string asst::ArpsCapture::session_command(const std::string& cmd) const
{
    return utils::string_replace_all(
        cmd,
        {
            { "[ArpsPort]", std::to_string(m_port) },
            { "[ArpsDevicePort]", std::to_string(m_device_port) },
            { "[ArpsToken]", m_token },
        });
}

bool asst::ArpsCapture::is_stopping() const
{
    return m_stopping || (m_should_stop && m_should_stop());
}

void asst::ArpsCapture::idle_proc()
{
    std::unique_lock lock(m_mutex);
    while (!m_stopping) {
        if (!m_receiver || m_idle) {
            m_idle_cv.wait(lock);
            continue;
        }
        const auto idle_at = m_last_capture + kIdleDuration;
        if (std::chrono::steady_clock::now() < idle_at) {
            m_idle_cv.wait_until(lock, idle_at);
            continue;
        }

        // 任务间隙释放 wake lock，避免实体机屏幕一直常亮；下次截图前由 resume_power 恢复。不等回复以免持锁阻塞截图
        m_idle = true;
        if (m_config.keep_screen_on && !send_power_control("screencap_idle", false, false, false)) {
            close_session("idle_release_failed");
        }
    }
}

bool asst::ArpsCapture::check_protocol(const arps::ArpsReadResult& result)
{
    if (result.protocol_major == arps::kProtocolMajor && result.protocol_minor >= arps::kProtocolMinor) {
        return true;
    }
    LogError << __FUNCTION__ << "| unsupported protocol" << result.protocol_major << "." << result.protocol_minor
             << ", required" << arps::kProtocolMajor << "." << arps::kProtocolMinor << "or newer";
    return false;
}

std::optional<cv::Mat> asst::ArpsCapture::to_bgr(const arps::ArpsFrame& frame)
{
    const auto width = static_cast<int>(frame.meta.width);
    const auto height = static_cast<int>(frame.meta.height);
    const auto row_bytes = static_cast<size_t>(frame.meta.row_bytes);
    if (width <= 0 || height <= 0 || row_bytes < static_cast<size_t>(width) * 4 ||
        frame.argb8888.size() < row_bytes * static_cast<size_t>(height)) {
        LogError << __FUNCTION__ << "| invalid frame" << width << "x" << height << "row_bytes:" << row_bytes;
        return std::nullopt;
    }

    // ARPS 像素按 R, G, B, A 字节序排列
    cv::Mat rgba(height, width, CV_8UC4, const_cast<std::uint8_t*>(frame.argb8888.data()), row_bytes);
    cv::Mat bgr;
    cv::cvtColor(rgba, bgr, cv::COLOR_RGBA2BGR);
    return bgr;
}
