#include "Assistant.h"

#include "MaaUtils/NoWarningCV.hpp"
#include <meojson/json.hpp>
#include <new>
#include <ranges>
#include <string_view>

#include "Config/GeneralConfig.h"
#include "Config/GpuDeviceError.h"
#include "Config/GpuDeviceSelector.h"
#include "Config/Miscellaneous/OcrPack.h"
#include "Config/OnnxSessions.h"
#include "Config/ResourceLoader.h"
#include "Controller/Controller.h"
#include "Status.h"
#include "Task/Interface/AwardTask.h"
#include "Task/Interface/CloseDownTask.h"
#include "Task/Interface/CopilotTask.h"
#include "Task/Interface/CustomTask.h"
#include "Task/Interface/DepotTask.h"
#include "Task/Interface/FightTask.h"
#include "Task/Interface/InfrastTask.h"
#include "Task/Interface/MallTask.h"
#include "Task/Interface/OperBoxTask.h"
#include "Task/Interface/OperProgressTask.h"
#include "Task/Interface/ParadoxCopilotTask.h"
#include "Task/Interface/ReclamationTask.h"
#include "Task/Interface/RecruitTask.h"
#include "Task/Interface/RoguelikeTask.h"
#include "Task/Interface/SSSCopilotTask.h"
#include "Task/Interface/SingleStepTask.h"
#include "Task/Interface/StartUpTask.h"
#include "Task/Interface/StrongholdProtocolTask.h"
#include "Task/Interface/SwitchThemeTask.h"
#include "Task/Interface/VideoRecognitionTask.h"
#include "Utils/Logger.hpp"
#ifdef ASST_DEBUG
#include "Task/Interface/DebugTask.h"
#endif

using namespace asst;

namespace
{
enum class TaskExceptionKind
{
    None,
    OpenCV,
    OutOfMemory,
    GpuDeviceRemoved,
    Standard,
    Unknown,
};

const char* task_exception_name(TaskExceptionKind kind) noexcept
{
    switch (kind) {
    case TaskExceptionKind::OpenCV:
        return "OpenCVException";
    case TaskExceptionKind::OutOfMemory:
        return "OutOfMemory";
    case TaskExceptionKind::GpuDeviceRemoved:
        return "GpuDeviceRemoved";
    case TaskExceptionKind::Standard:
        return "UnhandledException";
    case TaskExceptionKind::Unknown:
        return "UnknownException";
    default:
        return "";
    }
}

template <typename Function>
void best_effort(Function&& function) noexcept
{
    try {
        function();
    }
    catch (...) {
    }
}
}

bool ::AsstExtAPI::set_static_option(StaticOptionKey key, const std::string& value)
{
    Log.info(__FUNCTION__, "| key", static_cast<int>(key), "value", value);

    switch (key) {
    case StaticOptionKey::CpuOCR: {
        WordOcr::get_instance().use_cpu();
        CharOcr::get_instance().use_cpu();
        OnnxSessions::get_instance().use_cpu();
        return true;
    } break;
    case StaticOptionKey::GpuOCR: {
        const auto selector = GpuDeviceSelector::parse(value);
        if (!selector) {
            Log.error(__FUNCTION__, "| invalid GPU selector:", value);
            return false;
        }

        if (!OnnxSessions::get_instance().use_gpu(*selector)) {
            return false;
        }

        WordOcr::get_instance().use_gpu(*selector);
        CharOcr::get_instance().use_gpu(*selector);
        return true;
    } break;
    default:
        Log.error(__FUNCTION__, "| unknown key:", static_cast<int>(key));
        break;
    }

    return false;
}

Assistant::Assistant(ApiCallback callback, void* callback_arg) :
    m_callback(callback),
    m_callback_arg(callback_arg)
{
    LogTraceFunction;

    m_status = std::make_shared<Status>();
    m_ctrler = std::make_shared<Controller>(append_callback_for_inst, this);

    m_msg_thread = std::thread(&Assistant::msg_proc, this);
    m_call_thread = std::thread(&Assistant::call_proc, this);
    m_working_thread = std::thread(&Assistant::working_proc, this);
}

Assistant::~Assistant()
{
    LogTraceFunction;

    // dirty stuff preventing Logger from being destructed before ResourceLoader::load_thread_func exits,
    // which creates empty files with random name on Linux. I have no idea how this could work
    ResourceLoader::get_instance().cancel();

    m_thread_exit = true;
    m_thread_idle = true;

    {
        std::unique_lock<std::mutex> lock(m_call_mutex);
        m_call_condvar.notify_all();
    }
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_condvar.notify_all();
    }
    {
        std::unique_lock<std::mutex> lock(m_msg_mutex);
        m_msg_condvar.notify_all();
    }

    if (m_working_thread.joinable()) {
        m_working_thread.join();
    }
    if (m_call_thread.joinable()) {
        m_call_thread.join();
    }
    if (m_msg_thread.joinable()) {
        m_msg_thread.join();
    }
    if (m_callback) {
        m_callback(static_cast<AsstMsgId>(AsstMsg::Destroyed), "{}", m_callback_arg);
    }
}

bool asst::Assistant::set_instance_option(InstanceOptionKey key, const std::string& value)
{
    Log.info(__FUNCTION__, "| key", static_cast<int>(key), "value", value);
    switch (key) {
    case InstanceOptionKey::TouchMode:
        if (constexpr std::string_view Adb = "adb"; value == Adb) {
            m_ctrler->set_touch_mode(TouchMode::Adb);
            return true;
        }
        else if (constexpr std::string_view Minitouch = "minitouch"; value == Minitouch) {
            m_ctrler->set_touch_mode(TouchMode::Minitouch);
            return true;
        }
        else if (constexpr std::string_view MaaTouch = "maatouch"; value == MaaTouch) {
            m_ctrler->set_touch_mode(TouchMode::Maatouch);
            return true;
        }
        else if (constexpr std::string_view MacPlayTools = "MacPlayTools"; value == MacPlayTools) {
            m_ctrler->set_touch_mode(TouchMode::MacPlayTools);
            return true;
        }
        else if (constexpr std::string_view MaaFwAdb = "MaaFwAdb"; value == MaaFwAdb) {
            LogWarn << __FUNCTION__ << "TouchMode \"MaaFwAdb\" is deprecated, falling back to \"maatouch\"";
            m_ctrler->set_touch_mode(TouchMode::Maatouch);
            return true;
        }
        else if (constexpr std::string_view ModAvdExtras = "ModAvdExtras"; value == ModAvdExtras) {
            m_ctrler->set_touch_mode(TouchMode::ModAvdExtras);
            return true;
        }
#ifdef _WIN32
        else if (constexpr std::string_view WsaExtras = "WsaExtras"; value == WsaExtras) {
            m_ctrler->set_touch_mode(TouchMode::WsaExtras);
            return true;
        }
#endif
#if ASST_WITH_EMULATOR_EXTRAS
        else if (constexpr std::string_view MumuExtras = "MumuExtras"; value == MumuExtras) {
            m_ctrler->set_touch_mode(TouchMode::MumuExtras);
            return true;
        }
#endif
#ifdef __ANDROID__
        else if (constexpr std::string_view Android = "Android"; value == Android) {
            m_ctrler->set_touch_mode(TouchMode::Android);
            return true;
        }
#endif
        else if (constexpr std::string_view MaaFw = "MaaFw"; value == MaaFw) {
            m_ctrler->set_touch_mode(TouchMode::MaaFw);
            return true;
        }
        break;
    case InstanceOptionKey::DeploymentWithPause:
        if (constexpr std::string_view Enable = "1"; value == Enable) {
            m_ctrler->set_swipe_with_pause(true);
            return true;
        }
        else if (constexpr std::string_view Disable = "0"; value == Disable) {
            m_ctrler->set_swipe_with_pause(false);
            return true;
        }
        break;
    case InstanceOptionKey::AdbLiteEnabled:
        if (constexpr std::string_view Enable = "1"; value == Enable) {
            m_ctrler->set_adb_lite_enabled(true);
            return true;
        }
        else if (constexpr std::string_view Disable = "0"; value == Disable) {
            m_ctrler->set_adb_lite_enabled(false);
            return true;
        }
        break;
    case InstanceOptionKey::KillAdbOnExit:
        if (constexpr std::string_view Enable = "1"; value == Enable) {
            m_ctrler->set_kill_adb_on_exit(true);
            return true;
        }
        else if (constexpr std::string_view Disable = "0"; value == Disable) {
            m_ctrler->set_kill_adb_on_exit(false);
            return true;
        }
        break;
    case InstanceOptionKey::ClientType:
        m_ctrler->set_client_type(value);
        return true;
    default:
        break;
    }
    Log.error("Unknown key or value", value);
    return false;
}

bool asst::Assistant::ctrl_connect(const std::string& adb_path, const std::string& address, const std::string& config)
{
    LogTraceFunction;

    std::unique_lock<std::mutex> lock(m_mutex);

    apply_win32_stop_request();
    if (!m_thread_idle || m_running) {
        return false;
    }

    m_thread_idle = false;

    bool ret = m_ctrler->connect(adb_path, address, config.empty() ? "General" : config);
    if (ret) {
        m_uuid = m_ctrler->get_uuid();
    }

    m_thread_idle = true;
    return ret;
}

#ifdef _WIN32
bool asst::Assistant::ctrl_attach_window(
    void* hwnd,
    Win32ScreencapMethod screencap_method,
    Win32InputMethod mouse_method,
    Win32InputMethod keyboard_method)
{
    LogTraceFunction;

    std::unique_lock<std::mutex> lock(m_mutex);

    apply_win32_stop_request();
    if (!m_thread_idle || m_running) {
        return false;
    }

    m_thread_idle = false;

    bool ret = m_ctrler->attach_window(hwnd, screencap_method, mouse_method, keyboard_method);
    apply_win32_stop_request();
    if (ret) {
        m_uuid = m_ctrler->get_uuid();
    }

    m_thread_idle = true;
    return ret;
}
#endif

bool asst::Assistant::ctrl_click(int x, int y)
{
    std::unique_lock<std::mutex> lock(m_mutex);
    const bool ret = m_ctrler->click(Point(x, y));
    apply_win32_stop_request();
    return ret;
}

bool asst::Assistant::ctrl_screencap()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    const bool ret = m_ctrler->screencap_for_preview();
    apply_win32_stop_request();
    return ret;
}

asst::Assistant::TaskId asst::Assistant::append_task(const std::string& type, const std::string& params)
{
    Log.info(__FUNCTION__, type, params);

    auto ret = json::parse(params.empty() ? "{}" : params);
    if (!ret) {
        Log.error("json::parse failed");
        return 0;
    }

    std::shared_ptr<InterfaceTask> ptr = nullptr;

#define ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(TASK)        \
    else if (type == TASK::TaskType)                                  \
    {                                                                 \
        ptr = std::make_shared<TASK>(append_callback_for_inst, this); \
    }

    if constexpr (false) {
    }
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(FightTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(StartUpTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(CloseDownTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(AwardTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(MallTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(InfrastTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(OperProgressTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(RecruitTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(RoguelikeTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(CopilotTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(SSSCopilotTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(ParadoxCopilotTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(SingleStepTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(VideoRecognitionTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(DepotTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(OperBoxTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(ReclamationTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(StrongholdProtocolTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(SwitchThemeTask)
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(CustomTask)
#ifdef ASST_DEBUG
    ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH(DebugTask)
#endif
    else
    {
        Log.error(__FUNCTION__, "| invalid type:", type);
        return 0;
    }

#undef ASST_ASSISTANT_APPEND_TASK_FROM_STRING_IF_BRANCH

    auto& json = ret.value();

    bool params_ret = ptr->set_params(json);
    if (!params_ret) {
        Log.error(__FUNCTION__, "| invalid params:", params);
        return 0;
    }
    ptr->set_enable(json.get("enable", true));

    std::unique_lock<std::mutex> lock(m_mutex);
    int task_id = ++m_task_id;
    ptr->set_task_id(task_id);
    m_tasks_list.emplace_back(task_id, ptr);
    Log.info(__FUNCTION__, "| task_id:", task_id);

    return task_id;
}

bool asst::Assistant::set_task_params(TaskId task_id, const std::string& params)
{
    Log.info(__FUNCTION__, task_id, params);

    if (task_id <= 0) {
        return false;
    }

    auto ret = json::parse(params.empty() ? json::value().to_string() : params);
    if (!ret) {
        return false;
    }
    auto& json = ret.value();

    bool is_set = false;
    std::unique_lock<std::mutex> lock(m_mutex);
    for (auto&& [id, ptr] : m_tasks_list) {
        if (id != task_id) {
            continue;
        }
        // 先校验并应用任务参数，失败时保持原有启用状态不变
        is_set = ptr->set_params(json);
        if (is_set) {
            ptr->set_enable(json.get("enable", true));
        }
        break;
    }

    return is_set;
}

cv::Mat asst::Assistant::get_preview_image() const
{
    std::unique_lock<std::mutex> lock(m_mutex);
    return inited() ? m_ctrler->get_preview_image_cache() : cv::Mat {};
}

std::vector<uchar> asst::Assistant::get_image() const
{
    const cv::Mat img = get_preview_image();
    std::vector<uchar> buf;
    if (img.empty() || !cv::imencode(".png", img, buf)) {
        return {};
    }
    return buf;
}

std::vector<uchar> asst::Assistant::get_image_bgr() const
{
    cv::Mat img = get_preview_image();
    if (img.empty()) {
        return {};
    }

    if (!img.isContinuous()) {
        img = img.clone();
    }

    return { img.data, img.data + img.total() * img.elemSize() };
}

bool asst::Assistant::connect(const std::string& adb_path, const std::string& address, const std::string& config)
{
    LogTraceFunction;

    return ctrl_connect(adb_path, address, config);
}

asst::Assistant::AsyncCallId asst::Assistant::async_connect(
    const std::string& adb_path,
    const std::string& address,
    const std::string& config,
    bool block)
{
    LogTraceFunction;

    return append_async_call(
        AsyncCallItem::Type::Connect,
        AsyncCallItem::ConnectParams { .adb_path = adb_path, .address = address, .config = config },
        block);
}

#ifdef _WIN32
bool asst::Assistant::attach_window(
    void* hwnd,
    Win32ScreencapMethod screencap_method,
    Win32InputMethod mouse_method,
    Win32InputMethod keyboard_method)
{
    LogTraceFunction;

    return ctrl_attach_window(hwnd, screencap_method, mouse_method, keyboard_method);
}

asst::Assistant::AsyncCallId asst::Assistant::async_attach_window(
    void* hwnd,
    Win32ScreencapMethod screencap_method,
    Win32InputMethod mouse_method,
    Win32InputMethod keyboard_method,
    bool block)
{
    LogTraceFunction;

    return append_async_call(
        AsyncCallItem::Type::AttachWindow,
        AsyncCallItem::AttachWindowParams { .hwnd = hwnd,
                                            .screencap_method = screencap_method,
                                            .mouse_method = mouse_method,
                                            .keyboard_method = keyboard_method },
        block);
}
#endif

asst::Assistant::AsyncCallId asst::Assistant::async_click(int x, int y, bool block)
{
    LogTraceFunction;

    return append_async_call(AsyncCallItem::Type::Click, AsyncCallItem::ClickParams { .x = x, .y = y }, block);
}

asst::Assistant::AsyncCallId asst::Assistant::async_screencap(bool block)
{
    LogTraceFunction;

    return append_async_call(AsyncCallItem::Type::Screencap, AsyncCallItem::ScreencapParams {}, block);
}

bool asst::Assistant::connected() const
{
    std::unique_lock<std::mutex> lock(m_mutex);
    return inited();
}

std::string asst::Assistant::get_uuid() const
{
    return m_uuid;
}

std::vector<Assistant::TaskId> asst::Assistant::get_tasks_list() const
{
    std::unique_lock<std::mutex> lock(m_mutex);
    std::vector<TaskId> result(m_tasks_list.size());
    std::ranges::copy(m_tasks_list | std::views::keys, result.begin());
    return result;
}

bool asst::Assistant::start(bool block)
{
    LogTraceFunction;
    Log.info("Start |", block ? "block" : "non block");

    std::unique_lock<std::mutex> lock;
    if (block) { // 外部调用
        lock = std::unique_lock<std::mutex>(m_mutex);
    }
    apply_win32_stop_request();
    if (!m_thread_idle || m_running || (m_ctrler->uses_win32() && !inited())) {
        return false;
    }
    m_thread_idle = false;
    m_running = true;
    m_condvar.notify_one();

    return true;
}

bool Assistant::stop(bool block)
{
    LogTraceFunction;
    Log.info("Stop |", block ? "block" : "non block");

    // Let a running task observe an external stop even while another API call holds m_mutex.
    m_thread_idle = true;
    std::unique_lock<std::mutex> lock;
    if (block) { // 外部调用
        lock = std::unique_lock<std::mutex>(m_mutex);
        m_thread_idle = true;
    }
    m_tasks_list.clear();

    clear_cache();
    m_condvar.notify_one();
    return true;
}

bool asst::Assistant::running() const
{
    return m_running;
}

void Assistant::working_proc()
{
    LogTraceFunction;

    std::vector<TaskId> finished_tasks;
    bool terminal_callback_sent = false;
    while (true) {
        try {
            std::unique_lock<std::mutex> lock(m_mutex);
            if (m_thread_exit) {
                m_running = false;
                return;
            }

            apply_win32_stop_request();
            if (m_thread_idle || m_tasks_list.empty()) {
                if (m_thread_idle && m_running) {
                    m_tasks_list.clear();
                    clear_cache();
                    if (!terminal_callback_sent && m_ctrler->uses_win32() && !inited()) {
                        // The window can become invalid before the first chain or between chains.
                        append_callback(AsstMsg::TaskChainStopped, json::object {});
                    }
                }
                terminal_callback_sent = false;
                finished_tasks.clear();
                m_thread_idle = true;
                m_running = false;
                Log.flush();
#ifdef _WIN32
                m_ctrler->restore_window_position();
#endif
                m_condvar.wait(lock, [&] { return m_thread_exit || m_running; });
                continue;
            }

            m_running = true;
            terminal_callback_sent = false;
            const auto [id, task_ptr] = m_tasks_list.front();
            lock.unlock();
            // only one instance of working_proc running, unlock here to allow set_task_param to the running task

            json::value callback_json = json::object {
                { "taskchain", std::string(task_ptr->get_task_chain()) },
                { "taskid", id },
            };
            append_callback(AsstMsg::TaskChainStart, callback_json);

            bool ret = false;
            TaskExceptionKind exception_kind = TaskExceptionKind::None;
            try {
                ret = task_ptr->run();
            }
            catch (const cv::Exception& e) {
                if (e.code == cv::Error::StsNoMem) {
                    exception_kind = TaskExceptionKind::OutOfMemory;
                    best_effort([&] {
                        Log.error(
                            "OpenCV out of memory in task thread",
                            e.what(),
                            "code",
                            e.code,
                            "file",
                            e.file,
                            "line",
                            e.line);
                    });
                }
                else {
                    exception_kind = TaskExceptionKind::OpenCV;
                    best_effort([&] {
                        Log.error(
                            "Unhandled OpenCV exception in task thread",
                            e.what(),
                            "code",
                            e.code,
                            "file",
                            e.file,
                            "line",
                            e.line);
                    });
                }
            }
            catch (const std::bad_alloc&) {
                exception_kind = TaskExceptionKind::OutOfMemory;
            }
            catch (const std::exception& e) {
                if (is_gpu_device_removed(e)) {
                    exception_kind = TaskExceptionKind::GpuDeviceRemoved;
                    best_effort([&] { LogError << "GPU device removed in task thread" << e.what(); });
                }
                else {
                    exception_kind = TaskExceptionKind::Standard;
                    best_effort([&] { Log.error("Unhandled exception in task thread", e.what()); });
                }
            }
            catch (...) {
                exception_kind = TaskExceptionKind::Unknown;
                best_effort([&] { Log.error("Unknown exception in task thread"); });
            }

            const auto save_fail_img = [&]() {
                if (task_ptr == nullptr) {
                    return;
                }
                best_effort([&] { task_ptr->save_fail_img(); });
            };

            lock.lock();
            apply_win32_stop_request();
            if (m_thread_idle) {
                m_tasks_list.clear();
                clear_cache();
            }
            else if (!m_tasks_list.empty()) {
                m_tasks_list.pop_front();
            }
            lock.unlock();

            if (exception_kind != TaskExceptionKind::OutOfMemory) {
                finished_tasks.emplace_back(id);
            }

            if (exception_kind != TaskExceptionKind::None) {
                save_fail_img();
                const bool stop_remaining_tasks = exception_kind == TaskExceptionKind::OutOfMemory ||
                                                  exception_kind == TaskExceptionKind::GpuDeviceRemoved;
                if (stop_remaining_tasks) {
                    lock.lock();
                    m_thread_idle = true;
                    m_tasks_list.clear();
                    lock.unlock();
                    if (exception_kind == TaskExceptionKind::OutOfMemory) {
                        best_effort([&] { Log.error("Unhandled out of memory in task thread"); });
                    }
                }

                const auto append_error = [&] {
                    json::value error_json = callback_json;
                    error_json["details"] = json::object {
                        { "error", task_exception_name(exception_kind) },
                    };
                    append_callback(AsstMsg::TaskChainError, error_json);
                };
                if (exception_kind == TaskExceptionKind::OutOfMemory) {
                    best_effort(append_error);
                }
                else {
                    append_error();
                }
            }
            else {
                auto msg = m_thread_idle ? AsstMsg::TaskChainStopped
                                         : (ret ? AsstMsg::TaskChainCompleted : AsstMsg::TaskChainError);
                if (msg == AsstMsg::TaskChainError) {
                    save_fail_img();
                }
                append_callback(msg, callback_json);
                terminal_callback_sent = msg == AsstMsg::TaskChainStopped;
            }

            lock.lock();
            apply_win32_stop_request();
            if (m_thread_idle) {
                finished_tasks.clear();
                if (!terminal_callback_sent) {
                    if (exception_kind == TaskExceptionKind::OutOfMemory) {
                        best_effort([&] { clear_cache(); });
                        best_effort([&] { append_callback(AsstMsg::TaskChainStopped, callback_json); });
                    }
                    else {
                        clear_cache();
                        append_callback(AsstMsg::TaskChainStopped, callback_json);
                    }
                    terminal_callback_sent = true;
                }
                continue;
            }

            if (m_tasks_list.empty()) {
                callback_json["finished_tasks"] = json::array(finished_tasks);
                append_callback(AsstMsg::AllTasksCompleted, callback_json);
                terminal_callback_sent = true;
                finished_tasks.clear();
                clear_cache();
            }

            const int delay = Config.get_options().task_delay;
            m_condvar.wait_for(lock, std::chrono::milliseconds(delay), [&] { return m_thread_idle.load(); });

            if (m_thread_idle && !terminal_callback_sent) {
                append_callback(AsstMsg::TaskChainStopped, callback_json);
                terminal_callback_sent = true;
            }
        }
        catch (...) {
            best_effort([&] {
                std::unique_lock<std::mutex> recovery_lock(m_mutex);
                m_thread_idle = true;
                m_running = false;
                apply_win32_stop_request();
                m_tasks_list.clear();
            });
            // 任务链可能在 TaskChainStart 后中断于此，补发停止消息，避免上层等待链终结回调悬挂
            best_effort([&] { append_callback(AsstMsg::TaskChainStopped, json::object {}); });
            terminal_callback_sent = true;
        }
    }
}

void Assistant::msg_proc()
{
    LogTraceFunction;

    while (true) {
        std::unique_lock<std::mutex> lock(m_msg_mutex);
        if (m_thread_exit) {
            return;
        }

        if (m_msg_queue.empty()) {
            m_msg_condvar.wait(lock);
            continue;
        }

        auto [msg, detail] = std::move(m_msg_queue.front());
        m_msg_queue.pop();
        lock.unlock();

        try {
            if (m_callback) {
                auto detail_string = detail.to_string();
                m_callback(static_cast<AsstMsgId>(msg), detail_string.c_str(), m_callback_arg);
            }
        }
        catch (...) {
            best_effort([&] { Log.error("Unhandled exception in callback message thread"); });
        }
    }
}

asst::Assistant::AsyncCallId
    asst::Assistant::append_async_call(AsyncCallItem::Type type, AsyncCallItem::Parmas params, bool block)
{
    LogTraceFunction;

    AsyncCallId id = 0;
    {
        std::unique_lock<std::mutex> lock(m_call_mutex);
        id = ++m_call_id;
        AsyncCallItem item { .id = id, .type = type, .params = std::move(params) };

        m_call_queue.emplace(std::move(item));
        m_call_condvar.notify_one();
    }

    if (block) {
        // 需要保证队列中id一定是有序的
        wait_async_id(id);
    }

    return id;
}

bool asst::Assistant::wait_async_id(AsyncCallId id)
{
    while (true) {
        std::unique_lock<std::mutex> lock(m_completed_call_mutex);
        if (m_thread_exit) {
            return false;
        }

        // 需要保证队列中id一定是有序的
        if (id <= m_completed_call) {
            return true;
        }
        m_completed_call_condvar.wait(lock);
    }
    return false;
}

void asst::Assistant::call_proc()
{
    LogTraceFunction;

    while (true) {
        AsyncCallId current_call_id = 0;
        try {
            std::unique_lock<std::mutex> lock(m_call_mutex);
            if (m_thread_exit) {
                break;
            }

            if (m_call_queue.empty()) {
                m_call_condvar.wait(lock);
                continue;
            }

            auto call_item = std::move(m_call_queue.front());
            m_call_queue.pop();
            current_call_id = call_item.id;
            lock.unlock();

            auto start = std::chrono::steady_clock::now();
            bool ret = false;
            const char* what = "Unknown";
            TaskExceptionKind exception_kind = TaskExceptionKind::None;

            try {
                switch (call_item.type) {
                case AsyncCallItem::Type::Connect: {
                    what = "Connect";
                    const auto& [adb_path, address, config] = std::get<AsyncCallItem::ConnectParams>(call_item.params);
                    ret = ctrl_connect(adb_path, address, config);
                } break;
#ifdef _WIN32
                case AsyncCallItem::Type::AttachWindow: {
                    what = "AttachWindow";
                    const auto& [hwnd, screencap_method, mouse_method, keyboard_method] =
                        std::get<AsyncCallItem::AttachWindowParams>(call_item.params);
                    ret = ctrl_attach_window(hwnd, screencap_method, mouse_method, keyboard_method);
                } break;
#endif
                case AsyncCallItem::Type::Click: {
                    what = "Click";
                    const auto& [x, y] = std::get<AsyncCallItem::ClickParams>(call_item.params);
                    ret = ctrl_click(x, y);
                } break;
                case AsyncCallItem::Type::Screencap: {
                    what = "Screencap";
                    std::ignore = std::get<AsyncCallItem::ScreencapParams>(call_item.params);
                    ret = ctrl_screencap();
                } break;
                default:
                    what = "Unknown";
                    ret = false;
                    break;
                }
            }
            catch (const cv::Exception& e) {
                if (e.code == cv::Error::StsNoMem) {
                    exception_kind = TaskExceptionKind::OutOfMemory;
                    best_effort([&] {
                        Log.error(
                            "OpenCV out of memory in async call thread",
                            e.what(),
                            "code",
                            e.code,
                            "file",
                            e.file,
                            "line",
                            e.line);
                    });
                }
                else {
                    exception_kind = TaskExceptionKind::OpenCV;
                    best_effort([&] {
                        Log.error(
                            "Unhandled OpenCV exception in async call thread",
                            e.what(),
                            "code",
                            e.code,
                            "file",
                            e.file,
                            "line",
                            e.line);
                    });
                }
            }
            catch (const std::bad_alloc&) {
                exception_kind = TaskExceptionKind::OutOfMemory;
            }
            catch (const std::exception& e) {
                exception_kind = TaskExceptionKind::Standard;
                best_effort([&] { Log.error("Unhandled exception in async call thread", e.what()); });
            }
            catch (...) {
                exception_kind = TaskExceptionKind::Unknown;
                best_effort([&] { Log.error("Unknown exception in async call thread"); });
            }

            {
                std::unique_lock<std::mutex> completed_call_lock(m_completed_call_mutex);
                m_completed_call = call_item.id;
                m_completed_call_condvar.notify_all();
            }

            if (exception_kind == TaskExceptionKind::OutOfMemory) {
                {
                    std::unique_lock<std::mutex> task_lock(m_mutex);
                    m_thread_idle = true;
                    m_tasks_list.clear();
                }
                best_effort([&] { Log.error("Unhandled out of memory in async call thread"); });
            }

            auto cost =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            const auto append_call_info = [&] {
                json::value cb_info = json::object {
                    { "uuid", m_uuid },
                    { "what", what },
                    { "async_call_id", call_item.id },
                    {
                        "details",
                        json::object {
                            { "ret", ret },
                            { "cost", cost },
                        },
                    },
                };
                if (exception_kind != TaskExceptionKind::None) {
                    cb_info["details"]["error"] = task_exception_name(exception_kind);
                }
                append_callback(AsstMsg::AsyncCallInfo, cb_info);
            };
            if (exception_kind == TaskExceptionKind::OutOfMemory) {
                best_effort(append_call_info);
            }
            else {
                append_call_info();
            }
        }
        catch (...) {
            m_thread_idle = true;
            best_effort([&] {
                std::unique_lock<std::mutex> recovery_lock(m_mutex);
                m_tasks_list.clear();
            });
            AsyncCallId discarded_max_id = current_call_id;
            best_effort([&] {
                std::unique_lock<std::mutex> recovery_lock(m_call_mutex);
                while (!m_call_queue.empty()) {
                    if (discarded_max_id < m_call_queue.front().id) {
                        discarded_max_id = m_call_queue.front().id;
                    }
                    m_call_queue.pop();
                }
            });
            best_effort([&] {
                if (discarded_max_id == 0) {
                    return;
                }
                std::unique_lock<std::mutex> completed_call_lock(m_completed_call_mutex);
                if (m_completed_call < discarded_max_id) {
                    m_completed_call = discarded_max_id;
                }
                m_completed_call_condvar.notify_all();
            });
        }
    }
}

void Assistant::append_callback(AsstMsg msg, const json::value& detail)
{
    json::value more_detail = detail;
    if (!more_detail.contains("uuid")) {
        more_detail["uuid"] = m_uuid;
    }
    switch (msg) {
    case AsstMsg::InternalError:
    case AsstMsg::InitFailed:
        stop(false);
        break;
    case AsstMsg::ConnectionInfo: {
        const auto why = more_detail.get("why", std::string());
        if (why == "Win32ResolutionChanged" || why == "Win32ScreencapFailed" || why == "Win32WindowUnavailable") {
            // Capture can hold the image mutex. Defer cleanup until the caller can take both locks safely.
            m_win32_stop_requested = true;
        }
        else if (more_detail["what"] == "ResolutionChanged") {
            stop(false);
        }
        break;
    }
    default:
        break;
    }

    // 加入回调消息队列，由回调消息线程外抛给外部
    Log.info("Assistant::append_callback |", msg, more_detail.to_string());

    std::unique_lock<std::mutex> lock(m_msg_mutex);
    m_msg_queue.emplace(msg, std::move(more_detail));
    m_msg_condvar.notify_one();
}

void asst::Assistant::append_callback_for_inst(AsstMsg msg, const json::value& detail, Assistant* inst)
{
    if (!inst) {
        return;
    }
    inst->append_callback(msg, detail);
}

void Assistant::clear_cache()
{
    m_status->clear_number();
    m_status->clear_rect();
    m_status->clear_str();
}

void Assistant::apply_win32_stop_request()
{
    // The caller holds m_mutex and is outside the controller's capture and input calls.
    if (!m_win32_stop_requested) {
        return;
    }

    m_thread_idle = true;
    m_tasks_list.clear();
    m_ctrler->clear_image_cache();
    clear_cache();
    m_win32_stop_requested = false;
    m_condvar.notify_one();
}

bool asst::Assistant::inited() const noexcept
{
    return m_ctrler && m_ctrler->inited();
}

bool asst::Assistant::back_to_home() const
{
    std::unique_lock<std::mutex> lock(m_mutex);
    return m_ctrler->back_to_home();
}
