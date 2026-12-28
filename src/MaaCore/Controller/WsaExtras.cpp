#ifdef _WIN32

#include "WsaExtras.h"

#include "MaaUtils/SafeWindows.hpp"

#include <objbase.h>
#include <propsys.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <ranges>
#include <vector>

#include "Utils/Logger.hpp"
#include "Utils/Platform.hpp"

namespace asst
{
namespace wsa_detail
{
std::wstring utf8_to_wide(const std::string& str)
{
    if (str.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), out.data(), len);
    return out;
}

std::string wide_to_utf8(const std::wstring& wstr)
{
    if (wstr.empty()) {
        return {};
    }
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::string to_lower_ascii(std::string s)
{
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool contains_case_insensitive(const std::string& haystack, const std::string& needle)
{
    if (needle.empty()) {
        return false;
    }
    return to_lower_ascii(haystack).find(to_lower_ascii(needle)) != std::string::npos;
}

std::string query_process_image_name(DWORD pid)
{
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) {
        return {};
    }
    std::wstring buf(512, L'\0');
    DWORD size = static_cast<DWORD>(buf.size());
    std::string result;
    if (QueryFullProcessImageNameW(proc, 0, buf.data(), &size) && size > 0) {
        buf.resize(size);
        result = wide_to_utf8(buf);
    }
    CloseHandle(proc);
    return result;
}

bool is_wsa_client_process(DWORD pid)
{
    std::string path = to_lower_ascii(query_process_image_name(pid));
    constexpr std::string_view kSuffix = "\\wsaclient.exe";
    return path.size() >= kSuffix.size() && path.compare(path.size() - kSuffix.size(), kSuffix.size(), kSuffix) == 0;
}

std::string get_window_title_utf8(HWND hwnd)
{
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) {
        return {};
    }
    std::wstring buf(static_cast<size_t>(len) + 1, L'\0');
    int copied = GetWindowTextW(hwnd, buf.data(), static_cast<int>(buf.size()));
    if (copied <= 0) {
        return {};
    }
    buf.resize(static_cast<size_t>(copied));
    return wide_to_utf8(buf);
}

std::string get_window_aumid(HWND hwnd)
{
    using ShGetPropStoreFn = HRESULT(WINAPI*)(HWND, REFIID, void**);
    static const auto sh_get_prop_store = []() -> ShGetPropStoreFn {
        HMODULE shell32 = GetModuleHandleW(L"shell32.dll");
        if (!shell32) {
            shell32 = LoadLibraryW(L"shell32.dll");
        }
        if (!shell32) {
            return nullptr;
        }
        return reinterpret_cast<ShGetPropStoreFn>(GetProcAddress(shell32, "SHGetPropertyStoreForWindow"));
    }();

    if (!sh_get_prop_store) {
        return {};
    }

    IPropertyStore* store = nullptr;
    if (FAILED(sh_get_prop_store(hwnd, IID_PPV_ARGS(&store))) || !store) {
        return {};
    }

    // PKEY_AppUserModel_ID = {9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3}, 5
    static constexpr PROPERTYKEY kPkeyAppUserModelId = {
        { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } },
        5,
    };

    std::string aumid;
    PROPVARIANT pv {};
    PropVariantInit(&pv);
    if (SUCCEEDED(store->GetValue(kPkeyAppUserModelId, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
        aumid = wide_to_utf8(pv.pwszVal);
    }
    PropVariantClear(&pv);
    store->Release();
    return aumid;
}

std::string get_window_class_utf8(HWND hwnd)
{
    std::wstring buf(256, L'\0');
    int copied = GetClassNameW(hwnd, buf.data(), static_cast<int>(buf.size()));
    if (copied <= 0) {
        return {};
    }
    buf.resize(static_cast<size_t>(copied));
    return wide_to_utf8(buf);
}

bool is_wsa_ignored_class(const std::string& class_name)
{
    if (class_name.empty()) {
        return false;
    }
    // 跳过 WSA 启动闪屏窗口（如 ｢com.hypergryph.arknights(splash)｣）及输入法/辅助浮窗
    if (contains_case_insensitive(class_name, "(splash)") ||
        contains_case_insensitive(class_name, "uac_inputindicator") ||
        contains_case_insensitive(class_name, "uac input indicator")) {
        return true;
    }
    return false;
}

bool is_wsa_utility_window(const std::string& title, const std::string& aumid, const std::string& class_name)
{
    static const std::array<std::string_view, 8> kUtilityTitles = {
        "Windows Subsystem for Android", "Android 子系统", "Settings", "设置", "設定", "Files", "文件", "ファイル",
    };
    for (auto u : kUtilityTitles) {
        if (title == u) {
            return true;
        }
    }
    if (!aumid.empty()) {
        if (contains_case_insensitive(aumid, "com.android.settings") ||
            contains_case_insensitive(aumid, "com.android.documentsui") ||
            contains_case_insensitive(aumid, "com.microsoft.windows.homeapp")) {
            return true;
        }
    }
    if (!class_name.empty()) {
        if (contains_case_insensitive(class_name, "com.android.settings") ||
            contains_case_insensitive(class_name, "com.android.documentsui") ||
            contains_case_insensitive(class_name, "com.microsoft.windows.homeapp")) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> known_titles_for_package(const std::string& package_name)
{
    if (package_name == "com.hypergryph.arknights" || package_name == "com.hypergryph.arknights.bilibili" ||
        package_name == "tw.txwy.and.arknights") {
        return { "明日方舟" };
    }
    if (package_name == "com.YoStarJP.Arknights") {
        return { "アークナイツ", "Arknights" };
    }
    if (package_name == "com.YoStarEN.Arknights") {
        return { "Arknights" };
    }
    if (package_name == "com.YoStarKR.Arknights") {
        return { "명일방주", "Arknights" };
    }
    return {};
}

struct WsaWindowCandidate
{
    HWND hwnd = nullptr;
    std::string class_name;
    std::string title;
    std::string aumid;
    int width = 0;
    int height = 0;
};

struct EnumContext
{
    std::vector<WsaWindowCandidate> candidates;
};

BOOL CALLBACK enum_wsa_windows_proc(HWND hwnd, LPARAM lparam)
{
    auto* ctx = reinterpret_cast<EnumContext*>(lparam);
    if (!ctx || !IsWindowVisible(hwnd)) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || !is_wsa_client_process(pid)) {
        return TRUE;
    }

    std::string class_name = get_window_class_utf8(hwnd);
    if (is_wsa_ignored_class(class_name)) {
        return TRUE;
    }

    RECT client_rect {};
    if (!GetClientRect(hwnd, &client_rect)) {
        return TRUE;
    }
    int w = client_rect.right - client_rect.left;
    int h = client_rect.bottom - client_rect.top;
    if (w <= 0 || h <= 0) {
        // 窗口最小化时 client_rect 为 0x0，保留以便诊断或 FramePool 透明还原
        if (!IsIconic(hwnd)) {
            return TRUE;
        }
    }

    std::string title = get_window_title_utf8(hwnd);
    if (!IsIconic(hwnd) && title.empty() && (w < 200 || h < 200)) {
        return TRUE;
    }

    WsaWindowCandidate cand;
    cand.hwnd = hwnd;
    cand.class_name = std::move(class_name);
    cand.title = std::move(title);
    cand.aumid = get_window_aumid(hwnd);
    cand.width = w;
    cand.height = h;
    ctx->candidates.push_back(std::move(cand));
    return TRUE;
}
} // namespace wsa_detail

namespace
{
// WGC / GetClientRect 的结果与 ｢调用线程的 DPI 感知上下文｣ 强相关：
// 在不感知 DPI 的线程里（MaaCore 的工作线程就是），GetClientRect 返回 DIP 尺寸（1600x931），
// 而 WGC 仍按物理像素（2401x1397）渲染画面，帧池于是只装得下左上角一块，画面被 1:1 裁掉三分之二，
// 所有模板匹配必然失败。这里在真正访问窗口/截图时把线程临时提升为 PER_MONITOR_AWARE_V2。
struct ScopedPerMonitorDpi
{
    using Fn = void* (*)(void*);
    void* prev = nullptr;

    static Fn resolve()
    {
        static Fn fn = reinterpret_cast<Fn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext")));
        return fn;
    }

    ScopedPerMonitorDpi()
    {
        if (Fn fn = resolve()) {
            constexpr intptr_t kPerMonitorAwareV2 = -4;
            prev = fn(reinterpret_cast<void*>(kPerMonitorAwareV2));
        }
    }

    ~ScopedPerMonitorDpi()
    {
        if (prev) {
            if (Fn fn = resolve()) {
                fn(prev);
            }
        }
    }
};
} // namespace

WsaExtras::WsaExtras() :
    m_loader(std::make_unique<Win32ControlUnitLoader>())
{
}

WsaExtras::~WsaExtras()
{
    uninit();
}

bool WsaExtras::init(const std::string& package_name, const std::string& window_name, bool enable_input)
{
    LogTraceFunction;

    bool same =
        m_inited && m_package_name == package_name && m_window_name == window_name && m_input_enabled == enable_input;
    if (same && has_target_window()) {
        return true;
    }

    uninit();

    m_package_name = package_name;
    m_window_name = window_name;
    m_input_enabled = enable_input;

    if (!m_loader->loaded()) {
        if (!m_loader->load("MaaWin32ControlUnit")) {
            LogError << "WsaExtras failed to load MaaWin32ControlUnit.dll";
            return false;
        }
    }

    m_inited = true;

    // 连接时游戏窗口可能尚未启动（例如由 StartUpTask 稍后拉起），不将此处未找到窗口视为 init 失败；
    // screencap() 和 ensure_unit() 会在窗口出现后自动绑定。
    if (void* hwnd = find_wsa_window(m_package_name, m_window_name)) {
        attach_hwnd(hwnd);
    }
    else {
        LogInfo << "WsaExtras initialized, waiting for WSA window" << VAR(m_package_name) << VAR(m_window_name);
    }

    return true;
}

void WsaExtras::set_package_name(const std::string& package_name)
{
    if (m_package_name == package_name) {
        return;
    }
    m_package_name = package_name;
    destroy_unit();
}

bool WsaExtras::reload()
{
    LogTraceFunction;
    destroy_unit();
    if (!m_inited) {
        return false;
    }
    return ensure_unit();
}

void WsaExtras::uninit()
{
    m_inited = false;
    destroy_unit();
}

bool WsaExtras::has_target_window() const noexcept
{
    return m_unit_handle != nullptr && m_hwnd != nullptr && IsWindow(static_cast<HWND>(m_hwnd)) != FALSE;
}

std::optional<cv::Mat> WsaExtras::screencap()
{
    if (!m_inited) {
        return std::nullopt;
    }

    ScopedPerMonitorDpi dpi_guard;

    if (!ensure_unit()) {
        return std::nullopt;
    }

    // 窗口最小化时 DWM 暂停合成，WGC FramePool 会返回全黑帧；主动返回空让上层回落到 ADB + Task 裁剪，避免黑屏
    if (m_hwnd && IsIconic(static_cast<HWND>(m_hwnd))) {
        return std::nullopt;
    }

    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    if (!unit) {
        return std::nullopt;
    }

    cv::Mat image;
    if (!unit->screencap(image) || image.empty()) {
        LogWarn << "WsaExtras screencap failed, retrying after re-attach";
        destroy_unit();
        if (!ensure_unit()) {
            return std::nullopt;
        }
        unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
        if (!unit || !unit->screencap(image) || image.empty()) {
            LogError << "WsaExtras screencap failed after retry";
            return std::nullopt;
        }
    }

    static std::pair<int, int> s_last_size { 0, 0 };
    if (s_last_size != std::make_pair(image.cols, image.rows)) {
        s_last_size = { image.cols, image.rows };
        auto client = client_size();
        LogInfo << "WsaExtras screencap size" << VAR(image.cols) << VAR(image.rows) << VAR(client ? client->first : 0)
                << VAR(client ? client->second : 0);
    }

    return image;
}

std::optional<std::pair<int, int>> WsaExtras::client_size() const
{
    if (!m_hwnd || !IsWindow(static_cast<HWND>(m_hwnd))) {
        return std::nullopt;
    }
    ScopedPerMonitorDpi dpi_guard;
    RECT rect {};
    if (!GetClientRect(static_cast<HWND>(m_hwnd), &rect)) {
        return std::nullopt;
    }
    int w = rect.right - rect.left;
    int h = rect.bottom - rect.top;
    if (w <= 0 || h <= 0) {
        return std::nullopt;
    }
    return std::make_pair(w, h);
}

std::optional<WsaWindowRect> WsaExtras::window_rect() const
{
    if (!m_hwnd || !IsWindow(static_cast<HWND>(m_hwnd))) {
        return std::nullopt;
    }
    ScopedPerMonitorDpi dpi_guard;
    RECT rect {};
    if (!GetWindowRect(static_cast<HWND>(m_hwnd), &rect)) {
        return std::nullopt;
    }
    WsaWindowRect out { rect.left, rect.top, rect.right, rect.bottom };
    if (!out.valid()) {
        return std::nullopt;
    }
    return out;
}

std::optional<WsaWindowMetrics> WsaExtras::window_metrics() const
{
    HWND hwnd = static_cast<HWND>(m_hwnd);
    if (hwnd == nullptr || !IsWindow(hwnd)) {
        return std::nullopt;
    }

    // 必须与 SetWindowPos 处于同一个 DPI 感知上下文，否则 125%/150% 缩放下测到的是 DIP，
    // 换算出的外框会比真实窗口小一圈，调整后内容区比例仍然不对。
    ScopedPerMonitorDpi dpi_guard;

    RECT wr {};
    RECT cr {};
    if (!GetWindowRect(hwnd, &wr) || !GetClientRect(hwnd, &cr)) {
        return std::nullopt;
    }

    POINT origin { 0, 0 };
    if (!ClientToScreen(hwnd, &origin)) {
        origin = { wr.left, wr.top };
    }

    WsaWindowMetrics out;
    out.win_x = wr.left;
    out.win_y = wr.top;
    out.win_w = wr.right - wr.left;
    out.win_h = wr.bottom - wr.top;
    out.client_w = cr.right - cr.left;
    out.client_h = cr.bottom - cr.top;
    out.client_x = origin.x;
    out.client_y = origin.y;
    out.nc_w = out.win_w - out.client_w;
    out.nc_h = out.win_h - out.client_h;
    out.dpi = GetDpiForWindow(hwnd);
    out.iconic = IsIconic(hwnd) != FALSE;
    out.zoomed = IsZoomed(hwnd) != FALSE;

    MONITORINFO mi {};
    mi.cbSize = sizeof(MONITORINFO);
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
        out.work_x = mi.rcWork.left;
        out.work_y = mi.rcWork.top;
        out.work_w = mi.rcWork.right - mi.rcWork.left;
        out.work_h = mi.rcWork.bottom - mi.rcWork.top;
    }
    else {
        out.work_w = GetSystemMetrics(SM_CXSCREEN);
        out.work_h = GetSystemMetrics(SM_CYSCREEN);
    }

    if (!out.valid()) {
        return std::nullopt;
    }
    return out;
}

bool WsaExtras::is_iconic() const noexcept
{
    HWND hwnd = static_cast<HWND>(m_hwnd);
    return hwnd != nullptr && IsWindow(hwnd) && IsIconic(hwnd) != FALSE;
}

bool WsaExtras::is_zoomed() const noexcept
{
    HWND hwnd = static_cast<HWND>(m_hwnd);
    return hwnd != nullptr && IsWindow(hwnd) && IsZoomed(hwnd) != FALSE;
}

bool WsaExtras::restore_window()
{
    HWND hwnd = static_cast<HWND>(m_hwnd);
    if (hwnd == nullptr || !IsWindow(hwnd)) {
        return false;
    }
    ScopedPerMonitorDpi dpi_guard;
    const bool was_zoomed = IsZoomed(hwnd) != FALSE;
    const bool was_iconic = IsIconic(hwnd) != FALSE;
    if (!was_zoomed && !was_iconic) {
        return true;
    }
    // 使用 SW_SHOWNOACTIVATE 退出最大化：不抢 Windows 焦点，避免打断用户在其他窗口的操作
    const bool ok = ShowWindow(hwnd, SW_SHOWNOACTIVATE) != FALSE;
    LogInfo << "WsaExtras restore window (no-activate)" << VAR(was_zoomed) << VAR(was_iconic) << VAR(ok);
    return true;
}

bool WsaExtras::set_window_outer_rect(int x, int y, int w, int h)
{
    HWND hwnd = static_cast<HWND>(m_hwnd);
    if (hwnd == nullptr || !IsWindow(hwnd)) {
        return false;
    }
    if (w <= 0 || h <= 0) {
        return false;
    }
    ScopedPerMonitorDpi dpi_guard;
    // SWP_NOZORDER | SWP_NOACTIVATE：不改变层级、不抢焦点，避免把用户正在看的窗口顶到前台
    const bool ok = SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    LogInfo << "WsaExtras set_window_outer_rect" << VAR(x) << VAR(y) << VAR(w) << VAR(h) << VAR(ok);
    return ok;
}

bool WsaExtras::resize_client(int client_w, int client_h)
{
    if (client_w <= 0 || client_h <= 0) {
        return false;
    }

    // 用 ｢外框 = 目标客户区 + 非客户区｣ 换算，避免 AdjustWindowRect 在 WsaClient 的自定义外框上算错；
    // 非客户区必须来自同一 DPI 上下文下的实测值（见 window_metrics）。
    const auto metrics = window_metrics();
    if (!metrics) {
        return false;
    }
    if (metrics->client_w == client_w && metrics->client_h == client_h) {
        return true;
    }

    const int new_w = client_w + metrics->nc_w;
    const int new_h = client_h + metrics->nc_h;
    const int new_x = metrics->win_x + (metrics->win_w - new_w) / 2;
    const int new_y = metrics->win_y + (metrics->win_h - new_h) / 2;

    const bool ok = set_window_outer_rect(new_x, new_y, new_w, new_h);
    LogInfo << "WsaExtras resize_client" << VAR(client_w) << VAR(client_h) << VAR(ok);
    return ok;
}

bool WsaExtras::touch_down(int contact, int x, int y)
{
    if (!m_input_available || !ensure_unit()) {
        return false;
    }
    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    return unit && unit->touch_down(contact, x, y, 0);
}

bool WsaExtras::touch_move(int contact, int x, int y)
{
    if (!m_input_available || !ensure_unit()) {
        return false;
    }
    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    return unit && unit->touch_move(contact, x, y, 0);
}

bool WsaExtras::touch_up(int contact)
{
    if (!m_input_available || !ensure_unit()) {
        return false;
    }
    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    return unit && unit->touch_up(contact);
}

bool WsaExtras::key_down(int vk_code)
{
    if (!m_input_available || !ensure_unit()) {
        return false;
    }
    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    return unit && unit->key_down(vk_code);
}

bool WsaExtras::key_up(int vk_code)
{
    if (!m_input_available || !ensure_unit()) {
        return false;
    }
    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    return unit && unit->key_up(vk_code);
}

bool WsaExtras::click_key(int vk_code)
{
    if (!m_input_available || !ensure_unit()) {
        return false;
    }
    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    return unit && unit->click_key(vk_code);
}

bool WsaExtras::input_text(const std::string& text)
{
    if (!m_input_available || !ensure_unit()) {
        return false;
    }
    auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle);
    return unit && unit->input_text(text);
}

void* WsaExtras::find_wsa_window(const std::string& package_name, const std::string& custom_window_name)
{
    wsa_detail::EnumContext ctx;
    EnumWindows(&wsa_detail::enum_wsa_windows_proc, reinterpret_cast<LPARAM>(&ctx));
    if (ctx.candidates.empty()) {
        return nullptr;
    }

    // WsaClient 会为同一个包名保留一个 100~200px 的占位/后台窗口（真实游戏窗口可能同时在）。
    // 直接按枚举顺序取第一个会绑到占位窗口上（表现为 181x19 的 "Low screen resolution"），
    // 因此先按客户区面积从大到小排序，并优先在 ｢面积足够大｣ 的候选里匹配。
    constexpr long long MinUsableArea = 320LL * 200LL;
    std::vector<const wsa_detail::WsaWindowCandidate*> usable;
    std::vector<const wsa_detail::WsaWindowCandidate*> all;
    for (const auto& c : ctx.candidates) {
        all.push_back(&c);
        if (static_cast<long long>(c.width) * c.height >= MinUsableArea) {
            usable.push_back(&c);
        }
    }

    auto by_area_desc = [](const wsa_detail::WsaWindowCandidate* a, const wsa_detail::WsaWindowCandidate* b) {
        return static_cast<long long>(a->width) * a->height > static_cast<long long>(b->width) * b->height;
    };
    std::sort(all.begin(), all.end(), by_area_desc);
    std::sort(usable.begin(), usable.end(), by_area_desc);

    std::vector<const wsa_detail::WsaWindowCandidate*> pool = usable.empty() ? all : usable;

    // 1. 用户自定义窗口标题优先匹配（精确匹配优先于子串匹配）
    if (!custom_window_name.empty()) {
        for (const auto* c : pool) {
            if (c->title == custom_window_name) {
                return c->hwnd;
            }
        }
        for (const auto* c : pool) {
            if (wsa_detail::contains_case_insensitive(c->title, custom_window_name)) {
                return c->hwnd;
            }
        }
        return nullptr;
    }

    // 2. 通过窗口 AUMID 或 Win32 ClassName 精确匹配 Android 包名（不受语言/标题本地化影响）
    if (!package_name.empty()) {
        for (const auto* c : pool) {
            if (wsa_detail::contains_case_insensitive(c->aumid, package_name)) {
                return c->hwnd;
            }
        }
        for (const auto* c : pool) {
            if (wsa_detail::to_lower_ascii(c->class_name) == wsa_detail::to_lower_ascii(package_name)) {
                return c->hwnd;
            }
        }

        // 3. 按包名对应的已知客户端窗口标题匹配
        auto titles = wsa_detail::known_titles_for_package(package_name);
        for (const auto& expected : titles) {
            for (const auto* c : pool) {
                if (c->title == expected || wsa_detail::contains_case_insensitive(c->title, expected)) {
                    return c->hwnd;
                }
            }
        }
    }

    // 4. 兜底：过滤 WSA 工具窗口后，若仅剩一个可见应用窗口则直接绑定
    std::vector<const wsa_detail::WsaWindowCandidate*> app_windows;
    for (const auto* c : pool) {
        if (!wsa_detail::is_wsa_utility_window(c->title, c->aumid, c->class_name)) {
            app_windows.push_back(c);
        }
    }
    if (app_windows.size() == 1) {
        return app_windows.front()->hwnd;
    }

    return nullptr;
}

bool WsaExtras::ensure_unit()
{
    if (has_target_window()) {
        return true;
    }

    destroy_unit();

    void* hwnd = find_wsa_window(m_package_name, m_window_name);
    if (!hwnd) {
        return false;
    }

    return attach_hwnd(hwnd);
}

bool WsaExtras::attach_hwnd(void* hwnd)
{
    LogTraceFunction;

    ScopedPerMonitorDpi dpi_guard;

    if (!m_loader || !m_loader->loaded()) {
        if (!m_loader || !m_loader->load("MaaWin32ControlUnit")) {
            LogError << "WsaExtras cannot load MaaWin32ControlUnit.dll";
            return false;
        }
    }

    // 宿主侧 Win32 输入兜底直接复用 PC 端同款 AnchoredTouch（全后台合成触控，不抢鼠标不挪窗，WSA 原生认触摸）；
    // 若当前系统/权限不支持 AnchoredTouch，则在创建阶段自动回退到基础 PostMessage。
    std::vector<Win32InputMethod> mouse_candidates;
    if (m_input_enabled) {
        mouse_candidates.push_back(Win32Input::AnchoredTouch);
        mouse_candidates.push_back(Win32Input::PostMessage);
    }
    else {
        mouse_candidates.push_back(Win32Input::None);
    }
    const Win32InputMethod keyboard_method = m_input_enabled ? Win32Input::SendMessage : Win32Input::None;

    // WsaClient 在高 DPI 显示器上运行时，MaaWin32ControlUnit 的 WGC FramePool 可能按 ｢DIP 尺寸｣
    // 建帧池，于是只拿到客户区左上角的一小块（内容被 1:1 裁剪，画面只剩 2/3，模板全部失配）。
    // 这里在绑定窗口时依次探测各种截图方式，优先选择 ｢输出尺寸 == 客户区物理尺寸｣ 的那一种。
    const int client_w = [&] {
        RECT rc {};
        if (!GetClientRect(static_cast<HWND>(hwnd), &rc)) {
            return 0;
        }
        return static_cast<int>(rc.right - rc.left);
    }();
    const int client_h = [&] {
        RECT rc {};
        if (!GetClientRect(static_cast<HWND>(hwnd), &rc)) {
            return 0;
        }
        return static_cast<int>(rc.bottom - rc.top);
    }();
    // 同一份 GetClientRect 在不同线程 DPI 上下文下会返回 DIP 或物理像素，这里把两种可能都算出来，
    // 只要截图尺寸命中其中一个就认为 ｢整块客户区都抓到了｣。
    const UINT win_dpi = GetDpiForWindow(static_cast<HWND>(hwnd));
    const int ex_w = MulDiv(client_w, static_cast<int>(win_dpi == 0 ? 96 : win_dpi), 96);
    const int ex_h = MulDiv(client_h, static_cast<int>(win_dpi == 0 ? 96 : win_dpi), 96);

    static Win32ScreencapMethod s_preferred = Win32Screencap::None;
    std::vector<Win32ScreencapMethod> candidates;
    if (s_preferred != Win32Screencap::None) {
        candidates.emplace_back(s_preferred);
    }
    for (auto m : { Win32Screencap::FramePool,
                    Win32Screencap::PrintWindow,
                    Win32Screencap::GDI,
                    Win32Screencap::DXGI_DesktopDup_Window,
                    Win32Screencap::ScreenDC }) {
        if (std::ranges::find(candidates, m) == candidates.end()) {
            candidates.emplace_back(m);
        }
    }

    void* handle = nullptr;
    Win32ScreencapMethod chosen = Win32Screencap::None;
    Win32InputMethod chosen_mouse = Win32Input::None;
    std::pair<int, int> chosen_size { 0, 0 };
    long long best_area = -1;
    for (auto mouse_method : mouse_candidates) {
        for (auto method : candidates) {
            void* candidate = m_loader->create(hwnd, method, mouse_method, keyboard_method);
            if (!candidate) {
                continue;
            }
            auto* unit = static_cast<MaaFwControlUnitAPI*>(candidate);
            if (!unit->connect()) {
                m_loader->destroy(candidate);
                continue;
            }
            cv::Mat probe;
            const bool ok = unit->screencap(probe) && !probe.empty();
            const std::pair<int, int> size = ok ? std::make_pair(probe.cols, probe.rows) : std::make_pair(0, 0);
            LogInfo << "WsaExtras screencap probe" << VAR(method) << VAR(mouse_method) << VAR(size.first)
                    << VAR(size.second) << VAR(client_w) << VAR(client_h);
            if (!ok) {
                m_loader->destroy(candidate);
                continue;
            }

            const bool exact =
                (size.first == client_w && size.second == client_h) || (size.first == ex_w && size.second == ex_h);
            if (exact) {
                if (handle) {
                    m_loader->destroy(handle);
                }
                handle = candidate;
                chosen = method;
                chosen_mouse = mouse_method;
                chosen_size = size;
                break;
            }
            const long long area = static_cast<long long>(size.first) * size.second;
            if (area > best_area) {
                if (handle) {
                    m_loader->destroy(handle);
                }
                best_area = area;
                handle = candidate;
                chosen = method;
                chosen_mouse = mouse_method;
                chosen_size = size;
            }
            else {
                m_loader->destroy(candidate);
            }
        }
        if (handle) {
            break;
        }
        if (mouse_method == Win32Input::AnchoredTouch) {
            LogWarn << "WsaExtras AnchoredTouch init failed, falling back to PostMessage";
        }
    }

    if (!handle) {
        LogError << "WsaExtras failed to create Win32ControlUnit" << VAR(hwnd);
        return false;
    }

    if ((chosen_size.first != client_w || chosen_size.second != client_h) &&
        (chosen_size.first != ex_w || chosen_size.second != ex_h)) {
        LogWarn << "WsaExtras screencap size mismatch, best effort method" << VAR(chosen) << VAR(chosen_size.first)
                << VAR(chosen_size.second) << VAR(client_w) << VAR(client_h) << VAR(ex_w) << VAR(ex_h);
    }
    s_preferred = chosen;
    LogInfo << "WsaExtras screencap method selected" << VAR(chosen) << VAR(chosen_mouse);

    m_unit_handle = handle;
    m_hwnd = hwnd;
    m_input_available = m_input_enabled;
    m_mouse_method = chosen_mouse;

    LogInfo << "WsaExtras attached to WSA window" << VAR(hwnd)
            << VAR(wsa_detail::get_window_title_utf8(static_cast<HWND>(hwnd))) << VAR(m_input_available)
            << VAR(m_mouse_method);
    return true;
}

void WsaExtras::destroy_unit()
{
    if (m_unit_handle && m_loader) {
        if (auto* unit = static_cast<MaaFwControlUnitAPI*>(m_unit_handle)) {
            unit->inactive();
        }
        m_loader->destroy(m_unit_handle);
        m_unit_handle = nullptr;
    }
    m_hwnd = nullptr;
    m_input_available = false;
    m_mouse_method = Win32Input::None;
}
} // namespace asst

#endif // _WIN32
