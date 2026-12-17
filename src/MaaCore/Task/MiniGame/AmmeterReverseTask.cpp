// Game flow adapted from https://github.com/AM-26/AmmeterReverse (e6d8177).
// Copyright (c) 2025 AM-26
// SPDX-License-Identifier: MIT
// The original MIT notice is in AmmeterReverseTask.LICENSE.

#include "AmmeterReverseTask.h"

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"

#include <algorithm>
#include <boost/algorithm/hex.hpp>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace asst::ammeter_reverse
{
// 界面输入与原脚本的点击点都以 1920×1080 为基准，统一换算到 MaaCore 的 1280×720 坐标。
constexpr Point scaled(Point point)
{
    return { point.x * 2 / 3, point.y * 2 / 3 };
}

// 令节点的选项在右侧，提示正文不参与按钮匹配。
const Rect EncounterOptions { 640, 0, 640, 720 };
const Rect ExitConfirmation { 320, 540, 640, 180 };
constexpr Point CollectItem = scaled({ 980, 824 });
constexpr Point ConfirmReward = scaled({ 960, 990 });

// 后勤分队在地图上的钱盒内投骰，这组坐标与令节点的事件界面无关。
constexpr Point OpenDice = scaled({ 1135, 1021 });
constexpr Point CloseDice = scaled({ 1140, 1020 });
constexpr Point RollDice = scaled({ 1850, 152 });
constexpr Point ConfirmRoll = scaled({ 1440, 730 });
constexpr Point CollectRoll = scaled({ 1666, 812 });

constexpr int OfferCost = 50;
constexpr int MoneyReward = 65;
constexpr int CandleReward = 6;
constexpr int TicketReward = 12;

std::optional<int> read_number(const cv::Mat& image, std::string_view task_name)
{
    const auto task = Task.get<OcrTaskInfo>(task_name);
    if (image.empty() || !task) {
        return std::nullopt;
    }
    OCRer reader(image);
    reader.set_task_info(task);
    const auto results = reader.analyze();
    if (!results || results->size() != 1) {
        return std::nullopt;
    }
    const auto& text = results->front().text;
    int count = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), count);
    if (error != std::errc {} || end != text.data() + text.size() || count < 0) {
        return std::nullopt;
    }
    return count;
}

bool contains_text(const OCRer::ResultsVec& results, std::string_view text)
{
    return std::ranges::any_of(results, [text](const auto& result) {
        return result.text.find(text) != std::string::npos;
    });
}

OCRer::ResultsVecOpt read_encounter_options(const cv::Mat& image)
{
    if (image.empty()) {
        return std::nullopt;
    }
    OCRer reader(image);
    reader.set_roi(EncounterOptions);
    return reader.analyze();
}

Matcher::ResultOpt find_encounter_confirmation(const cv::Mat& image)
{
    const auto task = Task.get<MatchTaskInfo>("JieGarden@Roguelike@StageEncounterLeaveConfirm");
    if (image.empty() || !task) {
        return std::nullopt;
    }
    Matcher matcher(image);
    matcher.set_task_info(task);
    matcher.set_threshold(0.72);
    return matcher.analyze();
}

Matcher::ResultOpt find_result_button(const cv::Mat& image)
{
    const auto task = Task.get<MatchTaskInfo>("JieGarden@Roguelike@StageEncounterDrawCopperResult");
    if (image.empty() || !task) {
        return std::nullopt;
    }
    Matcher matcher(image);
    matcher.set_task_info(task);
    return matcher.analyze();
}

std::optional<bool> read_offer_result(const OCRer::ResultsVec& results, bool money)
{
    if (contains_text(results, money ? "获得了65源石锭" : "获得了自选奖励")) {
        return true;
    }
    if (contains_text(results, "什么都没有发生")) {
        return false;
    }
    return std::nullopt;
}

std::optional<Rect> find_option(const OCRer::ResultsVec& results, std::initializer_list<std::string_view> titles)
{
    std::optional<Rect> match;
    for (const auto& result : results) {
        auto title = result.text;
        std::erase(title, ' ');
        // 筹码标题带引号，离开选项常带省略号。只忽略标题两端的标点。
        auto normalized = std::string_view(title);
        for (const std::string_view prefix : { "“", "「", "『", "\"" }) {
            if (normalized.starts_with(prefix)) {
                normalized.remove_prefix(prefix.size());
            }
        }
        for (const std::string_view suffix : { "…", ".", "。", "！", "!", "？", "?", "”", "」", "』", "\"" }) {
            while (normalized.ends_with(suffix)) {
                normalized.remove_suffix(suffix.size());
            }
        }
        if (std::ranges::find(titles, normalized) == titles.end()) {
            continue;
        }
        if (match) {
            return std::nullopt;
        }
        match = result.rect;
    }
    return match;
}
}

bool asst::AmmeterReverseTask::set_params(const json::value& params)
{
    using namespace ammeter_reverse;
    const auto squad = params.get("squad", std::string());
    m_action = params.get("action", std::string());
    m_logistics = squad == "logistics";
    m_count = params.get("count", -1);
    m_money_groups = params.get("money_groups", 4);
    m_dice_limit = params.get("dice_limit", -1);
    m_candle_groups = params.get("candle_groups", 1);
    m_ticket_groups = params.get("ticket_groups", 2);
    const int x = params.get("ling_x", -1);
    const int y = params.get("ling_y", -1);
    // 后勤单刷源石锭、或循环中只投骰时，可以不填写令节点坐标。
    const bool needs_ling =
        !m_logistics || (m_action != "money" && (m_action != "cycle" || m_candle_groups > 0 || m_ticket_groups > 0));
    const bool empty_cycle =
        m_candle_groups == 0 &&
        (m_logistics ? m_ticket_groups == 0 && (m_count == 0 || m_dice_limit == 0) : m_money_groups == 0);
    const bool valid = (squad == "visitor" || m_logistics) &&
                       (m_action == "cycle" || m_action == "money" || m_action == "candle" ||
                        m_action == "collection" || m_action == "ticket") &&
                       m_count >= (m_action == "cycle" ? 0 : 1) && m_count <= 999 && m_money_groups >= 0 &&
                       m_money_groups <= 999 && m_dice_limit >= -1 && m_dice_limit <= 999 && m_candle_groups >= 0 &&
                       m_candle_groups <= 999 && m_ticket_groups >= 0 && m_ticket_groups <= 999 && x >= 0 && x < 1920 &&
                       y >= 0 && y < 1080 && (!needs_ling || (x > 0 && y > 0)) && !(m_action == "cycle" && empty_cycle);
    if (!valid) {
        LogError << __FUNCTION__ << "Invalid Ammeter Reverse parameters";
        return false;
    }
    m_ling = scaled({ x, y });
    return true;
}

bool asst::AmmeterReverseTask::map_ready(const cv::Mat& image) const
{
    if (need_exit()) {
        return false;
    }
    const auto marker = Task.get<MatchTaskInfo>("Roguelike@TutorialButton");
    if (image.empty() || !marker) {
        return false;
    }
    Matcher matcher(image);
    matcher.set_task_info(marker);
    return matcher.analyze().has_value();
}

template <typename Probe>
auto asst::AmmeterReverseTask::wait_for_frame(Probe probe, std::string_view expected, unsigned poll_interval)
{
    using namespace std::chrono;
    using Result = decltype(probe(std::declval<const cv::Mat&>()));
    const auto deadline = steady_clock::now() + seconds(20);
    while (!need_exit() && steady_clock::now() < deadline) {
        const auto image = ctrler()->get_image();
        if (!image.empty()) {
            if (auto result = probe(image)) {
                return result;
            }
        }
        if (!sleep(poll_interval)) {
            return Result {};
        }
    }
    if (!need_exit()) {
        LogError << __FUNCTION__ << "Timed out waiting for" << expected;
    }
    return Result {};
}

template <typename Target>
bool asst::AmmeterReverseTask::click_after_ready(const Target& target)
{
    // 画面可见时点击区域可能还未生效，给游戏留出短暂的输入缓冲。
    return !need_exit() && sleep(100) && !need_exit() && ctrler()->click(target);
}

std::optional<bool> asst::AmmeterReverseTask::wait_for_offer_result(Reward reward)
{
    using namespace ammeter_reverse;
    bool attempted_skip = false;
    const auto result = wait_for_frame(
        [&](const cv::Mat& image) -> std::optional<bool> {
            const auto results = OCRer(image).analyze();
            if (!results) {
                return std::nullopt;
            }
            if (const auto outcome = read_offer_result(*results, reward == Reward::Money)) {
                return outcome;
            }
            // 跳过按钮只短暂显示，结果已经出现或没截到按钮时直接等待结果。
            const auto skip = attempted_skip ? std::nullopt : find_option(*results, { "跳过" });
            if (skip && skip->x >= 1040 && skip->y < 120 && !need_exit()) {
                attempted_skip = true;
                report_step("SkipOfferAnimation", 0, 0, {}, nullptr, &image);
                click_after_ready(*skip);
            }
            return std::nullopt;
        },
        "the wager result");
    // 识别到最终结果后只记一次，超时或手动停止不算投掷失败。
    if (result == false) {
        ++m_round_totals.failed_offers;
    }
    return result;
}

bool asst::AmmeterReverseTask::dismiss_offer_result(Reward reward, bool success, std::string_view step)
{
    using namespace ammeter_reverse;
    if (!wait_for_frame(find_result_button, "the wager result checkmark")) {
        return false;
    }
    // 对勾可能比点击区更早出现。只有同一结果和对勾仍在时才重试。
    constexpr int max_clicks = 3;
    for (int click = 0; click < max_clicks && !need_exit(); ++click) {
        struct ResultFrame
        {
            Matcher::ResultOpt button;
            cv::Mat image;
        };

        const auto frame = wait_for_frame(
            [&](const cv::Mat& image) -> std::optional<ResultFrame> {
                const auto button = find_result_button(image);
                if (!button) {
                    return click > 0 ? std::optional { ResultFrame {} } : std::nullopt;
                }
                const auto results = OCRer(image).analyze();
                if (!results || read_offer_result(*results, reward == Reward::Money) != std::optional { success }) {
                    return std::nullopt;
                }
                return ResultFrame { button, image };
            },
            "the same wager result or its dismissal");
        if (!frame) {
            return false;
        }
        if (!frame->button) {
            return true;
        }
        report_step(step, 0, 0, {}, nullptr, &frame->image);
        if (!click_after_ready(frame->button->rect) || !sleep(500)) {
            return false;
        }
    }
    if (!need_exit()) {
        const auto frame = ctrler()->get_image();
        if (!frame.empty() && !find_result_button(frame)) {
            return true;
        }
        LogError << __FUNCTION__ << "The wager result is still open after" << max_clicks << "attempts";
    }
    return false;
}

void asst::AmmeterReverseTask::report_step(
    std::string_view step,
    int current,
    int total,
    std::string_view label,
    const Totals* totals,
    const cv::Mat* screenshot,
    const json::array* failed_rounds)
{
    auto info = basic_info_with_what("AmmeterReverseStep");
    info["details"] = json::object {
        { "step", std::string(step) },
        { "current", current },
        { "total", total },
        { "label", std::string(label) },
    };
    auto& details = info["details"];
    if (totals) {
        if (totals->money_known) {
            details["money_delta"] = totals->money;
        }
        details["candle_delta"] = totals->candles;
        details["ticket_delta"] = totals->tickets;
        details["failed_offers"] = totals->failed_offers;
    }
    if (failed_rounds) {
        details["failed_rounds"] = *failed_rounds;
    }

    // 在发出操作提示前取帧，将截图与消息一起传送，避免界面读取到下一步的画面。
    auto image = screenshot ? *screenshot : cv::Mat {};
    if (image.empty() && !need_exit() && ctrler()->screencap_for_preview()) {
        image = ctrler()->get_preview_image_cache();
    }
    if (!image.empty()) {
        cv::Mat thumbnail;
        cv::resize(image, thumbnail, cv::Size(480, 270), 0, 0, cv::INTER_AREA);
        std::vector<uchar> jpeg;
        if (cv::imencode(".jpg", thumbnail, jpeg, { cv::IMWRITE_JPEG_QUALITY, 70 })) {
            std::string encoded;
            encoded.reserve(jpeg.size() * 2);
            boost::algorithm::hex(jpeg.begin(), jpeg.end(), std::back_inserter(encoded));
            details["screenshot_hex"] = std::move(encoded);
        }
    }
    callback(AsstMsg::SubTaskExtraInfo, info);
}

bool asst::AmmeterReverseTask::tap(
    Point point,
    unsigned delay,
    std::string_view step,
    std::string_view label,
    int current)
{
    if (need_exit()) {
        return false;
    }
    report_step(step, current, 0, label);
    return click_after_ready(point) && (delay == 0 || sleep(delay));
}

bool asst::AmmeterReverseTask::choose_option(
    std::initializer_list<std::string_view> titles,
    std::string_view label,
    int current,
    std::string_view card_title)
{
    using namespace ammeter_reverse;
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;
    const auto find_card = [&](const cv::Mat& image) -> std::optional<Rect> {
        const auto options = read_encounter_options(image);
        const auto text = options ? find_option(*options, titles) : std::nullopt;
        if (!text || card_title.empty()) {
            return text;
        }
        const auto header = find_option(*options, { card_title });
        if (!header) {
            return std::nullopt;
        }
        // 卡片展开后标题和内容之间会拉开。用标题底边到内容顶边的间距关联同一张卡。
        constexpr int max_gap = 96;
        constexpr int vertical_tolerance = 10;
        const int gap = text->y - (header->y + header->height);
        if (gap < -vertical_tolerance || gap > max_gap + vertical_tolerance || text->x < header->x - 25 ||
            text->x > header->x + 120) {
            return std::nullopt;
        }
        return header;
    };
    const auto same_card_position = [](const Rect& lhs, const Rect& rhs) {
        constexpr int position_tolerance = 12;
        return std::abs(lhs.x - rhs.x) <= position_tolerance && std::abs(lhs.y - rhs.y) <= position_tolerance;
    };
    std::optional<Rect> previous_card;
    const auto option = wait_for_frame(
        [&](const cv::Mat& image) -> std::optional<Rect> {
            const auto card = find_card(image);
            // 标题会从屏幕右侧滑入。等目标已进入选项栏且连续两帧位置稳定。
            constexpr int settled_card_max_x = 1040;
            if (!card || card->x >= settled_card_max_x) {
                previous_card.reset();
                return std::nullopt;
            }
            const bool stable = previous_card && same_card_position(*previous_card, *card);
            previous_card = card;
            return stable ? card : std::nullopt;
        },
        *titles.begin(),
        100);
    if (!option) {
        return false;
    }
    const auto click_task = Task.get("JieGarden@RoguelikeEncounter-ClickOption");
    if (!click_task) {
        return false;
    }
    const auto click_card = [&](const Rect& card) {
        const Rect target { click_task->specific_rect.x, card.y, click_task->specific_rect.width, card.height };
        report_step(current > 0 ? "SelectOffer" : "Select", current, 0, label);
        return click_after_ready(target);
    };
    if (!click_card(*option)) {
        return false;
    }
    int select_attempts = 1;
    auto next_select_at = Clock::now() + 1s;
    const auto confirmation = wait_for_frame(
        [&](const cv::Mat& image) -> std::optional<Point> {
            const auto prompt_match = find_encounter_confirmation(image);
            constexpr int min_expansion_shift = 24;
            if (!prompt_match) {
                if (select_attempts < 3 && Clock::now() >= next_select_at) {
                    const auto card = find_card(image);
                    // 只有同一张卡仍留在原处，且画面上没有确认按钮时才重选。
                    if (card && same_card_position(*card, *option)) {
                        ++select_attempts;
                        click_card(*card);
                        next_select_at = Clock::now() + 1s;
                    }
                }
                return std::nullopt;
            }
            const auto selected = find_card(image);
            // 展开的目标卡片会向左移，避免确认其他卡片。
            if (!selected || option->x - selected->x < min_expansion_shift) {
                return std::nullopt;
            }
            const auto& prompt = prompt_match->rect;
            const Point checkmark { prompt.x + prompt.width / 2, prompt.y + prompt.height * 3 / 2 };
            return checkmark.y < image.rows ? std::optional { checkmark } : std::nullopt;
        },
        "confirmation for the selected card");
    if (!confirmation) {
        return false;
    }
    return tap(*confirmation, 0, "Confirm", label);
}

bool asst::AmmeterReverseTask::roll_for_money(int limit)
{
    using namespace ammeter_reverse;
    const auto image = ctrler()->get_image();
    if (!map_ready(image)) {
        return false;
    }
    report_step("ReadDice");
    const auto available_dice = read_number(image, "MiniGame@AmmeterReverse@DiceCount");
    if (!available_dice || *available_dice > 999) {
        return false;
    }
    report_step("DiceCount", *available_dice);
    const int count = limit >= 0 ? std::min(*available_dice, limit) : *available_dice;
    if (count == 0) {
        return true;
    }
    // 投骰所得不是固定值，以进出钱盒时的源石锭余额之差为准。
    static constexpr std::string_view balance_task = "MiniGame@AmmeterReverse@MoneyBalance";
    const auto before = read_number(image, balance_task);
    const bool money_known_before_rolls = m_round_totals.money_known;
    if (!tap(OpenDice, 2000, "OpenDice")) {
        return false;
    }
    for (int roll = 0; roll < count; ++roll) {
        report_step("Roll", roll + 1, count);
        if (!tap(RollDice, 2000, "ThrowAgain") || !tap(ConfirmRoll, 0, "ConfirmThrow")) {
            return false;
        }
        // 还没读到投骰后的余额，途中停止时这部分收益无法结算。
        m_round_totals.money_known = false;
        if (!sleep(8000) || !tap(CollectRoll, 2000, "ConfirmResult")) {
            return false;
        }
    }
    if (!tap(CloseDice, 3000, "ReturnToMap")) {
        return false;
    }
    const auto after_image = ctrler()->get_image();
    const auto after = map_ready(after_image) ? read_number(after_image, balance_task) : std::nullopt;
    if (before && after) {
        m_round_totals.money += static_cast<std::int64_t>(*after) - *before;
        m_round_totals.money_known = money_known_before_rolls;
    }
    return true;
}

bool asst::AmmeterReverseTask::claim_reward(Reward reward)
{
    using namespace ammeter_reverse;
    if (!tap(ConfirmReward, 0, "FinishReward")) {
        return false;
    }
    // 记账发生在确认点击之后，等待动画时停止也能保留本次收入。
    if (reward == Reward::Money) {
        m_round_totals.money += MoneyReward;
    }
    else if (reward == Reward::Candle) {
        m_round_totals.candles += CandleReward;
    }
    else if (reward == Reward::Ticket) {
        m_round_totals.tickets += TicketReward;
    }
    return wait_for_frame([this](const cv::Mat& image) { return map_ready(image); }, "the map after claiming rewards");
}

bool asst::AmmeterReverseTask::finish_reward(Reward reward)
{
    using namespace ammeter_reverse;
    if (!dismiss_offer_result(reward, true, "ConfirmResult")) {
        return false;
    }
    switch (reward) {
    case Reward::Money:
        return choose_option({ "获得65源石锭", "65源石锭" }, "Money", 0, "收下") && sleep(6000) && claim_reward(reward);
    case Reward::Candle:
        return choose_option({ "烛火", "6烛火", "获得6烛火" }, "Candle") && sleep(6000) && claim_reward(reward);
    case Reward::Ticket:
        return choose_option({ "票券", "票卷", "12票券", "12票卷", "获得12票券", "获得12票卷" }, "Ticket") &&
               sleep(6000) && claim_reward(reward);
    case Reward::Collection:
        if (!choose_option({ "要兵器一对" }, "Collection") || !sleep(3000)) {
            return false;
        }
        // 随机收藏品逐件领取，一次事件最多执行原脚本的六次领取操作。
        for (int index = 0; index < 6; ++index) {
            if (need_exit()) {
                return false;
            }
            report_step("CollectItem", index + 1, 6);
            if (!click_after_ready(CollectItem) || !sleep(1000)) {
                return false;
            }
        }
        return sleep(1000) && claim_reward(reward);
    }
    return false;
}

bool asst::AmmeterReverseTask::recover_failed_offer(Reward reward)
{
    using namespace ammeter_reverse;
    enum class NextScreen
    {
        Map,
        Return,
        Retry,
    };
    // 后勤流程及单刷票券沿用原脚本的票券补救分支，其余游客流程补救成功时选烛火。
    const bool retry_for_ticket = m_logistics || reward == Reward::Ticket;
    const auto close_event_task = Task.get<MatchTaskInfo>("JieGarden@Roguelike@CloseEvent");
    const auto find_return_button = [&](const cv::Mat& image) -> std::optional<Rect> {
        // 告别画面底部可能只有对勾，没有「返回地图」文字。
        if (close_event_task) {
            Matcher close_event(image);
            close_event.set_task_info(close_event_task);
            close_event.set_roi(ExitConfirmation);
            if (const auto match = close_event.analyze()) {
                return match->rect;
            }
        }
        OCRer reader(image);
        reader.set_roi(ExitConfirmation);
        const auto result = reader.analyze();
        return result ? find_option(*result, { "返回地图" }) : std::nullopt;
    };
    bool retried = false;
    while (!need_exit()) {
        const bool visitor_retry_failed = retried && !retry_for_ticket;
        if (!dismiss_offer_result(reward, false, visitor_retry_failed ? "ConfirmRepeatFailure" : "ConfirmFailure") ||
            !choose_option({ "离开" }, "FailureChoice")) {
            return false;
        }
        std::optional<Rect> return_button;
        const auto next_screen = wait_for_frame(
            [&](const cv::Mat& image) -> std::optional<NextScreen> {
                if (map_ready(image)) {
                    return NextScreen::Map;
                }
                const auto options = read_encounter_options(image);
                if (!visitor_retry_failed && options && find_option(*options, { "来就来" })) {
                    return NextScreen::Retry;
                }
                return_button = find_return_button(image);
                return return_button ? std::optional { NextScreen::Return } : std::nullopt;
            },
            "the map or a follow-up choice");
        if (!next_screen) {
            return false;
        }
        if (*next_screen == NextScreen::Map) {
            return true;
        }
        if (*next_screen == NextScreen::Return) {
            using Clock = std::chrono::steady_clock;
            int attempts = 0;
            auto next_click = Clock::now();
            return wait_for_frame(
                [&](const cv::Mat& image) {
                    if (map_ready(image)) {
                        return true;
                    }
                    if (attempts >= 3 || Clock::now() < next_click) {
                        return false;
                    }
                    const auto button = find_return_button(image);
                    if (!button) {
                        return false;
                    }
                    const Point center { button->x + button->width / 2, button->y + button->height / 2 };
                    if (!return_button->include(center)) {
                        return false;
                    }
                    // 用中心点避免触到圆形按钮边缘；确认仍是同一按钮才补点。
                    report_step("ReturnToMap", 0, 0, {}, nullptr, &image);
                    ++attempts;
                    click_after_ready(center);
                    next_click = Clock::now() + std::chrono::milliseconds(500);
                    return false;
                },
                "the map after closing the farewell screen");
        }
        if (!choose_option({ "来就来" }, "SecondOffer") || !choose_option({ "厉如锋" }, "Li")) {
            return false;
        }
        const auto reward_after_retry = retry_for_ticket ? Reward::Ticket : Reward::Candle;
        const auto result = wait_for_offer_result(reward_after_retry);
        if (!result) {
            return false;
        }
        if (*result) {
            return finish_reward(reward_after_retry);
        }
        retried = true;
    }
    return false;
}

bool asst::AmmeterReverseTask::visit_ling(Reward reward)
{
    using namespace ammeter_reverse;
    const bool money = reward == Reward::Money;
    const auto node_task = Task.get<MatchTaskInfo>("MiniGame@AmmeterReverse@PlaytimeNode");
    const auto enter_task = Task.get<MatchTaskInfo>("JieGarden@Roguelike@StageEncounterEnter");
    if (!node_task || !enter_task) {
        return false;
    }
    // 退场动画中，左上角的地图按钮可能先于节点出现。点击前等用户所选节点稳定。
    constexpr int node_search_radius = 64;
    const Rect node_roi {
        m_ling.x - node_search_radius,
        m_ling.y - node_search_radius,
        node_search_radius * 2,
        node_search_radius * 2,
    };
    std::optional<Rect> previous_node;
    const bool node_ready = wait_for_frame(
        [&](const cv::Mat& image) {
            if (!map_ready(image)) {
                previous_node.reset();
                return false;
            }
            Matcher node(image);
            node.set_task_info(node_task);
            node.set_roi(node_roi);
            const auto match = node.analyze();
            if (!match || !match->rect.include(m_ling)) {
                previous_node.reset();
                return false;
            }
            constexpr int position_tolerance = 6;
            const auto& rect = match->rect;
            const bool stable = previous_node && std::abs(previous_node->x - rect.x) <= position_tolerance &&
                                std::abs(previous_node->y - rect.y) <= position_tolerance;
            previous_node = rect;
            return stable;
        },
        "the selected Ling node to settle on the map",
        100);
    if (!node_ready || !tap(m_ling, 0, "SelectLing")) {
        return false;
    }
    const auto enter_match = wait_for_frame(
        [&](const cv::Mat& frame) {
            Matcher enter(frame);
            enter.set_task_info(enter_task);
            return enter.analyze();
        },
        "the encounter entrance");
    if (!enter_match || need_exit()) {
        return false;
    }
    report_step("EnterLing");
    if (!click_after_ready(enter_match->rect) ||
        !choose_option({ "消耗50源石锭" }, "Offer", m_round_money_spends + 1, "欣然应允")) {
        return false;
    }
    if (!wait_for_frame(
            [](const cv::Mat& frame) { return !find_encounter_confirmation(frame); },
            "the offer confirmation to close")) {
        return false;
    }
    // 投钱失败也会消耗 50 源石锭及一次机会。补救分支没有新的 50 源石锭确认。
    ++m_round_money_spends;
    m_round_totals.money -= OfferCost;
    --m_round_totals.candles;
    if (!(money ? choose_option({ "衡如常" }, "Heng") : choose_option({ "厉如锋" }, "Li"))) {
        return false;
    }
    const auto result = wait_for_offer_result(reward);
    if (!result) {
        return false;
    }
    // 源石锭与自选奖励的成功提示不同，识别到结果后再决定领奖或进入失败处理。
    if (!*result) {
        return recover_failed_offer(reward);
    }
    return finish_reward(reward);
}

bool asst::AmmeterReverseTask::run_round()
{
    if (m_action == "money") {
        return m_logistics ? roll_for_money() : visit_ling(Reward::Money);
    }
    if (m_action == "candle") {
        return visit_ling(Reward::Candle);
    }
    if (m_action == "ticket") {
        return visit_ling(Reward::Ticket);
    }
    if (m_action == "collection") {
        return visit_ling(Reward::Collection);
    }

    // 两个分队都先获取源石锭，再按配置领取烛火。后勤通过钱盒投骰获取源石锭。
    if (m_logistics) {
        if (m_dice_limit != 0 && !roll_for_money(m_dice_limit)) {
            return false;
        }
    }
    else {
        for (int index = 0; index < m_money_groups; ++index) {
            if (!visit_ling(Reward::Money)) {
                return false;
            }
        }
    }

    for (int index = 0; index < m_candle_groups; ++index) {
        if (!visit_ling(Reward::Candle)) {
            return false;
        }
    }
    if (m_logistics) {
        for (int index = 0; index < m_ticket_groups; ++index) {
            if (!visit_ling(Reward::Ticket)) {
                return false;
            }
        }
    }
    return true;
}

bool asst::AmmeterReverseTask::_run()
{
    int completed = 0;
    Totals run_totals;
    json::array failed_rounds;
    while (!need_exit()) {
        m_round_totals = {};
        m_round_money_spends = 0;
        report_step("Round", completed + 1);
        // 下一轮从地图开始，等退场动画结束后再结算。
        const bool round_completed =
            run_round() &&
            wait_for_frame([this](const cv::Mat& image) { return map_ready(image); }, "the map after the round");
        run_totals.money += m_round_totals.money;
        run_totals.candles += m_round_totals.candles;
        run_totals.tickets += m_round_totals.tickets;
        run_totals.failed_offers += m_round_totals.failed_offers;
        if (m_round_totals.failed_offers > 0) {
            failed_rounds.emplace_back(completed + 1);
        }
        run_totals.money_known &= m_round_totals.money_known;
        if (!round_completed) {
            if (!need_exit()) {
                LogError << __FUNCTION__ << "Ammeter Reverse lost the expected map or encounter state";
                callback(AsstMsg::SubTaskExtraInfo, basic_info_with_what("AmmeterReverseStateLost"));
            }
            break;
        }
        report_step("RoundDone", ++completed, 0, {}, &m_round_totals);
        if (m_count == completed) {
            break;
        }
    }
    // 停止或识别失败时也汇报已经发生的收支，包括最后一个未完成的循环。
    report_step("RunDone", completed, 0, {}, &run_totals, nullptr, &failed_rounds);
    return completed > 0 && m_count == completed;
}
