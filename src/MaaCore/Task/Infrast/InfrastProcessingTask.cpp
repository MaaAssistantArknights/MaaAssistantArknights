#include "InfrastProcessingTask.h"

#include <algorithm>
#include <ranges>

#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "Task/Infrast/InfrastScore.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Hasher.h"
#include "Vision/Infrast/InfrastOperImageAnalyzer.h"
#include "Vision/Matcher.h"
#include "Vision/RegionOCRer.h"

#include <charconv>

namespace
{
constexpr int MaxMaterialSynthesisOperatorPages = 100;
constexpr int MaxMaterialSynthesisCacheRebuilds = 1;
constexpr double MaterialSynthesisMoodThreshold = 1.0;
}

bool asst::InfrastProcessingTask::enter_workshop()
{
    LogTraceFunction;
    swipe_to_the_left_of_main_ui();
    if (!enter_facility(0, false)) {
        swipe_to_right_of_main_ui();
        if (!enter_facility()) {
            return false;
        }
    }
    return true;
}

bool asst::InfrastProcessingTask::_run()
{
    m_all_available_opers.clear();

    // 拦截统一走基类 check_room_shift_intent，非 Shift 视为本房间处理完成
    if (check_room_shift_intent() != RoomShiftIntent::Shift) {
        return true;
    }

    // 不是自定义的也换不了加工站
    if (!is_use_custom_opers()) {
        Log.info("skip this room");
        return true;
    }
    // 加工站，啥也造不了，随便写一个
    set_product("Placeholder");

    if (!enter_workshop()) {
        return false;
    }

    click_bottom_left_tab();

    ProcessTask(*this, { "InfrastProcessingEnterOperList" }).run();

    close_quick_formation_expand_role();

    for (int i = 0; i <= OperSelectRetryTimes; ++i) {
        if (need_exit()) {
            return false;
        }
        if (is_use_custom_opers()) {
            bool room_kept_unchanged = false;
            bool name_select_ret = swipe_and_select_custom_opers(false, false, &room_kept_unchanged);
            if (name_select_ret) {
                break;
            }
            if (room_kept_unchanged) {
                // 保持原样已由选人函数退出选人界面（停在房间页），此处补齐一次返回到主界面，
                // 对齐确认路径的退出深度，并跳过确认与剩余重试（循环后的确认是纯坐标点击，不识别界面）
                click_return_button();
                return true;
            }
            swipe_to_the_left_of_operlist();
            continue;
        }

        if (!opers_detect_with_swipe()) {
            return false;
        }
        break;
    }
    click_confirm_button();
    click_return_button();

    return true;
}

bool asst::InfrastProcessingTask::select_operator(
    const std::string& material_id,
    int material_rarity,
    bool& operator_changed)
{
    LogTraceFunction;

    operator_changed = false;
    if (need_exit()) {
        return false;
    }
    close_quick_formation_expand_role();
    // 现任加工站干员凭本设施编号豁免排除（心情满时连任，不被次优顶替）；
    // 每次进列表都重新采样，确认换人后采到的即新任
    detect_current_facility_number();
    bool selection_changed = false;
    for (int attempt = 0; attempt <= MaxMaterialSynthesisCacheRebuilds; ++attempt) {
        if (need_exit()) {
            return false;
        }

        if (!m_material_synthesis_cache_valid) {
            if (!rebuild_material_synthesis_cache()) {
                if (need_exit()) {
                    return false;
                }
                Log.warn("MaterialSynthesis | operator cache scan failed", attempt);
                invalidate_material_synthesis_cache();
                if (!is_material_synthesis_operator_list()) {
                    return false;
                }
                swipe_to_the_left_of_operlist();
                continue;
            }
        }
        else {
            Log.info("MaterialSynthesis | operator cache hit", m_material_synthesis_operator_cache.size());
            swipe_to_the_left_of_operlist();
            if (need_exit()) {
                return false;
            }
        }

        const auto best_index = find_best_material_synthesis_operator(material_id, material_rarity);
        if (!best_index) {
            Log.warn("MaterialSynthesis | no cached operator is available", material_id, material_rarity);
            return false;
        }
        const infrast::Oper target = m_material_synthesis_operator_cache.at(*best_index);

        if (!locate_and_select_material_synthesis_operator(target, selection_changed)) {
            if (need_exit()) {
                return false;
            }
            Log.warn("MaterialSynthesis | cached operator selection failed, rebuild cache", attempt);
            invalidate_material_synthesis_cache();
            if (!is_material_synthesis_operator_list()) {
                return false;
            }
            swipe_to_the_left_of_operlist();
            continue;
        }
        if (!confirm_material_synthesis_selection()) {
            if (need_exit()) {
                return false;
            }
            Log.warn("MaterialSynthesis | operator confirmation failed", attempt);
            invalidate_material_synthesis_cache();
            if (!is_material_synthesis_operator_list()) {
                return false;
            }
            swipe_to_the_left_of_operlist();
            continue;
        }

        const auto& chosen = m_material_synthesis_operator_cache.at(*best_index);
        const bool is_preferred = !m_preferred_operator_id.empty() &&
                                  (chosen.operator_id == m_preferred_operator_id ||
                                   chosen.operator_ids.contains(m_preferred_operator_id));
        if (!is_preferred) {
            // 自动选人时把用过的干员移出缓存，下一次换不同的；指定干员保留在缓存里复用
            m_material_synthesis_operator_cache.erase(m_material_synthesis_operator_cache.begin() + *best_index);
        }
        operator_changed = selection_changed;
        Log.info(
            "MaterialSynthesis | operator selected from cache",
            material_id,
            material_rarity,
            "remaining",
            m_material_synthesis_operator_cache.size());
        return true;
    }

    Log.error("MaterialSynthesis | operator selection failed after cache rebuild");
    return false;
}

bool asst::InfrastProcessingTask::rebuild_material_synthesis_cache()
{
    Log.info("MaterialSynthesis | full operator scan started");
    m_material_synthesis_operator_cache.clear();

    bool reached_end = false;
    for (int page = 0; page < MaxMaterialSynthesisOperatorPages && !need_exit(); ++page) {
        const auto scan_result = scan_material_synthesis_page();
        if (!scan_result) {
            invalidate_material_synthesis_cache();
            return false;
        }
        Log.trace(
            "MaterialSynthesis | operator cache page",
            page,
            "skilled operators",
            scan_result->skilled_operators,
            "new candidates",
            scan_result->new_candidates,
            "cached candidates",
            m_material_synthesis_operator_cache.size());
        // 与其他单人生产设施一致，进入首个没有本设施技能的页面即视为扫描完成。
        if (scan_result->skilled_operators == 0) {
            reached_end = true;
            break;
        }
        if (need_exit()) {
            invalidate_material_synthesis_cache();
            return false;
        }
        swipe_of_operlist();
    }
    if (need_exit()) {
        invalidate_material_synthesis_cache();
        return false;
    }
    swipe_to_the_left_of_operlist();
    if (need_exit()) {
        invalidate_material_synthesis_cache();
        return false;
    }
    if (!reached_end) {
        Log.error("MaterialSynthesis | operator scan exceeded page limit");
        invalidate_material_synthesis_cache();
        return false;
    }

    m_material_synthesis_cache_valid = true;
    Log.info("MaterialSynthesis | full operator scan completed", m_material_synthesis_operator_cache.size());
    return true;
}

std::optional<asst::InfrastProcessingTask::MaterialSynthesisScanResult>
    asst::InfrastProcessingTask::scan_material_synthesis_page()
{
    if (need_exit()) {
        return std::nullopt;
    }
    const auto image = ctrler()->get_image();
    InfrastOperImageAnalyzer analyzer(image);
    analyzer.set_to_be_calced(InfrastOperImageAnalyzer::ToBeCalced::All);
    analyzer.set_facility(facility_name());
    if (!analyzer.analyze()) {
        return std::nullopt;
    }
    analyzer.sort_by_loc();

    const int face_hash_threshold = Task.get("InfrastOperFace")->special_params[0];
    MaterialSynthesisScanResult result { static_cast<size_t>(analyzer.get_num_of_opers_with_skills()), 0 };
    for (const auto& oper : analyzer.get_result()) {
        if (oper.face_hash.empty()) {
            Log.warn("MaterialSynthesis | operator face hash is empty");
            return std::nullopt;
        }

        const bool is_preferred = !m_preferred_operator_id.empty() &&
                                  (oper.operator_id == m_preferred_operator_id ||
                                   oper.operator_ids.contains(m_preferred_operator_id));
        // 满心情才进候选；用户指定的干员放宽心情限制（后续心情处理会限制单批数量），
        // 避免心情未满时永远轮不到指定干员。
        if (!is_preferred && oper.mood_ratio < MaterialSynthesisMoodThreshold) {
            continue;
        }

        const auto duplicate =
            std::ranges::find_if(m_material_synthesis_operator_cache, [&](const infrast::Oper& cached) {
                return same_material_synthesis_operator(cached, oper, face_hash_threshold);
            });
        if (duplicate != m_material_synthesis_operator_cache.cend()) {
            continue;
        }

        // 驻扎生产设施（含训练室、回收站）的干员不选，避免拆散已进驻的设施；
        // 宿舍编号与未进驻不排除，宿舍中回满心情的技能干员仍是候选。
        // 用户明确指定的干员不受此限（明确要求优先使用）。
        if (!is_preferred && stationed_in_production_facility(oper)) {
            continue;
        }

        m_material_synthesis_operator_cache.emplace_back(oper);
        ++result.new_candidates;
    }
    return result;
}

void asst::InfrastProcessingTask::set_preferred_operator(std::string operator_id) noexcept
{
    m_preferred_operator_id = std::move(operator_id);
}

std::optional<size_t> asst::InfrastProcessingTask::find_best_material_synthesis_operator(
    const std::string& material_id,
    int material_rarity) const
{
    if (m_material_synthesis_operator_cache.empty()) {
        return std::nullopt;
    }

    // 指定干员：优先用它（仅当它在缓存里且满心情）；找不到则回落到自动最优。
    if (!m_preferred_operator_id.empty()) {
        for (size_t i = 0; i < m_material_synthesis_operator_cache.size(); ++i) {
            const auto& oper = m_material_synthesis_operator_cache.at(i);
            const bool matched = oper.operator_id == m_preferred_operator_id ||
                                 oper.operator_ids.contains(m_preferred_operator_id);
            if (matched) {
                LogInfo << "MaterialSynthesis | preferred operator hit" << m_preferred_operator_id << i;
                return i;
            }
        }
        LogInfo << "MaterialSynthesis | preferred operator not in cache (not owned or has no workshop skill),"
                << "fallback to best" << m_preferred_operator_id;
    }

    std::vector<infrast::ScoreOper> score_opers;
    score_opers.reserve(m_material_synthesis_operator_cache.size());
    for (const auto& oper : m_material_synthesis_operator_cache) {
        infrast::ScoreOper score_oper;
        for (const auto& skill : oper.skills) {
            score_oper.skills.emplace(skill.id);
        }
        score_oper.operator_id = oper.operator_id;
        score_oper.face_hash = oper.face_hash;
        score_oper.mood_ratio = oper.mood_ratio;
        score_opers.emplace_back(std::move(score_oper));
    }

    infrast::ScoreContext context;
    context.facility = facility_name();
    context.product = material_id;
    context.rarity = material_rarity;
    context.slots = 1;
    context.mood_threshold = MaterialSynthesisMoodThreshold;
    const auto result = infrast::select_best_opers(score_opers, context);
    if (result.indices.empty()) {
        return std::nullopt;
    }

    Log.info("MaterialSynthesis | cached operator score", result.score, material_id, material_rarity);
    return result.indices.front();
}

bool asst::InfrastProcessingTask::locate_and_select_material_synthesis_operator(
    const infrast::Oper& target,
    bool& selection_changed)
{
    const int face_hash_threshold = Task.get("InfrastOperFace")->special_params[0];
    std::vector<std::string> seen_face_hashes;
    int unchanged_pages = 0;
    for (int page = 0; page < MaxMaterialSynthesisOperatorPages && !need_exit(); ++page) {
        const auto image = ctrler()->get_image();
        InfrastOperImageAnalyzer analyzer(image);
        analyzer.set_to_be_calced(
            InfrastOperImageAnalyzer::ToBeCalced::Mood | InfrastOperImageAnalyzer::ToBeCalced::FaceHash |
            InfrastOperImageAnalyzer::ToBeCalced::Selected);
        if (!analyzer.analyze()) {
            return false;
        }
        analyzer.sort_by_loc();

        size_t new_faces = 0;
        for (const auto& oper : analyzer.get_result()) {
            if (oper.face_hash.empty()) {
                return false;
            }
            const bool seen = std::ranges::any_of(seen_face_hashes, [&](const std::string& face_hash) {
                return Hasher::hamming(face_hash, oper.face_hash) < face_hash_threshold;
            });
            if (!seen) {
                seen_face_hashes.emplace_back(oper.face_hash);
                ++new_faces;
            }

            if (!material_synthesis_avatar_matches(oper, target, face_hash_threshold)) {
                continue;
            }
            // 指定干员放宽心情限制（心情不足时插件会按 LowMood 降低单批数量）
            const bool target_is_preferred = !m_preferred_operator_id.empty() &&
                                             (target.operator_id == m_preferred_operator_id ||
                                              target.operator_ids.contains(m_preferred_operator_id));
            if (!target_is_preferred && oper.mood_ratio < MaterialSynthesisMoodThreshold) {
                return false;
            }
            Log.info("MaterialSynthesis | cached operator located", page);
            if (need_exit()) {
                return false;
            }
            // 加工站和发电站一样只有一个位置；目标已选中时无需清空，选择新目标时由列表直接替换。
            const bool already_selected = oper.selected;
            if (!already_selected) {
                ctrler()->click(oper.rect);
                sleep(500);
            }
            else {
                Log.info("MaterialSynthesis | cached operator is already selected");
            }
            if (!review_material_synthesis_selection(target)) {
                return false;
            }
            selection_changed = selection_changed || !already_selected;
            return true;
        }

        if (page != 0 && new_faces == 0) {
            if (++unchanged_pages >= 2) {
                break;
            }
        }
        else {
            unchanged_pages = 0;
        }
        if (need_exit()) {
            return false;
        }
        swipe_of_operlist();
    }
    return false;
}

bool asst::InfrastProcessingTask::review_material_synthesis_selection(const infrast::Oper& target)
{
    if (need_exit()) {
        return false;
    }

    // 加工站只有一个位置，点击新干员后会直接替换原选择，可在当前页复核目标头像和选中数量。
    InfrastOperImageAnalyzer analyzer(ctrler()->get_image());
    analyzer.set_to_be_calced(
        InfrastOperImageAnalyzer::ToBeCalced::FaceHash | InfrastOperImageAnalyzer::ToBeCalced::Selected);
    if (!analyzer.analyze()) {
        return false;
    }

    const int face_hash_threshold = Task.get("InfrastOperFace")->special_params[0];
    size_t selected_count = 0;
    bool target_selected = false;
    for (const auto& oper : analyzer.get_result()) {
        if (!oper.selected) {
            continue;
        }
        ++selected_count;
        target_selected = target_selected || material_synthesis_avatar_matches(oper, target, face_hash_threshold);
    }

    Log.info("MaterialSynthesis | operator selection review", selected_count, target_selected);
    return selected_count == 1 && target_selected;
}

bool asst::InfrastProcessingTask::confirm_material_synthesis_selection()
{
    if (need_exit()) {
        return false;
    }

    // 仅执行页面确认，不提交常规基建任务的待确认干员或排班状态。
    if (!ProcessTask(*this, { "InfrastDormConfirmButton" }).run() || need_exit()) {
        return false;
    }
    ProcessTask verify(*this, { "MiniGame@MaterialSynthesis@Workshop" });
    verify.set_retry_times(2);
    return verify.run();
}

bool asst::InfrastProcessingTask::is_material_synthesis_operator_list() const
{
    if (need_exit()) {
        return false;
    }

    const cv::Mat image = ctrler()->get_image();
    Matcher analyzer(image);
    analyzer.set_task_info("BattleQuickFormationExpandRole");
    if (analyzer.analyze()) {
        return true;
    }
    analyzer.set_task_info("InfrastCloseQuickFormationExpandRole");
    return analyzer.analyze().has_value();
}

bool asst::InfrastProcessingTask::same_material_synthesis_operator(
    const infrast::Oper& lhs,
    const infrast::Oper& rhs,
    int face_hash_threshold)
{
    if (lhs.skills != rhs.skills || !material_synthesis_avatar_matches(lhs, rhs, face_hash_threshold)) {
        return false;
    }
    if (!lhs.operator_id.empty() && !rhs.operator_id.empty() && lhs.operator_id != rhs.operator_id) {
        return false;
    }
    if (!lhs.operator_ids.empty() && !rhs.operator_ids.empty() &&
        std::ranges::none_of(lhs.operator_ids, [&](const std::string& id) { return rhs.operator_ids.contains(id); })) {
        return false;
    }
    return true;
}

bool asst::InfrastProcessingTask::material_synthesis_avatar_matches(
    const infrast::Oper& lhs,
    const infrast::Oper& rhs,
    int face_hash_threshold)
{
    if (lhs.face_hash.empty() || rhs.face_hash.empty()) {
        return false;
    }
    return Hasher::hamming(lhs.face_hash, rhs.face_hash) < face_hash_threshold;
}


int asst::InfrastProcessingTask::read_output_bonus_percent()
{
    LogTraceFunction;
    const auto task_ptr = Task.get("MiniGame@MaterialSynthesis@OutputBonus");
    if (!task_ptr) {
        return -1;
    }
    RegionOCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info(task_ptr);
    if (!analyzer.analyze()) {
        return -1;
    }
    const std::string& text = analyzer.get_result().text;
    // 形如 ｢10%+10%｣：前一个为基础产出概率，后一个为干员技能带来的提升量
    const auto plus = text.find('+');
    if (plus == std::string::npos) {
        return -1;
    }
    int base = 0;
    int bonus = 0;
    const auto [ptr1, ec1] = std::from_chars(text.data(), text.data() + plus, base);
    const char* rest = text.c_str() + plus + 1;
    const auto [ptr2, ec2] = std::from_chars(rest, text.c_str() + text.size(), bonus);
    if (ec1 != std::errc {} || ec2 != std::errc {}) {
        return -1;
    }
    return bonus;
}

void asst::InfrastProcessingTask::invalidate_material_synthesis_cache()
{
    m_material_synthesis_cache_valid = false;
    m_material_synthesis_operator_cache.clear();
    Log.info("MaterialSynthesis | operator cache invalidated");
}
