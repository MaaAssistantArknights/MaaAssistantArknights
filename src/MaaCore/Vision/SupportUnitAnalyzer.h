#pragma once

#include "Vision/MultiMatcher.h"
#include "Vision/VisionHelper.h"

namespace asst
{
/// 按底栏 Flag 定位助战卡片，并识别名称、精英化与等级。
/// 普通助战与肉鸽共用 SupportListAnalyzer-* 任务（含 Flag ROI）；场景若再分叉再拆任务。
class SupportUnitAnalyzer
{
public:
    struct Card
    {
        Rect flag_rect;
        std::string flag_templ_name;
        std::string name;
        Rect name_rect;
        int elite = 0;
        int level = 0;
        bool is_friend = false;
    };

    [[nodiscard]] static MultiMatcher::ResultsVecOpt match_flags(const cv::Mat& image);

    [[nodiscard]] static std::vector<Card> analyze_cards(const cv::Mat& image);

    [[nodiscard]] static std::optional<int> get_suffix_num(const std::string& s, char delimiter = '-');

private:
    [[nodiscard]] static std::optional<std::string> recognize_name(const cv::Mat& image, const Rect& flag_rect);
    [[nodiscard]] static std::optional<int> recognize_elite(const cv::Mat& image, const Rect& flag_rect);
    [[nodiscard]] static std::optional<int> recognize_level(const cv::Mat& image, const Rect& flag_rect);
};
}
