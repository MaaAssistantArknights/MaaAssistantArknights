#pragma once

#include "Vision/VisionHelper.h"

namespace asst
{
class InfrastAssistantAnalyzer : public VisionHelper
{
public:
    using VisionHelper::VisionHelper;

    struct Card
    {
        int x;
        int bottom;
        int rarity;
        bool selected;
    };

    bool is_descending() const;
    int empty_slots() const;
    std::vector<Card> cards() const;
    std::optional<int> trust(const Card& card) const;
    std::string selected_name() const;

private:
    static int read_stars(const cv::Mat& mask);
};
}
