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
// - 触控按「Task 落在哪个 Android Display」分成两条通道，坐标统一先换算成该 Display 的绝对像素：
//   1) Display #0：走 MAA 原生 minitouch（/dev/input/eventX + sendevent）。
//      minitouch 直接写 virtual_touchscreen 设备节点，多指手势与真实触摸完全一致。
//      （历史结论「WSA AOSP16 会丢弃 injectInputEvent 注入的多指事件」已被 2026-11-29 的
//      实测推翻：MaaTouch 在 Display #0 / Display #2 上都能让 InputDispatcher 同时持有
//      两个 FINGER 指针，见 ds-maa-fullfix-report.md。多指只在「该 Display 没有可触摸窗口」
//      时才会被拒收，这与单指是同一个条件。）
//   2) Display #N(N>0)：走**带 displayId 的 MaaTouch**（资源里那份打过补丁的 dex，
//      通过 app_process 启动并 `InputEvent#setDisplayId(N)`）。原因有两条：
//      a. minitouch 写的 virtual_touchscreen 只有一份、绑定在主屏 Display 0 上，
//         游戏窗口被 freeform 拖到副屏后，minitouch 的坐标只会落到 Launcher（点了没反应）；
//      b. `adb shell input -d N swipe` 是「一条阻塞式命令 + 匀速直线 + 无停顿」的惯性滑动，
//         既没有按下保持（干员卡拾取），也不会按 slope_out 在终点减速悬停，
//         更做不了 SWIPE_WITH_PAUSE / extra_swipe —— 明日方舟的拖拽部署因此经常「被吃掉」。
//      MaaTouch 与 minitouch 共用同一套 down/move/up 协议，单指点击、平滑拖拽、终点停顿、
//      键事件（ESC 暂停）都在设备侧按 w 指令精确计时，行为与 Display 0 的 minitouch 完全一致。
//      多指捏合：补丁版 MaaTouch 会把每个 MotionEvent 的 action / pointerIndex / downTime /
//      PointerProperties / PointerCoords / source / displayId / deviceId 全部填满，并对
//      「状态切换」事件改用 WAIT_FOR_RESULT 同步注入 —— 注入是否真被该 Display 的
//      InputDispatcher 接受，第一次 ACTION_POINTER_DOWN 就能测出来，不再靠外部硬判。
// - 兜底顺序：触控后端 → Win32 后台消息（单指）→ adb shell input -d N。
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
    // 当前触控后端（Display 0 = minitouch / Display #N = 带 displayId 的 MaaTouch）是否可用于当前 Task
    bool use_touch_backend() const noexcept;
    // Task 的 Display 归属变化时切换触控后端（minitouch <-> MaaTouch），返回后端是否可用
    bool sync_touch_backend();
    // 冷连时 Display 归属未知 -> connect() 只 push/chmod 不启动后端；
    // 一旦 screencap()/update_wsa_metrics()/refresh_after_resize() 首次解析出合法 Display，
    // 立即在这里把后端拉起（消除第一次点击/滑动时的热切换卡顿）
    void maybe_init_touch_backend_after_display_resolved();
    // 记录「后端 + 其服务的 Display」并校验能力（MaaTouch 必须真的带上了 displayId）
    void adopt_touch_backend(int display_id);
    // 启动回显里是否出现 "inject display id N"：旧版 MaaTouch 不认参数，会静默把事件打到 Display 0
    bool maatouch_display_verified(int display_id) const noexcept;
    // Task 不在 Display 0 时，必须走「带 display」的通道才能把事件送进游戏
    bool need_display_scoped_input() const noexcept;
    Point map_to_win32_client(const Point& p) const;
    // src_res = 传入坐标所属的画面分辨率（默认取当前画面）；窗口刚被回正时需要显式指定
    Point map_to_task_display(const Point& p, std::pair<int, int> src_res = { 0, 0 });
    bool adb_tap_task_display(const Point& p);
    bool adb_swipe_task_display(const Point& p1, const Point& p2, int duration);
    bool refresh_task_bounds_if_needed();
    std::optional<WsaWindowRect> query_task_bounds();
    // 宿主窗口不存在（WsaExtras 不可用）时，为「整屏截图按 Task bounds 裁剪」提供带 TTL 的 bounds 缓存
    std::optional<WsaWindowRect> task_bounds_with_ttl();

    // WsaClient 会在客户区顶部自绘一条宿主标题栏（约 24 DIP），WGC 抓帧会把它一起抓进去。
    // 这里按「客户区尺寸 : Android Task bounds」的比例反推这条标题栏的高度，供截图裁剪与触控下移使用。
    int compute_host_inset(int client_w, int client_h) const noexcept;
    // 真实宿主标题栏高度 = 客户区高 - Android Task 高；带区间校验，取不到时返回 -1
    int measure_host_inset(int client_w, int client_h) const noexcept;

    // 从客户区里取一块「严格 16:9」的画面区域（宽取 16 的整数倍，丢掉 WsaClient 的宿主标题栏/留白）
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

    // 自动 16:9 校正：检测内容区（Task w x h）比例，必要时把 WSA 窗口整体改成标准 16:9。
    // enforce_preferred = true 时（连接期 / 操作前强制回正）即使已经是 16:9，也继续收敛到
    // 首选精确 1920x1080（放不下才按工作区等比下缩）。
    // 返回 true 表示调整后已达标（或本来就不需要调整）。
    bool ensure_content_16x9(const std::string& reason, bool enforce_preferred = false);
    // 操作前强制回正：click()/swipe()/inject_input_event()（首指按下）之前调用。
    // 已是 16:9 时只做一次 GetWindowRect 就返回（零额外开销）；非 16:9 时绕过 5s 冷却
    // 立即强制转换，并刷新 WGC 帧池 / ROI / Task bounds。
    void ensure_aspect_before_input(const char* reason);
    // 窗口刚被回正后，把「回正前画面坐标系」里的点按比例换算到当前画面坐标系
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
    // 本帧是否为「整屏 ADB 截图按 Task bounds 裁剪」的结果：只有它与 WsaExtras 截图之一成立时，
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


