#include "ScreencapAgent.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/write.hpp>

#include "Platform/PlatformIO.h"
#include "ScreencapAgentCrypto.h"
#include "Utils/Logger.hpp"

// 协议见 tools/ScreencapAgent/src/plus/maa/screencap/Agent.java，整数均为大端
struct asst::ScreencapAgent::Impl
{
    static constexpr uint32_t AuthMagic = 0x4D434155;  // "MCAU"
    static constexpr uint32_t HelloMagic = 0x4D434150; // "MCAP"
    static constexpr uint32_t FrameMagic = 0x4D434652; // "MCFR"
    static constexpr uint32_t ErrorMagic = 0x4D434552; // "MCER"
    static constexpr uint32_t ProtocolVersion = 3;

    static constexpr uint8_t OpCapture = 1;
    static constexpr uint8_t RequestWholeFrame = 1;
    static constexpr uint8_t RequestChecksum = 2;
    static constexpr uint32_t FrameWholeFrame = 1;
    static constexpr uint32_t FrameChecksum = 2;

    static constexpr size_t AuthTokenSize = 16;
    static constexpr size_t NonceSize = 32;
    static constexpr size_t HelloSize = 16;
    static constexpr size_t RecordTagSize = 16;
    static constexpr size_t FrameHeaderSize = 48;
    static constexpr size_t MaxFrameSide = 16'384;
    static constexpr size_t MaxTileSize = 1024;
    static constexpr size_t MaxMessageSize = 4096;

    // 设备忙时启动与截图都可能明显变慢，超时放宽一些，失败后上层会回退到 adb 截图。
    // 连不回本机的设备每次连接都要白等 AcceptTimeout，不宜过长；代理自己的连接超时为 2 秒
    static constexpr std::chrono::milliseconds AcceptTimeout { 4000 };
    static constexpr std::chrono::milliseconds HandshakeTimeout { 5000 };
    static constexpr std::chrono::milliseconds FrameTimeout { 10'000 };

    struct FrameHeader
    {
        size_t width = 0;
        size_t height = 0;
        int source_width = 0;
        int source_height = 0;
        uint32_t flags = 0;
        size_t tile_size = 0;
        size_t dirty_tiles = 0;
        size_t payload_size = 0;
        uint32_t capture_us = 0;
        uint32_t encode_us = 0;
        uint32_t checksum = 0;
    };

    enum class CaptureResult
    {
        Success,
        TransportError,
        InvalidData,
        DeviceError,
    };

    static uint32_t read_be32(const uint8_t* data);

    bool start();
    void stop() noexcept;
    CaptureResult capture(cv::Mat& image, bool whole_frame);
    bool apply_frame(const FrameHeader& header);
    uint32_t frame_checksum() const;

    bool read_exact(void* buffer, size_t size, std::chrono::milliseconds timeout);
    bool write_all(const void* buffer, size_t size);
    bool write_record(std::span<const uint8_t> plaintext);
    CaptureResult read_record(std::vector<uint8_t>& plaintext, size_t max_size, std::chrono::milliseconds timeout);
    std::string read_message(std::chrono::milliseconds timeout);

    boost::asio::io_context m_context;
    boost::asio::ip::tcp::socket m_socket { m_context };
    // 持有设备内的代理进程，销毁即结束进程
    std::shared_ptr<IOHandler> m_process;

    Launcher m_launcher;
    std::array<screencap_agent_crypto::Digest, 4> m_session_keys {};
    uint64_t m_send_sequence = 0;
    uint64_t m_receive_sequence = 0;
    int m_target_short_side = 0;
    bool m_inited = false;
    bool m_worked = false;
    // 增量帧以上一帧为基准，基准不可信（刚启动、还原失败）时必须先要一幅整帧
    bool m_need_whole_frame = true;
    std::pair<int, int> m_source_size = { 0, 0 };

    cv::Mat m_frame; // 当前画面，BGR
    std::vector<uint8_t> m_payload;
};

uint32_t asst::ScreencapAgent::Impl::read_be32(const uint8_t* data)
{
    return static_cast<uint32_t>(data[0]) << 24 | static_cast<uint32_t>(data[1]) << 16 |
           static_cast<uint32_t>(data[2]) << 8 | static_cast<uint32_t>(data[3]);
}

bool asst::ScreencapAgent::Impl::read_exact(void* buffer, size_t size, std::chrono::milliseconds timeout)
{
    boost::system::error_code result = boost::asio::error::would_block;
    // MuMu 会把大帧拆成大量小包；累计一块后再唤醒，减少异步读取的回调与 CPU 开销。
    // 最后一块按剩余字节数等待，小消息保持低水位为 1，避免握手、帧头或尾块一直等不到。
    boost::system::error_code option_result;
    int watermark = 0;
    const auto completion = [&](const boost::system::error_code& ec, size_t received) -> size_t {
        if (ec) {
            return 0;
        }
        const size_t remaining = size - received;
        const size_t chunk = std::min(remaining, size_t { 65'536 });
        const int next_watermark = size >= 65'536 && chunk != 0 ? static_cast<int>(chunk) : 1;
        if (watermark != next_watermark) {
            m_socket.set_option(boost::asio::socket_base::receive_low_watermark(next_watermark), option_result);
            if (option_result) {
                return 0;
            }
            watermark = next_watermark;
        }
        return chunk;
    };
    boost::asio::async_read(
        m_socket,
        boost::asio::buffer(buffer, size),
        completion,
        [&result](const boost::system::error_code& ec, size_t) { result = ec; });

    m_context.restart();
    m_context.run_for(timeout);
    if (!m_context.stopped()) {
        // 超时：关闭连接以取消读操作，并等回调返回，回调引用的局部变量才不会悬空
        boost::system::error_code ignored;
        m_socket.close(ignored);
        m_context.run();
        LogWarn << __FUNCTION__ << "timeout" << VAR(size) << VAR(timeout.count());
        return false;
    }
    boost::system::error_code reset_result;
    m_socket.set_option(boost::asio::socket_base::receive_low_watermark(1), reset_result);
    if (option_result || reset_result) {
        LogWarn << __FUNCTION__ << "failed to set receive low watermark"
                << (option_result ? option_result : reset_result).message();
        return false;
    }
    if (result) {
        LogWarn << __FUNCTION__ << "failed" << VAR(size) << result.message();
        return false;
    }
    return true;
}

bool asst::ScreencapAgent::Impl::write_all(const void* buffer, size_t size)
{
    boost::system::error_code ec;
    boost::asio::write(m_socket, boost::asio::buffer(buffer, size), ec);
    if (ec) {
        LogWarn << __FUNCTION__ << "failed" << ec.message();
        return false;
    }
    return true;
}

bool asst::ScreencapAgent::Impl::write_record(std::span<const uint8_t> plaintext)
{
    using namespace screencap_agent_crypto;
    if (plaintext.size() > std::numeric_limits<uint32_t>::max()) {
        return false;
    }
    std::vector<uint8_t> ciphertext(plaintext.begin(), plaintext.end());
    crypt(ciphertext, m_session_keys[0], m_send_sequence);
    const auto tag = record_tag(m_session_keys[1], 0, m_send_sequence, ciphertext);
    std::vector<uint8_t> record;
    record.reserve(4 + ciphertext.size() + RecordTagSize);
    append_be32(record, static_cast<uint32_t>(ciphertext.size()));
    record.insert(record.end(), ciphertext.begin(), ciphertext.end());
    record.insert(record.end(), tag.begin(), tag.begin() + RecordTagSize);
    if (!write_all(record.data(), record.size())) {
        return false;
    }
    ++m_send_sequence;
    return true;
}

asst::ScreencapAgent::Impl::CaptureResult asst::ScreencapAgent::Impl::read_record(
    std::vector<uint8_t>& plaintext,
    size_t max_size,
    std::chrono::milliseconds timeout)
{
    using namespace screencap_agent_crypto;
    uint8_t length_data[4] = {};
    if (!read_exact(length_data, sizeof(length_data), timeout)) {
        return CaptureResult::TransportError;
    }
    const size_t length = read_be32(length_data);
    if (length > max_size) {
        LogError << __FUNCTION__ << "record exceeds limit" << VAR(length) << VAR(max_size);
        boost::system::error_code ignored;
        m_socket.close(ignored);
        return CaptureResult::InvalidData;
    }
    std::vector<uint8_t> record(length + RecordTagSize);
    if (!read_exact(record.data(), record.size(), timeout)) {
        return CaptureResult::TransportError;
    }
    const auto expected_tag = record_tag(m_session_keys[3], 1, m_receive_sequence, { record.data(), length });
    if (!secure_equal({ expected_tag.data(), RecordTagSize }, { record.data() + length, RecordTagSize })) {
        LogError << __FUNCTION__ << "record authentication failed";
        boost::system::error_code ignored;
        m_socket.close(ignored);
        return CaptureResult::InvalidData;
    }
    plaintext.assign(record.begin(), record.begin() + static_cast<std::ptrdiff_t>(length));
    crypt(plaintext, m_session_keys[2], m_receive_sequence);
    ++m_receive_sequence;
    return CaptureResult::Success;
}

std::string asst::ScreencapAgent::Impl::read_message(std::chrono::milliseconds timeout)
{
    uint8_t size_data[4] = {};
    if (!read_exact(size_data, sizeof(size_data), timeout)) {
        return {};
    }
    const size_t size = read_be32(size_data);
    if (size == 0 || size > MaxMessageSize) {
        // 长度不合理说明数据流已错位，后续内容不可信
        boost::system::error_code ignored;
        m_socket.close(ignored);
        return {};
    }
    std::string message(size, '\0');
    if (!read_exact(message.data(), size, timeout)) {
        return {};
    }
    return message;
}

bool asst::ScreencapAgent::Impl::start()
{
    LogTraceFunction;
    using boost::asio::ip::tcp;

    stop();
    if (!m_launcher) {
        return false;
    }

    boost::system::error_code ec;
    tcp::acceptor acceptor(m_context);
    const tcp::endpoint listen_endpoint(tcp::v4(), 0);
    acceptor.open(listen_endpoint.protocol(), ec);
    if (!ec) {
        acceptor.bind(listen_endpoint, ec);
    }
    if (!ec) {
        acceptor.listen(1, ec);
    }
    tcp::endpoint local_endpoint;
    if (!ec) {
        local_endpoint = acceptor.local_endpoint(ec);
    }
    if (ec) {
        LogError << __FUNCTION__ << "failed to listen" << ec.message();
        return false;
    }

    // The token is used only to authenticate fresh challenges; it is never sent over TCP.
    std::random_device random_device;
    std::array<uint8_t, AuthTokenSize * 2> token {};
    std::string token_hex;
    token_hex.reserve(token.size() * 2);
    constexpr char HexDigits[] = "0123456789abcdef";
    for (auto& byte : token) {
        byte = static_cast<uint8_t>(random_device());
        token_hex += HexDigits[byte >> 4];
        token_hex += HexDigits[byte & 0xF];
    }

    m_process = m_launcher(local_endpoint.port(), token_hex);
    if (!m_process) {
        LogError << __FUNCTION__ << "failed to launch the agent";
        return false;
    }

    boost::system::error_code accept_result = boost::asio::error::would_block;
    acceptor.async_accept(m_socket, [&accept_result](const boost::system::error_code& e) { accept_result = e; });
    m_context.restart();
    m_context.run_for(AcceptTimeout);
    if (!m_context.stopped()) {
        acceptor.close(ec);
        m_context.run();
    }
    acceptor.close(ec);
    if (accept_result) {
        // 代理起不来（设备不支持、连不回本机等）时它的报错在 shell 输出里
        LogWarn << __FUNCTION__ << "agent did not connect back" << accept_result.message()
                << "| agent output:" << m_process->read(1);
        stop();
        return false;
    }
    m_socket.set_option(tcp::no_delay(true), ec);

    using namespace screencap_agent_crypto;
    std::array<uint8_t, NonceSize> host_nonce {};
    for (auto& byte : host_nonce) {
        byte = static_cast<uint8_t>(random_device());
    }
    std::array<uint8_t, 8 + NonceSize> auth {};
    auth[0] = static_cast<uint8_t>(AuthMagic >> 24);
    auth[1] = static_cast<uint8_t>(AuthMagic >> 16);
    auth[2] = static_cast<uint8_t>(AuthMagic >> 8);
    auth[3] = static_cast<uint8_t>(AuthMagic);
    auth[7] = static_cast<uint8_t>(ProtocolVersion);
    std::copy(host_nonce.begin(), host_nonce.end(), auth.begin() + 8);
    if (!write_all(auth.data(), auth.size())) {
        stop();
        return false;
    }

    std::array<uint8_t, NonceSize * 2> agent_response {};
    if (!read_exact(agent_response.data(), agent_response.size(), HandshakeTimeout)) {
        stop();
        return false;
    }
    const std::span<const uint8_t> agent_nonce(agent_response.data(), NonceSize);
    const auto expected_agent_proof = labeled_hmac(
        { token.data() + AuthTokenSize, AuthTokenSize },
        "MAA-Screencap-Agent-v3/agent-proof",
        host_nonce,
        agent_nonce);
    if (!secure_equal(expected_agent_proof, { agent_response.data() + NonceSize, expected_agent_proof.size() })) {
        LogError << __FUNCTION__ << "agent challenge authentication failed";
        stop();
        return false;
    }

    const auto host_proof =
        labeled_hmac({ token.data(), AuthTokenSize }, "MAA-Screencap-Agent-v3/host-proof", host_nonce, agent_nonce);
    if (!write_all(host_proof.data(), host_proof.size())) {
        stop();
        return false;
    }
    m_session_keys = {
        labeled_hmac(token, "MAA-Screencap-Agent-v3/host-encryption", host_nonce, agent_nonce),
        labeled_hmac(token, "MAA-Screencap-Agent-v3/host-authentication", host_nonce, agent_nonce),
        labeled_hmac(token, "MAA-Screencap-Agent-v3/agent-encryption", host_nonce, agent_nonce),
        labeled_hmac(token, "MAA-Screencap-Agent-v3/agent-authentication", host_nonce, agent_nonce),
    };
    m_send_sequence = 0;
    m_receive_sequence = 0;

    uint8_t hello[HelloSize] = {};
    if (!read_exact(hello, sizeof(hello), HandshakeTimeout)) {
        stop();
        return false;
    }
    const uint32_t magic = read_be32(hello);
    const uint32_t version = read_be32(hello + 4);
    const uint32_t sdk = read_be32(hello + 8);
    const uint32_t status = read_be32(hello + 12);
    if (magic != HelloMagic || version != ProtocolVersion) {
        LogError << __FUNCTION__ << "unexpected handshake" << VAR(magic) << VAR(version);
        stop();
        return false;
    }
    if (status != 0) {
        LogWarn << __FUNCTION__ << "agent cannot capture on this device" << VAR(sdk) << VAR(status)
                << read_message(HandshakeTimeout);
        stop();
        return false;
    }

    LogInfo << __FUNCTION__ << "agent connected" << VAR(sdk) << VAR(version);
    m_need_whole_frame = true;
    return true;
}

void asst::ScreencapAgent::Impl::stop() noexcept
{
    // 先断开连接，代理读到 EOF 会自行退出；再释放句柄兜底
    boost::system::error_code ignored;
    m_socket.close(ignored);
    m_process.reset();
    m_session_keys = {};
    m_send_sequence = 0;
    m_receive_sequence = 0;
    m_need_whole_frame = true;
}

asst::ScreencapAgent::Impl::CaptureResult asst::ScreencapAgent::Impl::capture(cv::Mat& image, bool whole_frame)
{
    if (!m_socket.is_open()) {
        return CaptureResult::TransportError;
    }

    const auto request_start = std::chrono::steady_clock::now();
    uint8_t request_flags = (whole_frame || m_need_whole_frame) ? RequestWholeFrame : 0;
#ifdef ASST_DEBUG
    request_flags |= RequestChecksum;
#endif
    const uint8_t request[8] = {
        OpCapture,
        request_flags,
        static_cast<uint8_t>((m_target_short_side >> 8) & 0xFF),
        static_cast<uint8_t>(m_target_short_side & 0xFF),
    };
    if (!write_record(request)) {
        return CaptureResult::TransportError;
    }

    const size_t short_side =
        m_target_short_side > 0 ? (std::min)(static_cast<size_t>(m_target_short_side), MaxFrameSide) : MaxFrameSide;
    const size_t max_pixels = MaxFrameSide * short_side;
    const size_t max_tiles = ((MaxFrameSide + 15) / 16) * ((short_side + 15) / 16);
    const size_t max_record_size = FrameHeaderSize + max_pixels * 3 + (max_tiles + 7) / 8;
    std::vector<uint8_t> response;
    const auto record_result = read_record(response, max_record_size, FrameTimeout);
    if (record_result != CaptureResult::Success) {
        return record_result;
    }
    if (response.size() < 4) {
        LogError << __FUNCTION__ << "truncated response" << VAR(response.size());
        return CaptureResult::InvalidData;
    }
    const auto header_received = std::chrono::steady_clock::now();
    const uint32_t magic = read_be32(response.data());
    if (magic == ErrorMagic) {
        if (response.size() < 8) {
            LogError << __FUNCTION__ << "truncated error response";
            return CaptureResult::InvalidData;
        }
        const size_t message_size = read_be32(response.data() + 4);
        if (message_size > MaxMessageSize || response.size() != 8 + message_size) {
            LogError << __FUNCTION__ << "invalid error response size" << VAR(message_size);
            return CaptureResult::InvalidData;
        }
        LogWarn << __FUNCTION__ << "agent failed to capture:" << std::string(response.begin() + 8, response.end());
        return CaptureResult::DeviceError;
    }
    if (magic != FrameMagic) {
        LogError << __FUNCTION__ << "unexpected frame header" << VAR(magic);
        return CaptureResult::InvalidData;
    }
    if (response.size() < FrameHeaderSize) {
        LogError << __FUNCTION__ << "truncated frame header" << VAR(response.size());
        return CaptureResult::InvalidData;
    }

    const uint8_t* raw_header = response.data();
    FrameHeader header;
    header.width = read_be32(raw_header + 4);
    header.height = read_be32(raw_header + 8);
    header.source_width = static_cast<int>(read_be32(raw_header + 12));
    header.source_height = static_cast<int>(read_be32(raw_header + 16));
    header.flags = read_be32(raw_header + 20);
    header.tile_size = read_be32(raw_header + 24);
    header.dirty_tiles = read_be32(raw_header + 28);
    header.payload_size = read_be32(raw_header + 32);
    header.capture_us = read_be32(raw_header + 36);
    header.encode_us = read_be32(raw_header + 40);
    header.checksum = read_be32(raw_header + 44);

    if (header.width == 0 || header.width > MaxFrameSide || header.height == 0 || header.height > MaxFrameSide ||
        header.tile_size == 0 || header.tile_size > MaxTileSize ||
        header.payload_size > header.width * header.height * 3 + header.width * header.height / 8 + 1 ||
        response.size() != FrameHeaderSize + header.payload_size) {
        LogError << __FUNCTION__ << "invalid frame header" << VAR(header.width) << VAR(header.height)
                 << VAR(header.tile_size) << VAR(header.payload_size) << VAR(response.size());
        return CaptureResult::InvalidData;
    }

    m_payload.assign(response.begin() + FrameHeaderSize, response.end());
    const auto payload_received = std::chrono::steady_clock::now();
    // 还原失败后基准帧不再可信，不能继续使用本会话。
    m_need_whole_frame = true;
    if (!apply_frame(header)) {
        return CaptureResult::InvalidData;
    }
    if ((header.flags & FrameChecksum) && frame_checksum() != header.checksum) {
        LogError << __FUNCTION__ << "restored frame differs from the device" << VAR(header.flags)
                 << VAR(header.dirty_tiles);
        return CaptureResult::InvalidData;
    }
    m_need_whole_frame = false;

    m_source_size = { header.source_width, header.source_height };
    LogTrace << __FUNCTION__ << VAR(header.flags) << VAR(header.dirty_tiles) << VAR(header.payload_size)
             << VAR(header.capture_us) << VAR(header.encode_us);

    // m_frame 之后还要被增量帧原地改写，交出去的必须是独立的一份
    image = m_frame.clone();
    const auto completed = std::chrono::steady_clock::now();
    const auto total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(completed - request_start).count();
    if (total_ms >= 100) {
        // 只记录慢帧，区分设备截图、等待响应、传输与本机还原，避免逐帧日志增加开销
        const auto response_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(header_received - request_start).count();
        const auto transfer_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(payload_received - header_received).count();
        const auto restore_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(completed - payload_received).count();
        LogInfo << __FUNCTION__ << "slow frame" << VAR(total_ms) << VAR(response_ms) << VAR(transfer_ms)
                << VAR(restore_ms) << VAR(header.capture_us) << VAR(header.encode_us) << VAR(header.payload_size);
    }
    return CaptureResult::Success;
}

bool asst::ScreencapAgent::Impl::apply_frame(const FrameHeader& header)
{
    const size_t width = header.width;
    const size_t height = header.height;

    if (header.flags & FrameWholeFrame) {
        if (m_payload.size() != width * height * 3) {
            LogError << __FUNCTION__ << "whole frame size mismatch" << VAR(m_payload.size()) << VAR(width)
                     << VAR(height);
            return false;
        }
        m_frame.create(static_cast<int>(height), static_cast<int>(width), CV_8UC3);
        std::memcpy(m_frame.data, m_payload.data(), m_payload.size());
        return true;
    }

    if (m_frame.empty() || static_cast<size_t>(m_frame.cols) != width || static_cast<size_t>(m_frame.rows) != height) {
        LogError << __FUNCTION__ << "delta frame without a matching base" << VAR(width) << VAR(height);
        return false;
    }

    const size_t tile = header.tile_size;
    const size_t tiles_x = (width + tile - 1) / tile;
    const size_t tiles_y = (height + tile - 1) / tile;
    const size_t tiles = tiles_x * tiles_y;
    const size_t bitmap_size = (tiles + 7) / 8;
    if (m_payload.size() < bitmap_size) {
        LogError << __FUNCTION__ << "delta frame is too short" << VAR(m_payload.size()) << VAR(bitmap_size);
        return false;
    }

    const uint8_t* const bitmap = m_payload.data();
    const uint8_t* src = bitmap + bitmap_size;
    const uint8_t* const end = m_payload.data() + m_payload.size();
    for (size_t index = 0; index < tiles; ++index) {
        if (((bitmap[index >> 3] >> (index & 7)) & 1) == 0) {
            continue;
        }
        const size_t x0 = (index % tiles_x) * tile;
        const size_t y0 = (index / tiles_x) * tile;
        const size_t row_bytes = (std::min)(tile, width - x0) * 3;
        const size_t rows = (std::min)(tile, height - y0);
        if (static_cast<size_t>(end - src) < row_bytes * rows) {
            LogError << __FUNCTION__ << "delta frame is truncated" << VAR(index);
            return false;
        }
        for (size_t y = y0; y < y0 + rows; ++y) {
            std::memcpy(m_frame.ptr<uint8_t>(static_cast<int>(y)) + x0 * 3, src, row_bytes);
            src += row_bytes;
        }
    }
    if (src != end) {
        LogError << __FUNCTION__ << "delta frame has trailing data" << VAR(end - src);
        return false;
    }
    return true;
}

uint32_t asst::ScreencapAgent::Impl::frame_checksum() const
{
    // 与代理侧算法一致：逐像素 checksum = checksum * 31 + (B << 16 | G << 8 | R)
    uint32_t checksum = 0;
    for (int y = 0; y < m_frame.rows; ++y) {
        const uint8_t* pixel = m_frame.ptr<uint8_t>(y);
        for (int x = 0; x < m_frame.cols; ++x, pixel += 3) {
            checksum = checksum * 31 + (static_cast<uint32_t>(pixel[0]) << 16 | static_cast<uint32_t>(pixel[1]) << 8 |
                                        static_cast<uint32_t>(pixel[2]));
        }
    }
    return checksum;
}

asst::ScreencapAgent::ScreencapAgent() = default;

asst::ScreencapAgent::~ScreencapAgent()
{
    uninit();
}

bool asst::ScreencapAgent::inited() const noexcept
{
    return m_impl && m_impl->m_inited;
}

bool asst::ScreencapAgent::restartable() const noexcept
{
    return m_impl && m_impl->m_launcher && m_impl->m_worked;
}

bool asst::ScreencapAgent::init(Launcher launcher, int target_short_side)
{
    LogTraceFunction;

    uninit();
    // 用到时才创建：未启用代理或系统版本不支持的连接不会走到这里
    m_impl = std::make_unique<Impl>();
    m_impl->m_launcher = std::move(launcher);
    m_impl->m_target_short_side = target_short_side;

    // 首帧要初始化设备侧的读回通道，明显慢于之后的帧，在这里先付掉，不计入测速
    cv::Mat warm_up;
    m_impl->m_inited = m_impl->start() && m_impl->capture(warm_up, true) == Impl::CaptureResult::Success;
    if (!m_impl->m_inited) {
        uninit();
        return false;
    }
    return true;
}

bool asst::ScreencapAgent::reload()
{
    if (!m_impl) {
        return false;
    }
    m_impl->m_inited = m_impl->start();
    LogInfo << __FUNCTION__ << VAR(m_impl->m_inited);
    return m_impl->m_inited;
}

void asst::ScreencapAgent::uninit() noexcept
{
    if (!m_impl) {
        return;
    }
    m_impl->stop();
    m_impl.reset();
}

std::optional<cv::Mat> asst::ScreencapAgent::screencap(bool whole_frame)
{
    if (!inited()) {
        return std::nullopt;
    }

    cv::Mat image;
    auto result = m_impl->capture(image, whole_frame);
    if (result == Impl::CaptureResult::TransportError) {
        // 仅连接断开、读写失败时拉起一次；坏帧与认证失败不能靠重启掩盖。
        LogWarn << __FUNCTION__ << "transport failed, restart the agent and retry";
        if (m_impl->start()) {
            result = m_impl->capture(image, whole_frame);
        }
    }
    if (result == Impl::CaptureResult::Success) {
        m_impl->m_worked = true;
        return image;
    }
    if (result != Impl::CaptureResult::TransportError) {
        // 放弃本次连接的代理候选，防止上层重新测速时再次拉起同一个错误实现。
        LogError << __FUNCTION__ << "agent response rejected, disable until the next connection";
        uninit();
        return std::nullopt;
    }

    LogError << __FUNCTION__ << "transport failed even after restart";
    m_impl->stop();
    m_impl->m_inited = false;
    return std::nullopt;
}

std::pair<int, int> asst::ScreencapAgent::source_size() const noexcept
{
    return m_impl ? m_impl->m_source_size : std::pair<int, int> { 0, 0 };
}
