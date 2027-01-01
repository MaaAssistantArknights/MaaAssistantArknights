#pragma once
#include "Common/AsstTypes.h"
#include "MaaUtils/NoWarningCVMat.hpp"
#include "Task/AbstractTaskPlugin.h"

namespace asst
{
struct SanityResult
{
    int current = 0; // 当前理智
    int max = 0;     // 最大理智
};

struct FightSeriesListItem
{
public:
    enum class Status
    {
        Unknown = 0,      // 0 - 未知
        Available = 1,    // 1 - 可用
        NeedMedicine = 2, // 2 - 需要药品
        NeedStone = 3,    // 3 - 需要源石
    };

    int times = 0;                   // 代理倍率
    asst::Rect rect;                 // 点击区域
    Status status = Status::Unknown; // 是否可用
};

class FightTimesTaskPlugin : public AbstractTaskPlugin
{
public:
    using AbstractTaskPlugin::AbstractTaskPlugin;
    virtual ~FightTimesTaskPlugin() override = default;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;

    void set_series(int series) { m_series = series; }

    void set_min_series(int min_series) { m_min_series = min_series; }

    void set_fight_times(int times) { m_fight_times_max = times; }

    void finish_fight() { m_fight_times += m_series_current; }

    void set_has_used_medicine() { m_has_used_medicine = true; }

    // 本次任务实际使用药/石后，后续轮次持续放行最小倍率检查
    void set_min_series_bypass() { m_min_series_bypass = true; }

    // 新的一次作战任务开始时重置
    void reset_min_series_bypass() { m_min_series_bypass = false; }

    // 识别 当前理智/最大理智
    static std::optional<asst::SanityResult> analyze_sanity_remain(const cv::Mat& image);
    // 识别 代理倍率
    static std::optional<int> analyze_stage_series(const cv::Mat& image);
    // 识别 理智消耗
    static std::optional<int> analyze_sanity_cost(const cv::Mat& image);
    // 识别 倍率列表
    static std::vector<asst::FightSeriesListItem> analyze_series_list(const cv::Mat& image);
    // 识别 倍率列表
    static std::vector<asst::FightSeriesListItem> analyze_series_list_new(const cv::Mat& image);

protected:
    virtual bool _run() override;

private:
    bool open_series_list(const cv::Mat& image = cv::Mat());
    void close_series_list(const cv::Mat& image = cv::Mat());
    // 计算并调整连续代理倍率; 返回是否修改了次数
    std::optional<int> change_series(int sanity_current, int sanity_cost, int series);
    // 计算并调整连续代理倍率; 返回调整到的次数
    std::optional<int> change_series_new(int sanity_current, int sanity_cost, int series);
    // 选择代理倍率, available_only: 是否选择当前可用的次数; 返回调整到的次数
    std::optional<int> select_series(bool available_only);
    // 选择代理倍率, available_only: 是否选择当前可用的次数; 返回调整到的次数
    std::optional<int> select_series_new(bool available_only);
    // 选择指定代理倍率
    bool select_series(int times);
    // 选择指定代理倍率
    bool select_series_new(int times);
    // AUTO 选到的倍率低于最小倍率时，正常结束本次理智作战
    bool finish_by_min_series(int series, json::value& fight);
    // 到达 StartButton2 时，按本轮是否实际用药/碎石复核最小倍率
    bool check_min_series_before_start();

    mutable int m_fight_times = 0;                    // 已战斗次数
    int m_fight_times_max = INT_MAX;                  // 最大战斗次数
    int m_series = -1;                                // 代理倍率
    int m_min_series = 1;                             // 最小代理倍率
    int m_series_current = 1;                         // 当前代理倍率
    const int m_series_max = 10;                      // 最大代理倍率
    mutable bool m_check_min_series_at_start = false; // 已在 StartButton2 前等待复核最小倍率
    mutable bool m_has_used_medicine = false;         // 是否使用过药品
    mutable bool m_min_series_bypass = false;         // 本次任务实际用药/碎石后持续放行最小倍率检查
    mutable bool m_is_medicine_exhausted = false;     // 是否药品、石头用完
};
}
