#pragma once

#include <optional>
#include <unordered_set>

#include "Task/AbstractTaskPlugin.h"

namespace asst
{
class InfrastFacilityRotationTaskPlugin final : public AbstractTaskPlugin
{
public:
    using AbstractTaskPlugin::AbstractTaskPlugin;

    virtual bool verify(AsstMsg msg, const json::value& details) const override;
    void set_facilities(const std::vector<std::string>& facilities);

private:
    virtual bool _run() override;

    cv::Mat wait_for_rotation() const;
    void report_rotation(std::string& pending_facility);
    static std::string identify_facility(
        const cv::Mat& image,
        int center_y,
        const MatchTaskInfo& level,
        const MatchTaskPtr& icon_task);
    static std::optional<int> measure_shift(const cv::Mat& before, const cv::Mat& after, const MatchTaskInfo& task);

    std::unordered_set<std::string> m_facilities;
};
}
