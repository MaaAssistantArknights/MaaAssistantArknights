#pragma once

#include <memory>
#include <random>

#include "ControllerAPI.h"

#include "Common/AsstMsg.h"

namespace asst
{
class ControlScaleProxy
{
public:
    using ProxyCallback = std::function<void(const json::object&)>;

public:
    ControlScaleProxy(
        std::shared_ptr<ControllerAPI> controller,
        ControllerType controller_type,
        ProxyCallback proxy_callback);
    ~ControlScaleProxy() = default;

    ControlScaleProxy(const ControlScaleProxy&) = delete;
    ControlScaleProxy(ControlScaleProxy&&) = delete;

    bool click(const Point& p);
    bool click(const Rect& rect);

    bool input(const std::string text);

    bool swipe(
        const Point& p1,
        const Point& p2,
        int duration = 0,
        SwipeExtraDirection extra_swipe = SwipeExtraDirection::None,
        double slope_in = 1,
        double slope_out = 1,
        bool with_pause = false,
        bool high_resolution_swipe_fix = false);
    bool swipe(
        const Rect& r1,
        const Rect& r2,
        int duration = 0,
        SwipeExtraDirection extra_swipe = SwipeExtraDirection::None,
        double slope_in = 1,
        double slope_out = 1,
        bool with_pause = false,
        bool high_resolution_swipe_fix = false);

    bool inject_input_event(InputEvent event);

    std::pair<int, int> get_scale_size() const noexcept;

    // 控制器上报的画面分辨率变化后（WSA 自动 16:9 校正会改变窗口/内容尺寸），
    // 重新计算坐标缩放；返回是否发生了变化。
    bool refresh_screen_res();

private:
    Point rand_point_in_rect(const Rect& rect);

    void callback(const json::object& details);

    // strict = true 时与构造期行为一致（低分辨率/非 16:9 直接抛错）；运行期刷新用 false
    void update_scale(int width, int height, bool strict);

    std::shared_ptr<ControllerAPI> m_controller;
    ControllerType m_controller_type = ControllerType::Minitouch;
    ProxyCallback m_callback = nullptr;

    std::mt19937 m_rand_engine;

    std::pair<int, int> m_screen_res = { 0, 0 };
    std::pair<int, int> m_scale_size = { WindowWidthDefault, WindowHeightDefault };
    double m_control_scale = 1.0;
};
}
