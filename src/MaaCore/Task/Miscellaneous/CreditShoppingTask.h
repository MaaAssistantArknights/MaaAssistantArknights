#pragma once

#include "Task/AbstractTask.h"

#include <cstdint>
#include <optional>
#include <vector>

#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/ItemConfig.h"

namespace asst
{
enum class MaterialPurchaseSource
{
    GreenTickets,
    ParametricModels,
    PremiumVoucher,
    AdvancedVoucher,
};

struct MaterialPurchaseOptions
{
    std::vector<MaterialPurchaseSource> sources;

    bool enabled() const noexcept { return !sources.empty(); }

    bool can_buy(const std::string& item_id) const;
    bool supports(MaterialPurchaseSource source, const std::string& item_id) const;
    static std::optional<MaterialPurchaseOptions> parse(const json::value& params);
};

class CreditShoppingTask final : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    virtual ~CreditShoppingTask() override = default;

    void set_black_list(std::vector<std::string> black_list);
    void set_white_list(std::vector<std::string> white_list);

    static constexpr int MaxCredit = 300;

    CreditShoppingTask& set_force_shopping_if_credit_full(bool force_shopping_if_credit_full) noexcept;
    CreditShoppingTask& set_only_buy_discount(bool only_buy_discount) noexcept;
    CreditShoppingTask& set_reserve_max_credit(bool reserve_max_credit) noexcept;
    CreditShoppingTask& set_info_credit_full(bool info_credit_full) noexcept;

    // 返回已确认获得的数量，结果不确定时返回 nullopt，禁止继续兑换。
    std::optional<std::int64_t>
        replenish_material(const std::string& item_id, int count, const MaterialPurchaseOptions& options);

protected:
    virtual bool _run() override;
    bool m_force_shopping_if_credit_full = false; // 设置是否防止信用值溢出
    bool m_only_buy_discount = false;             // 设置只购买折扣信用商品（未打折的白名单物品仍会购买）
    bool m_reserve_max_credit = false;            // 设置消耗信用点至300以下时停止购买商品（仍然会购买白名单物品）
    bool m_info_credit_full = false;              // 设置是否在不购买黑名单物品阶段通知信用点溢出
    bool verify_commodity_name(const TextRect& commodity) const;
    int credit_ocr();

    // 用于在信用商店界面识别商品信息左上角的折扣信息
    int discount_ocr(const Rect& commodity);

    bool credit_shopping(bool white_list_enabled, bool should_stop_on_credit);

    std::vector<std::string> m_shopping_list;
    bool m_is_white_list = false;

private:
    bool run_material_purchase_task(const std::string& name, int retry_times = RetryTimesDefault);
    std::optional<std::int64_t> buy_material_with_tickets(const std::string& item_id, int count, bool parametric);
    std::optional<std::int64_t> redeem_material_voucher(const std::string& item_id, int count, bool premium);
    std::optional<std::int64_t> purchase_selected_material(
        const std::string& item_id,
        int count,
        const ItemConfig::TicketShopItem& limits,
        MaterialPurchaseSource source);
    void report_material_purchase(const std::string& item_id, std::int64_t count, int cost, const std::string& what);
    bool dismiss_material_popup(const std::string& page);
    static std::optional<int> read_remaining_stock(const cv::Mat& image);
};
}
