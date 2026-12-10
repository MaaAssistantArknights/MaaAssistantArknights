#include "PlayToolsController.h"

#include <boost/asio.hpp>
#include <chrono>

#include "Config/GeneralConfig.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "SwipeHelper.hpp"

using boost::asio::ip::tcp;
namespace socket_ops = boost::asio::detail::socket_ops;

asst::PlayToolsController::PlayToolsController(
    const AsstCallback& callback,
    Assistant* inst,
    PlatformType type [[maybe_unused]]) :
    InstHelper(inst),
    m_callback(callback),
    m_socket(m_context)
{
    LogTraceFunction;
}

asst::PlayToolsController::~PlayToolsController()
{
    close();
}

template <typename ConstBufferSequence>
void asst::PlayToolsController::write_packet(const ConstBufferSequence& buffers)
{
    const std::lock_guard lock(m_write_mutex);
    boost::asio::write(m_socket, buffers);
}

bool asst::PlayToolsController::connect(
    const std::string& adb_path [[maybe_unused]],
    const std::string& address,
    const std::string& config)
{
    const auto profile = Config.get_adb_cfg(config);
    // Early v4 servers lack numbered contacts. Enable them only for an opted-in connection.
    const bool opt_in = profile && profile->extras.get("playToolsMultiTouch", profile->playtools_multi_touch);
    if (m_address != address || m_multi_touch_opt_in != opt_in) {
        close();
        m_address = address;
        m_multi_touch_opt_in = opt_in;
    }

    if (config == "MacBGR") {
        m_screencap_method = ScreencapMethod::BGR;
        m_minimal_version = 3;
    }
    else if (config == "MacSCK") {
        m_screencap_method = ScreencapMethod::MacSCK;
        m_minimal_version = 3;
    }

    return open();
}

bool asst::PlayToolsController::inited() const noexcept
{
    return m_socket.is_open() && m_screen_size.first > 0;
}

const std::string& asst::PlayToolsController::get_uuid() const
{
    const static std::string uuid("com.hypergryph.arknights");
    return uuid;
}

size_t asst::PlayToolsController::get_pipe_data_size() const noexcept
{
    return size_t();
}

size_t asst::PlayToolsController::get_version() const noexcept
{
    return size_t();
}

bool asst::PlayToolsController::screencap(cv::Mat& image_payload, bool allow_reconnect)
{
    LogTraceFunction;
    switch (m_screencap_method) {
    case ScreencapMethod::RGBA:
        return screencap_rgba(image_payload, allow_reconnect);
    case ScreencapMethod::BGR:
        return screencap_bgr(image_payload, allow_reconnect);
    case ScreencapMethod::MacSCK: {
#if ASST_WITH_MAC_SCK
        if (!open()) {
            return false;
        }
        if (!m_sck_helper.running()) {
            LogInfo << __FUNCTION__ << "MacSCK stream is not running, reinitializing";
            if (!init_sck()) {
                return false;
            }
        }
        if (!m_sck_helper.capture(m_screencap_buffer)) {
            return false;
        }
        const auto expected_size = static_cast<size_t>(m_screen_size.first) * m_screen_size.second * 3;
        if (m_screencap_buffer.size() != expected_size) {
            LogError << __FUNCTION__ << "Unexpected screencap size:" << m_screencap_buffer.size()
                     << "expected:" << expected_size;
            return false;
        }
        auto mat = cv::Mat(m_screen_size.second, m_screen_size.first, CV_8UC3, m_screencap_buffer.data());
        mat.copyTo(image_payload);
        return true;
#else
        Log.error("MacSCK is not built, cannot capture screencap with this method");
        return false;
#endif // ASST_WITH_MAC_SCK
    }
    default:
        return false;
    }
}

bool asst::PlayToolsController::screencap_rgba(cv::Mat& image_payload, bool allow_reconnect [[maybe_unused]])
{
    if (!open()) {
        return false;
    }
    uint32_t image_size = 0;

    try {
        constexpr char request[6] = { 0, 4, 'S', 'C', 'R', 'N' };
        write_packet(boost::asio::buffer(request));
        boost::asio::read(m_socket, boost::asio::buffer(&image_size, sizeof(image_size)));
        image_size = socket_ops::network_to_host_long(image_size);
    }
    catch (const std::exception& e) {
        Log.error("Cannot get screencap:", e.what());
        return false;
    }

    if (image_size == 0) {
        Log.error("Cannot get screencap: invalid image size");
        return false;
    }

    try {
        m_screencap_buffer.resize(image_size);
        boost::asio::read(m_socket, boost::asio::buffer(m_screencap_buffer));
        auto mat = cv::Mat(m_screen_size.second, m_screen_size.first, CV_8UC4, m_screencap_buffer.data());
        cv::cvtColor(mat, image_payload, cv::COLOR_RGBA2BGR);
    }
    catch (const std::exception& e) {
        Log.error("Cannot get screencap:", e.what());
        return false;
    }

    return true;
}

bool asst::PlayToolsController::screencap_bgr(cv::Mat& image_payload, bool allow_reconnect [[maybe_unused]])
{
    if (!open()) {
        return false;
    }
    std::array<uint32_t, 3> header;

    try {
        constexpr char request[] = { 0, 4, 'B', 'G', 'R', 1 };
        write_packet(boost::asio::buffer(request));
        boost::asio::read(m_socket, boost::asio::buffer(header));
    }
    catch (const std::exception& e) {
        Log.error("Cannot get screencap:", e.what());
        return false;
    }

    uint32_t image_width = socket_ops::network_to_host_long(header[0]);
    uint32_t image_height = socket_ops::network_to_host_long(header[1]);
    uint32_t image_size = socket_ops::network_to_host_long(header[2]);

    if (image_size == 0) {
        Log.error("Cannot get screencap: invalid image size");
        return false;
    }

    try {
        m_screencap_buffer.resize(image_size);
        boost::asio::read(m_socket, boost::asio::buffer(m_screencap_buffer));
        auto mat = cv::Mat(image_height, image_width, CV_8UC3, m_screencap_buffer.data());
        mat.copyTo(image_payload);
    }
    catch (const std::exception& e) {
        Log.error("Cannot get screencap:", e.what());
        return false;
    }

    return true;
}

bool asst::PlayToolsController::start_game(const std::string& client_type [[maybe_unused]])
{
    Log.info("StartGame is not supported on PlayTools");
    return true;
}

bool asst::PlayToolsController::stop_game(const std::string& client_type [[maybe_unused]])
{
    try {
        constexpr char request[6] = { 0, 4, 'T', 'E', 'R', 'M' };
        write_packet(boost::asio::buffer(request));
    }
    catch (const std::exception& e) {
        Log.error("Cannot terminate game:", e.what());
        return false;
    }

    return true;
}

bool asst::PlayToolsController::click(const Point& p)
{
    Log.trace("PlayTools click:", p);
    return toucher_down(p) && toucher_up(p);
}

bool asst::PlayToolsController::input([[maybe_unused]] const std::string& text)
{
    Log.info("InputText is not supported on iOS");
    return true;
}

bool asst::PlayToolsController::inject_input_event(const InputEvent& event)
{
    if (!m_multi_touch_opt_in || m_protocol_version < 4 || !inited()) {
        return false;
    }

    using enum InputEvent::Type;
    const auto active = m_active_touches.find(event.pointerId);
    switch (event.type) {
    case COMMIT: // PlayTools dispatches each packet immediately.
        return true;
    case WAIT_MS:
        return toucher_wait(event.milisec);
    case TOUCH_RESET:
        return release_touches();
    case TOUCH_UP:
        if (active == m_active_touches.end() ||
            !toucher_commit(TouchPhase::Ended, active->second, 0, event.pointerId)) {
            return false;
        }
        m_active_touches.erase(active);
        return true;
    case TOUCH_DOWN:
    case TOUCH_MOVE:
        break;
    default:
        return false;
    }

    const bool down = event.type == TOUCH_DOWN;
    if (need_exit() || event.pointerId < 0 || event.pointerId >= UINT8_MAX ||
        down == (active != m_active_touches.end())) {
        return false;
    }
    const auto& [width, height] = m_screen_size;
    if (event.point.x < 0 || event.point.x >= width || event.point.y < 0 || event.point.y >= height) {
        LogWarn << __FUNCTION__ << "touch point out of range" << event.point << "screen size" << width << height;
        return false;
    }
    if (!toucher_commit(down ? TouchPhase::Began : TouchPhase::Moved, event.point, 0, event.pointerId)) {
        return false;
    }
    m_active_touches.insert_or_assign(event.pointerId, event.point);
    return true;
}

bool asst::PlayToolsController::release_touches()
{
    std::erase_if(m_active_touches, [this](const auto& touch) {
        return toucher_commit(TouchPhase::Ended, touch.second, 0, touch.first);
    });
    return m_active_touches.empty();
}

bool asst::PlayToolsController::swipe(
    const Point& p1,
    const Point& p2,
    int duration,
    SwipeExtraDirection extra_swipe,
    double slope_in,
    double slope_out,
    bool with_pause)
{
    int x1 = p1.x, y1 = p1.y;
    int x2 = p2.x, y2 = p2.y;

    const auto width = m_screen_size.first;
    const auto height = m_screen_size.second;

    // 起点不能在屏幕外，但是终点可以
    if (x1 < 0 || x1 >= width || y1 < 0 || y1 >= height) {
        Log.warn("swipe point1 is out of range", x1, y1);
        x1 = std::clamp(x1, 0, width - 1);
        y1 = std::clamp(y1, 0, height - 1);
    }

    Log.trace("PlayTools swipe", p1, p2, duration, extra_swipe, slope_in, slope_out);

    if (with_pause) {
        LogWarn << "swipe with_pause is not supported on PlayTools";
    }

    if (!toucher_down({ x1, y1 })) {
        return false;
    }

    auto bounds_check = [width, height](int x, int y) {
        return x >= 0 && x < width && y >= 0 && y < height;
    };

    // 按绝对节拍控制：以本段滑动起点为基准，第 k 步对齐
    // start + k * SwipeIntervalMs，调用耗时吃进预算，超时不补立即继续
    auto tick_start = std::chrono::steady_clock::now();
    int move_step = 0;
    auto move_func = [this, &tick_start, &move_step](int x, int y) {
        bool ret = toucher_move({ x, y });
        high_res_sleep_until(tick_start + ++move_step * std::chrono::milliseconds(SwipeIntervalMs));
        return ret;
    };

    auto progressive_move = [&](int _x1, int _y1, int _x2, int _y2, int _duration) -> bool {
        // 每段滑动各自成段，重置绝对节拍的起点与步计数
        tick_start = std::chrono::steady_clock::now();
        move_step = 0;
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
    };

    const auto& opt = Config.get_options();

    // 中途失败也必须尽力抬手，否则手指会一直按在屏幕上，后续操作全部失效
    if (!progressive_move(x1, y1, x2, y2, duration ? duration : opt.minitouch_swipe_default_duration)) {
        (void)toucher_up(p2);
        return false;
    }

    if (extra_swipe != SwipeExtraDirection::None && opt.minitouch_extra_swipe_duration > 0) {
        toucher_wait(opt.minitouch_swipe_extra_end_delay);
        const auto offset = extra_swipe_offset(extra_swipe, opt.minitouch_extra_swipe_dist);
        if (!progressive_move(x2, y2, x2 + offset.x, y2 + offset.y, opt.minitouch_extra_swipe_duration)) {
            LogWarn << "failed during extra swipe movement";
        }
    }

    return toucher_up(p2);
}

bool asst::PlayToolsController::press_esc()
{
    Log.info("ESC is not supported on iOS");
    return false;
}

std::pair<int, int> asst::PlayToolsController::get_screen_res() const noexcept
{
    return m_screen_size;
}

void asst::PlayToolsController::back_to_home() noexcept
{
    Log.info("HOME is not supported on iOS");
    return;
}

bool asst::PlayToolsController::toucher_down(const Point& p, const int delay)
{
    return toucher_commit(TouchPhase::Began, p, delay);
}

bool asst::PlayToolsController::toucher_move(const Point& p, const int delay)
{
    return toucher_commit(TouchPhase::Moved, p, delay);
}

bool asst::PlayToolsController::toucher_up(const Point& p, const int delay)
{
    return toucher_commit(TouchPhase::Ended, p, delay);
}

bool asst::PlayToolsController::toucher_wait(long delay)
{
    if (delay < 0) {
        return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    return true;
}

void asst::PlayToolsController::close()
{
    m_screen_size = { 0, 0 };
#if ASST_WITH_MAC_SCK
    m_sck_helper.reset();
#endif // ASST_WITH_MAC_SCK
    if (m_socket.is_open()) {
        release_touches();
        try {
            m_socket.shutdown(tcp::socket::shutdown_both);
        }
        catch (const std::exception& e) {
            Log.warn("Error during socket shutdown in close():", e.what());
        }

        try {
            m_socket.close();
        }
        catch (const std::exception& e) {
            Log.warn("Error during socket close() cleanup:", e.what());
        }
    }
    m_active_touches.clear();
}

bool asst::PlayToolsController::open()
{
    if (m_socket.is_open()) {
        return true;
    }

    std::string host, port;
    std::stringstream ss(m_address);
    std::getline(ss, host, ':');
    std::getline(ss, port);

    tcp::resolver resolver(m_context);

    std::array<uint8_t, 4> buffer;
    constexpr char handshake[4] = { 'M', 'A', 'A', 0 };
    constexpr char signature[4] = { 'O', 'K', 'A', 'Y' };

    try {
        boost::asio::connect(m_socket, resolver.resolve(host, port));
        write_packet(boost::asio::buffer(handshake));
        boost::asio::read(m_socket, boost::asio::buffer(buffer, 4));
    }
    catch (const std::exception& e) {
        Log.error("Cannot connect to", m_address, e.what());
        return false;
    }

    if (memcmp(&buffer, signature, 4)) {
        Log.error("Got invalid response:", buffer);
        return false;
    }

    if (!check_version() || !fetch_screen_res()) {
        return false;
    }

    if (m_screencap_method == ScreencapMethod::MacSCK) {
#if ASST_WITH_MAC_SCK
        return init_sck();
#else
        Log.error("MacSCK is not built, fallback to BGR screencap method");
        m_screencap_method = ScreencapMethod::BGR;
#endif // ASST_WITH_MAC_SCK
    }

    return true;
}

bool asst::PlayToolsController::check_version()
{
    uint32_t version = 0;
    constexpr char request[6] = { 0, 4, 'V', 'E', 'R', 'N' };

    try {
        write_packet(boost::asio::buffer(request));
        boost::asio::read(m_socket, boost::asio::buffer(&version, sizeof(version)));
    }
    catch (const std::exception& e) {
        Log.error("Cannot get MaaTools version:", e.what());
        return false;
    }

    version = socket_ops::network_to_host_long(version);
    if (version < m_minimal_version) {
        Log.error("Unsupported MaaTools version:", version);

        json::value details;
        details["what"] = "UnsupportedPlayTools";
        details["why"] = "NeedUpgrade";
        details["uuid"] = get_uuid();
        m_callback(AsstMsg::ConnectionInfo, details, m_inst);

        return false;
    }

    m_protocol_version = version;
    return true;
}

bool asst::PlayToolsController::fetch_screen_res()
{
    uint16_t width = 0, height = 0;
    constexpr char request[6] = { 0, 4, 'S', 'I', 'Z', 'E' };

    try {
        write_packet(boost::asio::buffer(request));
        boost::asio::read(m_socket, boost::asio::buffer(&width, sizeof(width)));
        boost::asio::read(m_socket, boost::asio::buffer(&height, sizeof(height)));
    }
    catch (const std::exception& e) {
        Log.error("Cannot get screen resolution:", e.what());
        return false;
    }

    width = socket_ops::network_to_host_short(width);
    height = socket_ops::network_to_host_short(height);

    m_screen_size = { width, height };
    return true;
}

bool asst::PlayToolsController::toucher_commit(TouchPhase phase, const Point& p, int delay, int pointer_id)
{
    if (!open()) {
        return false;
    }
    uint16_t x = socket_ops::host_to_network_short(static_cast<uint16_t>(p.x));
    uint16_t y = socket_ops::host_to_network_short(static_cast<uint16_t>(p.y));
    // Unnumbered clicks use wire contact 0. Numbered fingers start at 1.
    const auto contact = static_cast<uint8_t>(pointer_id + 1);
    uint8_t payload[] = { static_cast<uint8_t>(phase), 0, 0, 0, 0, contact };
    std::memcpy(payload + 1, &x, sizeof(x));
    std::memcpy(payload + 3, &y, sizeof(y));

    try {
        const uint8_t body_size = contact ? 10 : 9;
        const uint8_t request[] = { 0, body_size, 'T', 'U', 'C', 'H' };
        const std::array<boost::asio::const_buffer, 2> packet { boost::asio::buffer(request),
                                                                boost::asio::buffer(payload, body_size - 4) };
        write_packet(packet);
    }
    catch (const std::exception& e) {
        Log.error("Cannot touch screen:", e.what());
        return false;
    }

    return toucher_wait(delay);
}

bool asst::PlayToolsController::fetch_frame_rect()
{
    constexpr char request[] = { 0, 4, 'R', 'E', 'C', 'T' };

    try {
        write_packet(boost::asio::buffer(request));
        boost::asio::read(m_socket, boost::asio::buffer(m_frame_rect));
    }
    catch (const std::exception& e) {
        Log.error("Cannot get frame rectangle:", e.what());
        return false;
    }

    for (auto& val : m_frame_rect) {
        val = socket_ops::network_to_host_short(val);
    }

    return true;
}

bool asst::PlayToolsController::init_sck()
{
#if ASST_WITH_MAC_SCK
    if (!fetch_frame_rect() || !fetch_bundle_id()) {
        return false;
    }
    const auto port = m_address.substr(m_address.find(':') + 1);
    return m_sck_helper.init(m_bundle_id, port, m_screen_size, m_frame_rect);
#else
    return false;
#endif // ASST_WITH_MAC_SCK
}

bool asst::PlayToolsController::fetch_bundle_id()
{
    uint32_t length = 0;

    constexpr char request[] = { 0, 4, 'B', 'N', 'D', 'L' };

    try {
        write_packet(boost::asio::buffer(request));
        boost::asio::read(m_socket, boost::asio::buffer(&length, sizeof(length)));
        length = socket_ops::network_to_host_long(length);
    }
    catch (const std::exception& e) {
        Log.error("Cannot get bundle ID length:", e.what());
        return false;
    }

    if (length == 0 || length > BUFSIZ) {
        Log.error("Invalid bundle ID length:", length);
        return false;
    }

    try {
        m_bundle_id.resize(length);
        boost::asio::read(m_socket, boost::asio::buffer(m_bundle_id.data(), length));
    }
    catch (const std::exception& e) {
        Log.error("Cannot get bundle ID:", e.what());
        return false;
    }

    return true;
}

bool asst::PlayToolsController::release_screencap()
{
#if ASST_WITH_MAC_SCK
    if (m_screencap_method != ScreencapMethod::MacSCK) {
        return false;
    }
    LogInfo << __FUNCTION__ << "Stopping MacSCK stream";
    m_sck_helper.reset();
    return true;
#else
    return false;
#endif // ASST_WITH_MAC_SCK
}
