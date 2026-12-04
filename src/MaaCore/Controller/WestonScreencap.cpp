#include "WestonScreencap.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-client.h>

#include "MaaUtils/NoWarningCV.hpp"
#include "Utils/Logger.hpp"
#include "weston-output-capture.h"

// Adapted from MaaFramework's Weston output capture implementation.
namespace asst::weston
{
using Clock = std::chrono::steady_clock;
constexpr auto ConnectTimeout = std::chrono::milliseconds(250);
constexpr auto ConnectRetryDelay = std::chrono::milliseconds(10);
constexpr auto CaptureTimeout = std::chrono::seconds(2);

template <typename T, auto Destroy>
struct Deleter
{
    void operator()(T* object) const { Destroy(object); }
};

template <typename T, auto Destroy>
using Handle = std::unique_ptr<T, Deleter<T, Destroy>>;
using Display = Handle<wl_display, wl_display_disconnect>;

Display connect(const std::filesystem::path& socket_path)
{
    const auto& path = socket_path.native();
    sockaddr_un address {};
    if (!socket_path.is_absolute() || path.size() >= sizeof(address.sun_path) || path.find('\0') != std::string::npos) {
        return {};
    }
    address.sun_family = AF_UNIX;
    std::ranges::copy(path, address.sun_path);

    // An explicit socket must take precedence over inherited WAYLAND_SOCKET.
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return {};
    }
    const auto deadline = Clock::now() + ConnectTimeout;
    do {
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) {
            return Display(wl_display_connect_to_fd(fd));
        }
        if (errno != EAGAIN) {
            break;
        }
        // A full AF_UNIX listen queue leaves the socket unconnected. Retry connect after a short delay.
        std::this_thread::sleep_until(std::min(deadline, Clock::now() + ConnectRetryDelay));
    } while (Clock::now() < deadline);

    close(fd);
    return {};
}

struct ShmBuffer
{
    explicit ShmBuffer(int size) :
        size(size),
        fd(memfd_create("maa-weston", MFD_CLOEXEC | MFD_ALLOW_SEALING))
    {
        if (fd >= 0 && ftruncate(fd, size) == 0 && fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK) == 0) {
            data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        }
    }

    ShmBuffer(const ShmBuffer&) = delete;
    ShmBuffer& operator=(const ShmBuffer&) = delete;

    ~ShmBuffer()
    {
        if (data != MAP_FAILED) {
            munmap(data, size);
        }
        if (fd >= 0) {
            close(fd);
        }
    }

    const int size;
    const int fd;
    void* data = MAP_FAILED;
};

struct PixelFormat
{
    uint32_t shm;
    int bytes;
    int cv_type;
    int to_bgr;
};

std::optional<PixelFormat> pixel_format(uint32_t drm_format)
{
    // DRM makes XR24/AR24 fourcc values. wl_shm assigns them special values.
    constexpr auto fourcc = [](char a, char b, char c, char d) {
        return uint32_t(a) | (uint32_t(b) << 8) | (uint32_t(c) << 16) | (uint32_t(d) << 24);
    };
    switch (drm_format) {
    case fourcc('X', 'R', '2', '4'):
        return PixelFormat { WL_SHM_FORMAT_XRGB8888, 4, CV_8UC4, cv::COLOR_BGRA2BGR };
    case fourcc('A', 'R', '2', '4'):
        return PixelFormat { WL_SHM_FORMAT_ARGB8888, 4, CV_8UC4, cv::COLOR_BGRA2BGR };
    case WL_SHM_FORMAT_XBGR8888:
    case WL_SHM_FORMAT_ABGR8888:
        return PixelFormat { drm_format, 4, CV_8UC4, cv::COLOR_RGBA2BGR };
    case WL_SHM_FORMAT_RGB565:
        return PixelFormat { drm_format, 2, CV_8UC2, cv::COLOR_BGR5652BGR };
    default:
        return std::nullopt;
    }
}
}

struct asst::WestonScreencap::Connection
{
    using Clock = weston::Clock;

    enum class Result
    {
        Pending,
        Complete,
        Retry,
        Failed
    };

    bool open(const std::filesystem::path& socket_path);
    bool dispatch_until(const auto& done, Clock::time_point deadline);

    bool output_matches() const { return !output_changed && output_transform == WL_OUTPUT_TRANSFORM_NORMAL; }

    bool prepare_buffer(int width, int height);
    bool screencap(cv::Mat& image, int width, int height);

    weston::Display display;
    weston::Handle<wl_registry, wl_registry_destroy> registry;
    weston::Handle<wl_output, wl_output_destroy> output;
    weston::Handle<wl_shm, wl_shm_destroy> shm;
    weston::Handle<weston_capture_v1, weston_capture_v1_destroy> manager;
    std::unique_ptr<weston::ShmBuffer> pixels;
    weston::Handle<wl_buffer, wl_buffer_destroy> buffer;
    weston::Handle<weston_capture_source_v1, weston_capture_source_v1_destroy> source;
    std::vector<uint32_t> shm_formats;
    std::optional<uint32_t> output_id;
    std::optional<int32_t> output_transform;
    bool output_changed = false;
    uint32_t format = 0;
    uint32_t buffer_format = 0;
    cv::Size buffer_size;
    int width = 0;
    int height = 0;
    int stride = 0;
    weston::PixelFormat pixel_format {};
    Result result = Result::Pending;
};

bool asst::WestonScreencap::Connection::open(const std::filesystem::path& socket_path)
{
    display = weston::connect(socket_path);
    if (!display) {
        LogWarn << "Could not connect to Weston" << socket_path;
        return false;
    }

    registry.reset(wl_display_get_registry(display.get()));
    if (!registry) {
        return false;
    }
    static constexpr wl_shm_listener ShmListener {
        .format =
            [](void* data, wl_shm*, uint32_t format) { static_cast<Connection*>(data)->shm_formats.push_back(format); },
    };
    static constexpr wl_output_listener OutputListener {
        .geometry = [](void* data,
                       wl_output*,
                       int32_t,
                       int32_t,
                       int32_t,
                       int32_t,
                       int32_t,
                       const char*,
                       const char*,
                       int32_t transform) { static_cast<Connection*>(data)->output_transform = transform; },
        .mode = [](void*, wl_output*, uint32_t, int32_t, int32_t, int32_t) {},
        .done = [](void*, wl_output*) {},
        .scale =
            [](void* data, wl_output*, int32_t factor) {
                if (factor != 1) {
                    static_cast<Connection*>(data)->output_changed = true;
                }
            },
    };
    static constexpr wl_registry_listener RegistryListener {
        .global =
            [](void* data, wl_registry* registry, uint32_t id, const char* name, uint32_t version) {
                auto& self = *static_cast<Connection*>(data);
                const std::string_view interface(name);
                if (interface == wl_output_interface.name) {
                    if (self.output_id) {
                        self.output_changed = true;
                        return;
                    }
                    self.output_id = id;
                    self.output.reset(
                        static_cast<wl_output*>(
                            wl_registry_bind(registry, id, &wl_output_interface, std::min(version, 2u))));
                    if (self.output) {
                        wl_output_add_listener(self.output.get(), &OutputListener, &self);
                    }
                }
                else if (interface == wl_shm_interface.name && !self.shm) {
                    self.shm.reset(static_cast<wl_shm*>(wl_registry_bind(registry, id, &wl_shm_interface, 1)));
                    if (self.shm) {
                        wl_shm_add_listener(self.shm.get(), &ShmListener, &self);
                    }
                }
                else if (interface == weston_capture_v1_interface.name && !self.manager) {
                    self.manager.reset(
                        static_cast<weston_capture_v1*>(
                            wl_registry_bind(registry, id, &weston_capture_v1_interface, 1)));
                }
            },
        .global_remove =
            [](void* data, wl_registry*, uint32_t id) {
                auto& self = *static_cast<Connection*>(data);
                if (self.output_id == id) {
                    self.output_changed = true;
                }
            },
    };
    wl_registry_add_listener(registry.get(), &RegistryListener, this);
    const auto deadline = Clock::now() + weston::CaptureTimeout;
    bool ready = false;
    weston::Handle<wl_callback, wl_callback_destroy> sync(wl_display_sync(display.get()));
    if (!sync) {
        return false;
    }
    static constexpr wl_callback_listener SyncListener {
        .done = [](void* data, wl_callback*, uint32_t) { *static_cast<bool*>(data) = true; },
    };
    wl_callback_add_listener(sync.get(), &SyncListener, &ready);
    if (!dispatch_until([&ready] { return ready; }, deadline) || output_changed || !output || !shm || !manager) {
        LogWarn << "Weston capture requires one output and the output capture protocol";
        return false;
    }

    source.reset(weston_capture_v1_create(manager.get(), output.get(), WESTON_CAPTURE_V1_SOURCE_FRAMEBUFFER));
    if (!source) {
        return false;
    }
    static constexpr weston_capture_source_v1_listener SourceListener {
        .format = [](void* data,
                     weston_capture_source_v1*,
                     uint32_t format) { static_cast<Connection*>(data)->format = format; },
        .size =
            [](void* data, weston_capture_source_v1*, int32_t width, int32_t height) {
                auto& self = *static_cast<Connection*>(data);
                self.width = width;
                self.height = height;
            },
        .complete = [](void* data,
                       weston_capture_source_v1*) { static_cast<Connection*>(data)->result = Result::Complete; },
        .retry = [](void* data, weston_capture_source_v1*) { static_cast<Connection*>(data)->result = Result::Retry; },
        .failed =
            [](void* data, weston_capture_source_v1*, const char* message) {
                LogWarn << "Weston capture failed" << (message ? message : "");
                static_cast<Connection*>(data)->result = Result::Failed;
            },
    };
    weston_capture_source_v1_add_listener(source.get(), &SourceListener, this);
    return dispatch_until([this] { return output_transform && format != 0 && width > 0 && height > 0; }, deadline);
}

bool asst::WestonScreencap::Connection::dispatch_until(const auto& done, Clock::time_point deadline)
{
    while (wl_display_dispatch_pending(display.get()) >= 0) {
        if (done()) {
            return true;
        }
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (remaining <= 0) {
            return false;
        }
        if (wl_display_prepare_read(display.get()) != 0) {
            continue;
        }
        pollfd fd { .fd = wl_display_get_fd(display.get()), .events = POLLIN, .revents = 0 };
        if (wl_display_flush(display.get()) < 0) {
            if (errno != EAGAIN) {
                wl_display_cancel_read(display.get());
                return false;
            }
            fd.events |= POLLOUT;
        }
        const int ready = poll(&fd, 1, static_cast<int>(remaining));
        if (ready > 0 && (fd.revents & POLLIN)) {
            if (wl_display_read_events(display.get()) < 0) {
                return false;
            }
            continue;
        }
        const bool retry = (ready < 0 && errno == EINTR) || (ready > 0 && fd.revents == POLLOUT);
        wl_display_cancel_read(display.get());
        if (!retry) {
            return false;
        }
    }
    return false;
}

bool asst::WestonScreencap::Connection::prepare_buffer(int expected_width, int expected_height)
{
    if (width != expected_width || height != expected_height || width <= 0 || height <= 0) {
        LogWarn << "Weston output size does not match the Android display" << width << height << expected_width
                << expected_height;
        return false;
    }
    if (buffer && buffer_format == format && buffer_size == cv::Size(width, height)) {
        return true;
    }

    const auto spec = weston::pixel_format(format);
    if (!spec || std::ranges::find(shm_formats, spec->shm) == shm_formats.end()) {
        LogWarn << "Unsupported Weston shared memory format" << format;
        return false;
    }
    const int64_t aligned_stride = (int64_t(width) * spec->bytes + 3) & ~int64_t { 3 };
    if (aligned_stride > std::numeric_limits<int>::max() / height) {
        return false;
    }
    auto memory = std::make_unique<weston::ShmBuffer>(static_cast<int>(aligned_stride) * height);
    if (memory->data == MAP_FAILED) {
        return false;
    }
    weston::Handle<wl_shm_pool, wl_shm_pool_destroy> pool(wl_shm_create_pool(shm.get(), memory->fd, memory->size));
    if (!pool) {
        return false;
    }
    weston::Handle<wl_buffer, wl_buffer_destroy> next(
        wl_shm_pool_create_buffer(pool.get(), 0, width, height, static_cast<int>(aligned_stride), spec->shm));
    if (!next) {
        return false;
    }

    buffer = std::move(next);
    pixels = std::move(memory);
    buffer_format = format;
    buffer_size = { width, height };
    stride = static_cast<int>(aligned_stride);
    pixel_format = *spec;
    return true;
}

bool asst::WestonScreencap::Connection::screencap(cv::Mat& image, int expected_width, int expected_height)
{
    const auto deadline = Clock::now() + weston::CaptureTimeout;
    do {
        if (!output_matches() || !prepare_buffer(expected_width, expected_height)) {
            return false;
        }
        result = Result::Pending;
        weston_capture_source_v1_capture(source.get(), buffer.get());
        if (!dispatch_until([this] { return result != Result::Pending || !output_matches(); }, deadline) ||
            !output_matches()) {
            return false;
        }
        if (result == Result::Complete) {
            if (width != expected_width || height != expected_height) {
                return false;
            }
            const cv::Mat frame(expected_height, expected_width, pixel_format.cv_type, pixels->data, stride);
            cv::cvtColor(frame, image, pixel_format.to_bgr);
            return true;
        }
    } while (result == Result::Retry && Clock::now() < deadline);
    return false;
}

asst::WestonScreencap::WestonScreencap(const std::filesystem::path& socket_path)
{
    auto connection = std::make_unique<Connection>();
    if (connection->open(socket_path)) {
        m_connection = std::move(connection);
    }
}

asst::WestonScreencap::~WestonScreencap() = default;

bool asst::WestonScreencap::screencap(cv::Mat& image, int width, int height)
{
    try {
        if (m_connection && m_connection->screencap(image, width, height)) {
            return true;
        }
    }
    catch (const cv::Exception& e) {
        if (e.code == cv::Error::StsNoMem) {
            throw;
        }
        LogWarn << __FUNCTION__ << "Could not convert the Weston frame" << e.what();
    }
    m_connection.reset();
    return false;
}
