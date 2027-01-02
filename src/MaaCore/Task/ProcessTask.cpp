#include "ProcessTask.h"

#include <array>
#include <chrono>
#include <cmath>
#include <random>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include <meojson/json.hpp>

#include "Config/GeneralConfig.h"
#include "Config/ResourceLoader.h"
#include "Config/TaskData.h"
#include "Controller/Controller.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Status.h"
#include "Utils/Logger.hpp"
#include "Vision/Miscellaneous/PipelineAnalyzer.h"

using namespace asst;

namespace
{
// 主界面入口按钮，用于提取当前主题
// 资源重载后 ResourceLoader 会生成新的 uuid，这里通过比对 uuid 判断是否需要重新缓存
const std::unordered_set<std::string>& get_main_screen_entry_tasks()
{
    // 需要在主界面进行识别的任务，用于PC端
    constexpr std::array<std::string_view, 9> MainScreenEntryPrefixes = {
        "Friends", "Task", "Terminal", "Mall", "Infrast", "Recruit", "Depot", "OperBox", "Gacha",
    };

    static std::unordered_set<std::string> tasks;
    static std::string cached_uuid;

    const auto& current_uuid = ResourceLoader::get_instance().get_uuid();
    if (current_uuid != cached_uuid) {
        tasks.clear();
        for (const auto& prefix : MainScreenEntryPrefixes) {
            if (auto entry_task = Task.get(std::string(prefix) + "-Entry"); entry_task != nullptr) {
                tasks.insert(entry_task->next.cbegin(), entry_task->next.cend());
            }
        }
        cached_uuid = current_uuid;
    }

    return tasks;
}

bool is_main_screen_recognition(const std::string& name)
{
    // 任务链中位于主界面的入口
    if (name == "Award" || name == "Mall" || name == "Visit" || name == "Infrast" || name == "Recruit" ||
        name == "Fight" || name == "Depot" || name == "OperBox" || name == "Gacha") {
        return true;
    }
    // 主界面入口按钮及其主题变体
    return get_main_screen_entry_tasks().contains(name);
}

bool is_main_screen_recognition(const TaskList& list)
{
    return std::any_of(list.cbegin(), list.cend(), [](const std::string& name) {
        return is_main_screen_recognition(name);
    });
}

#ifdef _WIN32
// 鼠标视差还会轻微缩小主界面上的招募字样。只在原图匹配失败后尝试局部缩放，保留原阈值。
static Matcher::ResultOpt match_pc_recruit_entry(const cv::Mat& image, const MatchTaskInfo& task)
{
    const auto& roi = task.roi;
    if (image.empty() || roi.x < 0 || roi.y < 0 || roi.width <= 0 || roi.height <= 0 ||
        roi.x > image.cols - roi.width || roi.y > image.rows - roi.height) {
        return std::nullopt;
    }
    Matcher home(image);
    home.set_task_info("Home");
    if (!home.analyze()) {
        return std::nullopt;
    }

    constexpr double Scale = 1.03;
    cv::Mat enlarged;
    cv::resize(make_roi(image, roi), enlarged, {}, Scale, Scale, cv::INTER_LINEAR);
    auto local = std::make_shared<MatchTaskInfo>(task);
    local->roi = { 0, 0, enlarged.cols, enlarged.rows };
    Matcher matcher(enlarged);
    matcher.set_task_info(local);
    auto match = matcher.analyze();
    if (match) {
        auto& rect = match->rect;
        rect.x = roi.x + static_cast<int>(std::lround(rect.x / Scale));
        rect.y = roi.y + static_cast<int>(std::lround(rect.y / Scale));
        rect.width = static_cast<int>(std::lround(rect.width / Scale));
        rect.height = static_cast<int>(std::lround(rect.height / Scale));
    }
    return match;
}
#endif
} // namespace

ProcessTask::ProcessTask(const AbstractTask& abs, std::vector<std::string> tasks_name) :
    AbstractTask(abs),
    m_begin_task_list(std::move(tasks_name))
{
    m_task_delay = Config.get_options().task_delay;
    m_basic_info_cache = json::value();
}

ProcessTask::ProcessTask(AbstractTask&& abs, std::vector<std::string> tasks_name) noexcept :
    AbstractTask(std::move(abs)),
    m_begin_task_list(std::move(tasks_name))
{
    m_task_delay = Config.get_options().task_delay;
    m_basic_info_cache = json::value();
}

ProcessTask& ProcessTask::set_task_delay(int delay) noexcept
{
    m_task_delay = delay;
    return *this;
}

ProcessTask& ProcessTask::set_tasks(std::vector<std::string> tasks_name) noexcept
{
    m_begin_task_list = std::move(tasks_name);
    m_pre_task_name.clear();
    m_last_task_name.clear();
    return *this;
}

ProcessTask& ProcessTask::set_times_limit(std::string name, int limit, TimesLimitType type)
{
    m_times_limit[std::move(name)] = TimesLimitData { limit, type };
    return *this;
}

ProcessTask& ProcessTask::set_post_delay(std::string name, int delay)
{
    m_post_delay[std::move(name)] = delay;
    return *this;
}

ProcessTask& ProcessTask::set_reusable_image(const cv::Mat& reusable)
{
    m_reusable = reusable;
    return *this;
}

ProcessTask& asst::ProcessTask::set_override_next(std::unordered_map<std::string, TaskList> next_override)
{
    m_next_override = std::move(next_override);
    return *this;
}

bool asst::ProcessTask::override_next(std::string_view name, std::vector<std::string> next_tasks)
{
    if (Task.get(name) == nullptr) {
        LogError << __FUNCTION__ << "task not found:" << name;
        return false;
    }
    for (const auto& task_name : next_tasks) {
        if (Task.get(task_name) == nullptr) {
            LogError << __FUNCTION__ << "task not found:" << task_name;
            return false;
        }
    }
    LogInfo << __FUNCTION__ << "override next for task" << name << "to" << next_tasks;
    m_next_override.insert_or_assign(std::string(name), std::move(next_tasks));
    return true;
}

bool asst::ProcessTask::remove_override_next(std::string_view name)
{
    if (Task.get(name) == nullptr) {
        LogError << __FUNCTION__ << "task not found:" << name;
        return false;
    }
    m_next_override.erase(std::string(name));
    return true;
}

bool ProcessTask::run()
{
    LogTraceFunction;
    m_failed = false;

    if (!m_enable) {
        Log.info("task disabled, pass", basic_info().to_string());
        return true;
    }

    if (m_begin_task_list.empty()) {
        Log.warn("task list is empty, pass", basic_info().to_string());
        return true;
    }

    if (m_task_delay == TaskDelayUnsetted) {
        m_task_delay = Config.get_options().task_delay;
    }

    TaskConstPtr cur_task_ptr = nullptr;           // 当前任务，仅用于计算 on_error_next
    TaskList to_be_recognized = m_begin_task_list; // 待匹配任务列表
    while (true) {
        // 匹配列表里存在未定义任务说明资源与代码不匹配（任务名写错或版本错配），
        // 静默跳过会导致任务链缺步执行，按资源错误停止整条链
        TaskList undefined_tasks;
        for (const std::string& task_name : to_be_recognized) {
            if (Task.get(task_name) == nullptr) {
                undefined_tasks.emplace_back(task_name);
            }
        }
        if (!undefined_tasks.empty()) {
            LogError << "Undefined task(s) in recognition list, stop task chain:" << undefined_tasks;
            json::value info = basic_info_with_what("UnknownTask");
            info["details"] = json::object { { "tasks", json::array(undefined_tasks) } };
            callback(AsstMsg::SubTaskError, info);
            return false;
        }

        auto [status /*识别成功与否*/, next_task_ptr /*匹配到的任务*/] = find_and_run_task(to_be_recognized);
        switch (status) {
        case NodeStatus::RetryFailed:
            // retry 次数达到上限，下一个匹配列表是 on_error_next，若没有则回调 SubTaskError
            if (cur_task_ptr == nullptr || cur_task_ptr->on_error_next.empty()) {
                callback(AsstMsg::SubTaskError, basic_info());
                return false;
            }
            to_be_recognized = cur_task_ptr->on_error_next;
            break;
        case NodeStatus::Runout:
            // 成功匹配但执行次数达到上限，下一个匹配列表是 exceeded_next
            to_be_recognized = next_task_ptr->exceeded_next;
            break;
        case NodeStatus::NavigationConfirmed:
        case NodeStatus::Success:
            // 成功匹配且执行成功，下一个匹配列表是 next
            if (auto it = m_next_override.find(next_task_ptr->name); it != m_next_override.end()) {
                LogTrace << "found in override" << next_task_ptr->name << ", next:" << it->second;
                to_be_recognized = it->second;
            }
            else {
                to_be_recognized = next_task_ptr->next;
                if (status == NodeStatus::NavigationConfirmed) {
                    // 导航已确认，旧帧可能再次命中入口。只移除这一次 next 中的自身，避免重置补点次数。
                    std::erase(to_be_recognized, next_task_ptr->name);
                }
            }
            break;
        case NodeStatus::Interrupted:
            // need_exit() or Stop action
            return true;
        case NodeStatus::InternalError:
            callback(AsstMsg::SubTaskError, basic_info());
            return false;
        default:
            Log.error(__FUNCTION__, "| Unknown status", static_cast<int>(status));
            return false;
        }

        if (to_be_recognized.empty()) { // Finished, skip delay
            return true;
        }

        if (!sleep(m_task_delay)) { // Interrupted
            return true;
        }

        cur_task_ptr = next_task_ptr;
    }

    return true;
}

bool ProcessTask::_run()
{
    Log.error(__FUNCTION__, "should not be called");
#ifdef ASST_DEBUG
    throw std::runtime_error("ProcessTask::_run() should not be called");
#else
    return false;
#endif
}

ProcessTask::HitDetail ProcessTask::find_first(const TaskList& list) /* const, except m_reusable */
{
    if (list.empty()) [[unlikely]] {
        Log.warn(__FUNCTION__, "| empty task list");
        return { .task_ptr = nullptr };
    }

    // 如果第一个任务是JustReturn的，那就没必要再截图并计算了
    TaskConstPtr task_ptr = Task.get(list.front());
    if (task_ptr != nullptr && task_ptr->algorithm == AlgorithmType::JustReturn) {
        return { .task_ptr = std::move(task_ptr) };
    }

    // 告知本次截图是否用于主界面识别，然后决定鼠标位置
    ControllerAPI* underlying = nullptr;
    if (is_main_screen_recognition(list)) {
        underlying = ctrler()->get_underlying();
        if (underlying != nullptr) {
            underlying->set_main_screen_recognition(true);
        }
    }

    cv::Mat image = m_reusable.empty() ? ctrler()->get_image() : m_reusable;
    m_reusable = cv::Mat();

    if (underlying != nullptr) {
        underlying->set_main_screen_recognition(false);
    }
    PipelineAnalyzer analyzer(image, Rect(), m_inst);
    analyzer.set_tasks(list);

    auto res_opt = analyzer.analyze();
#ifdef _WIN32
    if (!res_opt && list.size() == 1 && list.front() == "RecruitDefault" && task_ptr &&
        task_ptr->action == ProcessTaskAction::ClickSelf && task_ptr->rect_move.empty() && !task_ptr->cache &&
        task_ptr->sub.empty() && !m_next_override.contains(task_ptr->name) &&
        task_ptr->next == TaskList { task_ptr->name, "Stop" } && calc_time_limit(task_ptr).times == INT_MAX &&
        ctrler()->get_controller_type() == ControllerType::Win32) {
        if (auto task = std::dynamic_pointer_cast<const MatchTaskInfo>(task_ptr)) {
            if (auto match = match_pc_recruit_entry(image, *task)) {
                return { .image = std::make_shared<cv::Mat>(std::move(image)),
                         .rect = match->rect,
                         .reco_detail = std::make_shared<Matcher::Result>(std::move(*match)),
                         .task_ptr = task_ptr };
            }
        }
    }
#endif
    if (!res_opt) {
        return { .image = std::make_shared<cv::Mat>(std::move(image)), .task_ptr = nullptr };
    }

    task_ptr = std::move(res_opt->task_ptr);

    if (task_ptr->algorithm == AlgorithmType::MatchTemplate) {
        auto& raw_result = std::get<Matcher::Result>(res_opt->result);
        return { .image = std::make_shared<cv::Mat>(std::move(image)),
                 .rect = res_opt->rect,
                 .reco_detail = std::make_shared<Matcher::Result>(std::move(raw_result)),
                 .task_ptr = task_ptr };
    }

    if (task_ptr->algorithm == AlgorithmType::OcrDetect) {
        auto& raw_result = std::get<OCRer::Result>(res_opt->result);
        return { .image = std::make_shared<cv::Mat>(std::move(image)),
                 .rect = res_opt->rect,
                 .reco_detail = std::make_shared<OCRer::Result>(std::move(raw_result)),
                 .task_ptr = task_ptr };
    }

    if (task_ptr->algorithm == AlgorithmType::FeatureMatch) {
        auto& raw_result = std::get<FeatureMatcher::Result>(res_opt->result);
        return { .image = std::make_shared<cv::Mat>(std::move(image)),
                 .rect = res_opt->rect,
                 .reco_detail = std::make_shared<FeatureMatcher::Result>(std::move(raw_result)),
                 .task_ptr = task_ptr };
    }

    return { .image = std::make_shared<cv::Mat>(std::move(image)), .rect = res_opt->rect, .task_ptr = task_ptr };
}

// action 为 Stop 时返回 Interrupted, 其它返回 Success
ProcessTask::NodeStatus ProcessTask::run_action(const HitDetail& hits) const
{
    const auto& task = hits.task_ptr;
    switch (task->action) {
    case ProcessTaskAction::ClickRect:
        exec_click_task(task->specific_rect);
        return NodeStatus::Success;
    case ProcessTaskAction::ClickSelf: {
        Rect rect = hits.rect;
        if (const auto& res_move = task->rect_move; !res_move.empty()) {
            rect = rect.move(res_move);
        }
        exec_click_task(rect);
        return NodeStatus::Success;
    }
    case ProcessTaskAction::Input: {
        exec_input_task(task->input_text);
        return NodeStatus::Success;
    }
    case ProcessTaskAction::Swipe: {
        size_t param_size = task->special_params.size();
        // Warning: 这里的后两个参数 slope_in 和 slope_out 是 double 类型，但是在 json 中是 int 类型
        // specialParams: [duration, extra_swipe 方向(0 不启用, 1/2/3/4 为上/下/左/右), slope_in, slope_out]
        exec_swipe_task(
            task->specific_rect,
            task->rect_move,
            (param_size > 0) ? task->special_params.at(0) : 0,
            (param_size > 1) ? to_swipe_extra_direction(task->special_params.at(1)) : SwipeExtraDirection::None,
            (param_size > 2) ? task->special_params.at(2) / 10.0 : 1,
            (param_size > 3) ? task->special_params.at(3) / 10.0 : 1,
            task->high_resolution_swipe_fix);
        return NodeStatus::Success;
    }
    case ProcessTaskAction::DoNothing:
        return NodeStatus::Success;
    case ProcessTaskAction::Stop:
        Log.info("Action: Stop");
        return NodeStatus::Interrupted;
    default:
        return NodeStatus::Success;
    }
};

#ifdef _WIN32
static const std::unordered_map<std::string, TaskList>& pc_home_destinations()
{
    // 沿用各业务已有的目的页识别项。这里只看新截图，不执行匹配到的任务。
    static const std::unordered_map<std::string, TaskList> targets = {
        { "TerminalDefault", { "GoTerminalStopflag", "GoLastBattle" } },
        { "InfrastDefault", { "InfrastEnteredFlag", "InfrastNotification" } },
        { "TaskDefault", { "ReceiveAward", "DailyTask", "WeeklyTask" } },
        { "FriendsDefault", { "FriendsList" } },
        { "RecruitDefault", { "RecruitFlag" } },
        { "MallDefault", { "CreditStoreOcr" } },
    };
    return targets;
}

ProcessTask::NodeStatus ProcessTask::click_pc_navigation(const HitDetail& hits, bool home)
{
    const auto& task = hits.task_ptr;
    // 主界面入口的 next 是 #self 和无条件 Stop，入口消失不能说明跳转成功。
    // 小房子按原 next 的顺序先检查目标入口，避免把已经展开的菜单关掉。
    const TaskList candidates = home ? TaskList { task->name } : task->next;
    const auto& targets = home ? pc_home_destinations().at(task->name) : task->next;
    Rect previous = hits.rect;
    int clicks = 0;
    bool waiting = false;
    // 慢加载时可能连续收到旧画面。保留任务后置延时，再给目的页一段时间出现。
    constexpr int StableSamples = 5;
    constexpr int ConfirmationSamples = 12;
    constexpr auto RetryDelay = std::chrono::seconds(5);
    auto retry_after = std::chrono::steady_clock::time_point::min();
    int remaining = StableSamples;
    while (remaining-- > 0) {
        const bool first = !clicks && remaining == StableSamples - 1;
        if (need_exit() || !m_enable || (!first && !sleep(clicks ? 500 : 150))) {
            return NodeStatus::Interrupted;
        }

        // 过渡期间只取新图确认目的页，避免反复把光标移回主界面中心。
        const auto fresh = home && waiting ? HitDetail { .image = std::make_shared<cv::Mat>(ctrler()->get_image()) }
                                           : find_first(candidates);
        if (need_exit() || !m_enable) {
            return NodeStatus::Interrupted;
        }
        bool source = fresh.task_ptr && fresh.task_ptr->name == task->name;
        if (!fresh.image || fresh.image->empty()) {
            source = false;
        }
        else if (home) {
            Matcher anchor(*fresh.image);
            anchor.set_task_info("Home");
            if (!anchor.analyze()) {
                if (clicks && !source) {
                    PipelineAnalyzer destination(*fresh.image, Rect(), m_inst);
                    destination.set_tasks(targets);
                    if (auto hit = destination.analyze();
                        hit && hit->task_ptr->algorithm != AlgorithmType::JustReturn) {
                        return NodeStatus::Success;
                    }
                }
                source = false;
            }
        }
        else if (
            fresh.task_ptr && fresh.task_ptr->name == targets.front() &&
            fresh.task_ptr->algorithm == AlgorithmType::MatchTemplate) {
            return NodeStatus::Success;
        }

        // 一旦看到过渡帧、遮挡或截图失败，只等待结果，不再补点。
        if (!source || fresh.rect.empty() || waiting) {
            previous = {};
            waiting = clicks > 0;
            continue;
        }

        // 视差会让按钮在两帧间移动。只在位置稳定时点两帧中重合区域的中心。
        const auto& rect = fresh.rect;
        const bool stable = rect.width == previous.width && rect.height == previous.height &&
                            std::abs(rect.x - previous.x) <= rect.width / 12 &&
                            std::abs(rect.y - previous.y) <= rect.height / 12;
        if (!stable || std::chrono::steady_clock::now() < retry_after) {
            previous = rect;
            continue;
        }

        const Point point((rect.x + previous.x + rect.width) / 2, (rect.y + previous.y + rect.height) / 2);
        if (need_exit() || !m_enable) {
            return NodeStatus::Interrupted;
        }
        if (!ctrler()->click(point)) {
            LogWarn << "PC navigation input failed" << task->name;
            return NodeStatus::InternalError;
        }
        ++clicks;
        waiting = clicks == 2;
        LogTrace << "PC navigation input" << task->name << VAR(clicks) << VAR(point);
        previous = {};
        if (!sleep(calc_post_delay(task))) {
            return NodeStatus::Interrupted;
        }
        retry_after = std::chrono::steady_clock::now() + RetryDelay;
        remaining = ConfirmationSamples;
    }

    LogWarn << "PC navigation not confirmed" << task->name << VAR(clicks);
    return NodeStatus::InternalError;
}
#endif

ProcessTask::NodeStatus ProcessTask::run_task(const HitDetail& hits)
{
    const auto& task = hits.task_ptr;
    const auto& task_name = task->name;
    int& exec_times = m_exec_times[task_name];
    auto [max_times, limit_type] = calc_time_limit(task);
    json::value info = basic_info();

    if (exec_times >= max_times && limit_type == TimesLimitType::Pre) {
        info["what"] = "ExceededLimit";
        info["details"] = json::object {
            { "task", task_name },
            { "exec_times", exec_times },
            { "max_times", max_times },
        };
        Log.info("exec times exceeded the limit", info.to_string());
        callback(AsstMsg::SubTaskExtraInfo, info);
        return NodeStatus::Runout;
    }

    ++exec_times;

    info["details"] = json::object {
        { "task", task_name },
        { "exec_times", exec_times },
        { "max_times", max_times },
        { "action", enum_to_string(task->action) },
        { "algorithm", enum_to_string(task->algorithm) },
        { "result", hits.reco_detail != nullptr ? *hits.reco_detail : json::object {} },
    };

    callback(AsstMsg::SubTaskStart, info);
    if (m_failed) {
        m_failed = false;
        return NodeStatus::InternalError;
    }
    // 允许插件停用ProcessTask
    if (!m_enable) {
        Log.info("task disabled after SubTaskStart callback, pass", basic_info().to_string());
        return NodeStatus::Interrupted;
    }

    // 前置固定延时
    if (!sleep(task->pre_delay)) {
        return NodeStatus::Interrupted;
    }

    // 仅对 PC 端日常导航做复核，避免对购买、招募确认、消耗理智等操作补点。
    bool navigation = false;
#ifdef _WIN32
    bool home = false;
    if (task->action == ProcessTaskAction::ClickSelf && task->algorithm == AlgorithmType::MatchTemplate &&
        task->rect_move.empty() && task->sub.empty() && !task->cache && max_times == INT_MAX &&
        !m_next_override.contains(task_name) && ctrler()->get_controller_type() == ControllerType::Win32) {
        home = pc_home_destinations().contains(task_name) && task->next == TaskList { task_name, "Stop" };
        const bool menu =
            task_name.ends_with("@Open") &&
            (task_name.starts_with("QuickSwitch@To") || task_name.find("@QuickSwitch@To") != std::string::npos) &&
            task->next.size() == 2 && task->next.back() == task_name &&
            task->next.front() == task_name.substr(0, task_name.size() - 4) + "Entry";
        // 自定义 Entry 可能是 JustReturn，find_first 会直接返回，不会截图。只复核有图标的菜单。
        const auto entry = menu ? Task.get(task->next.front()) : nullptr;
        navigation = home || (entry && entry->algorithm == AlgorithmType::MatchTemplate);
    }
    if (navigation) {
        if (auto result = click_pc_navigation(hits, home); result != NodeStatus::Success) {
            return result;
        }
    }
#endif
    if (!navigation) {
        if (auto result = run_action(hits); result != NodeStatus::Success) {
            return result;
        }
    }

    status()->set_number(Status::ProcessTaskLastTimePrefix + task_name, time(nullptr));

    // 减少其他任务的执行次数
    // 例如，进入使用理智药的界面了，相当于上一次点蓝色开始行动没生效
    // 所以要给蓝色开始行动的次数减一
    for (const std::string& other_task : task->reduce_other_times) {
        if (int& v = m_exec_times[other_task]; v > 0) {
            --v;
            Log.trace("task `", task_name, "` reduce `", other_task, "` exec times to", v);
        }
    }

    // 导航点击已在检查结果前等待过后置延时。
    if (!navigation && !sleep(calc_post_delay(task))) {
        return NodeStatus::Interrupted;
    }

    for (const std::string& sub : task->sub) {
        LogTraceScope("Sub: " + sub);
        bool sub_ret = ProcessTask(*this, { sub }).set_override_next(m_next_override).run();
        if (!sub_ret && !task->sub_error_ignored) {
            Log.error("Sub error and not ignored", sub);
            // 感觉应该把 run 改成 NodeStatus 类型，这样可以知道 sub 的具体执行结果
            return NodeStatus::InternalError;
        }
        if (need_exit()) {
            return NodeStatus::Interrupted;
        }
    }

    callback(AsstMsg::SubTaskCompleted, info);
    // 允许插件停用ProcessTask
    if (!m_enable) {
        Log.info("task disabled after SubTaskCompleted callback, pass", basic_info().to_string());
        return NodeStatus::Interrupted;
    }

    if (exec_times >= max_times && limit_type == TimesLimitType::Post) {
        info["what"] = "ExceededLimit";
        info["details"] = json::object {
            { "task", task_name },
            { "exec_times", exec_times },
            { "max_times", max_times },
        };
        Log.info("exec times exceeded the limit", info.to_string());
        callback(AsstMsg::SubTaskExtraInfo, info);
        return NodeStatus::Runout;
    }

    return navigation ? NodeStatus::NavigationConfirmed : NodeStatus::Success;
}

// 保证 first 为 Success、NavigationConfirmed 或 Runout 时 second 不为 nullptr
std::pair<ProcessTask::NodeStatus, TaskConstPtr> ProcessTask::find_and_run_task(const TaskList& list)
{
    if (need_exit()) {
        return { NodeStatus::Interrupted, nullptr };
    }

    if (!m_enable) {
        Log.info("task disabled, pass", basic_info().to_string());
        return { NodeStatus::Interrupted, nullptr };
    }

    HitDetail hits;
    for (int cur_retry = 0; cur_retry <= m_retry_times; ++cur_retry) {
        json::value info = basic_info();
        info["details"] = json::object {
            { "to_be_recognized", json::array(list) },
            { "cur_retry", cur_retry },
            { "retry_times", m_retry_times },
        };
        info["cur_task"] = m_last_task_name;
        Log.info(info.to_string());

        if (cur_retry != 0 && !sleep(m_task_delay)) {
            return { NodeStatus::Interrupted, nullptr };
        }
        if (hits = find_first(list); hits.task_ptr != nullptr) {
            break;
        }
    }

    if (hits.task_ptr == nullptr) {
        return { NodeStatus::RetryFailed, nullptr };
    }
    else {
        m_pre_task_name = std::move(m_last_task_name);
        m_last_task_name = hits.task_ptr->name;
        m_last_hit_detail = std::make_shared<HitDetail>(std::move(hits));
    }

    if (need_exit()) {
        return { NodeStatus::Interrupted, nullptr };
    }

    return { run_task(*m_last_hit_detail), m_last_hit_detail->task_ptr };
}

ProcessTask::TimesLimitData ProcessTask::calc_time_limit(TaskConstPtr task) const
{
    std::string task_name = task->name;
    // eg. "C@B@A" 的 times_limit 取 "C@B@A", "B@A", "A" 中有设置 m_times_limit 的最靠前者，否则取 task 的值
    while (true) {
        if (auto iter = m_times_limit.find(task_name); iter != m_times_limit.cend()) {
            return { .times = iter->second.times, .type = iter->second.type };
        }
        size_t at_pos = task_name.find('@');
        if (at_pos == std::string::npos) {
            return { .times = task->max_times, .type = TimesLimitType::Pre };
        }
        task_name = task_name.substr(at_pos + 1);
    }
}

int ProcessTask::calc_post_delay(TaskConstPtr task) const
{
    std::string task_name = task->name;
    // eg. "C@B@A" 的 post_delay 取 "C@B@A", "B@A", "A" 中有设置 m_post_delay 的最靠前者，否则取 task 的值
    while (true) {
        if (auto iter = m_post_delay.find(task_name); iter != m_post_delay.cend()) {
            return iter->second;
        }
        size_t at_pos = task_name.find('@');
        if (at_pos == std::string::npos) {
            return task->post_delay;
        }
        task_name = task_name.substr(at_pos + 1);
    }
}

json::value ProcessTask::basic_info() const
{
    return AbstractTask::basic_info() |
           json::object { { "first", json::array(m_begin_task_list) }, { "pre_task", m_pre_task_name } };
}

void ProcessTask::exec_click_task(const Rect& matched_rect) const
{
    ctrler()->click(matched_rect);
}

void ProcessTask::exec_input_task(const std::string& text) const
{
    ctrler()->input(text);
}

void ProcessTask::exec_swipe_task(
    const Rect& r1,
    const Rect& r2,
    int duration,
    SwipeExtraDirection extra_swipe,
    double slope_in,
    double slope_out,
    bool high_resolution_swipe_fix) const
{
    ctrler()->swipe(r1, r2, duration, extra_swipe, slope_in, slope_out, false, high_resolution_swipe_fix);
}
