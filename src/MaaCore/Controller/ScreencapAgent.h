#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "MaaUtils/NoWarningCVMat.hpp"

namespace asst
{
class IOHandler;

// 设备内的截图代理（resource/screencap_agent/agent.dex，源码见 tools/ScreencapAgent）。
// 代理常驻设备，由系统合成器把画面缩小后再读回，并且只回传与上一帧不同的区块；
// 高分辨率下比每次起一个 screencap 进程再整帧传输快得多，设备侧的 CPU 开销也小得多。
// 代理主动连回本机的一个临时端口，请求与应答都走这条连接，不经过 adb。
class ScreencapAgent
{
public:
    // 拉起代理进程，让它连接本机的 port；token 为双向认证凭据的十六进制编码。
    // 返回的句柄持有该进程，销毁句柄即结束进程；拉起失败返回空
    using Launcher = std::function<std::shared_ptr<IOHandler>(uint16_t port, const std::string& token)>;

    ScreencapAgent();
    ~ScreencapAgent();
    ScreencapAgent(const ScreencapAgent&) = delete;
    ScreencapAgent(ScreencapAgent&&) = delete;
    ScreencapAgent& operator=(const ScreencapAgent&) = delete;
    ScreencapAgent& operator=(ScreencapAgent&&) = delete;

    bool inited() const noexcept;

    // 曾经成功出过图。重新探测截图方式时据此决定是否值得再拉起一次
    bool restartable() const noexcept;

    // target_short_side：画面短边大于该值时由设备等比缩小到该值，否则原样返回
    bool init(Launcher launcher, int target_short_side);
    bool reload();
    void uninit() noexcept;

    // whole_frame 为 true 时要求设备回传整幅画面，耗时即最坏情况，用于测速
    std::optional<cv::Mat> screencap(bool whole_frame = false);

    // 最近一帧对应的设备逻辑分辨率（未缩小、当前方向）
    std::pair<int, int> source_size() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
} // namespace asst
