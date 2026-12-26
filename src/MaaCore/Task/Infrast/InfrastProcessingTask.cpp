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
    if (enter_facility(0, false)) {
        return true;
    }
    swipe_to_right_of_main_ui();
    if (enter_facility()) {
        return true;
    }
    // 兜底：基建总览处于其它缩放状态（实测整页缩到约 0.7 倍）时两个模板都匹配不到，
    // 退回用 OCR 找「加工站」房间文字直接点进去。
    if (ProcessTask(*this, { "InfrastProcessingEnterByOcr" }).run()) {
        return true;
    }
    return false;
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
            // 缓存被用光（前面已选走的干员都被移出）：重建一次再找，
            // 否则同一批计划里下一位干员会永远找不到。
            if (attempt == 0) {
                invalidate_material_synthesis_cache();
                if (!is_material_synthesis_operator_list()) {
                    return false;
                }
                swipe_to_the_left_of_operlist();
                continue;
            }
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

        const auto chosen = m_material_synthesis_operator_cache.at(*best_index);
        const bool is_configured = matches_operator_spec(chosen);
        (void)is_configured;
        // 一律移出缓存：被拒/心情用完的干员不会再被选中，配置里的干员如果需要复用，
        // 调用方重新 select_operator 时会重建缓存（按未被排除的候选重新扫描）。
        m_material_synthesis_operator_cache.erase(m_material_synthesis_operator_cache.begin() + *best_index);
        operator_changed = selection_changed;
        m_last_selected_operator_id = chosen.operator_id.empty() ? chosen.operator_ids.empty() ? std::string() : *chosen.operator_ids.begin() : chosen.operator_id;
        m_last_selected_operator_face = chosen.face_hash;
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
        if (!oper.operator_id.empty() && is_rejected_operator(oper.operator_id, m_rejected_operators)) {
            continue;
        }
        if (!oper.face_hash.empty() &&
            std::ranges::any_of(m_rejected_faces, [&](const std::string& rejected) {
                return Hasher::hamming(rejected, oper.face_hash) < face_hash_threshold;
            })) {
            continue;
        }

        // 技能交集无法唯一确定身份时，用干员名 OCR 确认（skill 图标会重合，名字不会）。
        // 加工站卡片的名字在 oper.name_img 里，直接复用 InfrastProductionTask 的现成实现。
        auto resolved = oper;
        // 不论技能图标是否认出来，身份为空时都用姓名确认：号角的 DIY·炽合金 图标分数只有 0.85 上下，
        // 偶尔整格认不出（skills 为空），只靠技能交集会漏掉这位干员。
        if (resolved.operator_id.empty()) {
            resolve_operator_identity(resolved);
        }

        // 被用户配置的干员放宽心情限制（心情不足时插件会按 LowMood 降低单批数量）
        const bool is_configured = matches_operator_spec(resolved);
        if (!is_configured && resolved.mood_ratio < MaterialSynthesisMoodThreshold) {
            continue;
        }

        const auto duplicate =
            std::ranges::find_if(m_material_synthesis_operator_cache, [&](const infrast::Oper& cached) {
                return same_material_synthesis_operator(cached, resolved, face_hash_threshold);
            });
        if (duplicate != m_material_synthesis_operator_cache.cend()) {
            continue;
        }

        // 驻扎生产设施（含训练室、回收站）的干员不选，避免拆散已进驻的设施；
        // 宿舍编号与未进驻不排除，宿舍中回满心情的技能干员仍是候选。
        // 用户明确指定的干员不受此限（明确要求优先使用）。
        if (!is_configured && stationed_in_production_facility(resolved)) {
            continue;
        }

        m_material_synthesis_operator_cache.emplace_back(resolved);
        ++result.new_candidates;
    }
    return result;
}

void asst::InfrastProcessingTask::set_operator_specs(std::vector<OperatorSpec> specs) noexcept
{
    m_operator_specs = std::move(specs);
}

void asst::InfrastProcessingTask::reject_operator(std::string operator_id)
{
    if (!operator_id.empty() && !is_rejected_operator(operator_id, m_rejected_operators)) {
        m_rejected_operators.emplace_back(std::move(operator_id));
    }
}

void asst::InfrastProcessingTask::reject_face(const std::string& face_hash)
{
    if (!face_hash.empty() && std::ranges::find(m_rejected_faces, face_hash) == m_rejected_faces.end()) {
        m_rejected_faces.emplace_back(face_hash);
    }
}

bool asst::InfrastProcessingTask::is_rejected_operator(
    const std::string& operator_id,
    const std::vector<std::string>& ids) const noexcept
{
    return std::ranges::find(ids, operator_id) != ids.end();
}

bool asst::InfrastProcessingTask::operator_allowed_for(const std::string& operator_id, const std::string& material_id) const noexcept
{
    if (m_operator_specs.empty()) {
        return false;
    }
    return std::ranges::any_of(m_operator_specs, [&](const OperatorSpec& spec) {
        return spec.operator_id == operator_id && (spec.material_ids.empty() || std::ranges::find(spec.material_ids, material_id) != spec.material_ids.end());
    });
}

bool asst::InfrastProcessingTask::spec_covers(const OperatorSpec& spec, const std::string& material_id, int material_rarity) noexcept
{
    const bool material_ok = spec.material_ids.empty() ||
                             std::ranges::find(spec.material_ids, material_id) != spec.material_ids.end();
    const bool rarity_ok = spec.rarities.empty() ||
                           std::ranges::find(spec.rarities, material_rarity) != spec.rarities.end();
    return material_ok && rarity_ok;
}

bool asst::InfrastProcessingTask::matches_operator_spec(const infrast::Oper& oper) const noexcept
{
    if (m_operator_specs.empty()) {
        return false;
    }
    const auto matched = [&](const std::string& id) {
        return is_rejected_operator(id, m_rejected_operators) == false &&
               (oper.operator_id == id || oper.operator_ids.contains(id));
    };
    return std::ranges::any_of(m_operator_specs, [&](const OperatorSpec& spec) { return matched(spec.operator_id); });
}

std::optional<size_t> asst::InfrastProcessingTask::find_best_material_synthesis_operator(
    const std::string& material_id,
    int material_rarity) const
{
    if (m_material_synthesis_operator_cache.empty()) {
        return std::nullopt;
    }

    // 用户设定的合成干员：按配置顺序取第一个在缓存里、且对该材料有规格的。
    // 这里找不到就直接不合成（不回落自动最优）：目的是省干员心情而不是抢产量。
    if (!m_operator_specs.empty()) {
        for (const auto& spec : m_operator_specs) {
            if (!spec_covers(spec, material_id, material_rarity)) {
                continue;
            }
            if (is_rejected_operator(spec.operator_id, m_rejected_operators)) {
                continue;
            }
            // 优先按精确身份匹配。技能交集只有在身份未知（operator_id 为空）时才用：
            // 熔泉和号角共用 ｢熔铸｣，交集里也有号角，按交集会点错人。
            const auto face_rejected = [&](const infrast::Oper& oper) {
                const int threshold = Task.get("InfrastOperFace")->special_params[0];
                return !oper.face_hash.empty() &&
                       std::ranges::any_of(m_rejected_faces, [&](const std::string& rejected) {
                           return Hasher::hamming(rejected, oper.face_hash) < threshold;
                       });
            };
            // 第一趟：精确身份（operator_id 一致）；第二趟：身份未知时按技能交集匹配。
            // 被拒绝的干员（按 id 或按脸）直接跳过，避免认错人时反复点同一个。
            for (const bool exact : { true, false }) {
                for (size_t i = 0; i < m_material_synthesis_operator_cache.size(); ++i) {
                    const auto& oper = m_material_synthesis_operator_cache.at(i);
                    if (face_rejected(oper)) {
                        continue;
                    }
                    const bool hit = exact ? oper.operator_id == spec.operator_id
                                           : (oper.operator_id.empty() && oper.operator_ids.contains(spec.operator_id));
                    if (hit) {
                        LogInfo << "MaterialSynthesis | operator spec hit" << spec.operator_id << "exact" << exact;
                        return i;
                    }
                }
            }
        }
        LogInfo << "MaterialSynthesis | no configured operator available for material" << material_id;
        return std::nullopt;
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
            const bool target_is_configured = matches_operator_spec(target);
            if (!target_is_configured && oper.mood_ratio < MaterialSynthesisMoodThreshold) {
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


std::optional<std::pair<int, int>> asst::InfrastProcessingTask::read_output_bonus()
{
    LogTraceFunction;
    const auto task_ptr = Task.get("MiniGame@MaterialSynthesis@OutputBonus");
    if (!task_ptr) {
        return std::nullopt;
    }
    RegionOCRer analyzer(ctrler()->get_image());
    analyzer.set_task_info(task_ptr);
    if (!analyzer.analyze()) {
        return std::nullopt;
    }
    const std::string& text = analyzer.get_result().text;
    // 形如 ｢10%+10%｣：前一个为基础产出概率，后一个为干员技能带来的加点
    const auto plus = text.find('+');
    if (plus == std::string::npos) {
        return std::nullopt;
    }
    int base = 0;
    int bonus = 0;
    const auto [ptr1, ec1] = std::from_chars(text.data(), text.data() + plus, base);
    const char* rest = text.c_str() + plus + 1;
    const auto [ptr2, ec2] = std::from_chars(rest, text.c_str() + text.size(), bonus);
    if (ec1 != std::errc {} || ec2 != std::errc {}) {
        return std::nullopt;
    }
    return std::pair { base, bonus };
}

bool asst::InfrastProcessingTask::release_operator()
{
    LogTraceFunction;
    if (need_exit()) {
        return false;
    }
    close_quick_formation_expand_role();
    swipe_to_the_left_of_operlist();

    // 加工站干员列表没有清空按钮：再点一次已选中的卡片即可取消选中
    InfrastOperImageAnalyzer analyzer(ctrler()->get_image());
    analyzer.set_to_be_calced(InfrastOperImageAnalyzer::ToBeCalced::Selected |
                              InfrastOperImageAnalyzer::ToBeCalced::FaceHash);
    if (!analyzer.analyze()) {
        Log.warn("MaterialSynthesis | release operator: operator list analyze failed");
        return false;
    }
    bool clicked = false;
    for (const auto& oper : analyzer.get_result()) {
        if (!oper.selected) {
            continue;
        }
        LogInfo << "MaterialSynthesis | release operator: deselect" << oper.operator_id;
        ctrler()->click(oper.rect);
        clicked = true;
        break;
    }
    if (!clicked) {
        Log.warn("MaterialSynthesis | release operator: no selected operator found");
    }

    if (!ProcessTask(*this, { "InfrastDormConfirmButton" }).run() || need_exit()) {
        Log.warn("MaterialSynthesis | release operator: confirm failed");
        return false;
    }
    ProcessTask verify(*this, { "MiniGame@MaterialSynthesis@Workshop" });
    verify.set_retry_times(2);
    if (!verify.run()) {
        Log.warn("MaterialSynthesis | release operator: not back at recipe page");
        return false;
    }
    return true;
}

void asst::InfrastProcessingTask::invalidate_material_synthesis_cache()
{
    m_material_synthesis_cache_valid = false;
    m_material_synthesis_operator_cache.clear();
    Log.info("MaterialSynthesis | operator cache invalidated");
}
