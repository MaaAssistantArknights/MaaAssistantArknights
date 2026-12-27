#ifdef _WIN32

#include "WsaController.h"

#include "MaaUtils/SafeWindows.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <regex>
#include <thread>

#include "Config/GeneralConfig.h"
#include "SwipeHelper.hpp"
#include "Utils/Logger.hpp"

namespace asst
{
namespace
{
constexpr double kTargetAspect = 16.0 / 9.0;
// 内容区（Android Task 的 w x h）比例偏离该容差即判定为非 16:9。
// 0.005 对应 1280x720 上约 3.5px、2016x1134 上约 5.6px 的误差，足以避开取整噪声。
constexpr double kAspectTolerance = 0.005;
// 目标内容区：需要自动回正时首选精确 1280x720（与 MAA 720p 处理分辨率一致，工作区放不下才等比下缩）
constexpr int kPreferredContentWidth = 1280;
constexpr int kPreferredContentHeight = 720;
// 自动校正后的最小内容区（与 ControlScaleProxy 的最低要求一致）
constexpr int kMinContentWidth = 1280;
constexpr int kMinContentHeight = 720;
// 运行期防抖：窗口几何需稳定 300ms，两次校正至少间隔 5s，同一目标尺寸最多重试 2 次
constexpr auto kClientStableDelay = std::chrono::milliseconds(300);
constexpr auto kAspectCooldown = std::chrono::seconds(5);
constexpr auto kAspectCheckInterval = std::chrono::seconds(1);
constexpr int kMaxAspectAttempts = 2;
// WsaClient 宿主标题栏高度（DIP），无法从 Task bounds 反推时的兜底值
constexpr int kHostTitleBarDip = 24;

int dip_to_px(int dip, HWND hwnd, int client_h)
{
    const UINT dpi = (hwnd != nullptr) ? GetDpiForWindow(hwnd) : 96;
    const int px = MulDiv(dip, dpi == 0 ? 96 : static_cast<int>(dpi), 96);
    return std::clamp(px, 0, client_h > 0 ? client_h / 4 : 0);
}

// 取一个严格 16:9、宽为 16 的整数倍（因此高也一定是整数）、且不超过给定上限的目标内容区尺寸。
// 首选精确 1280x720（只要工作区扣掉边框/标题栏后放得下）；放不下时才等比下缩到
// ｢能放下的最大 16 倍数 16:9｣。
std::pair<int, int> plan_content_16x9(int max_w, int max_h)
{
    if (max_w >= kPreferredContentWidth && max_h >= kPreferredContentHeight) {
        return { kPreferredContentWidth, kPreferredContentHeight };
    }

    const int max_by_width = (max_w / 16) * 16;
    const int max_by_height = ((max_h * 16 / 9) / 16) * 16;
    int w = std::min(max_by_width, max_by_height);
    if (w < kMinContentWidth) {
        // 上限本身够大时用 1280x720；连 1280 都放不下则退化为上限（调用方会再校验）
        const int limit = std::min(max_by_width, max_by_height);
        w = limit >= kMinContentWidth ? kMinContentWidth : std::max(limit, 0);
    }
    if (w <= 0 || w % 16 != 0) {
        return { 0, 0 };
    }
    return { w, w / 16 * 9 };
}
} // namespace

bool WsaController::connect(const std::string& adb_path, const std::string& address, const std::string& config)
{
    LogTraceFunction;

    m_adb_touch_fallback = false;
    m_wsa_frame_res = { 0, 0 };
    m_wsa_frame_cropped = false;
    m_wsa_host_inset = 0;
    m_cached_task_bounds.reset();
    m_last_win32_rect.reset();
    m_task_display_id = -1;
    m_task_bounds_stamp = std::chrono::steady_clock::time_point {};
    m_last_wsa_probe = std::chrono::steady_clock::time_point {};
    m_last_aspect_adjust = std::chrono::steady_clock::time_point {};
    m_last_aspect_check = std::chrono::steady_clock::time_point {};
    m_client_stable_since = std::chrono::steady_clock::time_point {};
    m_last_seen_client = { 0, 0 };
    m_failed_aspect_target = { 0, 0 };
    m_failed_aspect_attempts = 0;
    release_minitouch();
    // 触控程序是否已经 push/chmod 过，由 install/probe 决定；清除后避免用旧连接的模板起后端
    m_minitouch_available = false;
    m_minitouch_installed = false;
    m_minitouch_bin_installed = false;
    m_maatouch_bin_installed = false;
    m_adb.call_minitouch.clear();
    m_adb.call_maatouch.clear();

#ifdef ASST_DEBUG
    if (config == "DEBUG") {
        m_inited = true;
        return true;
    }
#endif

    if (!AdbController::connect(adb_path, address, config)) {
        return false;
    }

    // WsaExtras 窗口截图依赖 WsaController 的标题栏裁剪与 Task bounds 换算，仅在此处初始化，
    // 避免基类 AdbController 在非 WsaExtras 触控模式下混用未裁剪截图。
    if (config == "WSA") {
        init_wsa_extras(m_conn_ctx.adb_cfg);
        if (need_exit()) {
            return false;
        }
    }

    // 连接时若窗口非 16:9、处于最大化或低于 1280x720，先自动校正（默认目标 1280x720），
    // 已是标准 16:9 且不低于 720p 的窗口保持用户原尺寸；随后缓存 ｢真实画面｣ 尺寸供 ControlScaleProxy 使用。
    ensure_content_16x9("connect", /*enforce_preferred=*/false);
    update_wsa_metrics();

    // 触控后端统一优先走带 displayId 的补丁版 MaaTouch（Display #0 与 Display #N 均可直通 Android InputDispatcher，
    // 不抢 Windows 焦点，并彻底规避 Display #0 下旧 minitouch 在失焦/初态时首击被吞的问题）；
    // 仅当 Display #0 上 MaaTouch 不可用时再自动回退旧 minitouch。
    // m_task_display_id 已由上面的 update_wsa_metrics() 解析出来，这里必须先定好再 probe。
    m_use_maa_touch = true;
    m_touch_backend_display = -2;
    m_touch_backend_ok = false;

    if (m_task_display_id >= 0) {
        const bool ok = start_touch_backend_for_display(m_task_display_id, /*initial_probe=*/true);
        // 副屏上只要程序已安装，即使 MaaTouch 启动/校验失败也保持 m_minitouch_available = true，
        // 避免降级顺序退回在 WSA AOSP16 上无效的 Win32 消息注入，确保直接走 adb shell input -d N。
        m_minitouch_available = ok || (m_minitouch_installed && m_task_display_id > 0);
        if (ok) {
            LogInfo << "WsaController MiniTouch ready" << VAR(m_minitouch_props.max_x) << VAR(m_minitouch_props.max_y)
                    << VAR(m_minitouch_props.max_contacts) << VAR(m_minitouch_props.orientation) << VAR(m_use_maa_touch)
                    << VAR(m_touch_backend_display) << VAR(m_touch_backend_ok);
        }
        else {
            LogWarn << "WsaController MiniTouch probe failed, falling back to Win32/ADB input" << VAR(m_task_display_id)
                    << VAR(m_minitouch_available);
            m_adb_touch_fallback = true;
            m_use_maa_touch = false;
        }
    }
    else {
        // 目标 2：窗口还没弹出来时 Display 归属未知。这里只做 ｢资源/path 探测｣（push + chmod），
        // 不启动任何后端 —— 否则会按 Display 0 起一个错屏的 minitouch，等首击才热切换，
        // 首击就白白吃掉一次 interactive_shell（最长 3s）+ 一次重启。
        // 真正的启动延迟到 screencap()/update_wsa_metrics()/refresh_after_resize() 首次解析出
        // 合法 m_task_display_id 时，由 maybe_init_touch_backend_after_display_resolved() 主动完成。
        m_minitouch_available = install_touch_backend();
        m_use_maa_touch = false;
        m_touch_backend_display = -1;
        m_touch_backend_ok = false;
        if (m_minitouch_available) {
            LogInfo << "WsaController touch backend installed, defer start until task display is resolved";
        }
        else {
            LogWarn << "WsaController MiniTouch install failed, falling back to Win32/ADB input";
            m_adb_touch_fallback = true;
        }
    }

    // Win32 后台输入仅作为 minitouch 不可用时的单指兜底，不再参与双指缩放。
    // 是否可用由 use_wsa_win32_input() 每次动态判定（游戏窗口可能晚于 connect() 才出现），
    // 这里只做一次信息日志，不再锁存任何状态。
    if (m_wsa_extras.inited() && m_wsa_extras.input_available()) {
        LogInfo << "WsaController Win32 input available (fallback only)" << VAR(m_width) << VAR(m_height)
                << VAR(m_wsa_frame_res.first) << VAR(m_wsa_frame_res.second) << VAR(m_wsa_host_inset)
                << VAR(use_wsa_win32_input());
    }

    return true;
}

int WsaController::measure_host_inset(int client_w, int client_h) const noexcept
{
    // 真实宿主标题栏高度 = 客户区高 - Android Task 高。
    // 旧实现用 client_h - client_w*9/16 反推，在 ｢内容区本身不是 16:9｣ 时会把差值全算成标题栏
    // （2019x1211 时误得 57px，比真实的 38px 多切掉 19px 底部画面，把 START 按钮裁没了）。
    if (!m_cached_task_bounds || client_w <= 0 || client_h <= 0) {
        return -1;
    }

    const int task_w = m_cached_task_bounds->width();
    const int task_h = m_cached_task_bounds->height();
    if (task_w <= 0 || task_h <= 0) {
        return -1;
    }

    // 只有 WSA 把 Android 画面 1:1 映射进客户区时，高差才是纯标题栏；
    // 客户区被缩放/加黑边时高差里混入了画面缩放量，直接返回 -1 走兜底。
    if (std::abs(task_w - client_w) > std::max(8, client_w / 100)) {
        return -1;
    }

    const int inset = client_h - task_h;
    // 合理区间：[0, 客户区高度/5]。WsaClient 自绘标题栏实测在 120 DPI 下为 38px。
    if (inset < 0 || inset > std::max(8, client_h / 5)) {
        return -1;
    }
    return inset;
}

int WsaController::compute_host_inset(int client_w, int client_h) const noexcept
{
    if (client_w <= 0 || client_h <= 0) {
        return 0;
    }

    // 1) 首选：客户区高 - Android Task 高（动态测量，不写死 38px，也不再按 16:9 反推）
    if (const int inset = measure_host_inset(client_w, client_h); inset >= 0) {
        return inset;
    }

    // 2) 兜底：按 WsaClient 自绘标题栏的 DIP 高度估算，并做区间校验
    return dip_to_px(kHostTitleBarDip, static_cast<HWND>(m_wsa_extras.hwnd()), client_h);
}

WsaController::WsaRoi WsaController::compute_wsa_roi(int client_w, int client_h) const noexcept
{
    WsaRoi roi;
    if (client_w <= 0 || client_h <= 0) {
        return roi;
    }

    const int top = compute_host_inset(client_w, client_h);
    int avail_h = client_h - top;
    if (avail_h <= 0) {
        avail_h = client_h;
    }

    // 内容区：1:1 映射时可直接用 Android Task 的宽高，避免把 WsaClient 的左右边框算进画面
    int content_w = client_w;
    if (m_cached_task_bounds && m_cached_task_bounds->width() > 0 &&
        std::abs(m_cached_task_bounds->width() - client_w) <= std::max(8, client_w / 100)) {
        content_w = std::min(client_w, m_cached_task_bounds->width());
        if (m_cached_task_bounds->height() > 0) {
            avail_h = std::min(avail_h, m_cached_task_bounds->height());
        }
    }

    // 宽度取 16 的整数倍 => 高度 w*9/16 一定是整数，交给 MAA 的宽高比严格等于 16:9
    int w = content_w - (content_w % 16);
    int h = w / 16 * 9;
    if (h > avail_h) {
        // 高度受限时按高度反推宽度
        h = avail_h / 9 * 9;
        w = h / 9 * 16;
    }
    if (w <= 0 || h <= 0) {
        return roi;
    }

    roi.w = w;
    roi.h = h;
    roi.x = (client_w - w) / 2;
    roi.y = top + (avail_h - h) / 2;
    return roi;
}

void WsaController::update_wsa_metrics()
{
    m_wsa_frame_res = { 0, 0 };
    m_wsa_host_inset = 0;
    m_wsa_inset_x = 0;

    if (!m_wsa_extras.inited()) {
        return;
    }

    m_cached_task_bounds = query_task_bounds();
    m_task_bounds_stamp = std::chrono::steady_clock::now();
    m_last_win32_rect = m_wsa_extras.window_rect();

    auto client = m_wsa_extras.client_size();
    if (!client) {
        // 游戏窗口还没起来（StartUpTask 稍后拉起），等首帧截图时再校正
        return;
    }

    // 窗口比例由 ensure_content_16x9 负责；这里只把 ｢真实画面｣ 的尺寸算准。
    const WsaRoi roi = compute_wsa_roi(client->first, client->second);
    if (roi.w <= 0 || roi.h <= 0) {
        LogWarn << "WsaController cannot resolve WSA game region, keep fallback resolution";
        return;
    }

    m_wsa_host_inset = roi.y;
    m_wsa_inset_x = roi.x;
    m_wsa_frame_res = { roi.w, roi.h };
    LogInfo << "WsaController WSA content size" << VAR(m_wsa_frame_res.first) << VAR(m_wsa_frame_res.second)
            << VAR(m_wsa_host_inset) << VAR(m_wsa_inset_x) << VAR(client->first) << VAR(client->second);
}

void WsaController::refresh_after_resize()
{
    // WGC 帧池是在 attach 时按当时的客户区尺寸建立的；窗口尺寸变了必须重建，
    // 否则会继续按旧尺寸抓帧（画面被裁掉或出现黑边），模板匹配随之失配。
    if (m_wsa_extras.inited() && m_wsa_extras.has_target_window()) {
        if (!m_wsa_extras.reload()) {
            LogWarn << "auto16x9 WGC channel reload failed, keep old frame pool";
        }
    }

    m_cached_task_bounds = query_task_bounds();
    m_task_bounds_stamp = std::chrono::steady_clock::now();
    m_last_win32_rect = m_wsa_extras.window_rect();
    update_wsa_metrics();
}

bool WsaController::ensure_content_16x9(const std::string& reason, bool enforce_preferred)
{
    using namespace std::chrono_literals;

    if (!m_wsa_extras.inited() || !m_wsa_extras.has_target_window()) {
        LogInfo << "auto16x9 skip: WSA window not bound yet" << VAR(reason);
        return false;
    }

    auto metrics = m_wsa_extras.window_metrics();
    if (!metrics) {
        LogInfo << "auto16x9 skip: window metrics unavailable" << VAR(reason);
        return false;
    }

    if (metrics->iconic) {
        // 最小化时客户区为 0x0，任何 SetWindowPos 都会把窗口还原到奇怪的尺寸，直接跳过
        LogInfo << "auto16x9 skip: window is minimized" << VAR(reason);
        return false;
    }

    if (metrics->zoomed) {
        // 最大化时外框被显示器工作区锁死，在非 16:9 的屏幕上永远凑不出 16:9，先退出最大化
        LogInfo << "auto16x9 restore from maximized" << VAR(reason);
        m_wsa_extras.restore_window();
        std::this_thread::sleep_for(150ms);
        if (auto refreshed = m_wsa_extras.window_metrics()) {
            metrics = refreshed;
        }
        if (metrics->iconic || metrics->zoomed) {
            LogWarn << "auto16x9 abort: window still minimized/maximized" << VAR(metrics->zoomed);
            return false;
        }
    }

    // Android Task 尺寸才是真正的游戏内容区；宿主标题栏高度必须由 client_h - task_h 动态得出
    m_cached_task_bounds = query_task_bounds();
    m_task_bounds_stamp = std::chrono::steady_clock::now();
    if (!m_cached_task_bounds) {
        LogWarn << "auto16x9 skip: android task bounds unavailable" << VAR(reason);
        return false;
    }

    const int inset_h = measure_host_inset(metrics->client_w, metrics->client_h);
    if (inset_h < 0) {
        LogWarn << "auto16x9 skip: implausible host inset" << VAR(metrics->client_w) << VAR(metrics->client_h)
                << VAR(m_cached_task_bounds->width()) << VAR(m_cached_task_bounds->height());
        return false;
    }

    const int task_w = m_cached_task_bounds->width();
    const int task_h = m_cached_task_bounds->height();
    const double task_ratio = static_cast<double>(task_w) / static_cast<double>(task_h);
    const bool one_to_one = std::abs(task_w - metrics->client_w) <= std::max(8, metrics->client_w / 100);
    const bool ratio_ok = std::fabs(task_ratio - kTargetAspect) <= kAspectTolerance;

    LogInfo << "auto16x9 measure" << VAR(reason) << VAR(metrics->win_x) << VAR(metrics->win_y) << VAR(metrics->win_w)
            << VAR(metrics->win_h) << VAR(metrics->client_w) << VAR(metrics->client_h) << VAR(task_w) << VAR(task_h)
            << VAR(task_ratio) << VAR(inset_h) << VAR(metrics->nc_w) << VAR(metrics->nc_h) << VAR(metrics->dpi)
            << VAR(metrics->work_w) << VAR(metrics->work_h);

    const bool size_ok = task_w >= kMinContentWidth && task_h >= kMinContentHeight;
    if (ratio_ok && one_to_one && size_ok) {
        // 已经是严格 16:9 且不低于 1280x720：默认保持用户原窗口尺寸，绝不打断或缩小高分屏窗口。
        const bool at_preferred = task_w == kPreferredContentWidth && task_h == kPreferredContentHeight;
        if (!enforce_preferred || at_preferred) {
            LogInfo << "auto16x9 already standard 16:9, no action" << VAR(reason) << VAR(task_w) << VAR(task_h)
                    << VAR(task_ratio) << VAR(enforce_preferred);
            return true;
        }
        LogInfo << "auto16x9 adjust to preferred 1280x720" << VAR(reason) << VAR(task_w) << VAR(task_h);
    }

    const int max_client_w = metrics->work_w - metrics->nc_w;
    const int max_client_h = metrics->work_h - metrics->nc_h - inset_h;
    if (max_client_w < kMinContentWidth || max_client_h < kMinContentHeight) {
        LogWarn << "auto16x9 skip: monitor work area too small" << VAR(max_client_w) << VAR(max_client_h);
        return false;
    }

    // 首选精确 1280x720；工作区放不下才按上限等比下缩（见 plan_content_16x9）
    const auto [target_w, target_h] = plan_content_16x9(max_client_w, max_client_h);
    if (target_w <= 0 || target_h <= 0) {
        LogWarn << "auto16x9 skip: cannot derive a valid 16:9 size";
        return false;
    }
    if (target_w == task_w && target_h == task_h && ratio_ok && one_to_one) {
        // 已经是 ｢放得下的最佳 16:9｣：不折腾窗口
        LogInfo << "auto16x9 already at the largest fitting 16:9 size" << VAR(reason) << VAR(target_w) << VAR(target_h);
        return true;
    }

    // 外框 = 内容区 + 真实标题栏 + 非客户区边框，这样 Android Task 才会正好是 16:9
    const int target_win_w = target_w + metrics->nc_w;
    const int target_win_h = target_h + inset_h + metrics->nc_h;
    const int target_x = std::clamp(
        metrics->win_x + (metrics->win_w - target_win_w) / 2,
        metrics->work_x,
        std::max(metrics->work_x, metrics->work_x + metrics->work_w - target_win_w));
    const int target_y = std::clamp(
        metrics->win_y + (metrics->win_h - target_win_h) / 2,
        metrics->work_y,
        std::max(metrics->work_y, metrics->work_y + metrics->work_h - target_win_h));

    LogInfo << "auto16x9 plan" << VAR(reason) << VAR(task_w) << VAR(task_h) << VAR(target_w) << VAR(target_h)
            << VAR(target_win_w) << VAR(target_win_h) << VAR(target_x) << VAR(target_y) << VAR(inset_h);

    const bool same_geometry = metrics->win_w == target_win_w && metrics->win_h == target_win_h &&
                               metrics->win_x == target_x && metrics->win_y == target_y;
    if (same_geometry) {
        LogInfo << "auto16x9 geometry already matches plan, skip SetWindowPos";
    }
    else if (!m_wsa_extras.set_window_outer_rect(target_x, target_y, target_win_w, target_win_h)) {
        LogWarn << "auto16x9 SetWindowPos failed";
        return false;
    }

    // 轮询等待 WSA 把新的客户区尺寸同步成 Android Task bounds（最多 1.5s）
    auto wait_for_bounds = [&](int expect_w, int expect_h) -> bool {
        const auto deadline = std::chrono::steady_clock::now() + 1500ms;
        while (std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(80ms);
            m_cached_task_bounds = query_task_bounds();
            m_task_bounds_stamp = std::chrono::steady_clock::now();
            if (!m_cached_task_bounds) {
                continue;
            }
            const int w = m_cached_task_bounds->width();
            const int h = m_cached_task_bounds->height();
            if (h <= 0) {
                continue;
            }
            const bool exact = std::abs(w - expect_w) <= 2 && std::abs(h - expect_h) <= 2;
            const bool aspect_ok =
                std::fabs(static_cast<double>(w) / static_cast<double>(h) - kTargetAspect) <= kAspectTolerance;
            if (exact || aspect_ok) {
                return true;
            }
        }
        return false;
    };

    bool ok = wait_for_bounds(target_w, target_h);
    if (!ok) {
        // 允许最多 1 次二次校正：按 ｢实测 Task 与目标的差值｣ 补偿 DPI 取整/标题栏高度微变
        const auto cur = m_wsa_extras.window_metrics();
        if (cur && m_cached_task_bounds) {
            const int measured_w = m_cached_task_bounds->width();
            const int measured_h = m_cached_task_bounds->height();
            const double content_h = static_cast<double>(std::max(1, cur->client_h - inset_h));
            const int fix_client_w =
                cur->client_w +
                static_cast<int>(
                    std::llround(static_cast<double>(target_w - measured_w) * cur->client_w / std::max(1, measured_w)));
            const int fix_client_h =
                cur->client_h + static_cast<int>(std::llround(
                                    static_cast<double>(target_h - measured_h) * content_h / std::max(1, measured_h)));
            const int fix_win_w = fix_client_w + cur->nc_w;
            const int fix_win_h = fix_client_h + cur->nc_h;
            const int fix_x =
                std::clamp(target_x, cur->work_x, std::max(cur->work_x, cur->work_x + cur->work_w - fix_win_w));
            const int fix_y =
                std::clamp(target_y, cur->work_y, std::max(cur->work_y, cur->work_y + cur->work_h - fix_win_h));
            LogInfo << "auto16x9 second correction" << VAR(measured_w) << VAR(measured_h) << VAR(fix_client_w)
                    << VAR(fix_client_h) << VAR(fix_win_w) << VAR(fix_win_h);
            if (m_wsa_extras.set_window_outer_rect(fix_x, fix_y, fix_win_w, fix_win_h)) {
                ok = wait_for_bounds(target_w, target_h);
            }
        }
    }

    refresh_after_resize();

    const double final_ratio = (m_cached_task_bounds && m_cached_task_bounds->height() > 0)
                                   ? static_cast<double>(m_cached_task_bounds->width()) / m_cached_task_bounds->height()
                                   : 0.0;
    LogInfo << "auto16x9 result" << VAR(reason) << VAR(ok) << VAR(final_ratio) << VAR(m_wsa_frame_res.first)
            << VAR(m_wsa_frame_res.second) << VAR(m_wsa_host_inset) << VAR(m_wsa_inset_x);
    return ok || std::fabs(final_ratio - kTargetAspect) <= kAspectTolerance;
}

void WsaController::maybe_auto_fix_aspect()
{
    using namespace std::chrono_literals;

    if (!m_wsa_extras.inited() || !m_wsa_extras.has_target_window()) {
        return;
    }

    const auto client = m_wsa_extras.client_size();
    if (!client) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();

    // 几何稳定性：同一尺寸连续保持 300ms 后才认为用户已停止拖动，避免与手动缩放打架
    if (*client != m_last_seen_client) {
        m_last_seen_client = *client;
        m_client_stable_since = now;
        return;
    }
    if (now - m_client_stable_since < kClientStableDelay) {
        return;
    }
    if (now - m_last_aspect_check < kAspectCheckInterval) {
        return;
    }
    m_last_aspect_check = now;

    // 只在 ｢窗口外框变了 / 还没缓存 / 缓存超过 10s｣ 时才跑 dumpsys：
    // 稳态下每帧一次 dumpsys 会给触控线程带来几十毫秒的无谓阻塞。
    const auto win_rect = m_wsa_extras.window_rect();
    const bool geometry_changed = !m_last_win32_rect || !win_rect || *win_rect != *m_last_win32_rect;
    if (!m_cached_task_bounds || geometry_changed || now - m_task_bounds_stamp > 10s) {
        m_cached_task_bounds = query_task_bounds();
        m_task_bounds_stamp = now;
        if (win_rect) {
            m_last_win32_rect = win_rect;
        }
    }
    if (!m_cached_task_bounds || m_cached_task_bounds->height() <= 0) {
        return;
    }

    const int task_w = m_cached_task_bounds->width();
    const int task_h = m_cached_task_bounds->height();
    const double ratio = static_cast<double>(task_w) / static_cast<double>(task_h);
    if (std::fabs(ratio - kTargetAspect) <= kAspectTolerance && task_w >= kMinContentWidth &&
        task_h >= kMinContentHeight) {
        m_failed_aspect_attempts = 0;
        return;
    }

    if (now - m_last_aspect_adjust < kAspectCooldown) {
        LogInfo << "auto16x9 cooldown, defer runtime fix" << VAR(ratio) << VAR(client->first) << VAR(client->second);
        return;
    }

    if (*client == m_failed_aspect_target && m_failed_aspect_attempts >= kMaxAspectAttempts) {
        LogWarn << "auto16x9 give up for this size after repeated failures" << VAR(client->first) << VAR(client->second)
                << VAR(ratio);
        return;
    }

    LogInfo << "auto16x9 runtime trigger" << VAR(task_w) << VAR(task_h) << VAR(ratio) << VAR(client->first)
            << VAR(client->second);
    const bool ok = ensure_content_16x9("screencap");
    m_last_aspect_adjust = std::chrono::steady_clock::now();
    if (ok) {
        m_failed_aspect_attempts = 0;
        m_failed_aspect_target = { 0, 0 };
    }
    else if (*client == m_failed_aspect_target) {
        ++m_failed_aspect_attempts;
    }
    else {
        m_failed_aspect_target = *client;
        m_failed_aspect_attempts = 1;
    }

    // 校正后客户区已变化，重新开始稳定性计时
    m_last_seen_client = { 0, 0 };
    m_client_stable_since = std::chrono::steady_clock::now();
}

void WsaController::ensure_aspect_before_input(const char* reason)
{
    if (!m_wsa_extras.inited() || !m_wsa_extras.has_target_window()) {
        return;
    }

    // 极轻量快路径：只做一次 GetWindowRect。
    // ｢外框没变｣ + ｢缓存的内容区仍在 16:9 容差内｣ => 直接返回。
    // 正常 16:9 下的点击/滑动因此只多一次 GetWindowRect（几十纳秒的 syscall），
    // 绝不会因为 ｢操作前检查｣ 而拖慢战斗部署。
    const auto win_rect = m_wsa_extras.window_rect();
    const bool rect_unchanged = win_rect && m_last_win32_rect && *win_rect == *m_last_win32_rect;
    if (rect_unchanged && m_cached_task_bounds && m_cached_task_bounds->height() > 0 &&
        m_cached_task_bounds->width() >= kMinContentWidth && m_cached_task_bounds->height() >= kMinContentHeight &&
        std::fabs(
            static_cast<double>(m_cached_task_bounds->width()) / static_cast<double>(m_cached_task_bounds->height()) -
            kTargetAspect) <= kAspectTolerance) {
        return;
    }

    // 最小化时客户区是 0x0，任何 SetWindowPos 都会把窗口还原到奇怪的尺寸：直接跳过
    if (m_wsa_extras.is_iconic()) {
        LogInfo << "auto16x9 pre-input skip: window is minimized" << VAR(reason);
        if (win_rect) {
            m_last_win32_rect = win_rect;
        }
        return;
    }

    // 走到这里说明 ｢外框变了｣ 或 ｢缓存的内容区比例不对｣：花一次 dumpsys 拿真实几何
    const auto now = std::chrono::steady_clock::now();
    m_cached_task_bounds = query_task_bounds();
    m_task_bounds_stamp = now;
    if (win_rect) {
        m_last_win32_rect = win_rect;
    }
    if (!m_cached_task_bounds || m_cached_task_bounds->height() <= 0) {
        return;
    }

    const int task_w = m_cached_task_bounds->width();
    const int task_h = m_cached_task_bounds->height();
    const double ratio = static_cast<double>(task_w) / static_cast<double>(task_h);
    if (std::fabs(ratio - kTargetAspect) <= kAspectTolerance && task_w >= kMinContentWidth &&
        task_h >= kMinContentHeight) {
        // 只是被拖动/缩放过，比例仍然是 16:9 且不低于 720p：不折腾窗口，缓存已刷新，下次操作回到快路径
        return;
    }

    const auto client = m_wsa_extras.client_size();
    if (!client) {
        return;
    }
    // 同一个客户区尺寸连续失败达到上限就放弃（避免 ｢点一次试一次｣ 的死循环）
    if (*client == m_failed_aspect_target && m_failed_aspect_attempts >= kMaxAspectAttempts) {
        LogWarn << "auto16x9 pre-input give up for this size after repeated failures" << VAR(reason)
                << VAR(client->first) << VAR(client->second) << VAR(ratio);
        return;
    }

    // 非 16:9 或低于 720p：绕过 5s 运行期冷却，立即强制回正到标准 16:9（默认目标 1280x720）
    LogInfo << "auto16x9 pre-input forced fix" << VAR(reason) << VAR(task_w) << VAR(task_h) << VAR(ratio)
            << VAR(client->first) << VAR(client->second);
    const bool ok = ensure_content_16x9(reason, /*enforce_preferred=*/false);
    m_last_aspect_adjust = std::chrono::steady_clock::now();
    m_last_aspect_check = m_last_aspect_adjust;
    m_last_seen_client = { 0, 0 };
    m_client_stable_since = m_last_aspect_adjust;
    if (ok) {
        m_failed_aspect_attempts = 0;
        m_failed_aspect_target = { 0, 0 };
    }
    else if (*client == m_failed_aspect_target) {
        ++m_failed_aspect_attempts;
    }
    else {
        m_failed_aspect_target = *client;
        m_failed_aspect_attempts = 1;
    }
}

Point WsaController::rebase_input_point(const Point& p, const std::pair<int, int>& src_res) const
{
    const auto [src_w, src_h] = src_res;
    const auto [dst_w, dst_h] = get_screen_res();
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0 || (src_w == dst_w && src_h == dst_h)) {
        return p;
    }

    // 窗口刚被 ｢操作前强制回正｣ 过：上层给的坐标属于回正前的画面坐标系
    // （ControlScaleProxy 按上一次截图的分辨率算的倍率），必须按比例换算到新画面上，
    // 否则内容区从例如 2528x1422 变成 1920x1080 后同一个逻辑位置会整体偏移。
    const int x = static_cast<int>(std::llround(static_cast<double>(p.x) * dst_w / src_w));
    const int y = static_cast<int>(std::llround(static_cast<double>(p.y) * dst_h / src_h));
    LogInfo << "wsa input rebased after aspect fix" << VAR(p.x) << VAR(p.y) << VAR(x) << VAR(y) << VAR(src_w)
            << VAR(src_h) << VAR(dst_w) << VAR(dst_h);
    return Point(std::clamp(x, 0, dst_w - 1), std::clamp(y, 0, dst_h - 1));
}

void WsaController::try_promote_wsa_extras_screencap()
{
    using namespace std::chrono_literals;

    // 尚未跑过首次测速（UnknownYet）时交给 AdbController::screencap() 正常基准测试并上报 FastestWayToScreencap；
    // 已经在走 WsaExtras 就没有可升级的；WsaExtras 没 init（非 WSA / DLL 缺失）也不必探测。
    if (!m_wsa_extras.inited() || m_adb.screencap_method == AdbProperty::ScreencapMethod::UnknownYet ||
        m_adb.screencap_method == AdbProperty::ScreencapMethod::WsaExtras) {
        return;
    }

    // 冷连时游戏窗口可能几秒~几十秒后才出现：2s 一次的低频探测既能在窗口出现后立刻升级，
    // 又不会在窗口不存在时拖慢每帧的 ADB 截图（ensure_unit 找不到窗口会快速返回）。
    const auto now = std::chrono::steady_clock::now();
    if (now - m_last_wsa_probe < 2s) {
        return;
    }
    m_last_wsa_probe = now;

    const auto probe = m_wsa_extras.screencap();
    if (!probe || probe->empty()) {
        return;
    }

    // 窗口晚挂载成功：从这一帧起回到窗口级抓帧（ADB 整屏截图 + Task 裁剪只作兜底）
    m_adb.screencap_method = AdbProperty::ScreencapMethod::WsaExtras;
    m_wsa_frame_cropped = false;
    LogInfo << "WsaController WSA window attached late, switch screencap back to WsaExtras" << VAR(probe->cols)
            << VAR(probe->rows);

    // 窗口是 ｢刚出现｣ 的，几何/触控后端都还没按它校正过：立即补齐。
    // 校正会重建 WGC 帧池，因此上面那一帧只用于判定，真正返回给上层的是本函数返回后的新帧。
    ensure_content_16x9("late_attach");
    update_wsa_metrics();
    sync_touch_backend();
}

bool WsaController::screencap(cv::Mat& image_payload, bool allow_reconnect)
{
    // 冷连时窗口晚于 connect() 出现 -> 先尝试升级回 WsaExtras，再走正常的抓帧流程
    try_promote_wsa_extras_screencap();

    // 运行期兜底：用户手动把 WSA 窗口拉成非 16:9 后，这里在截图前自动回正（带 5s 冷却与 2 次重试上限），
    // 必须发生在真正抓帧之前，否则本帧仍是旧几何（WGC 帧池尺寸也与 ROI 不匹配）。
    maybe_auto_fix_aspect();

    if (!AdbController::screencap(image_payload, allow_reconnect)) {
        return false;
    }
    if (image_payload.empty()) {
        return true;
    }

    const bool wsa_frame = m_adb.screencap_method == AdbProperty::ScreencapMethod::WsaExtras;
    bool cropped_to_task = false;

    if (!wsa_frame) {
        // 宿主窗口不参与抓帧时（WSA 客户端窗口被关闭 / 最小化到托盘），WsaExtras 拿不到画面。
        // 此时按 freeform Task bounds 从整屏截图里裁出游戏窗口，等价于 ｢窗口级｣ 抓帧，
        // 避免 MAA 把整个桌面当成游戏画面导致模板全部失配。
        if (auto bounds = task_bounds_with_ttl()) {
            const cv::Rect task_rect(bounds->left, bounds->top, bounds->width(), bounds->height());
            const bool inside = task_rect.x >= 0 && task_rect.y >= 0 && task_rect.width > 0 && task_rect.height > 0 &&
                                task_rect.x + task_rect.width <= image_payload.cols &&
                                task_rect.y + task_rect.height <= image_payload.rows;
            if (inside) {
                image_payload = image_payload(task_rect).clone();
                cropped_to_task = true;
            }
            else {
                LogWarn << "WsaController task bounds exceed screencap" << VAR(bounds->left) << VAR(bounds->top)
                        << VAR(bounds->width()) << VAR(bounds->height()) << VAR(image_payload.cols)
                        << VAR(image_payload.rows);
            }
        }
    }

    if (wsa_frame || cropped_to_task) {
        // 裁掉 WsaClient 自绘的宿主标题栏 / 留白，并取严格 16:9 的一块，否则 MAA 会把标题栏当成画面顶部
        const WsaRoi roi = compute_wsa_roi(image_payload.cols, image_payload.rows);
        if (roi.w > 0 && roi.h > 0 && roi.x + roi.w <= image_payload.cols && roi.y + roi.h <= image_payload.rows) {
            image_payload = image_payload(cv::Rect(roi.x, roi.y, roi.w, roi.h)).clone();
            m_wsa_host_inset = roi.y;
            m_wsa_inset_x = roi.x;
        }
        m_wsa_frame_res = { image_payload.cols, image_payload.rows };
    }
    // 本帧的尺寸来源：只有 WsaExtras 抓帧或按 Task 裁剪过的整屏截图才与 m_wsa_frame_res 一致，
    // 否则（原始整屏 ADB 截图）get_screen_res() 必须回退到基类的 Android 分辨率。
    m_wsa_frame_cropped = cropped_to_task;
    // 首帧与每次几何刷新都是 ｢确认 Display 归属｣ 的机会：如果冷连时后端被推迟，
    // 这里立刻把新 MaaTouch/minitouch 起在该 Display 上，而不是等第一次点击。
    // 冷连时（窗口刚出现、m_task_display_id 还是 -1）先花一次 dumpsys 把归属定下来；
    // 用 2s 时间闸兜住 ｢游戏一直没起来｣ 的情况，避免每帧都跑 dumpsys。
    if (m_task_display_id < 0 && m_minitouch_installed && m_wsa_extras.has_target_window() &&
        std::chrono::steady_clock::now() - m_task_bounds_stamp > std::chrono::seconds(2)) {
        m_cached_task_bounds = query_task_bounds();
        m_task_bounds_stamp = std::chrono::steady_clock::now();
    }
    maybe_init_touch_backend_after_display_resolved();
    return true;
}

std::pair<int, int> WsaController::get_screen_res() const noexcept
{
    // 只有在 ｢本帧确实是 WSA 窗口画面｣ 时，上报 WSA 分辨率才与真实画面一致：
    //   1) 截图走 WsaExtras（窗口级抓帧）；
    //   2) 截图是整屏 ADB 帧，但已按 Task bounds 裁剪出游戏窗口。
    // 若两者都不成立（窗口未出现 / 最小化到托盘，当前是原始整屏 ADB 截图），必须回退基类的
    // Android 分辨率 —— 否则 ControlScaleProxy 会按 WSA 内容区尺寸缩放坐标，与截图尺寸不匹配。
    const bool wsa_frame = m_adb.screencap_method == AdbProperty::ScreencapMethod::WsaExtras;
    if ((wsa_frame || m_wsa_frame_cropped) && m_wsa_frame_res.first > 0 && m_wsa_frame_res.second > 0) {
        return m_wsa_frame_res;
    }

    if (wsa_frame && m_wsa_extras.inited()) {
        if (auto sz = m_wsa_extras.client_size()) {
            const int inset = compute_host_inset(sz->first, sz->second);
            const int content_h = sz->second - inset;
            // 只接受合理的 16:9 画面；否则交回基类的 Android 分辨率，
            // 避免把 WSA 的占位小窗口（如 181x19）当成游戏画面直接报 Low resolution。
            if (sz->first >= 640 && content_h >= 360 &&
                std::fabs(static_cast<double>(sz->first) / content_h - kTargetAspect) <= 0.006) {
                return { sz->first, content_h };
            }
        }
    }
    return AdbController::get_screen_res();
}

bool WsaController::use_wsa_win32_input() const noexcept
{
    // 仅当 minitouch 不可用时才启用宿主消息注入：WSA AOSP16 的 WsaClient 会忽略其中的多指消息，
    // 若仍作为首选会导致双指缩放 ｢调用成功但游戏毫无反应｣。
    // 窗口可能在 connect() 之后才出现，因此这里每次动态判定，不做任何锁存。
    return !m_minitouch_available && m_wsa_extras.inited() && m_wsa_extras.input_available() &&
           m_wsa_extras.has_target_window();
}

bool WsaController::use_touch_backend() const noexcept
{
    // 只有 ｢后端活着 + 后端服务的 Display 与 Task 当前 Display 一致 + 能力校验通过｣ 才能走流式触控。
    // 任一条件不满足都退回 adb shell input -d <display>，绝不退到不带 -d 的 input（那会打到主屏）。
    if (!m_touch_backend_ok || !touch_backend_alive()) {
        return false;
    }
    return m_touch_backend_display == (m_task_display_id < 0 ? 0 : m_task_display_id);
}

bool WsaController::maatouch_display_verified(int display_id) const noexcept
{
    if (!m_use_maa_touch || display_id < 0) {
        return false;
    }
    // 打过补丁的 MaaTouch 启动时会输出 "inject display id N"（含 Display #0）；
    // 老 dex 不认参数，会静默留在 Display 0 —— 副屏上必须放弃它，避免点击全部落到主屏。
    return touch_backend_report().find("inject display id " + std::to_string(display_id)) != std::string::npos;
}

void WsaController::adopt_touch_backend(int display_id)
{
    m_touch_backend_display = display_id;
    m_touch_backend_ok =
        m_minitouch_available && touch_backend_alive() && (display_id == 0 || maatouch_display_verified(display_id));
    if (m_touch_backend_ok) {
        LogInfo << "WsaController touch backend ready" << VAR(display_id) << VAR(m_use_maa_touch)
                << VAR(maatouch_display_verified(display_id)) << VAR(m_minitouch_props.max_x)
                << VAR(m_minitouch_props.max_y);
    }
    else {
        LogWarn << "WsaController touch backend unusable, fall back to adb input -d" << VAR(display_id)
                << VAR(m_use_maa_touch);
    }
}

bool WsaController::start_touch_backend_for_display(int display_id, bool initial_probe)
{
    // Display #0 与 Display #N 统一优先走带 displayId 的 MaaTouch；
    // 先复位 orientation = 0，避免此前降级过 minitouch 遗留的屏幕方向影响 MaaTouch 坐标换算。
    m_use_maa_touch = true;
    m_minitouch_props.orientation = 0;

    bool started = initial_probe ? probe_minitouch() : restart_touch_backend();
    if (started) {
        if (initial_probe) {
            m_minitouch_available = true;
        }
        adopt_touch_backend(display_id);
        if (m_touch_backend_ok) {
            return true;
        }
        // 进程起来了但能力校验未通过（例如老 dex 无法靶向副屏）：立刻回收，避免空占一条 adb shell
        release_minitouch(true);
    }

    // 仅 Display #0 允许自动回退旧 minitouch；Display #N 上 virtual_touchscreen 只绑定主屏，回退会点空。
    if (display_id == 0 && m_minitouch_installed) {
        LogWarn << "WsaController MaaTouch failed on display 0, fallback to legacy minitouch";
        m_use_maa_touch = false;
        if (!initial_probe) {
            read_orientation();
        }
        started = initial_probe ? probe_minitouch() : restart_touch_backend();
        if (started) {
            if (initial_probe) {
                m_minitouch_available = true;
            }
            adopt_touch_backend(display_id);
            if (m_touch_backend_ok) {
                return true;
            }
            release_minitouch(true);
        }
    }

    m_use_maa_touch = false;
    m_touch_backend_display = display_id;
    m_touch_backend_ok = false;
    LogWarn << "WsaController touch backend start failed, fall back to adb input -d" << VAR(display_id);
    return false;
}

bool WsaController::sync_touch_backend()
{
    const int display_id = m_task_display_id < 0 ? 0 : m_task_display_id;
    if (m_touch_backend_display == display_id) {
        return m_touch_backend_ok;
    }

    // 连 push/chmod 都没跑过（冷连时窗口还没出现，或这台设备上根本没有 minitouch/MaaTouch）
    // 时不要盲目起 shell；等 install/probe 成功之后再按真实 Display 启动。
    if (!m_minitouch_installed) {
        LogInfo << "WsaController touch backend not installed yet, skip start" << VAR(display_id);
        return false;
    }

    // 只有 ｢Task 换了 Display｣ 或 ｢冷连首次解析出 Display｣ 才重启后端；稳态下这里只是一次整数比较。
    LogInfo << "WsaController switching touch backend" << VAR(m_touch_backend_display) << VAR(display_id) << VAR(true);
    // 先记下 ｢这个 Display 已经尝试过｣，失败也不清空 —— 否则每次点击都会重试一次
    // interactive_shell（最长 3 s 超时），整台机器会变成一卡一顿。
    // 不把 m_minitouch_available 打成 false：避免把 WSA 的降级顺序改成 Win32 优先于 adb input -d。
    m_touch_backend_display = display_id;
    return start_touch_backend_for_display(display_id, /*initial_probe=*/false);
}

void WsaController::maybe_init_touch_backend_after_display_resolved()
{
    // 目标 2：冷连时窗口还没出现，connect() 只做了 push/chmod。
    // 一旦 screencap()/update_wsa_metrics()/refresh_after_resize() 首次解析出合法 Display，
    // 这里立刻把带 displayId 的 MaaTouch 拉起来，彻底消除 ｢第一次点击/滑动时才热切换｣ 的卡顿。
    if (m_task_display_id < 0 || !m_minitouch_installed) {
        return;
    }
    // 已经为这个 Display 启动过（无论成败）：sync_touch_backend 内部同样的判据，这里早退
    if (m_touch_backend_display == m_task_display_id) {
        return;
    }

    LogInfo << "WsaController task display resolved, initialize touch backend eagerly" << VAR(m_task_display_id)
            << VAR(m_touch_backend_display);
    sync_touch_backend();
}

std::string WsaController::touch_backend_args() const
{
    // minitouch 走设备节点，没有 display 概念；MaaTouch 统一显式传 displayId（含 Display #0），
    // 确保补丁版按实际 Display 报告尺寸并直通对应 InputDispatcher。
    if (!m_use_maa_touch || m_task_display_id < 0) {
        return {};
    }
    return std::to_string(m_task_display_id);
}

std::pair<int, int> WsaController::touch_space_size() const
{
    // MaaTouch 注入的是 Task 所在 Display 的绝对像素（如副屏 2560x1600 != 主屏 2560x1440），
    // 必须按后端实际报告的 Display 尺寸做边界校验，避免底部干员卡被主屏高度错误 clamp。
    if (m_touch_backend_display >= 0 && (m_touch_backend_display > 0 || m_use_maa_touch) &&
        m_minitouch_props.max_x > 0 && m_minitouch_props.max_y > 0) {
        return { m_minitouch_props.max_x, m_minitouch_props.max_y };
    }
    return { m_width, m_height };
}

bool WsaController::need_display_scoped_input() const noexcept
{
    return m_task_display_id > 0;
}

Point WsaController::map_to_win32_client(const Point& p) const
{
    auto size_opt = m_wsa_extras.client_size();
    const auto [src_w, src_h] = get_screen_res();
    if (!size_opt || src_w <= 0 || src_h <= 0) {
        return p;
    }
    const auto [cw, ch] = *size_opt;
    // src 就是 ROI 尺寸（与上报给 MAA 的画面尺寸一致），因此只需平移到客户区坐标
    int x = m_wsa_inset_x + p.x;
    int y = m_wsa_host_inset + p.y;
    return Point(std::clamp(x, 0, cw - 1), std::clamp(y, 0, ch - 1));
}

std::optional<WsaWindowRect> WsaController::query_task_bounds()
{
    if (m_conn_ctx.package_name.empty()) {
        return std::nullopt;
    }

    std::string cmd = m_conn_ctx.replace_cmd("[Adb] -s [AdbSerial] shell dumpsys activity activities");
    auto ret = call_command(cmd, 10'000, false);
    if (!ret || ret->empty()) {
        return std::nullopt;
    }

    static const std::regex kTaskHeaderRegex(R"(\* Task\{[^#]*#(\d+)[^}]*A=\d+:([^\s\}]+)[^}]*?mode=(\w+))");
    static const std::regex kBoundsRegex(R"(mBounds=Rect\((-?\d+),\s*(-?\d+)\s*-\s*(-?\d+),\s*(-?\d+)\))");

    bool matched_pkg = false;
    bool is_freeform = false;
    int task_id = 0;
    int cur_display_id = -1;
    static const std::regex kDisplayRegex(R"(Display #(\d+))");
    std::istringstream iss(*ret);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::smatch m;
        if (std::regex_search(line, m, kDisplayRegex)) {
            cur_display_id = std::stoi(m[1].str());
            continue;
        }
        if (std::regex_search(line, m, kTaskHeaderRegex)) {
            matched_pkg = (m[2].str() == m_conn_ctx.package_name);
            is_freeform = (m[3].str() == "freeform");
            task_id = std::stoi(m[1].str());
            continue;
        }
        if (!matched_pkg) {
            continue;
        }
        if (std::regex_search(line, m, kBoundsRegex)) {
            if (!is_freeform) {
                return std::nullopt;
            }
            WsaWindowRect rect {
                std::stoi(m[1].str()), std::stoi(m[2].str()), std::stoi(m[3].str()), std::stoi(m[4].str()), task_id,
            };
            if (rect.valid()) {
                m_task_display_id = cur_display_id;
                LogInfo << "WsaController task bounds" << VAR(m_conn_ctx.package_name) << VAR(rect.task_id)
                        << VAR(rect.left) << VAR(rect.top) << VAR(rect.right) << VAR(rect.bottom)
                        << VAR(m_task_display_id);
                // 目标 2：Display 归属刚刚解析出来 —— 冷连时被推迟的触控后端在这里立刻拉起
                maybe_init_touch_backend_after_display_resolved();
                return rect;
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<WsaWindowRect> WsaController::task_bounds_with_ttl()
{
    using namespace std::chrono_literals;
    const auto now = std::chrono::steady_clock::now();
    if (m_cached_task_bounds && now - m_task_bounds_stamp < 3s) {
        return m_cached_task_bounds;
    }

    // 纯 ADB 抓帧时没有窗口外框可参照，Task 可能被拖动/切换 Display，最多每 3 秒重新解析一次
    m_cached_task_bounds = query_task_bounds();
    m_task_bounds_stamp = now;
    return m_cached_task_bounds;
}

bool WsaController::refresh_task_bounds_if_needed()
{
    // 没有宿主窗口抓帧时（WsaExtras 不可用），坐标基准来自整屏截图里的 Task bounds，
    // 只能按 TTL 主动刷新，不能依赖 ｢窗口外框是否变化｣。
    if (m_adb.screencap_method != AdbProperty::ScreencapMethod::WsaExtras) {
        return task_bounds_with_ttl().has_value();
    }

    // 仅当 Windows 侧 WSA 窗口外框发生拖动/缩放，或尚未缓存、或 Display 归属未知时，才查询一次 dumpsys。
    // 点击路径上每帧都会调用本函数：先过一道 1s 时间闸，避免窗口句柄丢失时每次点击都跑一次 dumpsys；
    // Display 归属未知时必须尽快重查，否则 minitouch 会一直被判定为不可达。
    const auto now = std::chrono::steady_clock::now();
    if (m_cached_task_bounds && m_task_display_id >= 0 && now - m_task_bounds_stamp < std::chrono::seconds(1)) {
        return true;
    }

    auto cur_win_rect = m_wsa_extras.window_rect();
    if (m_cached_task_bounds && m_task_display_id >= 0 && cur_win_rect && m_last_win32_rect &&
        *cur_win_rect == *m_last_win32_rect) {
        return true;
    }

    m_last_win32_rect = cur_win_rect;
    m_cached_task_bounds = query_task_bounds();
    m_task_bounds_stamp = now;
    return m_cached_task_bounds.has_value();
}

Point WsaController::map_to_task_display(const Point& p, std::pair<int, int> src_res)
{
    if (src_res.first <= 0 || src_res.second <= 0) {
        src_res = get_screen_res();
    }
    const auto [src_w, src_h] = src_res;
    if (src_w <= 0 || src_h <= 0) {
        return p;
    }
    if (!refresh_task_bounds_if_needed() || !m_cached_task_bounds) {
        return p;
    }

    const auto& r = *m_cached_task_bounds;
    int x = r.left + static_cast<int>(std::llround(static_cast<double>(p.x) * r.width() / src_w));
    int y = r.top + static_cast<int>(std::llround(static_cast<double>(p.y) * r.height() / src_h));
    return Point(std::clamp(x, r.left, r.right - 1), std::clamp(y, r.top, r.bottom - 1));
}

bool WsaController::adb_tap_task_display(const Point& p)
{
    // freeform 应用运行在独立的虚拟 Display（dumpsys 里的 Display #N）上：
    // 事件注入如果不带 -d <N>，触摸会落到主屏（Launcher），游戏一侧完全收不到；
    // 而 Win32 后台消息注入在 WSA AOSP16 上也验证无效（WsaClient 不把它转成该 Display 的触摸）。
    if (m_task_display_id <= 0) {
        return false;
    }
    if (!refresh_task_bounds_if_needed() || !m_cached_task_bounds) {
        return false;
    }
    const auto [src_w, src_h] = get_screen_res();
    if (src_w <= 0 || src_h <= 0) {
        return false;
    }
    // input 的坐标是该 Display 的绝对坐标：Task 在 Display 内带有自己的原点（例如副屏上
    // Task.left=91 / Task.top=94），只做等比缩放而不加原点会整体偏移几十像素导致点空。
    const Point mapped = map_to_task_display(p);
    const int x = mapped.x;
    const int y = mapped.y;

    std::string cmd = m_conn_ctx.replace_cmd(
        "[Adb] -s [AdbSerial] shell input -d " + std::to_string(m_task_display_id) + " tap " + std::to_string(x) + " " +
        std::to_string(y));
    auto ret = call_command(cmd, 10'000, false);
    LogInfo << "wsa adb tap" << VAR(x) << VAR(y) << VAR(m_task_display_id) << VAR(ret.has_value());
    return ret.has_value();
}

bool WsaController::adb_swipe_task_display(const Point& p1, const Point& p2, int duration)
{
    if (m_task_display_id <= 0) {
        return false;
    }
    if (!refresh_task_bounds_if_needed() || !m_cached_task_bounds) {
        return false;
    }
    const auto [src_w, src_h] = get_screen_res();
    if (src_w <= 0 || src_h <= 0) {
        return false;
    }
    // 同 adb_tap_task_display：坐标 = Task 在 Display 内的原点 + 画面等比换算
    const Point m1 = map_to_task_display(p1);
    const Point m2 = map_to_task_display(p2);
    const int x1 = m1.x, y1 = m1.y, x2 = m2.x, y2 = m2.y;
    const int ms = std::max(duration, 100);

    std::string cmd = m_conn_ctx.replace_cmd(
        "[Adb] -s [AdbSerial] shell input -d " + std::to_string(m_task_display_id) + " swipe " + std::to_string(x1) +
        " " + std::to_string(y1) + " " + std::to_string(x2) + " " + std::to_string(y2) + " " + std::to_string(ms));
    auto ret = call_command(cmd, 15'000, false);
    LogInfo << "wsa adb swipe" << VAR(x1) << VAR(y1) << VAR(x2) << VAR(y2) << VAR(ms) << VAR(m_task_display_id)
            << VAR(ret.has_value());
    return ret.has_value();
}

bool WsaController::click(const Point& p)
{
    // 任何操作之前先确认窗口是标准 16:9 且不低于 720p；不满足时立即强制回正（默认目标 1280x720）。
    // 已满足时这里只多一次 GetWindowRect，正常战斗部署零额外耗时。
    const auto src_res = get_screen_res();
    ensure_aspect_before_input("click");
    const Point p_in = rebase_input_point(p, src_res);

    // 每次点击都做一次便宜的新鲜度检查（命中缓存时只是一次 GetWindowRect），
    // 以便窗口被拖到另一个 Display 后立刻更新 m_task_display_id / Task 原点 / 触控后端。
    refresh_task_bounds_if_needed();
    sync_touch_backend();

    if (use_touch_backend() && m_cached_task_bounds) {
        const Point mapped = map_to_task_display(p_in);
        LogInfo << "wsa touch click" << VAR(p_in.x) << VAR(p_in.y) << VAR(mapped.x) << VAR(mapped.y)
                << VAR(m_use_maa_touch) << VAR(m_task_display_id);
        return MinitouchController::click(mapped);
    }

    if (use_wsa_win32_input()) {
        Point cp = map_to_win32_client(p_in);
        LogTrace << "wsa win32 click" << VAR(p_in.x) << VAR(p_in.y) << VAR(cp.x) << VAR(cp.y);
        bool down = m_wsa_extras.touch_down(0, cp.x, cp.y);
        std::this_thread::sleep_for(std::chrono::milliseconds(TouchHoldMs));
        bool up = m_wsa_extras.touch_up(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(TouchHoldMs));
        return down && up;
    }

    if (adb_tap_task_display(p_in)) {
        return true;
    }

    if (need_display_scoped_input()) {
        // 关键：Task 在 Display #N 上时绝不能落到不带 -d 的 adb input —— 那种点击会静默打在主屏
        // （Launcher）上，游戏毫无反应，正是之前 ｢点了没反应｣ 的成因。
        LogWarn << "WsaController drop click instead of touching display 0" << VAR(p_in.x) << VAR(p_in.y)
                << VAR(m_task_display_id);
        return false;
    }

    Point mapped = map_to_task_display(p_in);
    return AdbController::click(mapped);
}

bool WsaController::swipe(
    const Point& p1,
    const Point& p2,
    int duration,
    SwipeExtraDirection extra_swipe,
    double slope_in,
    double slope_out,
    bool with_pause)
{
    // 目标 3：滑动前同样先强制回正（已是 16:9 时只多一次 GetWindowRect）
    const auto src_res = get_screen_res();
    ensure_aspect_before_input("swipe");
    const Point p1_in = rebase_input_point(p1, src_res);
    const Point p2_in = rebase_input_point(p2, src_res);

    refresh_task_bounds_if_needed();
    sync_touch_backend();

    if (use_touch_backend() && m_cached_task_bounds) {
        const Point m1 = map_to_task_display(p1_in);
        const Point m2 = map_to_task_display(p2_in);
        // 与 Display 0 的 minitouch 完全同一条路径：设备侧 down(hold 50ms) -> 逐 2ms 插值 move
        // -> up(hold 50ms)，并按 slope_in/slope_out 生成三次样条轨迹，
        // deploy_oper 传的 slope_out=0 会让手指在目标格上减速悬停，拖拽部署不再被吃掉。
        LogInfo << "wsa touch swipe" << VAR(p1_in.x) << VAR(p1_in.y) << VAR(p2_in.x) << VAR(p2_in.y) << VAR(m1.x)
                << VAR(m1.y) << VAR(m2.x) << VAR(m2.y) << VAR(duration) << VAR(enum_to_string(extra_swipe))
                << VAR(slope_in) << VAR(slope_out) << VAR(with_pause) << VAR(m_use_maa_touch) << VAR(m_task_display_id);
        return MinitouchController::swipe(m1, m2, duration, extra_swipe, slope_in, slope_out, with_pause);
    }

    if (use_wsa_win32_input()) {
        Point c1 = map_to_win32_client(p1_in);
        Point c2 = map_to_win32_client(p2_in);
        auto size_opt = m_wsa_extras.client_size();
        const auto [fallback_w, fallback_h] = get_screen_res();
        const int cw = size_opt ? size_opt->first : fallback_w;
        const int ch = size_opt ? size_opt->second : fallback_h;

        if (!m_wsa_extras.touch_down(0, c1.x, c1.y)) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(TouchHoldMs));

        const auto& opt = Config.get_options();
        auto tick_start = std::chrono::steady_clock::now();
        int move_step = 0;
        auto move_func = [this, &tick_start, &move_step](int x, int y) {
            bool ret = m_wsa_extras.touch_move(0, x, y);
            high_res_sleep_until(tick_start + ++move_step * std::chrono::milliseconds(SwipeIntervalMs));
            return ret;
        };
        auto bounds_check = [cw, ch](int x, int y) {
            return x >= 0 && x < cw && y >= 0 && y < ch;
        };

        bool need_pause = with_pause && use_swipe_with_pause();
        std::future<void> pause_future;
        auto pause_check = [&opt](int cur_x, int cur_y, int start_x, int start_y) {
            return std::sqrt(std::pow(cur_x - start_x, 2) + std::pow(cur_y - start_y, 2)) >
                   opt.swipe_with_pause_required_distance;
        };
        auto pause_action = [this, &pause_future]() {
            pause_future = std::async(std::launch::async, [this]() { press_esc(); });
        };

        auto do_swipe = [&](int sx, int sy, int ex, int ey, int dur) -> bool {
            tick_start = std::chrono::steady_clock::now();
            move_step = 0;
            if (need_pause) {
                return interpolate_swipe_with_pause(
                    sx,
                    sy,
                    ex,
                    ey,
                    dur,
                    SwipeIntervalMs,
                    slope_in,
                    slope_out,
                    move_func,
                    bounds_check,
                    pause_check,
                    [&]() {
                        need_pause = false;
                        pause_action();
                    });
            }
            return interpolate_swipe(
                sx,
                sy,
                ex,
                ey,
                dur,
                SwipeIntervalMs,
                slope_in,
                slope_out,
                move_func,
                bounds_check);
        };

        const int actual_duration = duration <= 0 ? opt.minitouch_swipe_default_duration : duration;
        if (!do_swipe(c1.x, c1.y, c2.x, c2.y, actual_duration)) {
            LogWarn << "WsaController Win32 swipe failed during movement";
            m_wsa_extras.touch_up(0);
            return false;
        }

        if (extra_swipe != SwipeExtraDirection::None && opt.minitouch_extra_swipe_duration > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(opt.minitouch_swipe_extra_end_delay));
            const auto offset = extra_swipe_offset(extra_swipe, opt.minitouch_extra_swipe_dist);
            if (!do_swipe(c2.x, c2.y, c2.x + offset.x, c2.y + offset.y, opt.minitouch_extra_swipe_duration)) {
                LogWarn << "WsaController Win32 extra swipe failed";
            }
        }

        bool up = m_wsa_extras.touch_up(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(TouchHoldMs));
        return up;
    }

    if (adb_swipe_task_display(p1_in, p2_in, duration)) {
        if (extra_swipe != SwipeExtraDirection::None || with_pause) {
            // adb shell input 是无停顿的一次性阻塞命令：既不能中途按键暂停，也不能补 extra 滑动。
            // 这里显式告警，避免上层以为 with_pause/extra_swipe 已经生效。
            LogWarn << "WsaController adb swipe cannot honor extra_swipe/with_pause" << VAR(enum_to_string(extra_swipe))
                    << VAR(with_pause) << VAR(m_task_display_id);
        }
        return true;
    }

    if (need_display_scoped_input()) {
        LogWarn << "WsaController drop swipe instead of touching display 0" << VAR(p1_in.x) << VAR(p1_in.y)
                << VAR(p2_in.x) << VAR(p2_in.y) << VAR(m_task_display_id);
        return false;
    }

    Point m1 = map_to_task_display(p1_in);
    Point m2 = map_to_task_display(p2_in);
    return AdbController::swipe(m1, m2, duration, extra_swipe, slope_in, slope_out, with_pause);
}

bool WsaController::inject_input_event(const InputEvent& event)
{
    // 双指缩放（InfrastInfoTask::try_zoom_out）靠这条通道逐帧注入 DOWN/POINTER_DOWN/MOVE/UP。
    // Display #0 走 minitouch（直接写 /dev/input/eventX，多指与真实触摸一致）；
    // Display #N 走带 displayId 的 MaaTouch —— 多指到底能不能用，由 MaaTouch 用
    // WAIT_FOR_RESULT 同步注入**实测**（见 Controller.injectTouch 的 multiTouchVerdict），
    // 被 InputDispatcher 拒收时它会原样返回 false，上层照旧退回静态识别。
    // 这里不再按 pointerId != 0 一刀切拦掉：旧拦截让 ｢捏合｣ 在副屏上永远没有机会被验证。
    const bool gesture_start = event.type == InputEvent::Type::TOUCH_RESET ||
                               (event.type == InputEvent::Type::TOUCH_DOWN && event.pointerId == 0);
    std::pair<int, int> src_res { 0, 0 };
    if (gesture_start) {
        // 目标 3：手势起手前强制回正（首指按下 / RESET 才做）。
        // 手势中途绝不再动窗口，否则同一条捏合轨迹会落在两套坐标系里。
        src_res = get_screen_res();
        ensure_aspect_before_input("inject");
        refresh_task_bounds_if_needed();
        sync_touch_backend();
    }

    if (use_touch_backend()) {
        InputEvent mapped = event;
        if (event.type == InputEvent::Type::TOUCH_DOWN || event.type == InputEvent::Type::TOUCH_MOVE) {
            mapped.point = map_to_task_display(rebase_input_point(event.point, src_res));
        }
        return MinitouchController::inject_input_event(mapped);
    }

    if (use_wsa_win32_input()) {
        switch (event.type) {
        case InputEvent::Type::TOUCH_DOWN: {
            // WSA AOSP16 的 WsaClient 不把宿主的多点消息转换成 Android 多点触摸，
            // 因此第二根手指直接判失败，让上层尽早放弃捏合并走静态识别。
            if (event.pointerId != 0) {
                return false;
            }
            Point cp = map_to_win32_client(event.point);
            return m_wsa_extras.touch_down(event.pointerId, cp.x, cp.y);
        }
        case InputEvent::Type::TOUCH_MOVE: {
            if (event.pointerId != 0) {
                return false;
            }
            Point cp = map_to_win32_client(event.point);
            return m_wsa_extras.touch_move(event.pointerId, cp.x, cp.y);
        }
        case InputEvent::Type::TOUCH_UP:
            if (event.pointerId != 0) {
                return false;
            }
            return m_wsa_extras.touch_up(event.pointerId);
        case InputEvent::Type::KEY_DOWN:
            return m_wsa_extras.key_down(event.keycode);
        case InputEvent::Type::KEY_UP:
            return m_wsa_extras.key_up(event.keycode);
        case InputEvent::Type::WAIT_MS:
            std::this_thread::sleep_for(std::chrono::milliseconds(event.milisec));
            return true;
        case InputEvent::Type::TOUCH_RESET:
        case InputEvent::Type::COMMIT:
            return true;
        default:
            return false;
        }
    }

    return false;
}

bool WsaController::input(const std::string& text)
{
    if (use_wsa_win32_input() && m_wsa_extras.input_text(text)) {
        return true;
    }
    if (use_touch_backend()) {
        return MinitouchController::input(text);
    }
    // 触控后端不可用（冷连窗口未出现 / Display 未解析 / MaaTouch 校验失败）时，
    // 绝不能再盲调 MinitouchController::input()：那是一条发往不存在的后端、注定失败的命令。
    // 这里显式回退到 adb shell input text（m_adb.input），保证输入任务仍能跑通。
    LogInfo << "WsaController input fallback to adb" << VAR(m_adb_touch_fallback) << VAR(m_task_display_id)
            << VAR(m_minitouch_available) << VAR(m_touch_backend_ok);
    return AdbController::input(text);
}

bool WsaController::press_esc()
{
    // minitouch 只有设备节点、没有按键通道；MaaTouch 自带 "k <code> d/u" 键通道，
    // 走它才能让 ESC 落到 Task 所在的那个 Display（adb keyevent 不带 -d 会打到主屏）。
    if (use_touch_backend() && m_use_maa_touch && m_minitoucher) {
        constexpr int EscKeyCode = 111;
        const bool down = m_minitoucher->key_down(EscKeyCode);
        const bool up = m_minitoucher->key_up(EscKeyCode);
        m_minitoucher->extra_sleep();
        LogInfo << "wsa maatouch press esc" << VAR(m_task_display_id) << VAR(down && up);
        return down && up;
    }
    // minitouch 没有按键通道：优先用宿主 Win32 按键，其次 adb keyevent
    if (use_wsa_win32_input() && m_wsa_extras.click_key(VK_ESCAPE)) {
        return true;
    }
    return AdbController::press_esc();
}

ControlFeat::Feat WsaController::support_features() const noexcept
{
    // 触控后端就绪时能力与 minitouch 完全一致（PRECISE_SWIPE，且 MaaTouch 自带键通道 =>
    // SWIPE_WITH_PAUSE）。这一点非常关键：deploy_oper 只有在报 SWIPE_WITH_PAUSE 时才会
    // 先暂停再拖干员（InstanceOption DeploymentWithPause=1 时），否则是实时拖拽。
    if (use_touch_backend()) {
        return MinitouchController::support_features();
    }
    if (use_wsa_win32_input()) {
        return ControlFeat::PRECISE_SWIPE | ControlFeat::SWIPE_WITH_PAUSE;
    }
    // 只剩 adb shell input -d N：能做直线滑动（因此仍是 PRECISE_SWIPE），
    // 但做不到轨迹控制与终点停顿，所以不报 SWIPE_WITH_PAUSE。
    return need_display_scoped_input() || m_minitouch_available ? ControlFeat::PRECISE_SWIPE : ControlFeat::NONE;
}

bool WsaController::on_screencap_size_changed(int width, int height)
{
    // WSA 的截图尺寸 = 宿主窗口客户区尺寸，用户拖动窗口或我们的自动校正都会让它变化。
    // 这不属于 ｢模拟器分辨率被外部改坏｣，不能像 ADB 那样把整条连接判死（那需要用户手动重连）；
    // 记录新基准后交给下一帧的 maybe_auto_fix_aspect 把窗口回正。
    LogInfo << "WsaController screencap size changed, keep connection for auto 16:9 correction" << VAR(width)
            << VAR(height);

    // 让运行期检查重新走一遍稳定性判定，避免在用户仍在拖动时抢窗口
    m_last_seen_client = { 0, 0 };
    m_client_stable_since = std::chrono::steady_clock::now();
    return true;
}

std::optional<std::string> WsaController::reconnect(const std::string& cmd, int64_t timeout, bool recv_by_socket)
{
    LogTraceFunction;

    m_cached_task_bounds.reset();
    m_last_win32_rect.reset();
    m_task_display_id = -1;
    m_touch_backend_display = -2;
    m_touch_backend_ok = false;
    m_last_aspect_adjust = std::chrono::steady_clock::time_point {};
    m_last_aspect_check = std::chrono::steady_clock::time_point {};
    m_client_stable_since = std::chrono::steady_clock::time_point {};
    m_last_seen_client = { 0, 0 };
    m_failed_aspect_target = { 0, 0 };
    m_failed_aspect_attempts = 0;

    auto ret = AdbController::reconnect(cmd, timeout, recv_by_socket);
    if (!ret) {
        return ret;
    }

    // 重连后 Task 可能已经换了位置/Display：先重新确认 Display 归属，再按归属重建触控后端
    // （Display #0 -> minitouch，Display #N -> 带 displayId 的 MaaTouch）
    if (m_minitouch_installed) {
        m_cached_task_bounds = query_task_bounds();
        if (m_task_display_id < 0) {
            // 窗口还没回来：不盲起一个错屏后端，等首帧截图解析出 Display 后由
            // maybe_init_touch_backend_after_display_resolved() 拉起
            m_touch_backend_display = -1;
            m_touch_backend_ok = false;
            LogWarn << "WsaController touch backend deferred after reconnect (display unknown)";
            return ret;
        }
        if (!sync_touch_backend()) {
            LogWarn << "WsaController touch backend restart failed after reconnect";
            m_adb_touch_fallback = true;
            m_touch_backend_ok = false;
        }
    }
    return ret;
}

void WsaController::on_display_rotated()
{
    m_cached_task_bounds.reset();
    m_last_win32_rect.reset();
    m_task_display_id = -1;
    m_touch_backend_display = -2;
    m_touch_backend_ok = false;
    if (!m_minitouch_installed) {
        return;
    }
    // 旋转后 Task 可能落到另一个 Display：先重新解析归属，再按归属重新探测后端
    m_cached_task_bounds = query_task_bounds();
    if (m_task_display_id < 0) {
        m_touch_backend_display = -1;
        m_touch_backend_ok = false;
        LogWarn << "WsaController touch backend deferred after rotation (display unknown)";
        return;
    }
    if (!start_touch_backend_for_display(m_task_display_id, /*initial_probe=*/true)) {
        m_minitouch_available = false;
        m_adb_touch_fallback = true;
        return;
    }
}

void WsaController::clear_info() noexcept
{
    m_adb_touch_fallback = false;
    m_wsa_frame_res = { 0, 0 };
    m_wsa_frame_cropped = false;
    m_wsa_host_inset = 0;
    m_cached_task_bounds.reset();
    m_last_win32_rect.reset();
    m_task_display_id = -1;
    m_touch_backend_display = -2;
    m_touch_backend_ok = false;
    m_task_bounds_stamp = std::chrono::steady_clock::time_point {};
    m_last_wsa_probe = std::chrono::steady_clock::time_point {};
    m_last_aspect_adjust = std::chrono::steady_clock::time_point {};
    m_last_aspect_check = std::chrono::steady_clock::time_point {};
    m_client_stable_since = std::chrono::steady_clock::time_point {};
    m_last_seen_client = { 0, 0 };
    m_failed_aspect_target = { 0, 0 };
    m_failed_aspect_attempts = 0;
    MinitouchController::clear_info();
}
} // namespace asst

#endif // _WIN32

