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
    const auto task = Task.get("InfrastAssistantTrustSort");
    if (!task || task->special_params.size() != 10) {
        return false;
    }
    const auto& params = task->special_params;
    const cv::Rect arrow(params[0], params[1], params[2], params[3]);
    if (arrow.empty() || (arrow & cv::Rect(cv::Point(), m_image.size())) != arrow) {
        return false;
    }
    cv::Mat hsv, blue;
    cv::cvtColor(m_image(arrow), hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(params[4], params[5], params[6]), cv::Scalar(params[7], params[8], params[9]), blue);
    return cv::countNonZero(blue) >= 5;
}

std::optional<InfrastAssistantAnalyzer::EmptySlots> InfrastAssistantAnalyzer::empty_slots() const
{
    EmptySlots empty;
    const auto task = Task.get("InfrastAssistantEmptySlots");
    if (!task || task->special_params.size() != empty.size() * 2) {
        return std::nullopt;
    }
    const auto& centers = task->special_params;
    // 副手总览空位中央的白色加号。检查横竖笔画和周围留白，避开浅色立绘。
    for (size_t i = 0; i < empty.size(); ++i) {
        const cv::Point center(centers[2 * i], centers[2 * i + 1]);
        if (center.x < 28 || center.y < 28 || center.x > m_image.cols - 28 || center.y > m_image.rows - 28) {
            return std::nullopt;
        }
        cv::Mat white;
        cv::inRange(
            m_image(cv::Rect(center.x - 28, center.y - 28, 56, 56)),
            cv::Scalar::all(210),
            cv::Scalar::all(255),
            white);
        if (cv::countNonZero(white.row(28)) > 40 && cv::countNonZero(white.col(28)) > 40 &&
            cv::countNonZero(white) < 750) {
            empty.set(i);
        }
    }
    return empty;
}

int InfrastAssistantAnalyzer::read_stars(const cv::Mat& mask, double threshold)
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
        if (score < threshold) {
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
    const auto task = Task.get("InfrastAssistantTrustIcon");
    const auto sort = Task.get("InfrastAssistantTrustSort");
    if (!task || !sort || task->special_params.size() != 7 || sort->special_params.size() != 10) {
        return result;
    }
    const auto& stars = task->special_params;
    const auto& highlight = sort->special_params;
    matcher.set_task_info(task);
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
        if (bottom < 264 || bottom > m_image.rows || x + 126 > m_image.cols) {
            continue;
        }
        cv::Mat yellow, blue;
        cv::inRange(
            hsv(cv::Rect(x + 33, bottom - 253, 77, 21)),
            cv::Scalar(stars[0], stars[1], stars[2]),
            cv::Scalar(stars[3], stars[4], stars[5]),
            yellow);
        cv::inRange(
            hsv(cv::Rect(x + 8, bottom - 264, 100, 6)),
            cv::Scalar(highlight[4], highlight[5], highlight[6]),
            cv::Scalar(highlight[7], highlight[8], highlight[9]),
            blue);
        result.push_back({ x, bottom, read_stars(yellow, stars[6] / 100.0), cv::countNonZero(blue) > 200 });
    }
    return result;
}

std::optional<int> InfrastAssistantAnalyzer::trust(const Card& card) const
{
    RegionOCRer analyzer(m_image, Rect(card.x + 33, card.bottom - 28, 58, 22));
    const auto task = Task.get("InfrastAssistantSelectedName");
    if (!task || task->special_params.size() != 2) {
        return std::nullopt;
    }
    analyzer.set_bin_threshold(task->special_params[1]);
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
    const auto replace = Task.get<OcrTaskInfo>("InfrastAssistantSelectedName");
    if (!replace || replace->special_params.size() != 2) {
        return {};
    }
    RegionOCRer analyzer(m_image, replace->roi);
    analyzer.set_replace(replace->replace_map, replace->replace_full);
    analyzer.set_bin_threshold(0, replace->special_params[0]);
    if (auto result = analyzer.analyze()) {
        return result->text;
    }
    return {};
}
