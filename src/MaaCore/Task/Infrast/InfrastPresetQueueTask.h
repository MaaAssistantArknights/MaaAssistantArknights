#pragma once

#include <optional>
#include <string>
#include <vector>

#include "Common/AsstInfrastDef.h"
#include "Common/AsstTypes.h"
#include "MaaUtils/NoWarningCVMat.hpp"
#include "Task/AbstractTask.h"

namespace asst
{
class InfrastPresetQueueTask final : public AbstractTask
{
public:
    InfrastPresetQueueTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~InfrastPresetQueueTask() override = default;

    InfrastPresetQueueTask& set_targets(std::vector<infrast::CustomPresetQueueTarget> targets) noexcept;

protected:
    virtual bool _run() override;
    virtual bool on_run_fails() override;

private:
    struct DialogPage
    {
        std::string facility;
        std::optional<int> explicit_index;
        int room_num = 0;
        int room_total = 0;
        int queue_count = 0;
    };

    std::optional<DialogPage> read_dialog_page() const;
    std::optional<DialogPage> read_dialog_page_with_retry() const;
    std::optional<DialogPage> advance_to_next_room(int current_room_num) const;
    void switch_room_preset(const DialogPage& page, int room_index, int target_queue);
    std::optional<Rect> locate_queue_button(int target_queue, cv::Mat& out_image) const;
    bool is_queue_empty(const cv::Mat& image, const Rect& button_rect) const;
    bool is_button_blue(const cv::Mat& image, const Rect& button_rect) const;
    bool is_queue_already_active(const cv::Mat& image, const Rect& button_rect, std::string_view facility) const;
    void notify_preset_result(std::string_view facility, int index, int preset_queue, std::string_view status);

    std::vector<infrast::CustomPresetQueueTarget> m_targets;
};
} // namespace asst
