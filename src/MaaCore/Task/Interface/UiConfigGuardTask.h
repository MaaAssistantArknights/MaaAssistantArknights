#pragma once
#include "Task/InterfaceTask.h"

namespace asst
{
// 界面配置保护：
// save    —— 记下当前界面配置的主题名与 ｢随机轮换｣ 开关状态，并关闭随机轮换，
//            避免运行中途配置轮换、MAA 切日间主题时改坏其他配置；
// restore —— 把主题切回记下的主题名，并按需重新打开随机轮换。
// 记录优先存在实例 Status 中；params 里的 theme / random 作为上一轮未恢复时 GUI 持久化下来的兜底值。
class UiConfigGuardTask final : public InterfaceTask
{
public:
    inline static constexpr std::string_view TaskType = "UiConfigGuard";

    UiConfigGuardTask(const AsstCallback& callback, Assistant* inst);
    virtual ~UiConfigGuardTask() override = default;

    virtual bool set_params(const json::value& params) override;
    virtual bool run() override;

private:
    enum class Mode
    {
        Save,
        Restore,
    };

    bool save();
    bool restore();

    // 空串视为未记录（恢复成功后会写回空串）
    std::optional<std::string> get_saved(const std::string& key) const;

    bool open_side_panel();
    std::string read_theme_name();
    bool open_config_page();
    std::optional<bool> is_random_on();
    bool set_random(bool on);
    bool return_home();

    // 用 properties 而不是 str/number：后两者在每轮任务开始时会被清空，而保存与恢复分属同一轮里的不同任务，
    // 中途停止时也希望下一轮还能拿到上次记下的值
    inline static const std::string ThemeKey = "UiConfigGuard.Theme";
    inline static const std::string RandomKey = "UiConfigGuard.Random";

    // ｢随机轮换｣ 开关开启时为亮蓝色（OpenCV HSV 色相约 99~100），关闭时为灰色
    static constexpr int RandomOnHueLow = 95;
    static constexpr int RandomOnHueHigh = 105;
    static constexpr int RandomOnSatLow = 150;
    static constexpr int RandomOnValLow = 150;
    static constexpr double RandomOnRatioThreshold = 0.15;

    // 主题名识别的最低置信度，用于滤掉缩略图里零碎图形被误识别成的单字
    static constexpr double ThemeNameMinScore = 0.8;

    Mode m_mode = Mode::Save;
    std::string m_fallback_theme;
    std::optional<bool> m_fallback_random;
};
}
