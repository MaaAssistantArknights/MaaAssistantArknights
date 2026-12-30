#include "InfrastAssistantAnalyzer.h"

#include <charconv>

#include "Config/TaskData.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/Logger.hpp"
#include "Vision/MultiMatcher.h"
#include "Vision/RegionOCRer.h"

using namespace asst;

bool InfrastAssistantAnalyzer::is_descending() const
{
    if (m_image.empty() || m_image.cols < 1280 || m_image.rows < 720) {
        return false;
    }
    // 信赖度下方蓝色箭头的下端尖角。
    cv::Mat hsv, blue;
    cv::cvtColor(m_image(cv::Rect(1046, 49, 6, 4)), hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(92, 130, 160), cv::Scalar(108, 255, 255), blue);
    return cv::countNonZero(blue) >= 5;
}

int InfrastAssistantAnalyzer::empty_slots() const
{
    if (m_image.empty() || m_image.cols < 1280 || m_image.rows < 720) {
        return 5;
    }
    int count = 0;
    // 副手总览空位中央的白色加号。检查横竖笔画和周围留白，避开浅色立绘。
    for (const cv::Point center :
         { cv::Point(423, 203), cv::Point(183, 501), cv::Point(343, 501), cv::Point(504, 501), cv::Point(664, 501) }) {
        cv::Mat white;
        cv::inRange(
            m_image(cv::Rect(center.x - 28, center.y - 28, 56, 56)),
            cv::Scalar::all(210),
            cv::Scalar::all(255),
            white);
        if (cv::countNonZero(white.row(28)) > 40 && cv::countNonZero(white.col(28)) > 40 &&
            cv::countNonZero(white) < 750) {
            ++count;
        }
    }
    return count;
}

int InfrastAssistantAnalyzer::read_stars(const cv::Mat& mask)
{
    // 游戏的星尖朝右。在二值图上匹配单颗星，避免依赖干员背景和皮肤。
    static const cv::Mat star = [] {
        cv::Mat shape(12, 11, CV_8U, cv::Scalar(0));
        const std::vector<cv::Point> vertices = { { 6, 0 }, { 7, 4 }, { 10, 6 }, { 7, 7 }, { 7, 11 },
                                                  { 4, 8 }, { 0, 9 }, { 2, 6 },  { 0, 2 }, { 4, 3 } };
        cv::fillPoly(shape, vertices, cv::Scalar(255));
        return shape;
    }();
    cv::Mat scores;
    cv::matchTemplate(mask, star, scores, cv::TM_CCORR_NORMED);
    int count = 0;
    for (; count < 6; ++count) {
        double score = 0;
        cv::minMaxLoc(scores.colRange(count * 11, count * 11 + 10), nullptr, &score);
        if (score < 0.65) {
            break;
        }
    }
    return count;
}

std::vector<InfrastAssistantAnalyzer::Card> InfrastAssistantAnalyzer::cards() const
{
    std::vector<Card> result;
    if (m_image.empty() || m_image.cols < 1280 || m_image.rows < 720) {
        return result;
    }
    // 与快速编队共用信赖图标。副手页有六列，选中时图标会被蓝色蒙层覆盖。
    MultiMatcher matcher(m_image);
    matcher.set_task_info("BattleQuickFormationTrustIcon");
    matcher.set_roi({ 360, 280, 920, 360 });
    matcher.set_threshold(0.74);
    auto icons = matcher.analyze();
    if (!icons) {
        return result;
    }
    sort_by_vertical_(*icons);
    cv::Mat hsv;
    cv::cvtColor(m_image, hsv, cv::COLOR_BGR2HSV);
    for (const auto& icon : *icons) {
        const int x = icon.rect.x + 11;
        const int bottom = icon.rect.y + 27;
        if (x + 126 > m_image.cols) {
            continue;
        }
        cv::Mat yellow, blue;
        cv::inRange(
            hsv(cv::Rect(x + 33, bottom - 253, 77, 21)),
            cv::Scalar(21, 135, 175),
            cv::Scalar(32, 255, 255),
            yellow);
        cv::inRange(
            hsv(cv::Rect(x + 8, bottom - 264, 100, 6)),
            cv::Scalar(92, 130, 160),
            cv::Scalar(108, 255, 255),
            blue);
        result.push_back({ x, bottom, read_stars(yellow), cv::countNonZero(blue) > 200 });
    }
    return result;
}

std::optional<int> InfrastAssistantAnalyzer::trust(const Card& card) const
{
    RegionOCRer analyzer(m_image, Rect(card.x + 33, card.bottom - 28, 58, 22));
    analyzer.set_bin_threshold(155);
    const auto result = analyzer.analyze();
    if (!result) {
        return std::nullopt;
    }
    const auto& text = result->text;
    int value = 0;
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc() || value < 0 || value > 200 ||
        (end != text.data() + text.size() && (*end != '%' || end + 1 != text.data() + text.size()))) {
        LogWarn << __FUNCTION__ << "Invalid trust" << text;
        return std::nullopt;
    }
    return value;
}

std::string InfrastAssistantAnalyzer::selected_name() const
{
    RegionOCRer analyzer(m_image, Rect(14, 104, 235, 36));
    const auto& replace = Task.get<OcrTaskInfo>("CharsNameOcrReplace");
    analyzer.set_replace(replace->replace_map, replace->replace_full);
    analyzer.set_bin_threshold(0, 135);
    if (auto result = analyzer.analyze()) {
        return result->text;
    }
    return {};
}
