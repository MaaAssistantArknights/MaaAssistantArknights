#pragma once

#include <cmath>

#include "Common/AsstTypes.h"

namespace asst
{
// Task resources describe rectangles in the 1280-wide reference frame.
// Detected rectangles are already in analysis pixels and must not be scaled again.
inline Rect map_reference_rect(Rect rect, int analysis_width)
{
    if (analysis_width == WindowWidthDefault || rect.empty()) {
        return rect;
    }
    const auto project = [analysis_width](int x) {
        return static_cast<int>(std::lround(static_cast<double>(x) * analysis_width / WindowWidthDefault));
    };
    const int right = project(rect.x + rect.width);
    rect.x = project(rect.x);
    rect.width = right - rect.x;
    return rect;
}
}
