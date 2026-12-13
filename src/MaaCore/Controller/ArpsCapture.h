#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "MaaUtils/NoWarningCV.hpp"
#include "Platform/PlatformIO.h"
#include "arps/receiver.h"

namespace asst
{
// ARPS 截图后端：设备端以 app_process 常驻，经 adb reverse 回连本机，按需请求单帧。
// 设备端 APK 来源、校验和与构建说明见 resource/arps/README.md。
class ArpsCapture
{
public:
    struct Config
    {
        std::string compression = "lz4_block";
        std::string capture_mode = "auto";
        bool power_on_if_screen_off = true;
        bool keep_screen_on = true;
        std::string exit_power_mode = "restore_previous";
        std::uint32_t display_id = 0;
        std::uint32_t max_packet_len = arps::kDefaultMaxPacketLen;
    };

    // 已替换 [Adb] / [AdbSerial] 等通用占位符的 adb 命令；[ArpsPort] / [ArpsDevicePort] / [ArpsToken] 由本类按会话填充
    struct Commands
    {
        std::string hash;
        std::string push;
        std::string reverse;
        std::string remove_reverse;
        std::string call;
    };

    ArpsCapture() = default;
    ~ArpsCapture();

    ArpsCapture(const ArpsCapture&) = delete;
    ArpsCapture& operator=(const ArpsCapture&) = delete;

    // 推送设备端 apk。会话在首次截图前建立
    bool init(
        const std::filesystem::path& apk_path,
        Commands commands,
        Config config,
        PlatformIO* platform_io,
        std::function<bool()> should_stop = {});
    void uninit() noexcept;

    // 建立或复用设备端会话（首次调用包含冷启动与预热）；失败时置 inited() 为 false
    bool ensure_session();

    // 首帧成功前建立会话或取帧失败则置为 false，本次连接不再尝试 ARPS；首帧成功后的失败视为暂时性，保持为 true
    bool inited() const noexcept { return m_inited; }

    std::optional<cv::Mat> screencap();

private:
    bool device_apk_matches(const std::filesystem::path& apk_path) const;
    bool open_session();
    void close_session(const std::string& reason);
    bool resume_power();
    bool send_power_control(
        const std::string& reason,
        std::optional<bool> keep_screen_on,
        bool power_on_if_screen_off,
        bool wait_reply);
    std::optional<cv::Mat> request_frame();
    arps::ArpsReadResult read_reply(arps::ArpsReadStatus expected, const std::string& request_id, int timeout_ms);
    void on_failure(const std::string& what);
    std::optional<std::string> run_command(const std::string& cmd, int64_t timeout_ms);
    std::string session_command(const std::string& cmd) const;
    bool is_stopping() const;
    void idle_proc();

    static bool check_protocol(const arps::ArpsReadResult& result);
    static std::optional<cv::Mat> to_bgr(const arps::ArpsFrame& frame);

    Commands m_commands;
    Config m_config;
    PlatformIO* m_platform_io = nullptr;
    std::function<bool()> m_should_stop;
    std::atomic_bool m_inited = false;

    // 以下成员均受 m_mutex 保护
    std::mutex m_mutex;
    std::unique_ptr<arps::ArpsReceiver> m_receiver; // 非空即会话已建立
    std::shared_ptr<IOHandler> m_device_process;
    bool m_reverse_added = false;
    std::uint16_t m_port = 0;
    std::uint16_t m_device_port = 0;
    std::string m_token;
    std::uint64_t m_request_seq = 0;
    std::chrono::steady_clock::time_point m_last_capture;
    bool m_idle = false;     // 空闲期间已释放 wake lock，下次截图前需恢复
    bool m_verified = false; // 本次连接已成功取到过帧

    std::condition_variable m_idle_cv;
    std::thread m_idle_thread;
    bool m_stopping = false;

    static constexpr int kAcceptTimeoutMs = 10'000;
    static constexpr int kAcceptSliceMs = 200;
    static constexpr int kReadyTimeoutMs = 10'000;
    static constexpr int kReplyTimeoutMs = 5000;
    static constexpr int kStopAckTimeoutMs = 300;
    static constexpr auto kIdleDuration = std::chrono::seconds(5);
};
} // namespace asst
