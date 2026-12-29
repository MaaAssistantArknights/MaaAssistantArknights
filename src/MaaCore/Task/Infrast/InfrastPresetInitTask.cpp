#include "InfrastAbstractTask.h"
#include "Task/Interface/InfrastTask.h"

#include <map>
#include <ranges>
#include <regex>

#include "Config/Miscellaneous/BattleDataConfig.h"
#include "Config/Miscellaneous/InfrastConfig.h"
#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"
#include "Config/TemplResource.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/Infrast/InfrastOperImageAnalyzer.h"
#include "Vision/OCRer.h"
#include "Vision/RegionOCRer.h"

namespace asst
{
class InfrastPresetInitTask final : public InfrastAbstractTask
{
    using Config = infrast::CustomRoomConfig;

    enum Result
    {
        Uncertain,
        Matched,
        Mismatched
    };

    struct Facility
    {
        std::string key, name, title;
        int count;

        std::string label(int index) const { return title + (count > 1 ? std::to_string(index + 1) : ""); }
    };

    // 进驻总览顺序
    inline static const Facility facilities[] = {
        { "control", "Control", "控制中枢", 1 }, { "meeting", "Reception", "会客室", 1 },
        { "manufacture", "Mfg", "制造站", 5 },   { "trading", "Trade", "贸易站", 5 },
        { "power", "Power", "发电站", 3 },       { "hire", "Office", "办公室", 1 },
        { "recycle", "Recycle", "回收站", 1 }
    };
    inline static const std::map<std::string, std::string> products {
        { "Battle Record", "作战记录" },   { "Pure Gold", "贵金属" }, { "Dualchip", "芯片" },
        { "Originium Shard", "源石材料" }, { "LMD", "商法" },         { "Orundum", "协力" }
    };

    struct Room
    {
        int mentions = 0;
        std::string product;
        std::map<int, Config> slots;
    };

    std::map<std::pair<int, int>, Room> rooms;
    std::set<std::string> warnings, known, assigned;
    json::array layout;
    int plan_count = 0, total = 0, completed = 0, slot = -1;
    const Facility* facility = nullptr;
    std::string reason, expected_product;
    std::vector<std::string> observed;
    size_t capacity = 1;

    static bool trade(const std::string& product) { return product == "LMD" || product == "Orundum"; }

    bool parse_room(Room& room, const Facility& type, const json::value& data, int q)
    {
        const auto bad_flag = [&](const char* key) {
            return data.contains(key) && !data.at(key).is_boolean();
        };
        std::string product = data.get("product", std::string {});
        Config config;
        using Names = std::vector<std::string>;
        auto operators = data.find<Names>("operators");
        auto candidates = data.find<Names>("candidates");
        if (bad_flag("skip") || bad_flag("sort") || bad_flag("autofill") || bad_flag("use_operator_groups") ||
            (data.contains("product") &&
             (!products.contains(product) || type.name != (trade(product) ? "Trade" : "Mfg"))) ||
            (!operators && data.contains("operators")) || (!candidates && data.contains("candidates"))) {
            return false;
        }
        config.names = std::move(operators).value_or(Names {});
        std::erase(config.names, std::string {});
        const bool dynamic = data.get("autofill", false) || data.get("use_operator_groups", false) ||
                             (candidates && std::ranges::any_of(*candidates, [](const auto& n) { return !n.empty(); }));
        // 跳过写入的占位队列仍受保护。
        ++room.mentions;
        if (data.get("skip", false) || dynamic || config.names.empty()) {
            if (dynamic && !data.get("skip", false)) {
                warnings.insert("dynamic_room");
            }
            return true;
        }
        const auto limit = InfrastData.get_facility_info(type.name).max_num_of_opers;
        if (config.names.size() > size_t(limit)) {
            reason = "capacity";
            observed = { std::to_string(config.names.size()), std::to_string(limit) };
            return false;
        }
        for (const auto& name : config.names) {
            if (name.find_first_not_of(" \t\r\n") == std::string::npos) {
                return false;
            }
            if (!assigned.insert(name).second) {
                reason = "duplicate";
                observed = { name };
                return false;
            }
        }
        if (!product.empty() && !room.product.empty() && room.product != product) {
            reason = "conflict";
            observed = { room.product, product };
            return false;
        }
        room.product = product.empty() ? room.product : product;
        config.sort = data.get("sort", false);
        room.slots.emplace(q, std::move(config));
        ++total;
        return true;
    }

public:
    using InfrastAbstractTask::InfrastAbstractTask;

    bool parse(const json::array& plans)
    {
        for (const auto& type : facilities) {
            for (int i = 0; i < type.count; ++i) {
                known.emplace(normalize(type.label(i)));
            }
        }
        if (plans.size() > 3) {
            warnings.insert("extra_plans");
        }
        plan_count = static_cast<int>(std::min<size_t>(plans.size(), 3));
        for (int q = 0; q < plan_count; ++q) {
            slot = q;
            assigned.clear();
            const auto& plan = plans.at(q);
            if (!plan.is_object() || (plan.contains("rooms") && !plan.at("rooms").is_object())) {
                return false;
            }
            for (const auto& [key, list] : plan.get("rooms", json::object {})) {
                const auto* type = std::ranges::find(facilities, key, &Facility::key);
                if (type == std::end(facilities)) {
                    continue;
                }
                if (!list.is_array() || list.as_array().size() > size_t(type->count)) {
                    return false;
                }
                int i = 0;
                for (const auto& item : list.as_array()) {
                    facility = type;
                    m_cur_facility_index = i;
                    if (!item.is_object() || !parse_room(rooms[{ int(type - facilities), i++ }], *type, item, q)) {
                        return false;
                    }
                    facility = nullptr;
                    m_cur_facility_index = 0;
                }
            }
        }
        slot = -1;
        std::erase_if(rooms, [](const auto& entry) { return entry.second.slots.empty(); });
        if (!total) {
            reason = "empty";
            return false;
        }
        return true;
    }

    void reject()
    {
        LogError << __FUNCTION__ << reason << facility_name() << m_cur_facility_index << slot << observed;
        report("invalid", reason.empty() ? "format" : reason);
    }

private:
    bool on_run_fails() override { return false; }

    std::string facility_name() const override { return facility ? facility->name : ""; }

    size_t max_num_of_opers() const noexcept override { return capacity; }

    bool step(const std::string& task, int retries = RetryTimesDefault)
    {
        return ProcessTask(*this, { "InfrastPreset" + task }).set_retry_times(retries).run();
    }

    static auto normalize(const std::string& text) { return OcrConfig::get_instance().process_equivalence_class(text); }

    static auto read(const cv::Mat& image, const std::string& task, std::vector<std::string> required = {})
    {
        OCRer ocr(image);
        ocr.set_task_info("InfrastPreset" + task);
        ocr.set_required(std::move(required));
        return ocr.analyze().value_or(OCRer::ResultsVec {});
    }

    template <class F>
    Result retry(F check, bool retry_mismatch = false, int attempts = 3)
    {
        Result result = Uncertain;
        for (int i = 0; i < attempts && !need_exit() && (!i || sleep(500)); ++i) {
            result = check();
            if (result == Matched || (result == Mismatched && !retry_mismatch)) {
                break;
            }
        }
        return result;
    }

    Result identity()
    {
        return retry(
            [&] {
                RegionOCRer title(ctrler()->get_image());
                title.set_task_info("InfrastPresetEditorRoom");
                const auto label = title.analyze();
                const auto text = label ? normalize(label->text) : "";
                observed = { label ? label->text : "—" };
                if (text != normalize(facility->label(m_cur_facility_index))) {
                    reason = "room";
                    return known.contains(text) ? Mismatched : Uncertain;
                }
                return Matched;
            },
            true);
    }

    bool selector()
    {
        return retry([&] {
                   return read(ctrler()->get_image(), "SelectorRoom", { facility->title }).empty() ? Uncertain
                                                                                                   : Matched;
               }) == Matched;
    }

    // 预检显示总览原文，写入前再核对贸易订单或编辑器中的制造产物。
    Result product(const std::string& expected, const OCRer::ResultsVec& labels, Rect row, bool overview = false)
    {
        const bool order = facility->name == "Trade";
        const bool from_row = overview || order;
        return retry(
            [&] {
                std::set<std::string> found;
                observed.clear();
                const int top = row.y + row.height;
                for (const auto& label : from_row ? labels : read(ctrler()->get_image(), "EditorProduct")) {
                    const auto& r = label.rect;
                    if (from_row && (r.y < top - 2 || r.y + r.height > top + 45 || r.x + r.width <= row.x ||
                                     r.x >= row.x + row.width)) {
                        continue;
                    }
                    observed.push_back(label.text);
                    for (const auto& [name, word] : products) {
                        if (trade(name) == order && normalize(label.text).find(normalize(word)) != std::string::npos) {
                            found.insert(name);
                        }
                    }
                }
                expected_product = expected;
                if (!order && !expected.empty()) {
                    expected_product = products.at(expected) + " (" + expected + ")";
                }
                if (overview) {
                    const auto number = facility->count > 1 ? m_cur_facility_index + 1 : 0;
                    const auto text = found.size() == 1 && observed.size() == 1 ? observed.front() : "—";
                    layout.emplace_back(
                        json::array { facility->name,
                                      number,
                                      order || facility->name == "Mfg" ? text : "",
                                      !expected.empty() && found.size() != 1 });
                }
                const bool matches = expected.empty() || found.contains(expected);
                return found.size() != 1 ? Uncertain : matches ? Matched : Mismatched;
            },
            false,
            from_row ? 1 : 3);
    }

    static bool same(const cv::Mat& a, const cv::Mat& b)
    {
        const auto roi = make_rect<cv::Rect>(Task.get("InfrastPresetEdit")->roi);
        return a.size() == b.size() && a.type() == b.type() && (roi & cv::Rect({}, a.size())) == roi &&
               cv::norm(a(roi), b(roi), cv::NORM_L1) <= 0.5 * roi.area() * a.channels();
    }

    cv::Mat stable()
    {
        auto last = ctrler()->get_image();
        for (int i = 0, n = 0; i < 12 && !need_exit() && sleep(250); ++i) {
            auto image = ctrler()->get_image();
            n = same(last, image) ? n + 1 : 0;
            if (n >= 2) {
                return image;
            }
            last = std::move(image);
        }
        return {};
    }

    bool open_room(const Room& room)
    {
        reason = "room";
        const auto expected = facility->label(m_cur_facility_index);
        const auto overview = Task.get("InfrastPresetOverviewRoom")->roi;
        int uncertain = 0;
        std::vector<Rect> rejected;
        cv::Mat previous;
        for (int page = 0, attempt = 0; page < 18 && !need_exit();) {
            const auto image = stable();
            if (image.empty()) {
                return false;
            }
            if (!same(previous, image)) {
                rejected.clear();
            }
            previous = image;
            const auto labels = read(image, "OverviewRoom");
            std::vector<Rect> exact, partial;
            observed.clear();
            for (const auto& label : labels) {
                const auto r = label.rect;
                const auto text = normalize(label.text);
                observed.push_back(label.text);
                const bool numbered = text.find(normalize(expected)) != std::string::npos;
                if (text.find(normalize(facility->title)) == std::string::npos ||
                    (!numbered && label.text.find_first_of("0123456789") != std::string::npos) ||
                    std::ranges::any_of(rejected, [&](Rect p) {
                        return std::abs(p.x - r.x) <= 8 && std::abs(p.y - r.y) <= 8;
                    })) {
                    continue;
                }
                // 缺号候选只允许打开编辑器，房间身份仍须完整匹配才能操作。
                (numbered ? exact : partial).push_back(r);
            }
            bool rescan = false;
            for (const auto& r : exact.empty() ? partial : exact) {
                const Rect band { 430, r.y + r.height, 160, 100 };
                OCRer edit(image, band);
                edit.set_required(Task.get<OcrTaskInfo>("InfrastPresetEdit")->text);
                const auto buttons = edit.analyze();
                if (!buttons || buttons->size() != 1 || buttons->front().score < 0.85) {
                    continue;
                }
                const bool add = buttons->front().text == "添加队列";
                rescan = true;
                if (need_exit() || !same(image, ctrler()->get_image())) {
                    break;
                }
                const auto b = buttons->front().rect;
                ctrler()->click(Point { b.x + b.width / 2, b.y + b.height / 2 });
                if (!step("Editor", 5)) {
                    if (need_exit() || !step("Overview", 2)) {
                        return false;
                    }
                    break;
                }
                const auto id = identity();
                const int count = queue_count();
                const bool valid = id == Matched && count >= 0 && (!add || count == 0);
                reason = id == Matched && !valid ? "queue_count" : "room";
                const auto check = !valid                 ? Uncertain
                                   : room.product.empty() ? Matched
                                                          : product(room.product, labels, r);
                if (check == Matched) {
                    for (int i = count; i < room.slots.rbegin()->first; ++i) {
                        if (!room.slots.contains(i)) {
                            slot = room.slots.upper_bound(i)->first;
                            reason = "queue_gap";
                            return false;
                        }
                    }
                    return true;
                }
                if (!step("CloseEditor") || (id != Mismatched && !valid)) {
                    return false;
                }
                if (id == Mismatched) {
                    rejected.push_back(r);
                    break;
                }

                if (check == Mismatched || !trade(room.product) || ++uncertain >= 3 ||
                    (band.y + 45 > overview.y + overview.height && !step("OverviewDown"))) {
                    reason = check == Mismatched ? "product_mismatch" : "product_unknown";
                    return false;
                }
                break;
            }
            if (!rescan || ++attempt == 6) {
                if (!step("OverviewDown")) {
                    return false;
                }
                ++page;
                attempt = 0;
                rejected.clear();
            }
        }
        return false;
    }

    int queue_count()
    {
        static const std::regex count(R"((?:^|[^0-9])([0-3])/3(?:$|[^0-9]))");
        std::smatch match;
        const auto rows = read(ctrler()->get_image(), "Editor");
        return rows.size() == 1 && std::regex_search(rows[0].text, match, count) ? match[1].str()[0] - '0' : -1;
    }

    bool click_queue(int number, bool remove = false)
    {
        const bool add = number == 0;
        const std::string key = add ? "AddQueue" : remove ? "DeleteQueue" : "OpenQueue";
        const auto task = Task.get<OcrTaskInfo>("InfrastPreset" + key);
        const auto target_text = task->text.at(0) + (add ? "" : std::to_string(number));
        for (int page = 0; page < 4 && !need_exit(); ++page) {
            if (identity() != Matched || (remove && queue_count() != number)) {
                return false;
            }
            const auto labels = read(ctrler()->get_image(), key, { target_text });
            if (labels.size() == 1 && labels.front().score >= 0.85) {
                const auto r = labels.front().rect;
                const auto target = add ? r : r.move(task->rect_move);
                if (target.y + target.height <= 635 && !need_exit()) {
                    ctrler()->click(target);
                    return remove || sleep(800);
                }
            }
            if (!step(!page && !add && !remove ? "QueueTop" : "QueueDown")) {
                break;
            }
        }
        return false;
    }

    bool open_slot(bool allow_add = true)
    {
        const int count = queue_count();
        if (count < 0 || slot > count || (!allow_add && slot == count)) {
            reason = count < 0 ? "queue_count" : "queue_gap";
            return false;
        }
        if (slot == count) {
            reason = "create";
            if (!click_queue(0) || identity() != Matched || queue_count() != slot + 1) {
                return false;
            }
            report("created");
            reason = "navigation";
        }
        return click_queue(slot + 1) && step(capacity == 1 ? "OK" : "Selector", 5) && selector() && prepare();
    }

    bool trim(int keep)
    {
        const int last = slot;
        slot = -1;
        int count = queue_count();
        while (count > keep && !need_exit()) {
            slot = count - 1;
            reason = "delete";
            if (!click_queue(count, true) || need_exit() || !step("DeleteConfirm", 5) || !step("Editor", 5) ||
                identity() != Matched || !sleep(500) || queue_count() != count - 1) {
                return false;
            }
            report("deleted");
            --count;
        }
        return count > last && count <= keep && !need_exit();
    }

    bool prepare()
    {
        close_quick_formation_expand_role();
        return ProcessTask(*this, { "BattleQuickFormationExpandRole" }).set_retry_times(3).run() &&
               ProcessTask(*this, { "BattleQuickFormationRole-Pioneer" }).run() &&
               ProcessTask(*this, { "BattleQuickFormationRole-All", "BattleQuickFormationRole-All-OCR" }).run() &&
               ProcessTask(*this, { "InfrastCloseQuickFormationExpandRole" }).run() && sleep(500) && !need_exit();
    }

    // 独立扫描已选边框，防止干员检测漏卡后误清空。
    bool complete(const cv::Mat& image, const std::vector<infrast::Oper>& opers)
    {
        const auto task = Task.get<MatchTaskInfo>("InfrastOperSelected");
        if (task->special_params.empty() || task->color_scales.size() != 1 ||
            !std::holds_alternative<MatchTaskInfo::ColorRange>(task->color_scales.front())) {
            return false;
        }
        const auto& color = std::get<MatchTaskInfo::ColorRange>(task->color_scales.front());
        size_t count = 0;
        for (int i = 0; i < 12; ++i) {
            Rect strip = task->specific_rect;
            strip.x = 411 + i % 6 * 144;
            strip.y = 85 + i / 6 * 281;
            if (strip.empty() || !Rect(0, 0, image.cols, image.rows).include(strip)) {
                return false;
            }
            cv::Mat hsv, mask;
            cv::cvtColor(image(make_rect<cv::Rect>(strip)), hsv, cv::COLOR_BGR2HSV);
            cv::inRange(hsv, color.first, color.second, mask);
            if (cv::countNonZero(mask) < task->special_params.front()) {
                continue;
            }
            ++count;
            if (std::ranges::count_if(opers, [&](const auto& op) {
                    return op.selected && std::abs(op.rect.x - task->rect_move.x - strip.x) <= 4 &&
                           std::abs(op.rect.y - task->rect_move.y - strip.y) <= 4;
                }) != 1) {
                return false;
            }
        }
        return count <= capacity && count == size_t(std::ranges::count_if(opers, &infrast::Oper::selected));
    }

    Result review(const Config& config, bool after_selection = false)
    {
        return retry([&] {
            reason = "verify";
            observed.clear();
            auto image = ctrler()->get_image();
            InfrastOperImageAnalyzer analyzer(image);
            analyzer.set_to_be_calced(InfrastOperImageAnalyzer::ToBeCalced::Selected);
            if (!analyzer.analyze() || !complete(image, analyzer.get_result())) {
                return Uncertain;
            }
            std::map<int, std::string> selected;
            std::set<std::string> names;
            const auto replace = Task.get<OcrTaskInfo>("CharsNameOcrReplace");
            for (const auto& op : analyzer.get_result() | std::views::filter(&infrast::Oper::selected)) {
                reason = "verify";
                RegionOCRer name(op.name_img);
                name.set_replace(replace->replace_map, replace->replace_full);
                name.set_bin_expansion(0);
                const auto match = name.analyze();
                observed.push_back(match ? match->text : "—");
                if (!match || !BattleData.get_all_oper_names().contains(match->text) ||
                    !names.insert(match->text).second) {
                    return Uncertain;
                }
                if (config.sort && capacity > 1) {
                    reason = "order";
                    // 只匹配白色数字轮廓，排除头像和状态图标的干扰。
                    cv::Mat mask, digits, scores;
                    const auto roi = make_rect<cv::Rect>(op.rect.move({ 63, 18, 61, 62 }));
                    const auto& atlas = TemplResource::get_instance().get_templ("InfrastPic/PresetDigits.png");
                    if (atlas.size() != cv::Size(245, 53) || (roi & cv::Rect({}, image.size())) != roi) {
                        return Uncertain;
                    }
                    cv::inRange(image(roi), cv::Scalar::all(245), cv::Scalar::all(255), mask);
                    cv::extractChannel(atlas, digits, 0);
                    std::vector<int> matches;
                    for (int i = 0; i < 5; ++i) {
                        cv::matchTemplate(mask, digits.colRange(i * 49, (i + 1) * 49), scores, cv::TM_CCOEFF_NORMED);
                        if (cv::countNonZero(scores >= 0.85)) {
                            matches.push_back(i + 1);
                        }
                    }
                    observed.back() += matches.size() == 1 ? " #" + std::to_string(matches.front()) : " #?";
                    if (matches.size() != 1 || matches.front() > int(capacity) ||
                        !selected.emplace(matches.front(), match->text).second) {
                        return Uncertain;
                    }
                }
            }
            if (!selected.empty() && selected.rbegin()->first != int(selected.size())) {
                return Uncertain;
            }
            if (!std::ranges::is_permutation(names, config.names)) {
                reason = "verify";
                if (after_selection && names.size() < config.names.size() &&
                    std::ranges::all_of(names, [&](const auto& name) {
                        return std::ranges::find(config.names, name) != config.names.end();
                    })) {
                    observed = config.names;
                    std::erase_if(observed, [&](const auto& name) { return names.contains(name); });
                    reason = "missing";
                }
                return Mismatched;
            }
            return selected.empty() || std::ranges::equal(selected | std::views::values, config.names) ? Matched
                                                                                                       : Mismatched;
        });
    }

    bool select_preset(const Config& config)
    {
        for (int attempt = 0; attempt < 2 && !need_exit(); ++attempt) {
            if (capacity > 1 && (!click_clear_button() || review({}) != Matched)) {
                return false;
            }
            infrast::CustomFacilityConfig list(m_cur_facility_index + 1);
            list.back() = config;
            // 普通换班会清空后仅在当前页重选。预设先核对序号，确实乱序才重排。
            list.back().sort = false;
            set_custom_config(std::move(list));
            bool prepared = false;
            const auto reset = [&] {
                observed = current_room_config().names;
                reason = observed.empty() ? "verify" : "missing";
                prepared = prepare();
                return prepared;
            };
            const bool selected = swipe_and_select_custom_opers(false, false, nullptr, reset);
            if (need_exit() || !prepared || reason == "missing" || !selector()) {
                return false;
            }
            auto check = review(config, true);
            if (selected && check == Mismatched && reason == "order" && !need_exit()) {
                if (!click_clear_button() || review({}) != Matched || need_exit()) {
                    return false;
                }
                order_opers_selection(config.names);
                check = review(config, true);
            }
            if (check == Matched) {
                reason = "verify";
                return selected;
            }
            // 只在可确认漏选时重新全列表选人，识别不确定时不继续操作。
            if (check != Mismatched || reason != "missing" || capacity == 1) {
                return false;
            }
            LogWarn << __FUNCTION__ << "Missing after selection" << observed;
            if (attempt || !prepare() || !selector()) {
                return false;
            }
        }
        return false;
    }

    bool import_slot(const Config& config)
    {
        auto result = review(config);
        if (result == Mismatched) {
            if (!select_preset(config) || need_exit()) {
                if (!need_exit()) {
                    step("CancelSelection");
                }
                return false;
            }
            reason = "save";
            // 仅确认预设，不执行实际换班。重新打开已保存队列进行回读。
            if (!step("Confirm") || !step("Editor", 5) || identity() != Matched || !open_slot(false)) {
                return false;
            }
            result = review(config);
        }
        if (result == Matched) {
            ++completed;
            reason = "navigation";
        }
        return step("CancelSelection") && result == Matched && step("Editor", 5) && identity() == Matched &&
               !need_exit();
    }

    void report(const std::string& status, const std::string& why = "", const Config* config = nullptr)
    {
        auto info = basic_info_with_what("InfrastPresetImport");
        auto& details = info["details"];
        details["status"] = status;
        details["layout"] = status == "checked" ? std::move(layout) : json::array {};
        details["reason"] = why;
        if (status == "failed" || status == "invalid") {
            details["observed"] = json::array(observed);
            details["product"] = expected_product;
        }
        details["completed"] = completed;
        details["total"] = total;
        details["slot"] = slot + 1;
        details["names"] = config ? json::array(config->names) : json::array {};
        callback(AsstMsg::SubTaskExtraInfo, info);
    }

    bool failed(const std::string& why, const Config* config = nullptr)
    {
        if (why == "navigation" && !need_exit()) {
            observed.clear();
            const auto dialog = OCRer(ctrler()->get_image(), { 360, 270, 560, 180 }).analyze();
            if (dialog) {
                std::ranges::transform(*dialog, std::back_inserter(observed), &OCRer::Result::text);
            }
        }
        LogError << __FUNCTION__ << why << facility_name() << m_cur_facility_index << slot;
        report(need_exit() ? "cancelled" : "failed", why, config);
        return false;
    }

    bool _run() override
    {
        for (const auto& warning : warnings) {
            report("warning", warning);
        }
        // 预检只扫描总览，队列数与空槽在实际进入房间后校验。
        auto next = rooms.begin();
        for (int page = 0; next != rooms.end() && !need_exit(); ++page) {
            const bool moved = page ? page < 18 && step("OverviewDown") : step("Begin") && step("Reset");
            if (!moved || !step("Overview")) {
                return failed(page >= 18 ? "room" : "navigation");
            }
            const auto image = stable();
            if (image.empty()) {
                return failed("navigation");
            }
            const auto labels = read(image, "OverviewRoom");
            while (next != rooms.end()) {
                facility = &facilities[next->first.first];
                m_cur_facility_index = next->first.second;
                const auto expected = normalize(facility->label(m_cur_facility_index));
                auto row = std::ranges::find(labels, expected, [](const auto& l) { return normalize(l.text); });
                if (row == labels.end()) {
                    observed.clear();
                    std::ranges::transform(labels, std::back_inserter(observed), &OCRer::Result::text);
                    break;
                }
                if (product(next->second.product, labels, row->rect, true) == Mismatched) {
                    return failed("product_mismatch");
                }
                ++next;
            }
        }
        if (need_exit() || !step("Reset") || need_exit()) {
            return failed("navigation");
        }
        report("checked");
        for (const auto& [key, room] : rooms) {
            facility = &facilities[key.first];
            capacity = InfrastData.get_facility_info(facility->name).max_num_of_opers;
            m_cur_facility_index = key.second;
            slot = -1;
            observed.clear();
            reason = "navigation";
            if (!step("Overview") || !open_room(room) || need_exit()) {
                return failed(reason);
            }
            report("room");
            for (const auto& [index, config] : room.slots) {
                slot = index;
                reason = "navigation";
                report("progress", "", &config);
                if (!open_slot() || !import_slot(config)) {
                    return failed(reason, &config);
                }
                report("saved", "", &config);
            }
            reason = "queue_count";
            // 只有每个计划都显式列出该房间时，才按计划数删除末尾队列。
            if (plan_count < 3 && room.mentions == plan_count && !trim(plan_count)) {
                return failed(reason);
            }
            slot = -1;
            if (!step("CloseEditor") || need_exit()) {
                return failed("navigation");
            }
        }
        report("completed");
        return true;
    }
};

bool InfrastTask::set_preset_import(const json::value& params)
{
    const auto path = utils::path(params.get("filename", std::string {}));
    std::error_code ec;
    auto config = std::filesystem::is_regular_file(path, ec) ? json::open(path, true, true) : std::nullopt;
    auto task = std::make_shared<InfrastPresetInitTask>(m_callback, m_inst, TaskType);
    if (!config || !config->is_object() || !config->contains("plans") || !config->at("plans").is_array() ||
        !task->parse(config->at("plans").as_array())) {
        task->reject();
        return false;
    }
    task->set_retry_times(0);
    m_subtasks = { std::move(task) };
    m_preset_init = true;
    return true;
}
}
