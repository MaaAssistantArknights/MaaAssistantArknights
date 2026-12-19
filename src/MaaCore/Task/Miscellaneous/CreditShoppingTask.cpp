#include "CreditShoppingTask.h"

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/FeatureMatcher.h"
#include "Vision/Matcher.h"
#include "Vision/Miscellaneous/CreditShopImageAnalyzer.h"
#include "Vision/Miscellaneous/DepotImageAnalyzer.h"
#include "Vision/Miscellaneous/MaterialSynthesisImageAnalyzer.h"
#include "Vision/OCRer.h"
#include "Vision/RegionOCRer.h"

void asst::CreditShoppingTask::set_black_list(std::vector<std::string> black_list)
{
    m_shopping_list = std::move(black_list);
    m_is_white_list = false;
}

void asst::CreditShoppingTask::set_white_list(std::vector<std::string> black_list)
{
    m_shopping_list = std::move(black_list);
    m_is_white_list = true;
}

asst::CreditShoppingTask&
    asst::CreditShoppingTask::set_force_shopping_if_credit_full(bool force_shopping_if_credit_full) noexcept
{
    m_force_shopping_if_credit_full = force_shopping_if_credit_full;
    return *this;
}

asst::CreditShoppingTask& asst::CreditShoppingTask::set_only_buy_discount(bool only_buy_discount) noexcept
{
    m_only_buy_discount = only_buy_discount;
    return *this;
}

asst::CreditShoppingTask& asst::CreditShoppingTask::set_info_credit_full(bool info_credit_full) noexcept
{
    m_info_credit_full = info_credit_full;
    return *this;
}

asst::CreditShoppingTask& asst::CreditShoppingTask::set_reserve_max_credit(bool reserve_max_credit) noexcept
{
    m_reserve_max_credit = reserve_max_credit;
    return *this;
}

bool asst::CreditShoppingTask::verify_commodity_name(const TextRect& commodity) const
{
    if (commodity.text.empty()) {
        return false;
    }

    const auto product_name_task_ptr = Task.get<OcrTaskInfo>("CreditShop-ProductName");
    Rect name_roi = product_name_task_ptr->roi;
    name_roi.x += commodity.rect.x;
    name_roi.y += commodity.rect.y;

    OCRer ocr_analyzer(ctrler()->get_image());
    ocr_analyzer.set_roi(name_roi);
    ocr_analyzer.set_replace(product_name_task_ptr->replace_map);
    ocr_analyzer.set_required({ commodity.text });
    return ocr_analyzer.analyze().has_value();
}

int asst::CreditShoppingTask::credit_ocr()
{
    cv::Mat credit_image = ctrler()->get_image();
    OCRer credit_analyzer(credit_image);
    credit_analyzer.set_task_info("CreditShop-CreditOcr");
    credit_analyzer.set_replace(Task.get<OcrTaskInfo>("NumberOcrReplace")->replace_map);

    if (!credit_analyzer.analyze()) {
        Log.trace("ERROR:!credit_analyzer.analyze():");
        return -1;
    }

    const std::string& credit = credit_analyzer.get_result().front().text;

    if (credit.empty() || !std::ranges::all_of(credit, [](char c) -> bool { return std::isdigit(c); })) {
        return -1;
    }

    Log.trace("credit:", credit);

    return std::stoi(credit);
}

int asst::CreditShoppingTask::discount_ocr(const asst::Rect& commodity)
{
    const auto discount_ocr_task_ptr = Task.get<OcrTaskInfo>("CreditShop-DiscountOcr");
    Rect discount_roi = discount_ocr_task_ptr->roi;

    discount_roi.x += commodity.x;
    discount_roi.y += commodity.y;

    cv::Mat discount_image = ctrler()->get_image();
    OCRer discount_analyzer(discount_image);
    discount_analyzer.set_task_info("CreditShop-DiscountOcr");
    discount_analyzer.set_roi(discount_roi);

    if (!discount_analyzer.analyze()) {
        return 0;
    }

    std::string discount = discount_analyzer.get_result().front().text;

    Log.trace("discount:", discount);

    if (discount.size() != 2) {
        return 0;
    }

    int discount_number = 0;

    return utils::chars_to_number(discount, discount_number) ? discount_number : 0;
}

bool asst::CreditShoppingTask::credit_shopping(bool white_list_enabled, bool should_stop_on_credit)
{
    const cv::Mat& image = ctrler()->get_image();

    CreditShopImageAnalyzer shop_analyzer(image);
    if (white_list_enabled) {
        if (m_is_white_list) {
            shop_analyzer.set_white_list(m_shopping_list);
        }
        else {
            shop_analyzer.set_black_list(m_shopping_list);
        }
    }

    if (!shop_analyzer.analyze()) {
        return false;
    }
    const auto& shopping_list = shop_analyzer.get_result();

    for (const TextRect& commodity : shopping_list) {
        if (need_exit()) {
            return false;
        }
        if (!m_is_white_list && m_reserve_max_credit) {
            int credit = credit_ocr();
            if (credit <= MaxCredit) {
                break;
            }
        }

        if (!m_is_white_list && m_only_buy_discount) {
            int discount = discount_ocr(commodity.rect);
            if (discount <= 0) {
                int credit = credit_ocr();
                if (credit > MaxCredit && m_info_credit_full) {
                    json::value cb_info = basic_info();
                    cb_info["what"] = "CreditFullOnlyBuyDiscount";
                    cb_info["details"] = json::object {
                        { "credit", credit },
                    };
                    callback(AsstMsg::SubTaskExtraInfo, cb_info);
                }
                break;
            }
        }

        // 因动画过渡等原因，ctrler()->click(commodity) 点击商品时可能失败，共可尝试 4 次
        // 若点击商品成功，则 CreditShop-BuyIt 的 ProcessTask 应顺利执行并返回 true
        bool bought = false;
        for (int clickCount = 0; clickCount <= 3; ++clickCount) {
            // 点击前复核一次商品名，避免动画或列表偏移导致盲点到错误商品。
            if (verify_commodity_name(commodity)) {
                ctrler()->click(commodity.rect);
            }
            if (ProcessTask(*this, { "CreditShop-BuyIt" }).run()) {
                bought = true;
                break;
            }
        }
        // 多次点击仍未进入购买流程，说明当前商品无法购买，跳过后续 NoMoney / 信用 OCR 检查
        if (!bought) {
            continue;
        }

        if (ProcessTask(*this, { "CreditShop-NoMoney" }).set_task_delay(0).set_retry_times(0).run()) {
            break;
        }
        if (need_exit()) {
            return false;
        }
        if (should_stop_on_credit) {
            int credit = credit_ocr();
            if (credit <= MaxCredit) { // 信用值不再溢出，停止购物
                break;
            }
        }
    }

    return true;
}

bool asst::CreditShoppingTask::_run()
{
    Log.trace(
        "CreditShopping: m_is_white_list:",
        m_is_white_list,
        " m_force_shopping_if_credit_full: ",
        m_force_shopping_if_credit_full);

    if (!m_force_shopping_if_credit_full) {
        return credit_shopping(true, false);
    }
    else {
        int credit = credit_ocr(); // 识别信用值，防止信用值溢出

        if (credit > MaxCredit) {  // 信用值溢出
            return credit_shopping(false, true);
        }
    }
    return true;
}

std::optional<std::int64_t>
    asst::CreditShoppingTask::buy_material_with_tickets(const std::string& item_id, int count, bool parametric)
{
    const int max_swipes = parametric ? 20 : 8;
    const auto limits = ItemData.get_ticket_shop_item(item_id, parametric);
    const auto click_task = Task.get<FeatureMatchTaskInfo>(
        parametric          ? "Parametric@Store@ClickItem"
        : item_id == "3302" ? "GreenTicket@Store@ReplenishClickSkillSummary"
                            : "GreenTicket@Store@ClickItem");
    if (!limits || !click_task || count <= 0) {
        LogWarn << __FUNCTION__ << "invalid ticket shop request" << item_id << count;
        return std::nullopt;
    }
    ProcessTask navigation(*this, { "GreenTicket@Store@ReplenishStoreBegin" });
    if (!navigation.override_next(
            "Store@ChooseTicketType",
            { parametric ? "Parametric@Store@ChooseTicketType" : "GreenTicket@Store@ReplenishChooseTicketType" }) ||
        need_exit() || !navigation.run()) {
        return std::nullopt;
    }

    for (int swipe = 0; swipe <= max_swipes && !need_exit(); ++swipe) {
        FeatureMatcher matcher(ctrler()->get_image());
        matcher.set_task_info(click_task);
        matcher.set_templ(item_id);
        const auto matches = matcher.analyze().value_or(FeatureMatcher::ResultsVec {});
        const auto match = std::ranges::find_if(matches, [&](const FeatureMatchRect& candidate) {
            return click_task->roi.include(candidate.rect);
        });
        if (match != matches.end()) {
            if (need_exit() || !ctrler()->click(match->rect)) {
                return std::nullopt;
            }
            std::optional<std::int64_t> purchased;
            if (run_material_purchase_task("GreenTicket@Store@ReplenishPurchasePage", 3)) {
                purchased = purchase_selected_material(
                    item_id,
                    count,
                    *limits,
                    parametric ? MaterialPurchaseSource::ParametricModels : MaterialPurchaseSource::GreenTickets);
            }
            if ((!purchased || *purchased == 0) &&
                (!dismiss_material_popup("GreenTicket@Store@ReplenishPurchasePage") ||
                 !run_material_purchase_task("GreenTicket@Store@ReplenishStoreCheck", 3))) {
                return std::nullopt;
            }
            return purchased;
        }
        if (swipe < max_swipes && !run_material_purchase_task("RedTicket@Store@Swipe")) {
            return std::nullopt;
        }
    }
    LogWarn << __FUNCTION__ << "could not locate ticket shop material" << item_id;
    return std::nullopt;
}

std::optional<std::int64_t> asst::CreditShoppingTask::purchase_selected_material(
    const std::string& item_id,
    int count,
    const ItemConfig::TicketShopItem& limits,
    MaterialPurchaseSource source)
{
    const bool parametric = source == MaterialPurchaseSource::ParametricModels;
    const int unit_price = limits.price;
    const int bundle_size = limits.quantity;
    const int monthly_limit = limits.monthly_limit;
    count = count / bundle_size + (count % bundle_size != 0);
    if (monthly_limit != 0) {
        count = std::min(count, monthly_limit);
    }
    const auto stock_sufficient = [&](std::optional<int> remaining) {
        return remaining ? *remaining >= count && (monthly_limit == 0 || *remaining <= monthly_limit)
                         : monthly_limit == 0;
    };
    const std::string balance_task =
        parametric ? "Parametric@Store@PurchaseBalance" : "GreenTicket@Store@ReplenishPurchaseBalance";
    const auto recognize_name = [&](const cv::Mat& image) {
        OCRer analyzer(image);
        analyzer.set_task_info(
            parametric ? "Parametric@Store@PurchaseName" : "GreenTicket@Store@ReplenishPurchaseName");
        analyzer.set_required({ ItemData.get_item_name(item_id) });
        const auto names = analyzer.analyze();
        return names && names->size() == 1 && names->front().score >= 0.9;
    };
    const auto initial_image = ctrler()->get_image();
    const auto initial_stock = read_remaining_stock(initial_image);
    if (initial_stock) {
        count = std::min(count, *initial_stock);
    }
    const auto initial_balance = MaterialSynthesisImageAnalyzer::read_number(initial_image, balance_task);
    if (!recognize_name(initial_image)) {
        return std::nullopt;
    }
    if (initial_stock == 0) {
        return 0;
    }
    if (count <= 0 ||
        MaterialSynthesisImageAnalyzer::read_number(initial_image, "GreenTicket@Store@ReplenishPurchaseQuantity") !=
            1 ||
        !stock_sufficient(initial_stock) || !initial_balance) {
        LogWarn << __FUNCTION__ << "purchase identity, remaining stock or balance could not be confirmed" << item_id
                << count << initial_stock.value_or(-1) << monthly_limit;
        return std::nullopt;
    }
    count = std::min(count, *initial_balance / unit_price);
    if (count == 0) {
        return 0;
    }
    // 兑换缺口、库存和余额允许的最大数量；付款前复核，数量被界面额外钳制时不付款。
    for (int selected = 1; selected < count; ++selected) {
        if (need_exit() || !run_material_purchase_task("Store@Increase")) {
            return std::nullopt;
        }
    }
    const auto image = ctrler()->get_image();
    const auto selected =
        MaterialSynthesisImageAnalyzer::read_number(image, "GreenTicket@Store@ReplenishPurchaseQuantity");
    const auto price =
        MaterialSynthesisImageAnalyzer::read_number(image, "GreenTicket@Store@ReplenishPurchaseTotalPrice");
    const auto balance = MaterialSynthesisImageAnalyzer::read_number(image, balance_task);
    const auto remaining = read_remaining_stock(image);
    if (need_exit() || !recognize_name(image) || !selected || !price || !balance || *selected != count ||
        !stock_sufficient(remaining) || *price <= 0 || *balance < *price ||
        static_cast<std::int64_t>(unit_price) * count != *price) {
        LogWarn << __FUNCTION__ << "purchase identity, quantity, stock, price or balance could not be confirmed"
                << item_id << count << selected.value_or(-1) << remaining.value_or(-1) << price.value_or(-1)
                << balance.value_or(-1);
        return std::nullopt;
    }
    // 保留默认识别重试以等待收据；付款节点只执行一次，任务链不会回到付款节点。
    if (!run_material_purchase_task("GreenTicket@Store@ReplenishPurchase") || need_exit()) {
        return std::nullopt;
    }
    const auto purchased_count = static_cast<std::int64_t>(count) * bundle_size;
    report_material_purchase(
        item_id,
        purchased_count,
        *price,
        parametric ? "ParametricPurchased" : "GreenTicketPurchased");
    return purchased_count;
}

void asst::CreditShoppingTask::report_material_purchase(
    const std::string& item_id,
    std::int64_t count,
    int cost,
    const std::string& what)
{
    auto info = basic_info_with_what(what);
    info["details"] = json::object {
        { "material", ItemData.get_item_name(item_id) },
        { "material_id", item_id },
        { "count", count },
        { "cost", cost },
    };
    callback(AsstMsg::SubTaskExtraInfo, info);
}

bool asst::CreditShoppingTask::run_material_purchase_task(const std::string& name, int retry_times)
{
    return !need_exit() && ProcessTask(*this, { name }).set_retry_times(retry_times).run();
}

bool asst::CreditShoppingTask::dismiss_material_popup(const std::string& page)
{
    if (need_exit()) {
        return false;
    }
    OCRer popup(ctrler()->get_image());
    popup.set_task_info(page);
    if (!popup.analyze()) {
        return true;
    }
    if (need_exit() || !ctrler()->press_esc() || !sleep(500) || need_exit()) {
        return false;
    }
    popup.set_image(ctrler()->get_image());
    return !popup.analyze();
}

std::optional<int> asst::CreditShoppingTask::read_remaining_stock(const cv::Mat& image)
{
    const auto task = Task.get<OcrTaskInfo>("GreenTicket@Store@ReplenishPurchaseStock");
    if (!task) {
        LogWarn << __FUNCTION__ << "missing green ticket stock observation configuration";
        return std::nullopt;
    }
    RegionOCRer analyzer(image);
    analyzer.set_task_info(task);
    analyzer.set_use_raw(true);
    analyzer.set_required({});
    analyzer.set_replace({});
    const auto result = analyzer.analyze();
    if (!result || result->score < 0.9) {
        return std::nullopt;
    }
    auto text = result->text;
    utils::string_trim(text);
    for (const auto& prefix : task->text) {
        if (prefix.empty() || !text.starts_with(prefix)) {
            continue;
        }
        auto number = text.substr(prefix.size());
        utils::string_trim(number);
        if (number.empty() || number.front() < '0' || number.front() > '9') {
            continue;
        }
        int remaining = 0;
        if (utils::chars_to_number<int, true>(number, remaining)) {
            return remaining;
        }
    }
    return std::nullopt;
}

bool asst::MaterialPurchaseOptions::supports(MaterialPurchaseSource source, const std::string& item_id) const
{
    const auto rarity = ItemData.get_item_rarity(item_id);
    const bool elite_material = item_id.starts_with("30") || item_id.starts_with("31");
    switch (source) {
    case MaterialPurchaseSource::GreenTickets:
        return ItemData.get_ticket_shop_item(item_id).has_value();
    case MaterialPurchaseSource::ParametricModels:
        return ItemData.get_ticket_shop_item(item_id, true).has_value();
    case MaterialPurchaseSource::PremiumVoucher:
        return rarity == 3 && elite_material;
    case MaterialPurchaseSource::AdvancedVoucher:
        return rarity == 2 && elite_material;
    }
    return false;
}

bool asst::MaterialPurchaseOptions::can_buy(const std::string& item_id) const
{
    return std::ranges::any_of(sources, [&](auto source) { return supports(source, item_id); });
}

std::optional<asst::MaterialPurchaseOptions> asst::MaterialPurchaseOptions::parse(const json::value& params)
{
    MaterialPurchaseOptions options;
    if (params.contains("material_purchase_sources")) {
        const auto sources = params.find<std::vector<std::string>>("material_purchase_sources");
        if (!sources) {
            return std::nullopt;
        }
        const std::unordered_map<std::string, MaterialPurchaseSource> names {
            { "GreenTickets", MaterialPurchaseSource::GreenTickets },
            { "ParametricModels", MaterialPurchaseSource::ParametricModels },
            { "PremiumVoucher", MaterialPurchaseSource::PremiumVoucher },
            { "AdvancedVoucher", MaterialPurchaseSource::AdvancedVoucher },
        };
        for (const auto& name : *sources) {
            const auto found = names.find(name);
            if (found == names.end() || std::ranges::find(options.sources, found->second) != options.sources.end()) {
                LogError << __FUNCTION__ << "unknown or duplicate material source" << name;
                return std::nullopt;
            }
            options.sources.push_back(found->second);
        }
    }
    else {
        // 保留已有调用方的独立开关；新来源列表存在时以列表为准，空列表即全部关闭。
        for (const auto& [key, source] : {
                 std::pair { "buy_materials_with_green_tickets", MaterialPurchaseSource::GreenTickets },
                 std::pair { "buy_materials_with_parametric_models", MaterialPurchaseSource::ParametricModels },
             }) {
            const auto value = params.find_value(key);
            if (value && !value->is<bool>()) {
                return std::nullopt;
            }
            if (params.get(key, false)) {
                options.sources.push_back(source);
            }
        }
    }
    return options;
}

std::optional<std::int64_t> asst::CreditShoppingTask::replenish_material(
    const std::string& item_id,
    int count,
    const MaterialPurchaseOptions& options)
{
    if (count <= 0 || !options.can_buy(item_id)) {
        return 0;
    }
    std::int64_t acquired = 0;
    for (const auto source : options.sources) {
        if (need_exit()) {
            return std::nullopt;
        }
        if (!options.supports(source, item_id)) {
            continue;
        }
        const bool voucher =
            source == MaterialPurchaseSource::PremiumVoucher || source == MaterialPurchaseSource::AdvancedVoucher;
        do {
            const auto result =
                voucher ? redeem_material_voucher(item_id, count, source == MaterialPurchaseSource::PremiumVoucher)
                        : buy_material_with_tickets(item_id, count, source == MaterialPurchaseSource::ParametricModels);
            if (need_exit() || (voucher && (!dismiss_material_popup("MaterialPurchase@VoucherSelect") ||
                                            !dismiss_material_popup("MaterialPurchase@VoucherDetail")))) {
                return std::nullopt;
            }
            if (!result) {
                return std::nullopt;
            }
            if (*result == 0) {
                break;
            }
            acquired += *result;
            if (*result >= count) {
                return acquired;
            }
            count -= static_cast<int>(*result);
            // 收据确认且仍有缺口时，重新定位同类的下一叠券。凭证商店不分批付款。
        } while (voucher);
    }
    return acquired;
}

std::optional<std::int64_t>
    asst::CreditShoppingTask::redeem_material_voucher(const std::string& item_id, int count, bool premium)
{
    if (!run_material_purchase_task("MaterialPurchase@DepotBegin")) {
        return std::nullopt;
    }
    const std::string kind = premium ? "premium" : "advanced";
    const std::vector<std::string> ids { kind + "_material_issue_voucher", kind + "_material_voucher_perm" };
    std::optional<ItemInfo> voucher;
    cv::Mat previous;
    DepotImageAnalyzer::clear_cached_templates();
    for (int page = 0; page < 20 && !need_exit(); ++page) {
        const auto image = ctrler()->get_image();
        OCRer tab(image);
        tab.set_task_info("MaterialPurchase@DepotConsumables");
        // ｢消耗物品｣ 在其他页签也可见，确认已离开 ｢养成材料｣ 页。
        Matcher material_tab(image);
        material_tab.set_task_info("DepotMaterialTab");
        const cv::Rect area(0, 100, 1280, 540);
        if (!tab.analyze() || !material_tab.analyze() || image.cols < area.br().x || image.rows < area.br().y) {
            return std::nullopt;
        }
        DepotImageAnalyzer analyzer(image);
        analyzer.set_item_ids(ids);
        analyzer.set_is_basic(true);
        // 部分限时券和永久券图标相同，只定位图标，数量在领取页单独确认。
        const bool scanned = analyzer.analyze(true);
        DepotImageAnalyzer::clear_cached_templates();
        if (!scanned) {
            return std::nullopt;
        }
        for (const auto& id : ids) {
            const auto found = analyzer.get_result().find(id);
            if (found != analyzer.get_result().end()) {
                voucher = found->second;
                break;
            }
        }
        if (voucher) {
            break;
        }
        const auto viewport = image(area);
        if (!previous.empty() && cv::norm(previous, viewport, cv::NORM_L1) / viewport.total() < 1.0) {
            return 0;
        }
        previous = viewport.clone();
        if (!run_material_purchase_task("DepotSlowlySwipeToTheRight")) {
            return std::nullopt;
        }
    }
    if (!voucher || need_exit() || !ctrler()->click(voucher->rect) ||
        !run_material_purchase_task("MaterialPurchase@VoucherDetail", 3)) {
        return std::nullopt;
    }
    OCRer title(ctrler()->get_image());
    title.set_task_info("MaterialPurchase@VoucherName");
    title.set_required({ ItemData.get_item_name(voucher->item_id) });
    if (!title.analyze() || !run_material_purchase_task("MaterialPurchase@VoucherUse")) {
        return std::nullopt;
    }
    const auto initial = ctrler()->get_image();
    const auto owned = MaterialSynthesisImageAnalyzer::read_number(initial, "MaterialPurchase@VoucherOwned");
    if (!owned || *owned <= 0 ||
        MaterialSynthesisImageAnalyzer::read_number(initial, "MaterialPurchase@VoucherSelected") != 0) {
        return std::nullopt;
    }
    count = std::min(count, *owned);
    std::optional<Rect> target;
    previous.release();
    for (int page = 0; page < 10 && !need_exit(); ++page) {
        const auto image = ctrler()->get_image();
        FeatureMatcher matcher(image);
        matcher.set_task_info("MaterialPurchase@VoucherItem");
        matcher.set_templ(item_id);
        const auto matches = matcher.analyze();
        if (matches && matches->size() > 1) {
            return std::nullopt;
        }
        if (matches && matches->size() == 1) {
            target = matches->front().rect;
            break;
        }
        OCRer select(image);
        select.set_task_info("MaterialPurchase@VoucherSelect");
        const cv::Rect area(190, 190, 900, 365);
        if (!select.analyze() || image.cols < area.br().x || image.rows < area.br().y) {
            return std::nullopt;
        }
        const auto viewport = image(area);
        if (!previous.empty() && cv::norm(previous, viewport, cv::NORM_L1) / viewport.total() < 1.0) {
            // 已找到券但未能定位目标材料，不能据此推断券已用尽。
            return std::nullopt;
        }
        previous = viewport.clone();
        if (!run_material_purchase_task("MaterialPurchase@VoucherSwipe")) {
            return std::nullopt;
        }
    }
    if (!target) {
        return std::nullopt;
    }
    // 点击图标中心增加同一种材料，避开右上角减号。
    for (int selected = 0; selected < count; ++selected) {
        if (need_exit() || !ctrler()->click(target->center_zoom(0.2)) || !sleep(150)) {
            return std::nullopt;
        }
    }
    const auto image = ctrler()->get_image();
    if (need_exit() ||
        MaterialSynthesisImageAnalyzer::read_number(image, "MaterialPurchase@VoucherSelected") != count ||
        MaterialSynthesisImageAnalyzer::read_number(image, "MaterialPurchase@VoucherOwned") != owned) {
        return std::nullopt;
    }
    if (!run_material_purchase_task("MaterialPurchase@VoucherConfirm") || need_exit()) {
        return std::nullopt;
    }
    report_material_purchase(item_id, count, count, premium ? "PremiumVoucherRedeemed" : "AdvancedVoucherRedeemed");
    return count;
}
