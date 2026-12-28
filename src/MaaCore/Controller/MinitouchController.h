#pragma once

#include "AdbController.h"

#include "Config/GeneralConfig.h"

#include <string_view>
#include <thread>

namespace asst
{
class MinitouchController : public AdbController
{
public:
    MinitouchController(const AsstCallback& callback, Assistant* inst, PlatformType type) :
        AdbController(callback, inst, type)
    {
    }

    MinitouchController(const MinitouchController&) = delete;
    MinitouchController(MinitouchController&&) = delete;
    virtual ~MinitouchController();

    virtual bool connect(const std::string& adb_path, const std::string& address, const std::string& config) override;

    virtual void set_swipe_with_pause(bool enable) noexcept override;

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

    virtual ControlFeat::Feat support_features() const noexcept override;

    MinitouchController& operator=(const MinitouchController&) = delete;
    MinitouchController& operator=(MinitouchController&&) = delete;

    virtual void back_to_home() noexcept override;

protected:
    virtual std::optional<std::string> reconnect(const std::string& cmd, int64_t timeout, bool recv_by_socket) override;

    virtual void on_display_rotated() override;

    bool call_and_hup_minitouch();

    bool probe_minitouch();

    // 按当前 m_use_maa_touch 仅推送并授权对应触控后端，不启动任何进程。
    // 冷连时 WSA 窗口还没出现、Task 落在哪个 Display 上未知；这时起后端只会在 Display 0
    // 起一个错屏的进程，等首击再热切换，白白吃掉一次 interactive_shell。
    bool install_touch_backend();
    bool install_minitouch_binary();
    bool install_maatouch_binary();

    // 本地 MaaTouch 资源子目录名（位于 resource/minitouch/<dir>/minitouch），子类可覆盖。
    // 默认 "maatouch" 保持原版 MaaTouch 不受影响；WsaController 覆盖为独立的 "maatouch-wsa-extra"。
    virtual std::string_view maatouch_program_dir() const noexcept { return "maatouch"; }

    // 触控后端（minitouch / MaaTouch）启动时追加的命令行参数，子类可覆盖（如 WSA 追加 displayId）。
    virtual std::string touch_backend_args() const { return {}; }

    // 触控后端最近一次启动的设备回显（含 MaaTouch 的 "inject display id N"），供子类校验能力
    const std::string& touch_backend_report() const noexcept { return m_touch_backend_report; }

    bool touch_backend_alive() const noexcept { return m_minitoucher != nullptr; }

    // 按当前 m_use_maa_touch 选择程序并重启触控后端（目标后端已安装时不重复 push/chmod）
    bool restart_touch_backend();
    // 把 touch_backend_args() 塞进 shell 命令行（落在最外层引号内）
    std::string with_touch_backend_args(std::string cmd) const;

    // 读取设备当前屏幕方向，仅在输出为 0-3 时更新，失败或解析失败时保留旧值
    void read_orientation();

    bool input_to_minitouch(const std::string& cmd);
    void release_minitouch(bool force = false);

    bool use_swipe_with_pause() const noexcept;

    // 触控坐标空间上限（用于边界校验/起点 clamp），默认就是设备分辨率。
    // 子类若注入的是 ｢某个 Display 的绝对像素｣（WSA 副屏 2560x1600 比主屏 2560x1440 更高），
    // 必须覆盖它，否则底部干员卡（y 最大 1517）会被 clamp 到 1439 而拖错位置。
    virtual std::pair<int, int> touch_space_size() const { return { m_width, m_height }; }

    virtual void clear_info() noexcept override;

    bool m_minitouch_available = false;
    // 至少有一个触控后端已 push/chmod 到设备上（Display 归属未知时只有它，没有进程）
    bool m_minitouch_installed = false;
    bool m_minitouch_bin_installed = false;
    bool m_maatouch_bin_installed = false;
    bool m_use_maa_touch = false;
    bool m_swipe_with_pause_enabled = false;
    // 子类若已经把坐标换算成 ｢设备/Display 绝对像素｣（如 WsaController 按 Task bounds 换算），
    // 置位后不再按截图分辨率二次缩放，MaaTouch/Minitouch 收到的坐标即最终注入坐标。
    bool m_use_raw_touch_coordinates = false;

    std::shared_ptr<IOHandler> m_minitouch_handler = nullptr;
    // 触控后端启动时的回显，recorded for capability probing (e.g. MaaTouch displayId)
    std::string m_touch_backend_report;

    class Minitoucher;
    std::unique_ptr<Minitoucher> m_minitoucher = nullptr;

    struct MinitouchProps
    {
        int max_contacts = 0;
        int max_x = 0;
        int max_y = 0;
        int max_pressure = 0;

        double x_scaling = 0;
        double y_scaling = 0;
        int orientation = 0;
    } m_minitouch_props;

    class Minitoucher
    {
    public:
        using InputFunc = std::function<bool(const std::string&)>;

    public:
        Minitoucher(InputFunc func, const MinitouchProps& props) :
            m_input_func(func),
            m_props(props)
        {
        }

        ~Minitoucher() = default;

        // nodiscard! for false return value may indicating *this got replaced in m_input_func
        [[nodiscard]] bool reset() { return m_input_func(reset_cmd()); }

        [[nodiscard]] bool commit() { return m_input_func(commit_cmd()); }

        [[nodiscard]] bool down(int x, int y, int wait_ms = TouchHoldMs, bool with_commit = true, int contact = 0)
        {
            return m_input_func(down_cmd(x, y, wait_ms, with_commit, contact));
        }

        [[nodiscard]] bool move(int x, int y, int wait_ms = SwipeIntervalMs, bool with_commit = true, int contact = 0)
        {
            return m_input_func(move_cmd(x, y, wait_ms, with_commit, contact));
        }

        [[nodiscard]] bool up(int wait_ms = TouchHoldMs, bool with_commit = true, int contact = 0)
        {
            return m_input_func(up_cmd(wait_ms, with_commit, contact));
        }

        [[nodiscard]] bool key_down(int key_code, int wait_ms = TouchHoldMs, bool with_commit = true)
        {
            return m_input_func(key_down_cmd(key_code, wait_ms, with_commit));
        }

        [[nodiscard]] bool key_up(int key_code, int wait_ms = TouchHoldMs, bool with_commit = true)
        {
            return m_input_func(key_up_cmd(key_code, wait_ms, with_commit));
        }

        [[nodiscard]] bool wait(int ms) { return m_input_func(wait_cmd(ms)); }

        void clear() noexcept { m_wait_ms_count = 0; }

        void extra_sleep() { sleep(); }

    private:
        [[nodiscard]] std::string reset_cmd() const noexcept { return "r\n"; }

        [[nodiscard]] std::string commit_cmd() const noexcept { return "c\n"; }
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
        [[nodiscard]] std::string
            down_cmd(int x, int y, int wait_ms = TouchHoldMs, bool with_commit = true, int contact = 0)
        {
            auto [c_x, c_y] = scale(x, y);
            std::string str = std::format("d {} {} {} {}\n", contact, c_x, c_y, m_props.max_pressure);

            if (with_commit) {
                str += commit_cmd();
            }
            if (wait_ms) {
                str += wait_cmd(wait_ms);
            }
            return str;
        }

        [[nodiscard]] std::string
            move_cmd(int x, int y, int wait_ms = SwipeIntervalMs, bool with_commit = true, int contact = 0)
        {
            auto [c_x, c_y] = scale(x, y);
            std::string str = std::format("m {} {} {} {}\n", contact, c_x, c_y, m_props.max_pressure);

            if (with_commit) {
                str += commit_cmd();
            }
            if (wait_ms) {
                str += wait_cmd(wait_ms);
            }
            return str;
        }

        [[nodiscard]] std::string up_cmd(int wait_ms = TouchHoldMs, bool with_commit = true, int contact = 0)
        {
            std::string str = std::format("u {}\n", contact);

            if (with_commit) {
                str += commit_cmd();
            }
            if (wait_ms) {
                str += wait_cmd(wait_ms);
            }
            return str;
        }

        [[nodiscard]] std::string key_down_cmd(int key_code, int wait_ms = TouchHoldMs, bool with_commit = true)
        {
            std::string str = std::format("k {} d\n", key_code);

            if (with_commit) {
                str += commit_cmd();
            }
            if (wait_ms) {
                str += wait_cmd(wait_ms);
            }
            return str;
        }

        [[nodiscard]] std::string key_up_cmd(int key_code, int wait_ms = TouchHoldMs, bool with_commit = true)
        {
            std::string str = std::format("k {} u\n", key_code);

            if (with_commit) {
                str += commit_cmd();
            }
            if (wait_ms) {
                str += wait_cmd(wait_ms);
            }
            return str;
        }

        [[nodiscard]] std::string wait_cmd(int ms)
        {
            m_wait_ms_count += ms;
            return std::format("w {}\n", ms);
        }
#ifdef _MSC_VER
#pragma warning(pop)
#endif
        void sleep()
        {
            using namespace std::chrono_literals;
            std::this_thread::sleep_for(m_wait_ms_count * 1ms);
            m_wait_ms_count = 0;
        }

    private:
        Point scale(int x, int y) const noexcept
        {
            switch (m_props.orientation) {
            case 0:
            default:
                return {
                    static_cast<int>(x * m_props.x_scaling),
                    static_cast<int>(y * m_props.y_scaling),
                };
            case 1:
                return {
                    m_props.max_y - static_cast<int>(y * m_props.y_scaling),
                    static_cast<int>(x * m_props.x_scaling),
                };
            case 2:
                return {
                    m_props.max_x - static_cast<int>(x * m_props.x_scaling),
                    m_props.max_y - static_cast<int>(y * m_props.y_scaling),
                };
            case 3:
                return {
                    static_cast<int>(y * m_props.y_scaling),
                    m_props.max_x - static_cast<int>(x * m_props.x_scaling),
                };
            }
        }

        const std::function<bool(const std::string&)> m_input_func = nullptr;
        const MinitouchProps& m_props;
        int m_wait_ms_count = 0;
    };
};
} // namespace asst
