#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <boost/asio.hpp>

#include "Controller/AdbController.h"
#include "Controller/Platform/PosixIO.h"
#include "Controller/ScreencapAgent.h"
#include "Controller/ScreencapAgentCrypto.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/WorkingDir.hpp"

// 链接 Debug MaaCore，直接测试生产实现；不依赖设备或完整资源加载。
void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void test_reap(int mode)
{
    int ready[2];
    require(::pipe(ready) == 0, "pipe failed");
    const pid_t child = ::fork();
    require(child >= 0, "fork failed");
    if (child == 0) {
        ::close(ready[0]);
        if (mode == 2) {
            ::signal(SIGTERM, SIG_IGN);
        }
        const char value = 1;
        if (::write(ready[1], &value, 1) != 1) {
            ::_exit(1);
        }
        ::close(ready[1]);
        if (mode == 0) {
            ::_exit(0);
        }
        while (true) {
            ::pause();
        }
    }
    ::close(ready[1]);
    char value;
    require(::read(ready[0], &value, 1) == 1, "child did not initialize");
    ::close(ready[0]);
    if (mode == 0) {
        siginfo_t info {};
        require(::waitid(P_PID, child, &info, WEXITED | WNOWAIT) == 0, "waitid failed");
    }
    const auto start = std::chrono::steady_clock::now();
    {
        asst::IOHandlerPosix handler(-1, -1, child);
    }
    require(std::chrono::steady_clock::now() - start < std::chrono::seconds(2), "destructor blocked");
    errno = 0;
    require(::waitpid(child, nullptr, WNOHANG) == -1 && errno == ECHILD, "child was not reaped");
}

class TestProcess : public asst::IOHandler
{
public:
    explicit TestProcess(std::future<void> worker) :
        m_worker(std::move(worker))
    {
    }

    bool write(std::string_view) override { return false; }

    std::string read(unsigned) override { return {}; }

private:
    std::future<void> m_worker;
};

void append_int(std::string& data, uint32_t value)
{
    for (int shift = 24; shift >= 0; shift -= 8) {
        data += static_cast<char>(value >> shift);
    }
}

std::vector<uint8_t> decode_hex(std::string_view hex)
{
    require(hex.size() % 2 == 0, "invalid test vector hex length");
    std::vector<uint8_t> result;
    result.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        result.push_back(static_cast<uint8_t>(std::stoul(std::string(hex.substr(i, 2)), nullptr, 16)));
    }
    return result;
}

std::string decode_token(const std::string& hex)
{
    std::string token;
    for (size_t i = 0; i < hex.size(); i += 2) {
        token += static_cast<char>(std::stoul(hex.substr(i, 2), nullptr, 16));
    }
    return token;
}

std::array<asst::screencap_agent_crypto::Digest, 4> derive_session(
    const std::string& token,
    const std::array<uint8_t, 32>& host_nonce,
    const std::array<uint8_t, 32>& agent_nonce)
{
    using namespace asst::screencap_agent_crypto;
    const auto master = std::span(reinterpret_cast<const uint8_t*>(token.data()), token.size());
    return {
        labeled_hmac(master, "MAA-Screencap-Agent-v3/host-encryption", host_nonce, agent_nonce),
        labeled_hmac(master, "MAA-Screencap-Agent-v3/host-authentication", host_nonce, agent_nonce),
        labeled_hmac(master, "MAA-Screencap-Agent-v3/agent-encryption", host_nonce, agent_nonce),
        labeled_hmac(master, "MAA-Screencap-Agent-v3/agent-authentication", host_nonce, agent_nonce),
    };
}

std::vector<uint8_t> read_record(
    boost::asio::ip::tcp::socket& socket,
    const asst::screencap_agent_crypto::Digest& encryption_key,
    const asst::screencap_agent_crypto::Digest& authentication_key,
    uint8_t direction,
    uint64_t sequence)
{
    using namespace asst::screencap_agent_crypto;
    std::array<uint8_t, 4> length_bytes {};
    boost::asio::read(socket, boost::asio::buffer(length_bytes));
    const size_t length = static_cast<size_t>(length_bytes[0]) << 24 | static_cast<size_t>(length_bytes[1]) << 16 |
                          static_cast<size_t>(length_bytes[2]) << 8 | length_bytes[3];
    require(length <= 1'000'000, "oversized test record");
    std::vector<uint8_t> record(length + 16);
    boost::asio::read(socket, boost::asio::buffer(record));
    const auto tag = record_tag(authentication_key, direction, sequence, { record.data(), length });
    require(secure_equal({ tag.data(), 16 }, { record.data() + length, 16 }), "secure record tag mismatch");
    std::vector<uint8_t> plaintext(record.begin(), record.begin() + static_cast<std::ptrdiff_t>(length));
    crypt(plaintext, encryption_key, sequence);
    return plaintext;
}

void write_record(
    boost::asio::ip::tcp::socket& socket,
    std::vector<uint8_t> plaintext,
    const asst::screencap_agent_crypto::Digest& encryption_key,
    const asst::screencap_agent_crypto::Digest& authentication_key,
    uint8_t direction,
    uint64_t sequence)
{
    using namespace asst::screencap_agent_crypto;
    crypt(plaintext, encryption_key, sequence);
    const auto tag = record_tag(authentication_key, direction, sequence, plaintext);
    std::vector<uint8_t> record;
    append_be32(record, static_cast<uint32_t>(plaintext.size()));
    record.insert(record.end(), plaintext.begin(), plaintext.end());
    record.insert(record.end(), tag.begin(), tag.begin() + 16);
    boost::asio::write(socket, boost::asio::buffer(record));
}

void test_host(bool valid, bool corrupt_after_warmup = false)
{
    using namespace asst::screencap_agent_crypto;
    std::atomic_int launch_count = 0;
    std::promise<void> result;
    auto checked = result.get_future();
    asst::ScreencapAgent agent;
    const bool initialized = agent.init(
        [&](uint16_t port, const std::string& hex) {
            ++launch_count;
            return std::make_shared<TestProcess>(std::async(std::launch::async, [&, port, token = decode_token(hex)] {
                try {
                    using boost::asio::ip::tcp;
                    boost::asio::io_context context;
                    tcp::socket socket(context);
                    socket.connect({ boost::asio::ip::address_v4::loopback(), port });
                    std::array<uint8_t, 40> auth {};
                    boost::asio::read(socket, boost::asio::buffer(auth));
                    require(
                        auth[0] == 0x4D && auth[1] == 0x43 && auth[2] == 0x41 && auth[3] == 0x55,
                        "auth magic mismatch");
                    require(auth[7] == 3, "auth protocol version mismatch");
                    std::array<uint8_t, 32> host_nonce {};
                    std::copy(auth.begin() + 8, auth.end(), host_nonce.begin());
                    std::array<uint8_t, 32> agent_nonce {};
                    agent_nonce.fill(0xA5);
                    const auto agent_proof = labeled_hmac(
                        { reinterpret_cast<const uint8_t*>(token.data()) + 16, 16 },
                        "MAA-Screencap-Agent-v3/agent-proof",
                        host_nonce,
                        agent_nonce);
                    std::string response(reinterpret_cast<const char*>(agent_nonce.data()), agent_nonce.size());
                    response.append(reinterpret_cast<const char*>(agent_proof.data()), agent_proof.size());
                    if (!valid) {
                        response.back() ^= 1;
                    }
                    boost::asio::write(socket, boost::asio::buffer(response));
                    if (!valid) {
                        std::array<uint8_t, 1> unexpected {};
                        boost::system::error_code ec;
                        socket.read_some(boost::asio::buffer(unexpected), ec);
                        require(
                            ec == boost::asio::error::eof || ec == boost::asio::error::connection_reset,
                            "unauthenticated agent received host proof");
                        result.set_value();
                        return;
                    }

                    std::array<uint8_t, 32> host_proof {};
                    boost::asio::read(socket, boost::asio::buffer(host_proof));
                    const auto expected_host_proof = labeled_hmac(
                        { reinterpret_cast<const uint8_t*>(token.data()), 16 },
                        "MAA-Screencap-Agent-v3/host-proof",
                        host_nonce,
                        agent_nonce);
                    require(secure_equal(host_proof, expected_host_proof), "host challenge proof mismatch");

                    std::string hello;
                    for (uint32_t value : { 0x4D434150u, 3u, 32u, 0u }) {
                        append_int(hello, value);
                    }
                    boost::asio::write(socket, boost::asio::buffer(hello));
                    const auto keys = derive_session(token, host_nonce, agent_nonce);
                    size_t frames = 0;
                    uint64_t request_sequence = 0;
                    uint64_t response_sequence = 0;
                    while (true) {
                        std::vector<uint8_t> request;
                        try {
                            request = read_record(socket, keys[0], keys[1], 0, request_sequence++);
                        }
                        catch (const boost::system::system_error& e) {
                            if (e.code() == boost::asio::error::eof ||
                                e.code() == boost::asio::error::connection_reset) {
                                break;
                            }
                            throw;
                        }
                        require(request.size() == 8, "secure request size mismatch");
                        require(request[0] == 1, "unexpected capture op");
                        std::string raw_frame;
                        const uint32_t checksum = corrupt_after_warmup && frames == 1 ? 0x02424241 : 0x02424240;
                        for (uint32_t value : { 0x4D434652u, 2u, 1u, 2u, 1u, 3u, 16u, 1u, 6u, 0u, 0u, checksum }) {
                            append_int(raw_frame, value);
                        }
                        raw_frame.append(6, '\x12');
                        write_record(
                            socket,
                            { raw_frame.begin(), raw_frame.end() },
                            keys[2],
                            keys[3],
                            1,
                            response_sequence++);
                        ++frames;
                    }
                    require(frames == (corrupt_after_warmup ? 2 : 101), "unexpected number of frames");
                    result.set_value();
                }
                catch (...) {
                    try {
                        result.set_exception(std::current_exception());
                    }
                    catch (const std::future_error&) {
                    }
                }
            }));
        },
        720);
    require(initialized == valid, "agent authentication result mismatch");
    if (valid && corrupt_after_warmup) {
        const auto image = agent.screencap();
        require(!image && !agent.inited(), "corrupt checksum was accepted");
        require(launch_count == 1, "corrupt frame triggered an unnecessary agent restart");
    }
    else if (valid) {
        for (int i = 0; i < 100; ++i) {
            auto image = agent.screencap();
            require(image && image->cols == 2 && image->rows == 1, "frame decode failed");
            require(image->data[0] == 0x12, "frame pixels differ");
        }
    }
    agent.uninit();
    checked.get();
}

class MockIO : public asst::PlatformIO
{
public:
    std::string sdk;
    std::string png;
    int queries = 0;
    int pushes = 0;

    std::optional<int> call_command(
        const std::string& cmd,
        bool,
        std::string& pipe_data,
        std::string&,
        int64_t,
        std::chrono::steady_clock::time_point) override
    {
        if (cmd.find("getprop ro.build.version.sdk") != std::string::npos) {
            ++queries;
            pipe_data = sdk;
            return 0;
        }
        if (cmd == "push") {
            ++pushes;
            return 1; // 到达部署前检查即可，不启动真实设备进程。
        }
        if (cmd == "png") {
            pipe_data = png;
            return 0;
        }
        return 1;
    }

    std::optional<unsigned short> init_socket(const std::string&) override { return std::nullopt; }

    void close_socket() noexcept override {}

    std::shared_ptr<asst::IOHandler> interactive_shell(const std::string&) override
    {
        throw std::runtime_error("unexpected process launch");
    }

    void release_adb(const std::string&, int64_t) override {}
};

class TestController : public asst::AdbController
{
public:
    TestController() :
        AdbController({}, nullptr, asst::PlatformType::Native)
    {
        io = std::make_shared<MockIO>();
        m_platform_io = io;
        m_width = 4;
        m_height = 2;
        m_inited = true;
        m_adb.screencap_encode = "png";
        m_conn_ctx.adb_cfg.push_screencap_agent = "push";
        m_conn_ctx.adb_cfg.call_screencap_agent = "call";
        m_version = 121; // Android 12.1 的旧发行版本字段不得影响 SDK 判定。
    }

    void encoded() { m_adb.screencap_method = AdbProperty::ScreencapMethod::Encode; }

    void reprobe() { m_adb.screencap_method = AdbProperty::ScreencapMethod::UnknownYet; }

    void init_agent()
    {
        m_inited = false;
        init_screencap_agent();
    }

    void reset() { clear_info(); }

    auto history() const { return m_last_screencap_size; }

    bool expired() const { return m_connection_expired; }

    void on_display_rotated() override { ++rotations; }

    std::shared_ptr<MockIO> io;
    int rotations = 0;
};

void test_controller(const std::string& resource_dir)
{
    require(asst::ResDir.set(asst::utils::path(resource_dir)), "resource directory not found");
    for (const auto& sdk :
         { "31", "32\r\n", " 33\n", "30", "34", "", "3x1", "31\n32", "999999999999999999999999999999999999" }) {
        TestController controller;
        controller.io->sdk = sdk;
        controller.set_screencap_agent_enabled(true);
        controller.init_agent();
        const bool supported = std::string(sdk) == "31" || std::string(sdk) == "32\r\n" || std::string(sdk) == " 33\n";
        require(controller.io->queries == 1, "SDK query missing");
        require(controller.io->pushes == (supported ? 1 : 0), "SDK compatibility result mismatch");
    }
    TestController disabled;
    disabled.init_agent();
    require(disabled.io->queries == 0 && disabled.io->pushes == 0, "disabled agent performed deployment");

    TestController controller;
    auto set_image = [&](int width, int height) {
        cv::Mat pixels(height, width, CV_8UC3, cv::Scalar(18, 18, 18));
        std::vector<uint8_t> png;
        require(cv::imencode(".png", pixels, png), "PNG encoding failed");
        controller.io->png.assign(png.begin(), png.end());
    };
    cv::Mat image;
    set_image(4, 2);
    controller.encoded();
    require(controller.screencap(image), "initial controller capture failed");
    require(controller.history() == std::pair(4, 2), "initial source size not recorded");
    controller.reprobe();
    require(controller.screencap(image), "screenshot reprobe failed");
    require(controller.history() == std::pair(4, 2), "reprobe discarded source size history");
    set_image(2, 4);
    require(controller.screencap(image), "rotated capture failed");
    require(controller.rotations == 1 && !controller.expired(), "rotation after reprobe was missed");
    require(controller.screencap(image) && controller.rotations == 1, "rotation callback repeated");
    set_image(6, 2);
    controller.screencap(image);
    require(controller.expired() && !controller.inited(), "resolution change did not invalidate connection");
    controller.reset();
    require(controller.history() == std::pair(0, 0), "new connection retained old source size history");
}

std::string shell_quote(const std::string& value)
{
    std::string result = "'";
    for (char c : value) {
        result += c == '\'' ? "'\\''" : std::string(1, c);
    }
    return result + "'";
}

void test_java_peer(const std::string& classpath)
{
    asst::PosixIO io(nullptr);
    asst::ScreencapAgent agent;
    require(
        agent.init(
            [&](uint16_t port, const std::string& token) {
                return io.interactive_shell(
                    "java -cp " + shell_quote(classpath) + " AgentAuthTest --peer " + std::to_string(port) + " " +
                    shell_quote(token));
            },
            720),
        "production C++/Java mutual authentication failed");
    for (int i = 0; i < 100; ++i) {
        auto image = agent.screencap();
        require(image && image->cols == 2 && image->rows == 1, "Java frame decode failed");
        require(image->data[0] == 0x12, "Java frame pixels differ");
    }
    agent.uninit();
}

int main(int argc, char** argv)
{
    using namespace asst::screencap_agent_crypto;
    const auto empty_hash = sha256({});
    constexpr Digest expected_hash = {
        0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14, 0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24,
        0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c, 0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55,
    };
    require(empty_hash == expected_hash, "SHA-256 empty-message vector failed");
    const auto abc_hash = sha256(std::span(reinterpret_cast<const uint8_t*>("abc"), size_t { 3 }));
    const auto expected_abc_hash = decode_hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    require(
        std::equal(expected_abc_hash.begin(), expected_abc_hash.end(), abc_hash.begin()),
        "SHA-256 abc vector failed");

    std::array<uint8_t, 20> hmac_key {};
    hmac_key.fill(0x0b);
    constexpr std::string_view HmacMessage = "Hi There";
    const auto hmac =
        hmac_sha256(hmac_key, { reinterpret_cast<const uint8_t*>(HmacMessage.data()), HmacMessage.size() });
    const auto expected_hmac = decode_hex("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    require(std::equal(expected_hmac.begin(), expected_hmac.end(), hmac.begin()), "HMAC-SHA256 RFC 4231 vector failed");

    const Digest chacha_key {};
    constexpr std::array<uint8_t, 16> expected_keystream = {
        0x76, 0xb8, 0xe0, 0xad, 0xa0, 0xf1, 0x3d, 0x90, 0x40, 0x5d, 0x6a, 0xe5, 0x53, 0x86, 0xbd, 0x28,
    };
    const auto keystream = chacha20_block(chacha_key, 0, 0);
    require(
        std::equal(expected_keystream.begin(), expected_keystream.end(), keystream.begin()),
        "ChaCha20 self-test failed");
    for (int mode = 0; mode < 3; ++mode) {
        test_reap(mode);
    }
    test_host(false);
    test_host(true);
    test_host(true, true);
    require(argc == 3, "expected Java classpath and resource directory");
    test_controller(argv[2]);
    test_java_peer(argv[1]);
    std::cout
        << "PASS: SHA-256, exited child, SIGTERM, SIGKILL, mutual authentication, encrypted records, 100 captures\n";
}
