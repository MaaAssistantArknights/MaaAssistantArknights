#include "InfrastPresetQueueTask.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>
#include <set>
#include <unordered_map>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/MultiMatcher.h"
#include "Vision/OCRer.h"

namespace asst::infrast_preset
{
// 对应 tasks.json 中 InfrastPresetRoomTitle.text 的固定顺序
constexpr std::array<std::string_view, 7> TitleOrderFacilities = {
    "Control", "Reception", "Mfg", "Trade", "Power", "Office", "Recycle",
};

// 弹窗内 5 个干员槽的水平坐标（1280x720，宽 100、间距 11，全设施左对齐）
constexpr std::array<int, 5> SlotLeftX = { 462, 573, 684, 795, 906 };
constexpr int SlotWidth = 100;
constexpr int SlotHeight = 100;
constexpr int CurrentRowSlotTopY = 170;
// 按钮模板顶边到同行干员槽顶边的垂直偏移（按钮模板中心在卡片垂直居中）
constexpr int ButtonToSlotTopOffsetY = 30;
constexpr int ButtonToCardTopOffsetY = 43;

constexpr double BlueButtonMinRatio = 0.30;
constexpr double ActiveSlotMatchThreshold = 0.78;
constexpr int MaxPageReadRetries = 3;
constexpr int MaxRoomTotalGuard = 20;

int facility_slot_capacity(std::string_view facility)
{
    if (facility == "Control") {
        return 5;
    }
    if (facility == "Mfg" || facility == "Trade") {
        return 3;
    }
    if (facility == "Reception" || facility == "Recycle") {
        return 2;
    }
    return 1;
}

bool is_single_room_facility(std::string_view facility)
{
    return facility == "Control" || facility == "Reception" || facility == "Office" || facility == "Recycle";
}

std::string strip_whitespace(std::string text)
{
    std::erase_if(text, [](unsigned char ch) { return std::isspace(ch) != 0; });
    return text;
}

std::optional<std::pair<int, int>> parse_ratio_numbers(const std::string& text)
{
    static const std::regex RatioRegex(R"((\d+)\s*/\s*(\d+))");
    std::smatch match;
    if (!std::regex_search(text, match, RatioRegex)) {
        return std::nullopt;
    }
    try {
        return std::make_pair(std::stoi(match[1].str()), std::stoi(match[2].str()));
    }
    catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<int> extract_queue_digit(const std::string& text)
{
    for (auto it = text.rbegin(); it != text.rend(); ++it) {
        if (*it >= '1' && *it <= '3') {
            return *it - '0';
        }
    }
    return std::nullopt;
}

Rect clamp_rect(const Rect& rect, const cv::Mat& image)
{
    const int x1 = std::clamp(rect.x, 0, image.cols);
    const int y1 = std::clamp(rect.y, 0, image.rows);
    const int x2 = std::clamp(rect.x + rect.width, x1, image.cols);
    const int y2 = std::clamp(rect.y + rect.height, y1, image.rows);
    return Rect(x1, y1, x2 - x1, y2 - y1);
}

bool is_slot_visually_empty(const cv::Mat& image, int slot_x, int slot_y)
{
    // 空的当前进驻槽位为暗灰底色（或带细斜线），像素方差远低于干员立绘头像
    const Rect inner = clamp_rect(Rect(slot_x + 12, slot_y + 12, SlotWidth - 24, SlotHeight - 24), image);
    if (inner.width < 20 || inner.height < 20) {
        return true;
    }
    cv::Scalar mean, stddev;
    cv::meanStdDev(make_roi(image, inner), mean, stddev);
    const double max_std = std::max({ stddev[0], stddev[1], stddev[2] });
    return max_std < 18.0;
}

double match_slot_patch(const cv::Mat& image, int q_slot_x, int q_slot_y, int cur_slot_x)
{
    const Rect tmpl_rect =
        clamp_rect(Rect(cur_slot_x + 6, CurrentRowSlotTopY + 6, SlotWidth - 12, SlotHeight - 12), image);
    const Rect search_rect = clamp_rect(Rect(q_slot_x, q_slot_y - 6, SlotWidth, SlotHeight + 12), image);
    if (tmpl_rect.width <= 0 || tmpl_rect.height <= 0 || search_rect.width < tmpl_rect.width ||
        search_rect.height < tmpl_rect.height) {
        return 0.0;
    }
    cv::Mat res;
    cv::matchTemplate(make_roi(image, search_rect), make_roi(image, tmpl_rect), res, cv::TM_CCOEFF_NORMED);
    double max_val = 0.0;
    cv::minMaxLoc(res, nullptr, &max_val);
    return max_val;
}
} // namespace asst::infrast_preset

asst::InfrastPresetQueueTask::InfrastPresetQueueTask(
    const AsstCallback& callback,
    Assistant* inst,
    std::string_view task_chain) :
    AbstractTask(callback, inst, task_chain)
{
}

asst::InfrastPresetQueueTask&
    asst::InfrastPresetQueueTask::set_targets(std::vector<infrast::CustomPresetQueueTarget> targets) noexcept
{
    m_targets = std::move(targets);
    return *this;
}

bool asst::InfrastPresetQueueTask::_run()
{
    LogTraceFunction;

    if (m_targets.empty()) {
        return true;
    }

    // 兼容从基建主界面、进驻总览或已打开的编辑队列弹窗三种起点切入
    if (!ProcessTask(*this, { "InfrastPresetDialogFlag", "InfrastPresetOpenEdit", "InfrastPresetEnterOverview" })
             .run()) {
        LogError << __FUNCTION__ << "failed to enter preset queue dialog";
        return false;
    }
    sleep(300);

    std::map<std::pair<std::string, int>, int> remaining;
    for (const auto& target : m_targets) {
        remaining[{ target.facility, target.index }] = target.preset_queue;
    }

    std::unordered_map<std::string, int> seen_facility_counts;
    std::set<int> visited_room_nums;

    std::optional<DialogPage> current_page = read_dialog_page_with_retry();
    for (int step = 0; step < infrast_preset::MaxRoomTotalGuard && !remaining.empty(); ++step) {
        if (need_exit()) {
            return false;
        }

        if (!current_page) {
            LogError << __FUNCTION__ << "failed to recognize preset dialog page at step" << step;
            return false;
        }
        const DialogPage page = *current_page;

        if (visited_room_nums.contains(page.room_num)) {
            LogInfo << __FUNCTION__ << "wrapped around to visited room" << page.room_num;
            break;
        }
        visited_room_nums.insert(page.room_num);

        int room_index = 0;
        if (!infrast_preset::is_single_room_facility(page.facility)) {
            const int sequential_index = seen_facility_counts[page.facility];
            room_index = page.explicit_index.value_or(sequential_index);
            seen_facility_counts[page.facility] = std::max(sequential_index + 1, room_index + 1);
        }

        LogInfo << __FUNCTION__ << "room" << page.room_num << "/" << page.room_total << page.facility << room_index
                << "queues" << page.queue_count;

        const auto key = std::make_pair(page.facility, room_index);
        if (auto iter = remaining.find(key); iter != remaining.end()) {
            const int target_queue = iter->second;
            switch_room_preset(page, room_index, target_queue);
            remaining.erase(iter);
            if (remaining.empty()) {
                break;
            }
        }

        if (static_cast<int>(visited_room_nums.size()) >= page.room_total) {
            break;
        }

        current_page = advance_to_next_room(page.room_num);
        if (!current_page) {
            LogWarn << __FUNCTION__ << "failed to advance past room" << page.room_num;
            break;
        }
    }

    for (const auto& [key, target_queue] : remaining) {
        LogWarn << __FUNCTION__ << "preset target room not found:" << key.first << key.second << "queue"
                << target_queue;
        notify_preset_result(key.first, key.second, target_queue, "room_not_found");
    }

    if (!ProcessTask(*this, { "InfrastPresetCloseDialog" }).run()) {
        LogWarn << __FUNCTION__ << "close preset dialog chain failed, fallback recovery";
        on_run_fails();
    }

    return true;
}

bool asst::InfrastPresetQueueTask::on_run_fails()
{
    LogTraceFunction;

    if (ProcessTask(*this, { "InfrastPresetDialogFlag" }).set_retry_times(0).set_ignore_error(true).run()) {
        ProcessTask(*this, { "InfrastPresetCloseDialog" }).set_retry_times(2).set_ignore_error(true).run();
    }

    ProcessTask recover(*this, { "InfrastRotationReturn", "Infrast@ReturnButton" });
    recover.set_retry_times(3);
    recover.set_ignore_error(true);
    recover.run();

    return true;
}

std::optional<asst::InfrastPresetQueueTask::DialogPage> asst::InfrastPresetQueueTask::read_dialog_page() const
{
    const cv::Mat image = ctrler()->get_image();
    if (image.empty()) {
        return std::nullopt;
    }

    const auto title_task = Task.get<OcrTaskInfo>("InfrastPresetRoomTitle");
    const auto progress_task = Task.get<OcrTaskInfo>("InfrastPresetRoomProgress");
    const auto count_task = Task.get<OcrTaskInfo>("InfrastPresetQueueCount");
    if (!title_task || !progress_task || !count_task ||
        title_task->text.size() != infrast_preset::TitleOrderFacilities.size()) {
        LogError << __FUNCTION__ << "missing or malformed preset OCR task definitions";
        return std::nullopt;
    }

    OCRer progress_ocr(image);
    progress_ocr.set_roi(progress_task->roi);
    const auto progress_res = progress_ocr.analyze();
    if (!progress_res || progress_res->empty()) {
        return std::nullopt;
    }
    std::string progress_text;
    for (const auto& item : *progress_res) {
        progress_text += item.text;
    }
    const auto room_ratio = infrast_preset::parse_ratio_numbers(progress_text);
    if (!room_ratio || room_ratio->first < 1 || room_ratio->second < 1 || room_ratio->first > room_ratio->second ||
        room_ratio->second > infrast_preset::MaxRoomTotalGuard) {
        return std::nullopt;
    }

    OCRer count_ocr(image);
    count_ocr.set_roi(count_task->roi);
    const auto count_res = count_ocr.analyze();
    if (!count_res || count_res->empty()) {
        return std::nullopt;
    }
    std::string count_text;
    for (const auto& item : *count_res) {
        count_text += item.text;
    }
    const auto queue_ratio = infrast_preset::parse_ratio_numbers(count_text);
    if (!queue_ratio || queue_ratio->first < 0 || queue_ratio->second < 1 || queue_ratio->first > queue_ratio->second) {
        return std::nullopt;
    }

    OCRer title_ocr(image);
    title_ocr.set_roi(title_task->roi);
    auto title_res = title_ocr.analyze();
    if (!title_res || title_res->empty()) {
        return std::nullopt;
    }
    std::ranges::sort(*title_res, {}, [](const auto& item) { return item.rect.x; });
    std::string title_text;
    for (const auto& item : *title_res) {
        title_text += infrast_preset::strip_whitespace(item.text);
    }

    std::string matched_facility;
    std::optional<int> explicit_index;
    for (size_t i = 0; i < title_task->text.size(); ++i) {
        const std::string keyword = infrast_preset::strip_whitespace(title_task->text[i]);
        if (keyword.empty()) {
            continue;
        }
        const size_t pos = title_text.find(keyword);
        if (pos == std::string::npos) {
            continue;
        }
        matched_facility = std::string(infrast_preset::TitleOrderFacilities[i]);
        const size_t after = pos + keyword.size();
        if (after < title_text.size() && title_text[after] >= '1' && title_text[after] <= '9') {
            explicit_index = (title_text[after] - '1');
        }
        break;
    }
    if (matched_facility.empty()) {
        LogWarn << __FUNCTION__ << "unrecognized preset dialog title:" << title_text;
        return std::nullopt;
    }

    return DialogPage {
        .facility = std::move(matched_facility),
        .explicit_index = explicit_index,
        .room_num = room_ratio->first,
        .room_total = room_ratio->second,
        .queue_count = queue_ratio->first,
    };
}

std::optional<asst::InfrastPresetQueueTask::DialogPage>
    asst::InfrastPresetQueueTask::read_dialog_page_with_retry() const
{
    for (int attempt = 0; attempt < infrast_preset::MaxPageReadRetries; ++attempt) {
        if (need_exit()) {
            return std::nullopt;
        }
        if (auto page = read_dialog_page()) {
            return page;
        }
        sleep(300);
    }
    return std::nullopt;
}

std::optional<asst::InfrastPresetQueueTask::DialogPage>
    asst::InfrastPresetQueueTask::advance_to_next_room(int current_room_num) const
{
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (need_exit()) {
            return std::nullopt;
        }
        if (!ProcessTask(*this, { "InfrastPresetNextRoom" }).set_retry_times(2).run()) {
            continue;
        }
        if (auto next_page = read_dialog_page_with_retry(); next_page && next_page->room_num != current_room_num) {
            return next_page;
        }
    }
    return std::nullopt;
}

std::optional<asst::Rect> asst::InfrastPresetQueueTask::locate_queue_button(int target_queue, cv::Mat& out_image) const
{
    auto find_buttons = [&](const cv::Mat& image) -> std::vector<Rect> {
        MultiMatcher matcher(image);
        matcher.set_task_info("InfrastPresetSwitchButton");
        if (!matcher.analyze()) {
            return {};
        }
        std::vector<Rect> rects;
        for (const auto& match : matcher.get_result()) {
            rects.emplace_back(match.rect);
        }
        std::ranges::sort(rects, {}, [](const Rect& r) { return r.y; });
        return rects;
    };

    auto read_card_queue_digit = [&](const cv::Mat& image, const Rect& button_rect) -> std::optional<int> {
        const int card_top = std::max(0, button_rect.y - infrast_preset::ButtonToCardTopOffsetY);
        const Rect label_roi = infrast_preset::clamp_rect(Rect(255, card_top, 165, 50), image);
        if (label_roi.width <= 0 || label_roi.height <= 0) {
            return std::nullopt;
        }
        OCRer label_ocr(image);
        label_ocr.set_roi(label_roi);
        const auto res = label_ocr.analyze();
        if (!res || res->empty()) {
            return std::nullopt;
        }
        std::string text;
        for (const auto& item : *res) {
            text += item.text;
        }
        return infrast_preset::extract_queue_digit(text);
    };

    if (target_queue == 3) {
        // 队列 3 位于滚屏底部，每次进入房间后列表默认停在顶部，需上划露出
        for (int swipe_attempt = 0; swipe_attempt < 2; ++swipe_attempt) {
            if (need_exit()) {
                return std::nullopt;
            }
            ProcessTask(*this, { "InfrastPresetScrollDown" }).run();
            out_image = ctrler()->get_image();
            if (out_image.empty()) {
                continue;
            }
            const auto buttons = find_buttons(out_image);
            for (const auto& btn : buttons) {
                if (read_card_queue_digit(out_image, btn) == 3) {
                    return btn;
                }
            }
            // 若标签 OCR 漏读，仅在底部按钮明显落于滚到底后的低位区间时兜底命中
            if (!buttons.empty() && buttons.back().y >= 550) {
                return buttons.back();
            }
        }
        return std::nullopt;
    }

    out_image = ctrler()->get_image();
    if (out_image.empty()) {
        return std::nullopt;
    }
    const auto buttons = find_buttons(out_image);
    for (const auto& btn : buttons) {
        if (read_card_queue_digit(out_image, btn) == target_queue) {
            return btn;
        }
    }

    const size_t fallback_idx = static_cast<size_t>(target_queue - 1);
    if (fallback_idx < buttons.size()) {
        return buttons[fallback_idx];
    }
    return std::nullopt;
}

bool asst::InfrastPresetQueueTask::is_queue_empty(const cv::Mat& image, const Rect& button_rect) const
{
    // 预设干员从最左侧第 1 槽顺序填充，第 1 槽呈现空白加号即可判定该队列未预设干员
    const int slot_top = button_rect.y - infrast_preset::ButtonToSlotTopOffsetY;
    const Rect first_slot_roi = infrast_preset::clamp_rect(
        Rect(
            infrast_preset::SlotLeftX[0] - 4,
            slot_top - 8,
            infrast_preset::SlotWidth + 8,
            infrast_preset::SlotHeight + 16),
        image);
    if (first_slot_roi.width <= 0 || first_slot_roi.height <= 0) {
        return false;
    }
    Matcher empty_matcher(image);
    empty_matcher.set_task_info("InfrastPresetEmptySlot");
    empty_matcher.set_roi(first_slot_roi);
    return static_cast<bool>(empty_matcher.analyze());
}

bool asst::InfrastPresetQueueTask::is_button_blue(const cv::Mat& image, const Rect& button_rect) const
{
    const Rect roi = infrast_preset::clamp_rect(button_rect, image);
    if (roi.width <= 0 || roi.height <= 0 || image.channels() != 3) {
        return false;
    }
    const cv::Mat patch = make_roi(image, roi);
    int blue_pixels = 0;
    for (int y = 0; y < patch.rows; ++y) {
        const cv::Vec3b* row = patch.ptr<cv::Vec3b>(y);
        for (int x = 0; x < patch.cols; ++x) {
            // 可切换态按钮底色为青蓝（BGR 约 [125, 99, 0]），不可切换态为纯灰（R≈G≈B≈105）
            if (row[x][0] > 100 && row[x][1] > 70 && row[x][2] < 40) {
                ++blue_pixels;
            }
        }
    }
    const double ratio = static_cast<double>(blue_pixels) / static_cast<double>(patch.rows * patch.cols);
    return ratio >= infrast_preset::BlueButtonMinRatio;
}

bool asst::InfrastPresetQueueTask::is_queue_already_active(
    const cv::Mat& image,
    const Rect& button_rect,
    std::string_view facility) const
{
    const int capacity = infrast_preset::facility_slot_capacity(facility);
    const int slot_top = button_rect.y - infrast_preset::ButtonToSlotTopOffsetY;

    // 统计目标预设队列实际填了多少名干员（从左向右直到首个空槽）
    int preset_filled = 0;
    for (int slot = 0; slot < capacity; ++slot) {
        const Rect slot_roi = infrast_preset::clamp_rect(
            Rect(
                infrast_preset::SlotLeftX[slot] - 4,
                slot_top - 8,
                infrast_preset::SlotWidth + 8,
                infrast_preset::SlotHeight + 16),
            image);
        Matcher empty_matcher(image);
        empty_matcher.set_task_info("InfrastPresetEmptySlot");
        empty_matcher.set_roi(slot_roi);
        if (empty_matcher.analyze()) {
            break;
        }
        ++preset_filled;
    }
    if (preset_filled == 0) {
        return false;
    }

    int current_filled = 0;
    for (int slot = 0; slot < capacity; ++slot) {
        if (!infrast_preset::is_slot_visually_empty(
                image,
                infrast_preset::SlotLeftX[slot],
                infrast_preset::CurrentRowSlotTopY)) {
            ++current_filled;
        }
    }
    if (current_filled != preset_filled) {
        return false;
    }

    // 逐个校验预设队列中的已填干员槽在当前进驻区域均有高相似度匹配
    for (int q_slot = 0; q_slot < preset_filled; ++q_slot) {
        double best_score = 0.0;
        for (int c_slot = 0; c_slot < capacity; ++c_slot) {
            if (infrast_preset::is_slot_visually_empty(
                    image,
                    infrast_preset::SlotLeftX[c_slot],
                    infrast_preset::CurrentRowSlotTopY)) {
                continue;
            }
            const double score = infrast_preset::match_slot_patch(
                image,
                infrast_preset::SlotLeftX[q_slot],
                slot_top,
                infrast_preset::SlotLeftX[c_slot]);
            best_score = std::max(best_score, score);
        }
        if (best_score < infrast_preset::ActiveSlotMatchThreshold) {
            LogInfo << __FUNCTION__ << "slot mismatch for gray button:" << facility << "slot" << q_slot << "best_score"
                    << best_score;
            return false;
        }
    }

    return true;
}

void asst::InfrastPresetQueueTask::switch_room_preset(const DialogPage& page, int room_index, int target_queue)
{
    LogTraceFunction;

    if (target_queue > page.queue_count) {
        LogWarn << __FUNCTION__ << "target preset queue does not exist:" << page.facility << room_index << "target"
                << target_queue << "available" << page.queue_count;
        notify_preset_result(page.facility, room_index, target_queue, "queue_not_found");
        return;
    }

    cv::Mat image;
    const auto button_opt = locate_queue_button(target_queue, image);
    if (!button_opt || image.empty()) {
        LogWarn << __FUNCTION__ << "failed to locate switch button:" << page.facility << room_index << "queue"
                << target_queue;
        notify_preset_result(page.facility, room_index, target_queue, "switch_failed");
        return;
    }
    const Rect button_rect = *button_opt;

    if (is_queue_empty(image, button_rect)) {
        LogWarn << __FUNCTION__ << "target preset queue has no operators:" << page.facility << room_index << "queue"
                << target_queue;
        notify_preset_result(page.facility, room_index, target_queue, "queue_empty");
        return;
    }

    if (!is_button_blue(image, button_rect)) {
        if (is_queue_already_active(image, button_rect, page.facility)) {
            LogInfo << __FUNCTION__ << "target preset queue already active:" << page.facility << room_index << "queue"
                    << target_queue;
            notify_preset_result(page.facility, room_index, target_queue, "already_active");
        }
        else {
            LogWarn << __FUNCTION__ << "target preset queue button disabled:" << page.facility << room_index << "queue"
                    << target_queue;
            notify_preset_result(page.facility, room_index, target_queue, "queue_unavailable");
        }
        return;
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (need_exit()) {
            return;
        }
        LogInfo << __FUNCTION__ << "click preset switch:" << page.facility << room_index << "queue" << target_queue
                << "rect" << button_rect;
        ctrler()->click(button_rect);
        sleep(900);

        const cv::Mat after_image = ctrler()->get_image();
        if (!after_image.empty() && !is_button_blue(after_image, button_rect)) {
            notify_preset_result(page.facility, room_index, target_queue, "switched");
            return;
        }
    }

    LogWarn << __FUNCTION__ << "preset switch did not take effect:" << page.facility << room_index << "queue"
            << target_queue;
    notify_preset_result(page.facility, room_index, target_queue, "switch_failed");
}

void asst::InfrastPresetQueueTask::notify_preset_result(
    std::string_view facility,
    int index,
    int preset_queue,
    std::string_view status)
{
    json::value info = basic_info_with_what("CustomInfrastPresetQueue");
    auto& details = info["details"];
    details["facility"] = std::string(facility);
    details["index"] = index;
    details["preset_queue"] = preset_queue;
    details["status"] = std::string(status);
    callback(AsstMsg::SubTaskExtraInfo, info);
}
