#include "ItemConfig.h"

#include <meojson/json.hpp>
#include <ranges>
#include <string_view>

#include "Utils/Logger.hpp"

namespace
{
constexpr std::string_view ChipCatalystItemId = "32001";
}

bool asst::ItemConfig::parse(const json::value& json)
{
    LogTraceFunction;

    clear();
    std::unordered_map<std::string, int> material_sortid;
    std::unordered_set<std::string> non_chip_formula_item_ids;
    for (const auto& [id, item_json] : json.as_object()) {
        std::string name = item_json.at("name").as_string();
        m_item_name.emplace(id, std::move(name));
        m_all_item_id.emplace(id);
        for (const auto& [key, items] : {
                 std::pair { "greenTicketShop", &m_green_ticket_items },
                 std::pair { "parametricShop", &m_parametric_items },
             }) {
            if (const auto shop = item_json.find_value(key)) {
                const auto price = shop->find<int>("price");
                const auto quantity = shop->find<int>("quantity");
                // 绿票商品必须显式声明限额，只有寻访参数模型商店默认不限购。
                const auto limit = items == &m_parametric_items && !shop->contains("monthlyLimit")
                                       ? std::optional<int>(0)
                                       : shop->find<int>("monthlyLimit");
                if (!price || *price <= 0 || !quantity || *quantity <= 0 || !limit || *limit < 0) {
                    LogError << __FUNCTION__ << "invalid ticket shop item" << id << key;
                    return false;
                }
                items->emplace(id, TicketShopItem { *price, *quantity, *limit });
            }
        }
        if (auto rarity_opt = item_json.find<int>("rarity")) {
            m_item_rarity.emplace(id, *rarity_opt);
        }
        if (item_json.at("classifyType").as_string() == "MATERIAL") {
            material_sortid.emplace(id, item_json.at("sortId").as_integer());
            if (const auto formula = item_json.find<std::unordered_map<std::string, int>>("formula")) {
                m_item_formulas.emplace(id, *formula);
                // All dual-chip formulas in the current official data consume chip catalysts.
                if (!formula->contains(ChipCatalystItemId.data())) {
                    non_chip_formula_item_ids.emplace(id);
                }
            }
        }
    }

    m_ordered_material_item_id.clear();
    m_ordered_material_item_id.reserve(material_sortid.size());
    std::ranges::copy(material_sortid | std::views::keys, std::back_inserter(m_ordered_material_item_id));
    std::ranges::sort(m_ordered_material_item_id, std::less {}, [&](const std::string& name) -> int {
        return material_sortid[name];
    });

    m_ordered_non_chip_formula_item_id.clear();
    std::ranges::copy_if(
        m_ordered_material_item_id,
        std::back_inserter(m_ordered_non_chip_formula_item_id),
        [&](const std::string& id) { return non_chip_formula_item_ids.contains(id); });

    return true;
}

void asst::ItemConfig::clear()
{
    m_item_name.clear();
    m_item_rarity.clear();
    m_all_item_id.clear();
    m_ordered_material_item_id.clear();
    m_ordered_non_chip_formula_item_id.clear();
    m_item_formulas.clear();
    m_green_ticket_items.clear();
    m_parametric_items.clear();
}
