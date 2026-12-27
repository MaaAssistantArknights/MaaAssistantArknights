#pragma once

#ifdef _WIN32

#include <chrono>
#include <optional>
#include <string>

#include "MinitouchController.h"

namespace asst
{
// WSA 专用控制器：
// - 截图由基类 AdbController 的 WsaExtras（WGC FramePool 按窗口抓帧）提供，延迟 2~8ms 且无黑边。
// - 触控后端优先统一走**带 displayId 的补丁版 MaaTouch**（资源里打过补丁的 dex，通过 app_process 启动并
//   `InputEvent#setDisplayId(displayId)`），坐标统一先换算成 Task 所在 Display 的绝对像素：
//   1) Display #0 与 Display #N 统一走补丁版 MaaTouch（2026-11-29 实测 Display #0 / #2 上单指、拖拽、
//      双指捏合、ESC 7/7 全通过）。相比旧内核 minitouch（直写 /dev/input/eventX），MaaTouch 直接通过
//      Android InputDispatcher 按 displayId 注入完整 MotionEvent，不依赖 /dev/input/eventX 的初始状态，
//      可彻底规避 WSA 后台失焦状态下 minitouch 首次点击哑火/被吞，且完全不触碰 Windows 窗口焦点。
//   2) 仅当 Display #0 上 MaaTouch 启动失败时，自动回退一次旧 minitouch；Display #N 上因 minitouch 的
//      virtual_touchscreen 绑定在主屏，绝不回退到 minitouch，也不回落到不带 -d 的 adb input。
//   3) 多指捏合：补丁版 MaaTouch 会把每个 MotionEvent 的 action / pointerIndex / downTime /
//      PointerProperties / PointerCoords / source / displayId / deviceId 全部填满，并对
//      ｢状态切换｣ 事件改用 WAIT_FOR_RESULT 同步注入 —— 注入是否真被该 Display 的
//      InputDispatcher 接受，第一次 ACTION_POINTER_DOWN 就能测出来，不再靠外部硬判。
// - 兜底顺序：MaaTouch → (仅 Display #0) minitouch → Win32 后台消息（单指）→ adb shell input -d N。
//   Task 不在 Display 0 时**禁止**回落到不带 -d 的 adb input（那会把事件静默灌到主屏）。
class WsaController : public MinitouchController
{
public:
    WsaController(const AsstCallback& callback, Assistant* inst, PlatformType type) :
        MinitouchController(callback, inst, type)
    {
        // 所有点击坐标都会先被 map_to_task_display 换算成 Display 绝对像素，
        // 因此禁止 Minitoucher 再按截图尺寸做一次缩放。
        m_use_raw_touch_coordinates = true;
    }

    WsaController(const WsaController&) = delete;
    WsaController(WsaController&&) = delete;
    virtual ~WsaController() override = default;

    virtual bool connect(const std::string& adb_path, const std::string& address, const std::string& config) override;

    virtual bool screencap(cv::Mat& image_payload, bool allow_reconnect = false) override;

    virtual std::pair<int, int> get_screen_res() const noexcept override;

    virtual bool click(const Point& p) override;

    virtual bool swipe(
        const Point& p1,
        const Point& p2,
        int duration = 0,
        SwipeExtraDirection extra_swipe = SwipeExtraDirection::None,
        double slope_in = 1,
        double slope_out = 1,
        bool with_pause = false) override;

    virtual bool inject_input_event(const InputEvent& event) override;

    virtual bool input(const std::string& text) override;

    virtual bool press_esc() override;

    virtual ControlFeat::Feat support_features() const noexcept override;

    WsaController& operator=(const WsaController&) = delete;
    WsaController& operator=(WsaController&&) = delete;

protected:
    virtual std::optional<std::string> reconnect(const std::string& cmd, int64_t timeout, bool recv_by_socket) override;

    // 宿主窗口缩放会让 WGC 帧尺寸跟着变：这里接管事件（不判连接失效），
    // 交给 maybe_auto_fix_aspect 在下一帧把窗口回正成 16:9。
    virtual bool on_screencap_size_changed(int width, int height) override;

    virtual void on_display_rotated() override;

    // MaaTouch 启动参数：Task 在 Display #N 时把 displayId 传进去，事件才会派发到副屏
    virtual std::string touch_backend_args() const override;

    // 注入坐标所在 Display 的尺寸（副屏 2560x1600 != 主屏 2560x1440），用于拖拽边界校验
    virtual std::pair<int, int> touch_space_size() const override;

    virtual void clear_info() noexcept override;

private:
    bool use_wsa_win32_input() const noexcept;
    // 当前触控后端（统一优先带 displayId 的 MaaTouch；Display #0 失败时回退 minitouch）是否可用于当前 Task
    bool use_touch_backend() const noexcept;
    // 为指定 Display 启动触控后端（优先 MaaTouch；仅 Display #0 失败时自动回退 minitouch）
    bool start_touch_backend_for_display(int display_id, bool initial_probe);
    // Task 的 Display 归属变化时切换触控后端，返回后端是否可用
    bool sync_touch_backend();
    // 冷连时 Display 归属未知 -> connect() 只 push/chmod 不启动后端；
    // 一旦 screencap()/update_wsa_metrics()/refresh_after_resize() 首次解析出合法 Display，
    // 立即在这里把后端拉起（消除第一次点击/滑动时的热切换卡顿）
    void maybe_init_touch_backend_after_display_resolved();
    // 记录 ｢后端 + 其服务的 Display｣ 并校验能力（MaaTouch 必须真的带上了 displayId）
    void adopt_touch_backend(int display_id);
    // 启动回显里是否出现 "inject display id N"：旧版 MaaTouch 不认参数，会静默把事件打到 Display 0
    bool maatouch_display_verified(int display_id) const noexcept;
    // Task 不在 Display 0 时，必须走 ｢带 display｣ 的通道才能把事件送进游戏
    bool need_display_scoped_input() const noexcept;
    Point map_to_win32_client(const Point& p) const;
    // src_res = 传入坐标所属的画面分辨率（默认取当前画面）；窗口刚被回正时需要显式指定
    Point map_to_task_display(const Point& p, std::pair<int, int> src_res = { 0, 0 });
    bool adb_tap_task_display(const Point& p);
    bool adb_swipe_task_display(const Point& p1, const Point& p2, int duration);
    bool refresh_task_bounds_if_needed();
    std::optional<WsaWindowRect> query_task_bounds();
    // 宿主窗口不存在（WsaExtras 不可用）时，为 ｢整屏截图按 Task bounds 裁剪｣ 提供带 TTL 的 bounds 缓存
    std::optional<WsaWindowRect> task_bounds_with_ttl();

    // WsaClient 会在客户区顶部自绘一条宿主标题栏（约 24 DIP），WGC 抓帧会把它一起抓进去。
    // 这里按 ｢客户区尺寸 : Android Task bounds｣ 的比例反推这条标题栏的高度，供截图裁剪与触控下移使用。
    int compute_host_inset(int client_w, int client_h) const noexcept;
    // 真实宿主标题栏高度 = 客户区高 - Android Task 高；带区间校验，取不到时返回 -1
    int measure_host_inset(int client_w, int client_h) const noexcept;

    // 从客户区里取一块 ｢严格 16:9｣ 的画面区域（宽取 16 的整数倍，丢掉 WsaClient 的宿主标题栏/留白）
    struct WsaRoi
    {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
    };

    WsaRoi compute_wsa_roi(int client_w, int client_h) const noexcept;
    // 连接时校正窗口：把 Android Task 与 Windows 客户区一起调成 16:9，并缓存有效画面尺寸
    void update_wsa_metrics();

    // 自动 16:9 校正：检测内容区（Task w x h）比例与最小尺寸，仅在非 16:9、最大化或低于 1280x720 时
    // 自动把 WSA 窗口调整为标准 16:9（默认目标 1280x720，工作区放不下才等比下缩）；
    // 已经是标准 16:9 且不低于 1280x720 的窗口保持原尺寸不变（除非 enforce_preferred = true）。
    // 返回 true 表示调整后已达标（或本来就不需要调整）。
    bool ensure_content_16x9(const std::string& reason, bool enforce_preferred = false);
    // 操作前强制回正：click()/swipe()/inject_input_event()（首指按下）之前调用。
    // 已是 16:9 时只做一次 GetWindowRect 就返回（零额外开销）；非 16:9 时绕过 5s 冷却
    // 立即强制转换，并刷新 WGC 帧池 / ROI / Task bounds。
    void ensure_aspect_before_input(const char* reason);
    // 窗口刚被回正后，把 ｢回正前画面坐标系｣ 里的点按比例换算到当前画面坐标系
    Point rebase_input_point(const Point& p, const std::pair<int, int>& src_res) const;
    // 运行期截图入口调用的防抖检查（≥5s 冷却、同一目标尺寸最多重试 2 次）
    void maybe_auto_fix_aspect();
    // 冷连时游戏窗口可能晚于 connect() 出现，AdbController 已把截图方式锁在 ADB 上。
    // 这里按 2s 低频探测 WsaExtras，一旦能抓到有效画面就切回窗口级截图并刷新几何/触控后端。
    void try_promote_wsa_extras_screencap();
    // 窗口尺寸被改动后，重建 WGC 帧池并按新几何刷新 ROI / 标题栏 / Task bounds
    void refresh_after_resize();

    bool m_adb_touch_fallback = false;
    std::pair<int, int> m_wsa_frame_res { 0, 0 };
    // 本帧是否为 ｢整屏 ADB 截图按 Task bounds 裁剪｣ 的结果：只有它与 WsaExtras 截图之一成立时，
    // m_wsa_frame_res 才与真实画面尺寸一致，get_screen_res() 才允许上报 WSA 分辨率。
    bool m_wsa_frame_cropped = false;
    int m_wsa_host_inset = 0;
    int m_wsa_inset_x = 0;
    // freeform 窗口所在的虚拟 Display（0 = 主屏；>0 时触控必须显式指定 display id）
    int m_task_display_id = -1;
    // 当前触控后端服务的 Display：-2 = 尚未初始化，-1 = 未就绪
    int m_touch_backend_display = -2;
    // 触控后端是否真的可用（MaaTouch 还必须校验 displayId 被接受）
    bool m_touch_backend_ok = false;
    std::optional<WsaWindowRect> m_cached_task_bounds;
    std::optional<WsaWindowRect> m_last_win32_rect;
    // Task bounds 的最近查询时间（避免每帧都跑 dumpsys）
    std::chrono::steady_clock::time_point m_task_bounds_stamp = std::chrono::steady_clock::time_point {};
    // WsaExtras 晚挂载探测的最近时间（低频 2s，窗口没出现时不做逐帧轮询）
    std::chrono::steady_clock::time_point m_last_wsa_probe = std::chrono::steady_clock::time_point {};

    // 自动 16:9 的防抖状态：窗口被用户拖动时先等几何稳定，同一目标尺寸连续失败只重试 2 次
    std::chrono::steady_clock::time_point m_last_aspect_adjust = std::chrono::steady_clock::time_point {};
    std::chrono::steady_clock::time_point m_last_aspect_check = std::chrono::steady_clock::time_point {};
    std::chrono::steady_clock::time_point m_client_stable_since = std::chrono::steady_clock::time_point {};
    std::pair<int, int> m_last_seen_client { 0, 0 };
    std::pair<int, int> m_failed_aspect_target { 0, 0 };
    int m_failed_aspect_attempts = 0;
};
} // namespace asst

#endif // _WIN32

