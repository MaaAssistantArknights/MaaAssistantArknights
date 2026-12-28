#pragma once

#ifdef _WIN32

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "MaaUtils/NoWarningCVMat.hpp"
#include "Win32ControlUnitLoader.h"

namespace asst
{
struct WsaWindowRect
{
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    int task_id = 0;

    int width() const noexcept { return right - left; }

    int height() const noexcept { return bottom - top; }

    bool valid() const noexcept { return right > left && bottom > top; }

    bool operator==(const WsaWindowRect&) const noexcept = default;
};

// WSA 窗口的物理像素几何（全部在 PER_MONITOR_AWARE_V2 线程上下文中测得，
// 避免 MaaCore 工作线程非 DPI 感知时拿到 DIP 尺寸导致 SetWindowPos 偏移）。
struct WsaWindowMetrics
{
    int win_x = 0; // 外框（GetWindowRect）
    int win_y = 0;
    int win_w = 0;
    int win_h = 0;
    int client_w = 0; // 客户区（GetClientRect）
    int client_h = 0;
    int client_x = 0; // 客户区左上角在屏幕坐标中的位置（ClientToScreen(0,0)）
    int client_y = 0;
    int nc_w = 0;     // 窗口外框 - 客户区（WsaClient 的左右边框 + 底部边框）
    int nc_h = 0;
    unsigned int dpi = 96;
    bool iconic = false;
    bool zoomed = false;
    int work_x = 0; // 所在显示器的 rcWork（物理像素，已排除任务栏）
    int work_y = 0;
    int work_w = 0;
    int work_h = 0;

    bool valid() const noexcept { return win_w > 0 && win_h > 0 && client_w > 0 && client_h > 0; }
};

// WSA 窗口级高速截图与输入增强（复用 MaaWin32ControlUnit.dll 的 WGC FramePool）
// 兼容 Android 11 / 12L / 13 / 16 等各版本 WSA，不依赖 Root 或第三方外部库。
class WsaExtras
{
public:
    WsaExtras();
    ~WsaExtras();

    WsaExtras(const WsaExtras&) = delete;
    WsaExtras& operator=(const WsaExtras&) = delete;
    WsaExtras(WsaExtras&&) = delete;
    WsaExtras& operator=(WsaExtras&&) = delete;

    bool inited() const noexcept { return m_inited; }

    bool init(const std::string& package_name, const std::string& window_name, bool enable_input);
    void set_package_name(const std::string& package_name);
    bool reload();
    void uninit();

    // 是否已绑定到正在运行的目标 WSA 应用窗口
    bool has_target_window() const noexcept;

    void* hwnd() const noexcept { return m_hwnd; }

    // 捕获目标 WSA 应用窗口的客户区画面（BGR，WGC FramePool）
    std::optional<cv::Mat> screencap();

    // 目标窗口当前客户区尺寸（像素）与屏幕外框位置（用于检测拖动/缩放）
    std::optional<std::pair<int, int>> client_size() const;
    std::optional<WsaWindowRect> window_rect() const;

    // 一次性读取外框/客户区/DPI/所在显示器工作区（物理像素），用于自动 16:9 校正
    std::optional<WsaWindowMetrics> window_metrics() const;

    bool is_iconic() const noexcept;
    bool is_zoomed() const noexcept;
    // 最小化或最大化时先用 SW_RESTORE 退出该状态，避免最大化把窗口锁在非 16:9 的工作区里
    bool restore_window();

    // 按 ｢外框｣ 物理像素设置窗口位置与大小（不抢焦点、不改变 Z 序）
    bool set_window_outer_rect(int x, int y, int w, int h);

    // 将客户区调整为指定像素尺寸（用于把游戏内容校正成 16:9），返回是否已达成
    bool resize_client(int client_w, int client_h);

    // 宿主侧 Win32 输入兜底（可选，默认优先 PC 端同款 AnchoredTouch 合成触控）
    bool input_enabled() const noexcept { return m_input_enabled; }

    bool input_available() const noexcept { return m_input_available; }

    bool uses_anchored_touch() const noexcept { return (m_mouse_method & Win32Input::AnchoredTouch) != 0; }

    bool touch_down(int contact, int x, int y);
    bool touch_move(int contact, int x, int y);
    bool touch_up(int contact);
    bool key_down(int vk_code);
    bool key_up(int vk_code);
    bool click_key(int vk_code);
    bool input_text(const std::string& text);

    // 供外部查询指定包名对应的 WSA 窗口句柄
    static void* find_wsa_window(const std::string& package_name, const std::string& custom_window_name);

private:
    bool ensure_unit();
    bool attach_hwnd(void* hwnd);
    void destroy_unit();

private:
    std::unique_ptr<Win32ControlUnitLoader> m_loader;
    void* m_unit_handle = nullptr;
    void* m_hwnd = nullptr;

    std::string m_package_name;
    std::string m_window_name;
    bool m_input_enabled = false;
    bool m_input_available = false;
    Win32InputMethod m_mouse_method = Win32Input::None;
    bool m_inited = false;
};
} // namespace asst

#endif // _WIN32
