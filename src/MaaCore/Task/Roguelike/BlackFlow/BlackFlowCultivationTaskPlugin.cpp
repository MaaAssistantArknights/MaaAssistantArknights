#include "BlackFlowCultivationTaskPlugin.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <string_view>
#include <utility>

#include "Config/Roguelike/BlackFlow/BlackFlowNodeExecutionConfig.h"
#include "Config/Roguelike/RoguelikeShoppingConfig.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Utils/DebugImageHelper.hpp"
#include "Utils/Logger.hpp"
#include "Vision/Matcher.h"
#include "Vision/OCRer.h"
#include "Vision/Roguelike/RoguelikeParameterAnalyzer.h"

namespace asst::blackflow
{
namespace
{
constexpr std::string_view EnterTask = "BlackFlow@Roguelike@CultivateEnter";
constexpr std::string_view SellDecisionTask = "BlackFlow@Roguelike@CultivateSellDecision";
constexpr std::string_view SellAction = "BlackFlow@Roguelike@CultivateSellAction";
constexpr std::string_view SellItemsTask = "BlackFlow@Roguelike@CultivateSellItems";
constexpr std::string_view SellConfirmEntry = "BlackFlow@Roguelike@CultivateSellConfirm-Enter";
constexpr std::string_view ToggleToBuyTask = "BlackFlow@Roguelike@CultivateToggleToBuy";
constexpr std::string_view BuyDecisionTask = "BlackFlow@Roguelike@CultivateBuyDecision";
constexpr std::string_view BuyAction = "BlackFlow@Roguelike@CultivateBuyAction";
constexpr std::string_view ShelfSeedTask = "BlackFlow@Roguelike@CultivateShelfSeed";
constexpr std::string_view WalletTask = "BlackFlow@Roguelike@CultivateWallet";
constexpr std::string_view HeldSeedCountTask = "BlackFlow@Roguelike@CultivateHeldSeedCount";
constexpr std::string_view BuyConfirmEntry = "BlackFlow@Roguelike@CultivateBuyConfirm-Enter";
constexpr std::string_view BuyConfirmTask = "BlackFlow@Roguelike@CultivateBuyConfirm";
constexpr std::string_view RefreshEntry = "BlackFlow@Roguelike@CultivateRefresh-Enter";
constexpr std::string_view RefreshCompletedTask = "BlackFlow@Roguelike@CultivateRefreshCompleted";
constexpr std::string_view StartCultivationEntry = "BlackFlow@Roguelike@CultivateStartButton-Enter";
constexpr std::string_view LeaveEntry = "BlackFlow@Roguelike@CultivateLeave-Enter";
constexpr std::string_view AtMostTask = "BlackFlow@Roguelike@CultivateAtMost";
constexpr std::string_view HarvestReadyTask = "BlackFlow@Roguelike@CultivateHarvestReady";
constexpr std::string_view HarvestItemsTask = "BlackFlow@Roguelike@CultivateHarvestItems";
constexpr std::string_view CultivationResultTask = "BlackFlow@Roguelike@CultivationResult";
constexpr std::string_view CompletionAction = "BlackFlow@Roguelike@NodeCompletionAction";
constexpr std::string_view NoSeedCompletionEntry = "BlackFlow@Roguelike@Event-BabyNoSeed-Enter";
constexpr std::string_view CultivatedCompletionEntry = "BlackFlow@Roguelike@Event-BabyCultivationCompleted-Enter";

constexpr int SeedPrice = 4;
constexpr int RefreshPriceStep = 4;
constexpr int MaxRefreshTimes = 4;
constexpr int SameShelfSlotTolerance = 20;
constexpr int AtMostClickTimes = 3;
constexpr int RepeatedClickInterval = 100;
} // namespace

bool BlackFlowCultivationTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    const std::string task = details.get("details", "task", "");
    if (msg == AsstMsg::SubTaskStart) {
        if (task == EnterTask) {
            m_pending = PendingWork::Enter;
            return true;
        }
        if (task == SellDecisionTask) {
            m_pending = PendingWork::SellDecision;
            return true;
        }
        if (task == BuyDecisionTask) {
            m_pending = PendingWork::BuyDecision;
            m_pending_details = details;
            return true;
        }
        if (task == RefreshCompletedTask) {
            m_pending = PendingWork::RefreshCompleted;
            return true;
        }
        if (task == AtMostTask) {
            m_pending = PendingWork::ClickAtMost;
            return true;
        }
        if (task == HarvestReadyTask) {
            m_pending = PendingWork::ReadHarvest;
            return true;
        }
    }
    if (msg == AsstMsg::SubTaskCompleted && task == BuyConfirmTask) {
        m_pending = PendingWork::BuyConfirmed;
        return true;
    }
    if (msg == AsstMsg::SubTaskCompleted && task == CultivationResultTask) {
        m_pending = PendingWork::ApplyCultivationResult;
        m_pending_details = details;
        return true;
    }
    return false;
}

void BlackFlowCultivationTaskPlugin::reset_in_run_variables()
{
    m_pending = PendingWork::None;
    m_pending_details = {};
    m_pending_purchase.reset();
    m_purchased_shelf_rects.clear();
    m_refresh_count = 0;
    m_seedmax_refreshed_nodes.clear();
    m_cultivated_animals = 0;
    m_cultivated_animal_types.clear();
}

bool BlackFlowCultivationTaskPlugin::already_purchased(const Rect& rect) const
{
    const int center_x = rect.x + rect.width / 2;
    const int center_y = rect.y + rect.height / 2;
    return std::ranges::any_of(m_purchased_shelf_rects, [&](const Rect& bought) {
        return std::abs(center_x - (bought.x + bought.width / 2)) <= SameShelfSlotTolerance &&
               std::abs(center_y - (bought.y + bought.height / 2)) <= SameShelfSlotTolerance;
    });
}

bool BlackFlowCultivationTaskPlugin::_run()
{
    LogTraceFunction;
    const PendingWork work = m_pending;
    m_pending = PendingWork::None;

    if (work == PendingWork::Enter) {
        if (m_session && m_session->fast_preparation()) {
            Task.set_task_base(
                "BlackFlow@Roguelike@LocalFastCultivateFinishAction",
                "BlackFlow@Roguelike@LocalFastCultivateFinishLeave");
        }
        m_pending_purchase.reset();
        m_purchased_shelf_rects.clear();
        m_refresh_count = 0;
        m_cultivated_animals = 0;
        m_cultivated_animal_types.clear();
        return true;
    }

    if (work == PendingWork::SellDecision) {
        Task.set_task_base(std::string(SellAction), std::string(ToggleToBuyTask));
        const auto& table = m_config->status().shopping_sell_table;
        // 没有选中卖表时不出售，空名单交给 OCR 会匹配任意文字
        if (table.empty()) {
            return true;
        }
        const auto& names = RoguelikeShopping.get_sell_goods(m_config->get_theme(), table);
        const auto items = recognize(ctrler()->get_image(), std::string(SellItemsTask), names);
        if (!items.empty()) {
            ctrler()->click(items.front().rect);
            Task.set_task_base(std::string(SellAction), std::string(SellConfirmEntry));
        }
        return true;
    }

    if (work == PendingWork::BuyDecision) {
        const cv::Mat image = ctrler()->get_image();
        const int wallet = read_number(image, std::string(WalletTask));
        const auto shelf_seeds = recognize(image, std::string(ShelfSeedTask));
        const auto available =
            std::ranges::find_if(shelf_seeds, [this](const TextRect& seed) { return !already_purchased(seed.rect); });

        if (available != shelf_seeds.end() && wallet >= SeedPrice) {
            ctrler()->click(available->rect);
            m_pending_purchase = available->rect;
            Task.set_task_base(std::string(BuyAction), std::string(BuyConfirmEntry));
            return true;
        }

        const bool seedmax_transit = m_session && m_session->profile() == "start_run_animals" &&
                                     m_session->page_context() && m_session->page_context()->floor < 3 &&
                                     m_config->status().shopping_sell_table == "local_seedmax_v2_transit_sell";
        std::string node_key;
        if (seedmax_transit) {
            const auto& page = *m_session->page_context();
            node_key =
                std::to_string(page.run_revision) + ":" + std::to_string(page.floor) + ":" + std::to_string(page.node);
        }
        const int refresh_price = RefreshPriceStep * (m_refresh_count + 1);
        if (available == shelf_seeds.end() && m_refresh_count < MaxRefreshTimes &&
            wallet >= refresh_price + SeedPrice &&
            (!seedmax_transit || (m_refresh_count == 0 && m_seedmax_refreshed_nodes.emplace(node_key).second))) {
            Task.set_task_base(std::string(BuyAction), std::string(RefreshEntry));
            return true;
        }

        const int held_seeds = read_number(image, std::string(HeldSeedCountTask));
        if (seedmax_transit) {
            // 仅普通节点完成，不写入培育完成/失败事实。保留种子进入下一层。
            bind_completion("BlackFlow@Roguelike@LegacyCompletion-NodePage");
            Task.set_task_base(std::string(BuyAction), std::string(LeaveEntry));
            LogInfo << __FUNCTION__ << "SeedMax transit trade complete" << node_key << "seeds" << held_seeds << "wallet"
                    << wallet << "refreshes" << m_refresh_count;
            return true;
        }
        if (held_seeds > 0) {
            Task.set_task_base(std::string(BuyAction), std::string(StartCultivationEntry));
        }
        else {
            m_cultivated_animals = 0;
            apply_cultivation_result(std::string(NoSeedCompletionEntry));
            Task.set_task_base(std::string(BuyAction), std::string(LeaveEntry));
        }
        return true;
    }

    if (work == PendingWork::BuyConfirmed) {
        if (m_pending_purchase.has_value()) {
            m_purchased_shelf_rects.emplace_back(*m_pending_purchase);
            m_pending_purchase.reset();
            Log.info("BlackFlow cultivation shelf purchased", "slots", m_purchased_shelf_rects.size());
        }
        return true;
    }

    if (work == PendingWork::RefreshCompleted) {
        m_pending_purchase.reset();
        m_purchased_shelf_rects.clear();
        ++m_refresh_count;
        return true;
    }

    if (work == PendingWork::ClickAtMost) {
        if (const auto hit = get_hit_detail<Matcher::Result>(); hit != nullptr) {
            int times = AtMostClickTimes;
            while (times-- > 0) {
                ctrler()->click(hit->rect);
                sleep(RepeatedClickInterval);
            }
        }
        return true;
    }

    if (work == PendingWork::ReadHarvest) {
        const auto task = std::string(HarvestItemsTask);
        if (!m_session || m_session->profile() != "start_run_animals") {
            const auto items = recognize(ctrler()->get_image(), task);
            m_cultivated_animals = static_cast<int>(items.size());
            m_cultivated_animal_types.clear();
            for (const auto& item : items) {
                if (const auto type = cultivated_animal_type_from_name(item.text); type.has_value()) {
                    m_cultivated_animal_types.emplace_back(*type);
                }
            }
            Log.info("BlackFlow cultivation harvest recognized", "count", m_cultivated_animals);
            return true;
        }

        // Retain only harvest-page evidence, using the existing debug-image
        // rotation. Never save every recognition frame.
        std::map<CultivatedAnimalType, int> best_counts;

        struct Page
        {
            bool valid = false;
            bool left = false;
            bool right = false;
            bool partial = false;
            int labels = 0;
            std::string signature;
        };

        const auto on_harvest_page = [](const cv::Mat& frame) {
            if (frame.empty()) {
                return false;
            }
            Matcher confirm(frame);
            confirm.set_task_info(std::string(HarvestReadyTask));
            return confirm.analyze().has_value();
        };
        const auto observe = [&](const cv::Mat& frame, const std::string& suffix) {
            Page page;
            if (!on_harvest_page(frame)) {
                LogWarn << "SeedMax harvest scan: confirmation template absent" << suffix;
                return page;
            }
            page.valid = true;
            try {
                utils::save_debug_image(frame, "debug/blackflow_harvest", true, "BlackFlow harvest evidence", suffix);
            }
            catch (const std::exception& error) {
                LogWarn << "SeedMax harvest evidence write failed" << error.what();
            }
            // Share raw OCR between the unfiltered diagnostic pass and the
            // existing name normalizer. Expand vertically and to both edges.
            const Rect roi { 0, 275, frame.cols, std::min(145, frame.rows - 275) };
            OCRer::RawCache cache;
            OCRer raw(frame);
            raw.set_task_info(task);
            raw.set_roi(roi);
            raw.set_required({});
            raw.set_replace({});
            const auto raw_items = raw.analyze(&cache);
            OCRer filtered(frame);
            filtered.set_task_info(task);
            filtered.set_roi(roi);
            const auto items = filtered.analyze(&cache);
            std::map<CultivatedAnimalType, int> current_counts;
            if (items) {
                for (const auto& item : *items) {
                    if (const auto type = cultivated_animal_type_from_name(item.text); type.has_value()) {
                        ++current_counts[*type];
                    }
                }
            }
            if (raw_items) {
                for (const auto& item : *raw_items) {
                    // Name row only: ignore prices and unrelated HUD text.
                    if (item.rect.y < 315 || item.rect.y > 390 || item.rect.width < 24) {
                        continue;
                    }
                    ++page.labels;
                    page.signature += item.text + ":" + std::to_string(item.rect.x / 12) + ";";
                    const bool complete =
                        items && std::ranges::any_of(*items, [&](const auto& hit) {
                            return std::abs(hit.rect.x - item.rect.x) <= 12 && std::abs(hit.rect.y - item.rect.y) <= 12;
                        });
                    if (!complete && item.text.find("襁褓") != std::string::npos) {
                        page.partial = true;
                    }
                    page.left |= item.rect.x <= 45;
                    page.right |= item.rect.x + item.rect.width >= frame.cols - 45;
                }
            }
            // Overlapping viewports can contain the same animal. The maximum
            // count of each type in any one viewport is a conservative lower
            // bound; do not add counts across repeated screenshots.
            for (const auto& [type, count] : current_counts) {
                best_counts[type] = std::max(best_counts[type], count);
            }
            LogInfo << "SeedMax harvest scan" << suffix << "labels" << page.labels << "partial" << page.partial
                    << "left" << page.left << "right" << page.right;
            return page;
        };
        auto page = observe(ctrler()->get_image(), "initial");
        if (page.valid && (page.partial || page.left || page.right || best_counts.empty()) && !need_exit()) {
            sleep(250);
            const auto retry = observe(ctrler()->get_image(), "retry");
            if (retry.valid) {
                page = retry;
            }
            else {
                page.valid = false;
            }
        }

        // Probe a clipped side only while the confirmation button still
        // proves we are on the harvest page. Keep a wide overlap and a
        // finite budget; no swipe near the confirmation button.
        const auto scan_side = [&](bool toward_right, Page current) {
            for (int step = 0; step < 3 && current.valid && !need_exit(); ++step) {
                if (!ctrler()->swipe(
                        toward_right ? Point { 1060, 350 } : Point { 400, 350 },
                        toward_right ? Point { 690, 350 } : Point { 770, 350 },
                        350)) {
                    LogWarn << "SeedMax harvest swipe failed";
                    break;
                }
                sleep(450);
                if (need_exit()) {
                    break;
                }
                cv::Mat frame = ctrler()->get_image();
                if (!on_harvest_page(frame)) {
                    sleep(350);
                    frame = ctrler()->get_image();
                }
                const auto next =
                    observe(frame, std::string(toward_right ? "right" : "left") + std::to_string(step + 1));
                if (!next.valid) {
                    return next;
                }
                if (next.signature == current.signature) {
                    return next;
                }
                current = next;
                if (!(toward_right ? current.right : current.left) && !current.partial) {
                    break;
                }
            }
            return current;
        };
        const bool check_left = page.valid && page.left;
        if (page.valid && (page.right || (page.partial && !page.left))) {
            page = scan_side(true, page);
        }
        if (page.valid && check_left) {
            page = scan_side(false, page);
        }
        m_cultivated_animals = 0;
        m_cultivated_animal_types.clear();
        for (const auto& [type, count] : best_counts) {
            for (int i = 0; i < count; ++i) {
                m_cultivated_animal_types.emplace_back(type);
                LogInfo << "SeedMax harvest confirmed animal" << to_string(type);
            }
            m_cultivated_animals += count;
        }
        Log.info("BlackFlow cultivation harvest recognized", "count", m_cultivated_animals);
        auto info = basic_info_with_what("BlackFlowCultivationHarvest");
        info["details"]["count"] = m_cultivated_animals;
        info["details"]["floor"] = m_session->current_floor().value_or(0);
        json::array animals;
        for (const auto type : m_cultivated_animal_types) {
            animals.emplace_back(std::string(to_string(type)));
        }
        info["details"]["animals"] = std::move(animals);
        callback(AsstMsg::SubTaskExtraInfo, info);
        return true;
    }

    if (work == PendingWork::ApplyCultivationResult) {
        apply_cultivation_result(std::string(CultivatedCompletionEntry));
        return true;
    }
    return true;
}

std::vector<TextRect> BlackFlowCultivationTaskPlugin::recognize(const cv::Mat& image, const std::string& task) const
{
    const auto task_info = Task.get<OcrTaskInfo>(task);
    if (task_info == nullptr) {
        return {};
    }

    return recognize(image, task, task_info->text);
}

std::vector<TextRect> BlackFlowCultivationTaskPlugin::recognize(
    const cv::Mat& image,
    const std::string& task,
    const std::vector<std::string>& names) const
{
    if (names.empty()) {
        return {};
    }
    OCRer analyzer(image);
    analyzer.set_task_info(task);
    analyzer.set_required(names);
    const auto results = analyzer.analyze();
    return results.has_value() ? std::move(*results) : std::vector<TextRect> {};
}

int BlackFlowCultivationTaskPlugin::read_number(const cv::Mat& image, const std::string& task) const
{
    RoguelikeParameterAnalyzer analyzer(image);
    return analyzer.get_number(image, task);
}

void BlackFlowCultivationTaskPlugin::bind_completion(const std::string& task) const
{
    Task.set_task_base(std::string(CompletionAction), task);
}

void BlackFlowCultivationTaskPlugin::apply_cultivation_result(const std::string& completion_task)
{
    if (m_session == nullptr) {
        return;
    }

    const auto result = BlackFlowNodeExecution.get_task_result(std::string(CultivationResultTask));
    if (!result) {
        return;
    }

    m_session->set_cultivated_animal_types(m_cultivated_animal_types);

    json::value details = m_pending_details;
    details["details"]["result"] = json::object { { "text", std::to_string(m_cultivated_animals) } };

    std::string error;
    if (!m_session->apply_node_task_result(result->get(), details, &error)) {
        Log.error("BlackFlow cultivation result callback failed", error);
        return;
    }

    bind_completion(completion_task);
    if (m_session->fast_preparation() && m_session->fast_cultivation_can_finish_in_shop()) {
        Task.set_task_base(
            "BlackFlow@Roguelike@LocalFastCultivateFinishAction",
            "BlackFlow@Roguelike@LocalFastCultivateFinishDirect");
        Log.info("BlackFlow cultivation terminal: try direct exit after harvest confirmation");
    }
    report_outputs();
}
} // namespace asst::blackflow
