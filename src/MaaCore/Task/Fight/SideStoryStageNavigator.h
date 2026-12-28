#pragma once

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Common/AsstTypes.h"
#include "Task/AbstractTask.h"

namespace cv
{
class Mat;
}

namespace asst
{
class SideStoryStageNavigator final : public AbstractTask
{
public:
    enum class SelectResult
    {
        Selected,
        NotFound,
        Failed,
    };

    using AbstractTask::AbstractTask;
    virtual ~SideStoryStageNavigator() noexcept override = default;

    /// <summary>
    /// 按活动关卡序号递增规律执行定向寻关（同时支持 OCR 与模板匹配分支）。
    /// </summary>
    /// <param name="prefix">活动两字母前缀（大写），如 "AS"、"IS"、"TD"</param>
    /// <param name="target_index">目标关卡序号（>= 1）</param>
    /// <param name="fallback_on_boundary_absent">确认已抵地图边界且目标在边界之外时，是否仍回落语义全扫</param>
    SelectResult select(const std::string& prefix, int target_index, bool fallback_on_boundary_absent);
    bool close_stage_detail(const std::string& prefix);

protected:
    virtual bool _run() override { return false; }

private:
    enum class SwipeDirection
    {
        None,
        Prev,
        Next,
    };

    enum class ClickVerifyResult
    {
        Selected,
        NotOpened,
        WrongDetail,
        Failed,
    };

    struct VisibleStage
    {
        int index = 0;
        Rect rect;
        double score = 0.0;
    };

    struct FrameProbeResult
    {
        std::optional<Rect> target_rect;
        std::vector<VisibleStage> visible_stages;
    };

    FrameProbeResult probe_frame(
        const cv::Mat& image,
        const std::string& prefix,
        int target_index,
        const std::string& stage_code,
        const std::shared_ptr<OcrTaskInfo>& ocr_task,
        const std::shared_ptr<MatchTaskInfo>& match_task,
        const std::string& target_templ_path,
        const std::vector<std::pair<int, std::string>>& stage_templates,
        bool collect_direction_hints);

    ClickVerifyResult click_and_verify(
        const std::string& prefix,
        const Rect& raw_rect,
        const Rect& rect_move,
        const std::string& stage_code,
        const std::shared_ptr<OcrTaskInfo>& clicked_correct_task);

    bool exec_semantic_swipe(const TaskConstPtr& swipe_task, bool half_step, bool fast_mode);

    SelectResult fallback_full_scan(
        const std::string& prefix,
        int target_index,
        const std::string& stage_code,
        const TaskConstPtr& prev_swipe_task,
        const TaskConstPtr& next_swipe_task,
        const std::shared_ptr<OcrTaskInfo>& ocr_task,
        const std::shared_ptr<MatchTaskInfo>& match_task,
        const std::string& target_templ_path,
        const std::vector<std::pair<int, std::string>>& stage_templates,
        const Rect& click_rect_move,
        const std::shared_ptr<OcrTaskInfo>& clicked_correct_task);
};
} // namespace asst
