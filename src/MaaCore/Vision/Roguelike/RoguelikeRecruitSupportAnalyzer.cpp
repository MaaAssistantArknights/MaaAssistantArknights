#include "RoguelikeRecruitSupportAnalyzer.h"

#include <boost/regex.hpp>

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"
#include "Utils/Logger.hpp"
#include "Vision/OCRer.h"
#include "Vision/Roguelike/RoguelikeRecruitImageAnalyzer.h"
#include "Vision/SupportUnitAnalyzer.h"

bool asst::RoguelikeRecruitSupportAnalyzer::analyze()
{
    LogTraceFunction;

    if (m_mode == battle::roguelike::SupportAnalyzeMode::ChooseSupportBtn) {
        if (!match_choose_support_btn(&m_choose_support_result)) {
            return false;
        }
        Log.info(__FUNCTION__, "| ChooseSupportBtn");
        return true;
    }
    else if (m_mode == battle::roguelike::SupportAnalyzeMode::AnalyzeChars) {
        const auto cards = SupportUnitAnalyzer::analyze_cards(m_image);

        m_char_result.clear();
        for (const auto& card : cards) {
            if (card.level <= 0) {
                LogDebug << __FUNCTION__ << "skip unread level" << card.name << card.level;
                continue;
            }

            std::string name = card.name;
            if (!m_required.empty()) {
                const auto matched = match_required_name(name);
                if (!matched) {
                    continue;
                }
                name = *matched;
            }

            battle::roguelike::RecruitSupportCharInfo char_info {
                { name, card.flag_rect, card.elite, card.level },
                card.is_friend,
                card.elite,
                card.level,
            };

            // 助战招募最多精一
            const int rarity = BattleData.get_rarity(battle::Role::Unknown, name);
            if (rarity == 0) {
                // 非干员名，可能是屏幕边角，舍弃结果
                LogInfo << __FUNCTION__ << "can't get rarity of" << name;
                continue;
            }
            else if (rarity > 3 && card.elite == 2) {
                char_info.oper_info.elite = 1;
                char_info.oper_info.level = 60 + 10 * (rarity - 4);
            }

            LogDebug << __FUNCTION__ << "AnalyzeChars append" << char_info.oper_info.name << char_info.oper_info.rect
                     << "name_rect" << card.name_rect << char_info.oper_info.elite << char_info.oper_info.level
                     << card.is_friend << char_info.max_elite << char_info.max_level;
            m_char_result.push_back(char_info);
        }
        return !m_char_result.empty();
    }
    else if (m_mode == battle::roguelike::SupportAnalyzeMode::RefreshSupportBtn) {
        const auto refresh = analyze_refresh_btn();
        if (!refresh) {
            LogInfo << __FUNCTION__ << "RefreshSupportBtn analyze failed";
            return false;
        }
        if (!refresh->in_cooldown) {
            LogInfo << __FUNCTION__ << "RefreshSupportBtn no cooldown";
        }
        else {
            LogInfo << __FUNCTION__ << "RefreshSupportBtn cooldown" << refresh->remain_secs;
        }
        m_refresh_result = *refresh;
        return true;
    }

    return false;
}

asst::battle::roguelike::SupportPageState asst::RoguelikeRecruitSupportAnalyzer::detect_page() const
{
    LogTraceFunction;

    if (match_choose_support_btn() || match_own_recruit_list()) {
        LogDebug << __FUNCTION__ << "OwnRecruit";
        return battle::roguelike::SupportPageState::OwnRecruit;
    }

    // 助战页面已加载不代表存在可招募干员。
    // 肉鸽希望不足时整页可能灰化，此时正常 Flag 可能全部失配。
    // 后续调整页面判定时，别又把这两件事绑在一起。
    if (SupportUnitAnalyzer::match_flags(m_image).has_value()) {
        LogDebug << __FUNCTION__ << "SupportWithCards";
        return battle::roguelike::SupportPageState::SupportWithCards;
    }
    if (analyze_refresh_btn()) {
        LogDebug << __FUNCTION__ << "SupportLoadedNoFlags";
        return battle::roguelike::SupportPageState::SupportLoadedNoFlags;
    }

    LogDebug << __FUNCTION__ << "Unknown";
    return battle::roguelike::SupportPageState::Unknown;
}

bool asst::RoguelikeRecruitSupportAnalyzer::match_choose_support_btn(Rect* out_rect) const
{
    OCRer analyzer(m_image);
    const auto& task = Task.get<OcrTaskInfo>("RoguelikeChooseSupportBtnOcr");
    analyzer.set_roi(task->roi);
    analyzer.set_required(task->text);
    if (!analyzer.analyze()) {
        return false;
    }
    if (out_rect) {
        *out_rect = analyzer.get_result().front().rect;
    }
    return true;
}

std::optional<asst::battle::roguelike::RefreshSupportInfo>
    asst::RoguelikeRecruitSupportAnalyzer::analyze_refresh_btn() const
{
    OCRer analyzer(m_image);

    analyzer.set_task_info("RoguelikeRefreshSupportBtnOcr");
    if (analyzer.analyze()) {
        return battle::roguelike::RefreshSupportInfo { analyzer.get_result().front().rect, false, 0 };
    }

    analyzer.set_required({});
    analyzer.set_replace({ { "：", ":" } });
    if (!analyzer.analyze()) {
        return std::nullopt;
    }
    for (const auto& result : analyzer.get_result()) {
        LogDebug << __FUNCTION__ << "refresh ocr" << result.text << result.score;
        boost::smatch match_results;
        if (boost::regex_search(result.text, match_results, boost::regex("[0-9]{2}:[0-9]{2}:[0-9]{2}"))) {
            const auto& match_str = match_results[0].str();
            const auto& hour = std::atoi(match_str.substr(0, 2).c_str());
            const auto& min = std::atoi(match_str.substr(3, 2).c_str());
            const auto& sec = std::atoi(match_str.substr(6, 2).c_str());
            return battle::roguelike::RefreshSupportInfo { result.rect, true, 3600 * hour + 60 * min + sec };
        }
    }
    return std::nullopt;
}

bool asst::RoguelikeRecruitSupportAnalyzer::match_own_recruit_list() const
{
    RoguelikeRecruitImageAnalyzer recruit(m_image);
    return recruit.analyze();
}

std::optional<std::string> asst::RoguelikeRecruitSupportAnalyzer::match_required_name(const std::string& ocr_text) const
{
    auto& ocr_config = OcrConfig::get_instance();
    const std::string equ_text = ocr_config.process_equivalence_class(ocr_text);
    const bool ocr_is_known_oper = BattleData.get_rarity(battle::Role::Unknown, ocr_text) != 0;

    const std::string* exact = nullptr;
    const std::string* best_sub = nullptr;
    size_t best_len = 0;
    for (const auto& required : m_required) {
        const std::string equ_required = ocr_config.process_equivalence_class(required);
        if (equ_text == equ_required) {
            exact = &required;
            break;
        }
        if (equ_text.find(equ_required) != std::string::npos && equ_required.size() > best_len) {
            best_sub = &required;
            best_len = equ_required.size();
        }
    }
    if (exact) {
        return *exact;
    }
    if (!best_sub) {
        return std::nullopt;
    }
    // 逐卡结果若本身已是另一干员名（如异格包含原名），不得按子串收成 required
    if (ocr_is_known_oper) {
        return std::nullopt;
    }
    return *best_sub;
}
