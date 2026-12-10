#pragma once

#include "ControllerAPI.h"
#include "MinitouchController.h"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <cstdint>
#include <map>
#include <mutex>

#include "Platform/PlatformFactory.h"

#include "Common/AsstMsg.h"
#include "InstHelper.h"
#include "MacSCKHelper.h"

namespace asst
{
class PlayToolsController : public ControllerAPI, protected InstHelper
{
public:
    PlayToolsController(const AsstCallback& callback, Assistant* inst, PlatformType type);
    PlayToolsController(const PlayToolsController&) = delete;
    PlayToolsController(PlayToolsController&&) = delete;
    virtual ~PlayToolsController();

    virtual bool connect(const std::string& adb_path, const std::string& address, const std::string& config) override;
    virtual bool inited() const noexcept override;

    virtual const std::string& get_uuid() const override;

    virtual size_t get_pipe_data_size() const noexcept override;

    virtual size_t get_version() const noexcept override;

    virtual bool screencap(cv::Mat& image_payload, bool allow_reconnect = false) override;

    virtual bool start_game(const std::string& client_type) override;
    virtual bool stop_game(const std::string& client_type) override;

    virtual bool click(const Point& p) override;

    virtual bool input(const std::string& text) override;

    virtual bool swipe(
        const Point& p1,
        const Point& p2,
        int duration = 0,
        SwipeExtraDirection extra_swipe = SwipeExtraDirection::None,
        double slope_in = 1,
        double slope_out = 1,
        bool with_pause = false) override;

    virtual bool inject_input_event(const InputEvent& event) override;

    virtual bool press_esc() override;

    virtual ControlFeat::Feat support_features() const noexcept override { return ControlFeat::NONE; }

    virtual std::pair<int, int> get_screen_res() const noexcept override;

    PlayToolsController& operator=(const PlayToolsController&) = delete;
    PlayToolsController& operator=(PlayToolsController&&) = delete;

    virtual void back_to_home() noexcept override;

    bool release_screencap();

protected:
    AsstCallback m_callback;

    boost::asio::io_context m_context;
    boost::asio::ip::tcp::socket m_socket;

    std::vector<uint8_t> m_screencap_buffer;

    std::string m_address;
    std::pair<int, int> m_screen_size = { 0, 0 };

    enum class ScreencapMethod
    {
        RGBA,
        BGR,
        MacSCK,
    } m_screencap_method = ScreencapMethod::RGBA;

    enum class TouchPhase
    {
        Began = 0,
        Moved = 1,
        Ended = 3,
    };

    // move 的节拍由 swipe 的 move_func 以绝对节拍控制，这里不再内建等待
    bool toucher_down(const Point& p, const int delay = TouchHoldMs);
    bool toucher_move(const Point& p, const int delay = 0);
    bool toucher_up(const Point& p, const int delay = TouchHoldMs);

    bool toucher_wait(long delay);

private:
    std::mutex m_write_mutex;
    template <typename ConstBufferSequence>
    void write_packet(const ConstBufferSequence& buffers);

    unsigned m_minimal_version = 2;
    bool m_multi_touch_opt_in = false;
    uint32_t m_protocol_version = 0;
    std::map<int, Point> m_active_touches;
    std::string m_bundle_id;
    std::array<int16_t, 8> m_frame_rect = { 0, 0, 0, 0, 0, 0, 0, 0 };

    void close();
    bool open();
    bool check_version();
    bool fetch_screen_res();
    bool toucher_commit(TouchPhase phase, const Point& p, int delay, int pointer_id = -1);
    bool release_touches();

    bool screencap_rgba(cv::Mat& image_payload, bool allow_reconnect);
    bool screencap_bgr(cv::Mat& image_payload, bool allow_reconnect);

    bool fetch_frame_rect();
    bool fetch_bundle_id();
    bool init_sck();

#if ASST_WITH_MAC_SCK
    MacSCKHelper m_sck_helper;
#endif // ASST_WITH_MAC_SCK
};
} // namespace asst
