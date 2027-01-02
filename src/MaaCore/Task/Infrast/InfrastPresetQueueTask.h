#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Common/AsstInfrastDef.h"
#include "Common/AsstTypes.h"
#include "MaaUtils/NoWarningCVMat.hpp"
#include "Task/AbstractTask.h"

namespace asst::infrast_preset
{
inline constexpr std::array<std::string_view, 7> SupportedFacilities = {
    "Control", "Reception", "Mfg", "Trade", "Power", "Office", "Recycle",
};

// 弹窗内 5 个干员槽的水平坐标（1280x720，宽 100、间距 11，全设施左对齐）
inline constexpr std::array<int, 5> SlotLeftX = { 462, 573, 684, 795, 906 };
inline constexpr int SlotWidth = 100;
inline constexpr int SlotHeight = 100;
inline constexpr int CurrentRowSlotTopY = 170;
// 按钮模板顶边到同行干员槽顶边与卡片顶边的垂直偏移
inline constexpr int ButtonToSlotTopOffsetY = 30;
inline constexpr int ButtonToCardTopOffsetY = 43;
inline constexpr int MaxRoomTotalGuard = 30;

struct DialogPage
{
    // 空串表示游戏新增的未知工作区设施（顶栏未命中任何已知标题词表）
    std::string facility;
    std::string raw_title;
    std::optional<int> explicit_index;
    infrast::RoomProduct product = infrast::RoomProduct::Unknown;
    int room_num = 0;
    int room_total = 0;
    int queue_count = 0;
};

int facility_slot_capacity(std::string_view facility);
bool is_single_room_facility(std::string_view facility);
Rect clamp_rect(const Rect& rect, const cv::Mat& image);
bool enter_preset_dialog(AbstractTask& task, bool allow_add_queue);
std::optional<DialogPage> read_dialog_page(AbstractTask& task);
std::optional<DialogPage> read_dialog_page_with_retry(AbstractTask& task);
std::optional<DialogPage> advance_to_next_room(AbstractTask& task, int current_room_num);
bool rewind_to_first_room(AbstractTask& task, DialogPage& current_page);
std::optional<Rect>
    locate_queue_button(AbstractTask& task, int target_queue, cv::Mat& out_image, bool allow_scroll_up = false);
} // namespace asst::infrast_preset

namespace asst
{
class InfrastPresetQueueTask final : public AbstractTask
{
public:
    InfrastPresetQueueTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~InfrastPresetQueueTask() override = default;

    InfrastPresetQueueTask& set_targets(std::vector<infrast::CustomPresetQueueTarget> targets) noexcept;
    InfrastPresetQueueTask& set_task_data(std::shared_ptr<infrast::TaskData> data) noexcept;

protected:
    virtual bool _run() override;
    virtual bool on_run_fails() override;

private:
    void switch_room_preset(const infrast_preset::DialogPage& page, int room_index, int target_queue);
    bool is_queue_empty(const cv::Mat& image, const Rect& button_rect) const;
    bool is_button_blue(const cv::Mat& image, const Rect& button_rect) const;
    bool is_queue_already_active(const cv::Mat& image, const Rect& button_rect, std::string_view facility) const;
    void notify_preset_result(std::string_view facility, int index, int preset_queue, std::string_view status);

    std::vector<infrast::CustomPresetQueueTarget> m_targets;
    std::shared_ptr<infrast::TaskData> m_task_data;
};
} // namespace asst
