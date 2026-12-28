#include "MinitouchController.h"

#include <filesystem>
#include <future>

#include "Common/AsstTypes.h"
#include "Config/GeneralConfig.h"
#include "SwipeHelper.hpp"
#include "Utils/Logger.hpp"
#include "Utils/StringMisc.hpp"

asst::MinitouchController::~MinitouchController()
{
    LogTraceFunction;

    release_minitouch();
}

void asst::MinitouchController::release_minitouch([[maybe_unused]] bool force)
{
    m_minitoucher.reset();
    m_minitouch_handler.reset();
}

bool asst::MinitouchController::call_and_hup_minitouch()
{
    LogTraceFunction;
    release_minitouch(true);
    m_touch_backend_report.clear();

    std::string cmd = m_use_maa_touch ? with_touch_backend_args(m_adb.call_maatouch) : m_adb.call_minitouch;
    Log.info(cmd);

    std::string pipe_str;

    m_minitouch_handler = m_platform_io->interactive_shell(cmd);
    if (!m_minitouch_handler) {
        Log.error("unable to start minitouch");
        return false;
    }

    auto check_timeout = [&](const auto& start_time) -> bool {
        using namespace std::chrono_literals;
        return std::chrono::steady_clock::now() - start_time < 3s;
    };

    const auto start_time = std::chrono::steady_clock::now();
    while (true) {
        if (need_exit()) {
            release_minitouch(true);
            return false;
        }

        pipe_str += m_minitouch_handler->read(3);

        if (!check_timeout(start_time)) {
            Log.info("unable to find $ from pipe_str:", Logger::separator::newline, pipe_str);
            release_minitouch(true);
            return false;
        }

        if (pipe_str.find('$') != std::string::npos) {
            break;
        }
    }

    Log.info("pipe str", Logger::separator::newline, pipe_str);

    convert_lf(pipe_str);
    // 记录启动回显：WsaController 靠它确认 MaaTouch 是否真的接受了 displayId
    m_touch_backend_report = pipe_str;
    size_t s_pos = pipe_str.find('^');
    size_t e_pos = pipe_str.find('\n', s_pos);
    if (s_pos == std::string::npos || e_pos == std::string::npos) {
        Log.error("Failed to find ^ in minitouch pipe");
        release_minitouch(true);
        return false;
    }
    std::string key_info = pipe_str.substr(s_pos + 1, e_pos - s_pos - 1);
    Log.info("minitouch key props", key_info);
    int size_1 = 0, size_2 = 0;
    std::stringstream ss;
    ss << key_info;
    ss >> m_minitouch_props.max_contacts;
    ss >> size_1;
    ss >> size_2;
    ss >> m_minitouch_props.max_pressure;

    // 有些模拟器在竖屏分辨率时，这里的输出是反过来的
    // 考虑到应该没人竖屏玩明日方舟，所以取较大值为 x，较小值为 y
    m_minitouch_props.max_x = std::max(size_1, size_2);
    m_minitouch_props.max_y = std::min(size_1, size_2);

    if (m_use_raw_touch_coordinates) {
        // 坐标已由子类换算成设备/Display 绝对像素（WSA freeform Task bounds），
        // 这里必须保持 1:1，否则会被 ｢截图宽度 -> 触控上限｣ 再乘一次缩放系数。
        m_minitouch_props.x_scaling = 1.0;
        m_minitouch_props.y_scaling = 1.0;
    }
    else {
        m_minitouch_props.x_scaling = static_cast<double>(m_minitouch_props.max_x) / m_width;
        m_minitouch_props.y_scaling = static_cast<double>(m_minitouch_props.max_y) / m_height;
    }

    m_minitoucher = std::make_unique<Minitoucher>(
        std::bind(&MinitouchController::input_to_minitouch, this, std::placeholders::_1),
        m_minitouch_props);

    return true;
}

std::string asst::MinitouchController::with_touch_backend_args(std::string cmd) const
{
    // 追加参数必须落在最外层 shell 引号之内，否则会变成 sh -c 的 $0/$1 而不是程序的参数：
    //   [Adb] ... shell "export CLASSPATH=...; app_process /data/local/tmp com.shxyke.MaaTouch.App"
    // 追加后：                                ... MaaTouch.App 2"
    const std::string args = touch_backend_args();
    if (args.empty() || cmd.empty()) {
        return cmd;
    }
    const auto quote_pos = cmd.rfind('"');
    if (quote_pos == std::string::npos) {
        return cmd + " " + args;
    }
    return cmd.substr(0, quote_pos) + " " + args + cmd.substr(quote_pos);
}

bool asst::MinitouchController::restart_touch_backend()
{
    LogTraceFunction;

    release_minitouch(true);
    const bool target_installed = m_use_maa_touch ? m_maatouch_bin_installed : m_minitouch_bin_installed;
    if (!target_installed && !install_touch_backend()) {
        m_use_maa_touch = false;
        return false;
    }
    const bool ok = call_and_hup_minitouch();
    if (!ok) {
        m_use_maa_touch = false;
    }
    // 注意：不动 m_minitouch_available。它表示 ｢这台设备上有可用的流式触控程序｣，
    // 由 probe 决定；某一次重启失败不应该把 WSA 的兜底顺序打乱（否则会退到 Win32 消息注入）。
    return ok;
}

std::optional<std::string>
    asst::MinitouchController::reconnect(const std::string& cmd, int64_t timeout, bool recv_by_socket)
{
    LogTraceFunction;

    auto ret = AdbController::reconnect(cmd, timeout, recv_by_socket);
    if (!ret) {
        return std::nullopt;
    }

    call_and_hup_minitouch();
    return ret;
}

bool asst::MinitouchController::input_to_minitouch(const std::string& cmd)
{
    if (!(m_minitouch_handler && m_minitouch_handler->write(cmd))) {
        Log.error("Failed to write to minitouch, try restart minitouch and re-write");
        return call_and_hup_minitouch() && m_minitouch_handler->write(cmd);
    }
    return true;
}

void asst::MinitouchController::set_swipe_with_pause(bool enable) noexcept
{
    m_swipe_with_pause_enabled = enable;
}

bool asst::MinitouchController::use_swipe_with_pause() const noexcept
{
    // pause 依赖 adb 的 press_esc 命令配置存在，或 maatouch 自带的 key 通道，故做通道前置检查
    return m_swipe_with_pause_enabled && (!m_adb.press_esc.empty() || m_use_maa_touch);
}

bool asst::MinitouchController::click(const Point& p)
{
    if (!m_minitoucher) {
        Log.error("minitoucher is not initialized");
        if (!call_and_hup_minitouch()) {
            return false;
        }
    }

    const auto [space_w, space_h] = touch_space_size();
    if (p.x < 0 || p.x >= space_w || p.y < 0 || p.y >= space_h) {
        Log.error("click point out of range");
    }

    Log.trace(m_use_maa_touch ? "maatouch" : "minitouch", "click:", p);
    bool ret = m_minitoucher->down(p.x, p.y) && m_minitoucher->up();
    if (ret) {
        m_minitoucher->extra_sleep();
    }
    return ret;
}

bool asst::MinitouchController::swipe(
    const Point& p1,
    const Point& p2,
    int duration,
    SwipeExtraDirection extra_swipe,
    double slope_in,
    double slope_out,
    bool with_pause)
{
    if (!m_minitoucher) {
        Log.error("minitoucher is not initialized");
        if (!call_and_hup_minitouch()) {
            return false;
        }
    }

    int x1 = p1.x, y1 = p1.y;
    int x2 = p2.x, y2 = p2.y;

    // 触控坐标空间（WSA 副屏 2560x1600 与主屏 2560x1440 不同，必须按后端所在的 Display 校验）
    const auto [space_w, space_h] = touch_space_size();

    // 起点不能在屏幕外，但是终点可以
    if (x1 < 0 || x1 >= space_w || y1 < 0 || y1 >= space_h) {
        Log.warn("swipe point1 is out of range", x1, y1);
        x1 = std::clamp(x1, 0, space_w - 1);
        y1 = std::clamp(y1, 0, space_h - 1);
    }

    Log.trace(m_use_maa_touch ? "maatouch" : "minitouch", "swipe", p1, p2, duration, extra_swipe, slope_in, slope_out);
    if (!m_minitoucher->down(x1, y1)) {
        return false;
    }

    bool need_pause = with_pause && use_swipe_with_pause();
    const auto& opt = Config.get_options();
    std::future<void> pause_future;

    // 输入坐标是触控坐标空间（默认即设备分辨率）的像素，按后端所在 Display 的尺寸校验
    auto bounds_check = [space_w, space_h](int x, int y) {
        return x >= 0 && x < space_w && y >= 0 && y < space_h;
    };

    auto move_func = [this](int x, int y) {
        return m_minitoucher->move(x, y);
    };

    auto pause_check = [&opt](int cur_x, int cur_y, int start_x, int start_y) {
        return std::sqrt(std::pow(cur_x - start_x, 2) + std::pow(cur_y - start_y, 2)) >
               opt.swipe_with_pause_required_distance;
    };

    auto pause_action = [this, &pause_future]() {
        if (m_use_maa_touch) {
            constexpr int EscKeyCode = 111;
            (void)m_minitoucher->key_down(EscKeyCode);
            (void)m_minitoucher->key_up(EscKeyCode, 0);
        }
        else {
            pause_future = std::async(std::launch::async, [this]() { press_esc(); });
        }
    };

    auto minitouch_move = [&](int _x1, int _y1, int _x2, int _y2, int _duration) -> bool {
        if (need_pause) {
            bool result = interpolate_swipe_with_pause(
                _x1,
                _y1,
                _x2,
                _y2,
                _duration,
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
            return result;
        }
        else {
            return interpolate_swipe(
                _x1,
                _y1,
                _x2,
                _y2,
                _duration,
                SwipeIntervalMs,
                slope_in,
                slope_out,
                move_func,
                bounds_check);
        }
    };

    // 中途失败也必须尽力抬手，否则手指会一直按在屏幕上，后续操作全部失效
    if (!minitouch_move(x1, y1, x2, y2, duration ? duration : opt.minitouch_swipe_default_duration)) {
        (void)m_minitoucher->up();
        return false;
    }

    if (extra_swipe != SwipeExtraDirection::None && opt.minitouch_extra_swipe_duration > 0) {
        bool extra_ok = m_minitoucher->wait(opt.minitouch_swipe_extra_end_delay);
        if (extra_ok) {
            const auto offset = extra_swipe_offset(extra_swipe, opt.minitouch_extra_swipe_dist);
            extra_ok = minitouch_move(x2, y2, x2 + offset.x, y2 + offset.y, opt.minitouch_extra_swipe_duration);
        }
        if (!extra_ok) {
            // extra 是主滑成功后的补偿段，失败不判整体失败，避免上层无谓重试
            LogWarn << "failed during extra swipe movement";
        }
    }
    if (!m_minitoucher->up()) {
        return false;
    }
    m_minitoucher->extra_sleep();
    return true;
}

bool asst::MinitouchController::inject_input_event(const InputEvent& event)
{
    LogTraceFunction;

    if (!m_minitoucher) {
        Log.error("minitoucher is not initialized");
        if (!call_and_hup_minitouch()) {
            return false;
        }
    }

    switch (event.type) {
    case InputEvent::Type::KEY_DOWN:
        return m_minitoucher->key_down(event.keycode, 0, false);
    case InputEvent::Type::KEY_UP:
        return m_minitoucher->key_up(event.keycode, 0, false);
    case InputEvent::Type::TOUCH_DOWN:
        return m_minitoucher->down(event.point.x, event.point.y, 0, false, event.pointerId);
    case InputEvent::Type::TOUCH_UP:
        return m_minitoucher->up(0, false, event.pointerId);
    case InputEvent::Type::TOUCH_MOVE:
        return m_minitoucher->move(event.point.x, event.point.y, 0, false, event.pointerId);
    case InputEvent::Type::TOUCH_RESET:
        return m_minitoucher->reset();
    case InputEvent::Type::WAIT_MS:
        return m_minitoucher->wait(event.milisec);
    case InputEvent::Type::COMMIT:
        return m_minitoucher->commit();
    case InputEvent::Type::UNKNOWN:
    default:
        Log.error("unknown input event type");
        return false;
    }
}

asst::ControlFeat::Feat asst::MinitouchController::support_features() const noexcept
{
    auto feat = ControlFeat::PRECISE_SWIPE;
    if (use_swipe_with_pause()) {
        feat |= ControlFeat::SWIPE_WITH_PAUSE;
    }
    return feat;
}

void asst::MinitouchController::clear_info() noexcept
{
    AdbController::clear_info();
    m_minitouch_available = false;
    m_minitouch_installed = false;
    m_minitouch_bin_installed = false;
    m_maatouch_bin_installed = false;
    m_minitouch_props = decltype(m_minitouch_props)();
}

void asst::MinitouchController::on_display_rotated()
{
    LogTraceFunction;

    if (!m_use_maa_touch) {
        // 重读设备当前方向，避免把旧值写入旋转后的所有坐标换算
        read_orientation();
    }
    call_and_hup_minitouch();
}

void asst::MinitouchController::read_orientation()
{
    std::string orientation_str = call_command(m_conn_ctx.replace_cmd(m_conn_ctx.adb_cfg.orientation)).value_or("");
    if (!orientation_str.empty()) {
        char first = orientation_str.front();
        if (first == '0' || first == '1' || first == '2' || first == '3') {
            m_minitouch_props.orientation = static_cast<int>(first - '0');
        }
    }
}

bool asst::MinitouchController::install_minitouch_binary()
{
    LogTraceFunction;

    if (m_minitouch_bin_installed) {
        return true;
    }

    const auto& adb_cfg = m_conn_ctx.adb_cfg;

    std::string abilist = call_command(m_conn_ctx.replace_cmd(adb_cfg.abilist)).value_or(std::string());
    std::string_view abi;
    for (const auto& candidate : Config.get_options().minitouch_programs_order) {
        if (abilist.find(candidate) != std::string::npos) {
            abi = candidate;
            break;
        }
    }
    if (abi.empty()) {
        LogError << __FUNCTION__ << "no minitouch abi matched" << VAR(abilist);
        return false;
    }

    auto rep =
        [&](const std::string& cfg_cmd, std::string_view program, const std::string& working_file) -> std::string {
        using namespace asst::utils::path_literals;
        return utils::string_replace_all(
            m_conn_ctx.replace_cmd(cfg_cmd),
            {
                { "[minitouchLocalPath]",
                  utils::path_to_utf8_string(ResDir.get() / "minitouch"_p / program / "minitouch"_p) },
                { "[minitouchWorkingFile]", working_file },
            });
    };

    // minitouch 与 maatouch 使用不同的落地文件名，避免按需切换后端时互相覆盖。
    const std::string minitouch_file = m_uuid + "-mt";
    bool ok = call_command(rep(adb_cfg.push_minitouch, abi, minitouch_file)).has_value();
    ok = call_command(rep(adb_cfg.chmod_minitouch, abi, minitouch_file)).has_value() && ok;
    if (!ok) {
        LogError << __FUNCTION__ << "install minitouch failed" << VAR(m_uuid) << VAR(abi);
        return false;
    }

    m_adb.call_minitouch = rep(adb_cfg.call_minitouch, abi, minitouch_file);
    m_minitouch_bin_installed = true;
    m_minitouch_installed = true;
    LogInfo << __FUNCTION__ << "minitouch installed" << VAR(abi) << VAR(minitouch_file);
    return true;
}

bool asst::MinitouchController::install_maatouch_binary()
{
    LogTraceFunction;

    if (m_maatouch_bin_installed) {
        return true;
    }

    using namespace asst::utils::path_literals;
    std::string_view maatouch_dir = maatouch_program_dir();
    if (maatouch_dir != "maatouch") {
        const auto custom_path = ResDir.get() / "minitouch"_p / maatouch_dir / "minitouch"_p;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(custom_path, ec)) {
            LogWarn << __FUNCTION__ << "custom maatouch binary missing, fallback to default maatouch"
                    << VAR(maatouch_dir) << VAR(utils::path_to_utf8_string(custom_path));
            maatouch_dir = "maatouch";
        }
    }

    const auto& adb_cfg = m_conn_ctx.adb_cfg;
    auto rep = [&](const std::string& cfg_cmd, const std::string& working_file) -> std::string {
        return utils::string_replace_all(
            m_conn_ctx.replace_cmd(cfg_cmd),
            {
                { "[minitouchLocalPath]",
                  utils::path_to_utf8_string(ResDir.get() / "minitouch"_p / maatouch_dir / "minitouch"_p) },
                { "[minitouchWorkingFile]", working_file },
            });
    };

    const std::string maatouch_file = maatouch_dir == "maatouch" ? (m_uuid + "-ma") : (m_uuid + "-ma-wsa");
    bool ok = call_command(rep(adb_cfg.push_minitouch, maatouch_file)).has_value();
    ok = call_command(rep(adb_cfg.chmod_minitouch, maatouch_file)).has_value() && ok;
    if (!ok) {
        LogError << __FUNCTION__ << "install maatouch failed" << VAR(m_uuid) << VAR(maatouch_dir);
        return false;
    }

    // 保留原始命令模板，由 with_touch_backend_args() 在每次启动时现算附加参数，避免重连或切换后参数重复叠加。
    m_adb.call_maatouch = rep(adb_cfg.call_maatouch, maatouch_file);
    m_maatouch_bin_installed = true;
    m_minitouch_installed = true;
    LogInfo << __FUNCTION__ << "maatouch installed" << VAR(maatouch_dir) << VAR(maatouch_file);
    return true;
}

bool asst::MinitouchController::install_touch_backend()
{
    return m_use_maa_touch ? install_maatouch_binary() : install_minitouch_binary();
}

bool asst::MinitouchController::probe_minitouch()
{
    LogTraceFunction;

    const bool target_installed = m_use_maa_touch ? m_maatouch_bin_installed : m_minitouch_bin_installed;
    if (!target_installed && !install_touch_backend()) {
        return false;
    }

    if (m_use_maa_touch) {
        m_minitouch_props.orientation = 0;
    }
    else {
        read_orientation();
    }
    LogInfo << __FUNCTION__ << "touch backend" << (m_use_maa_touch ? "maatouch" : "minitouch")
            << VAR(m_minitouch_props.orientation);

    if (!call_and_hup_minitouch()) {
        return false;
    }

    return true;
}

bool asst::MinitouchController::connect(
    const std::string& adb_path,
    const std::string& address,
    const std::string& config)
{
    LogTraceFunction;

    release_minitouch();

#ifdef ASST_DEBUG
    if (config == "DEBUG") {
        m_inited = true;
        return true;
    }
#endif

    auto ret = AdbController::connect(adb_path, address, config);

    if (!ret) {
        return false;
    }

    // AdbController::connect() 已填充 m_conn_ctx（含 adb_cfg、display_id 等），直接使用
    m_minitouch_available = probe_minitouch();

    if (!m_minitouch_available) {
        json::value info =
            json::object {
                { "uuid", m_uuid },
                { "details",
                  json::object {
                      { "adb", adb_path },
                      { "address", address },
                      { "config", config },
                  } },
            } |
            json::object {
                { "what", "TouchModeNotAvailable" },
                { "why", "" },
            };
        callback(AsstMsg::ConnectionInfo, info);
        return false;
    }

    return true;
}

void asst::MinitouchController::back_to_home() noexcept
{
    AdbController::back_to_home();
    return;
}
