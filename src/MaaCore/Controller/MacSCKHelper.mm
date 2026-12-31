#include "MacSCKHelper.h"

#if ASST_WITH_MAC_SCK

#import <Accelerate/Accelerate.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <cctype>
#include <mach/mach_time.h>

#include "Utils/Logger.hpp"

static constexpr const char* kOutputQueueLabel = "plus.maa.MacSCKOutput";

static uint64_t machTimeToNanoseconds(uint64_t machTime)
{
    static const mach_timebase_info_data_t timebase = [] {
        mach_timebase_info_data_t info;
        mach_timebase_info(&info);
        return info;
    }();
    return machTime * timebase.numer / timebase.denom;
}

static bool isFrameStatusUnavailable(SCFrameStatus status)
{
    switch (status) {
    case SCFrameStatusBlank:
    case SCFrameStatusSuspended:
    case SCFrameStatusStopped:
        return true;
    default:
        return false;
    }
}

typedef NS_ENUM(NSInteger, MacSCKStreamState) {
    MacSCKStreamStateStarting,
    MacSCKStreamStateRunning,
    MacSCKStreamStateStopped,
};

@interface MacSCKOutput : NSObject <SCStreamDelegate, SCStreamOutput>

@property (nonatomic, readonly) CVImageBufferRef buffer;

@property (nonatomic, readonly) uint64_t frameTime;

@property (nonatomic, readonly) SCFrameStatus frameStatus;

@property (nonatomic, assign) MacSCKStreamState state;

- (instancetype)initWithQueue:(dispatch_queue_t)queue;

- (void)setWaiter:(dispatch_semaphore_t)semaphore after:(uint64_t)after;

- (void)clearWaiter:(dispatch_semaphore_t)semaphore;

- (void)notifyWaiterIfNeeded;

@end

@implementation MacSCKOutput {
    dispatch_queue_t _queue;
    dispatch_semaphore_t _waiter;
    uint64_t _waitAfter;
}

- (instancetype)initWithQueue:(dispatch_queue_t)queue
{
    self = [super init];
    if (self) {
        dispatch_retain(queue);
        _queue = queue;
        // 首帧到达前不能视为不可用，否则首次截图会立即失败
        _frameStatus = SCFrameStatusIdle;
    }
    return self;
}

- (void)setWaiter:(dispatch_semaphore_t)semaphore after:(uint64_t)after
{
    dispatch_retain(semaphore);
    if (_waiter) {
        dispatch_release(_waiter);
    }
    _waiter = semaphore;
    _waitAfter = after;
    [self notifyWaiterIfNeeded];
}

- (void)clearWaiter:(dispatch_semaphore_t)semaphore
{
    if (_waiter == semaphore) {
        dispatch_release(_waiter);
        _waiter = nil;
    }
}

- (void)notifyWaiterIfNeeded
{
    if (!_waiter) {
        return;
    }
    const bool frameReady = _buffer && _frameTime >= _waitAfter;
    if (frameReady || _state != MacSCKStreamStateRunning || isFrameStatusUnavailable(_frameStatus)) {
        dispatch_semaphore_signal(_waiter);
        dispatch_release(_waiter);
        _waiter = nil;
    }
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error
{
    if (error) {
        LogError << __FUNCTION__ << "Stream stopped with error:" << error.localizedDescription.UTF8String;
    } else {
        LogTrace << __FUNCTION__ << "Stream stopped without error";
    }
    dispatch_async(_queue, ^{
        _state = MacSCKStreamStateStopped;
        [self notifyWaiterIfNeeded];
    });
}

- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer ofType:(SCStreamOutputType)type
{
    if (type != SCStreamOutputTypeScreen || !CMSampleBufferIsValid(sampleBuffer)) {
        return;
    }

    auto attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, NO);
    if (!attachments || CFArrayGetCount(attachments) == 0) {
        return;
    }
    const auto frameInfo = (CFDictionaryRef)CFArrayGetValueAtIndex(attachments, 0);
    if (!frameInfo) {
        return;
    }

    SCFrameStatus status;
    const auto statusValue = (CFNumberRef)CFDictionaryGetValue(frameInfo, SCStreamFrameInfoStatus);
    if (!statusValue || !CFNumberGetValue(statusValue, kCFNumberNSIntegerType, &status)) {
        return;
    }

    uint64_t displayTime = 0;
    if (const auto timeValue = (CFNumberRef)CFDictionaryGetValue(frameInfo, SCStreamFrameInfoDisplayTime)) {
        CFNumberGetValue(timeValue, kCFNumberSInt64Type, &displayTime);
    }
    const auto frameTime = displayTime ? machTimeToNanoseconds(displayTime) : clock_gettime_nsec_np(CLOCK_UPTIME_RAW);

    if (status != _frameStatus) {
        LogTrace << __FUNCTION__ << "Frame status changed:" << static_cast<long>(_frameStatus) << "->" << static_cast<long>(status);
    }
    _frameStatus = status;

    switch (status) {
    case SCFrameStatusComplete:
    case SCFrameStatusStarted:
        break;
    case SCFrameStatusIdle:
        if (_buffer) {
            _frameTime = std::max(_frameTime, frameTime);
            [self notifyWaiterIfNeeded];
        }
        return;
    default:
        [self notifyWaiterIfNeeded];
        return;
    }

    const auto newBuffer = CMSampleBufferGetImageBuffer(sampleBuffer);
    if (!newBuffer) {
        return;
    }

    if (_buffer != newBuffer) {
        CFRetain(newBuffer);
        if (_buffer) {
            CFRelease(_buffer);
        }
        _buffer = newBuffer;
    }
    _frameTime = std::max(_frameTime, frameTime);
    [self notifyWaiterIfNeeded];
}

- (void)dealloc
{
    if (_buffer) {
        CFRelease(_buffer);
    }
    if (_waiter) {
        dispatch_release(_waiter);
    }
    dispatch_release(_queue);
    [super dealloc];
}

@end

bool asst::MacSCKHelper::hasPermission()
{
    return CGPreflightScreenCaptureAccess();
}

bool asst::MacSCKHelper::requestPermission()
{
    return CGRequestScreenCaptureAccess();
}

struct asst::MacSCKHelper::Impl {
    Impl();
    ~Impl();

    SCStream* m_stream = nil;
    MacSCKOutput* m_output = nil;

    dispatch_queue_t m_queue = nil;

    uint64_t m_generation = 0;

    bool init(std::string_view bundle_id, std::string_view port, std::pair<int, int> size, std::array<int16_t, 8> rect);
    void reset();

    bool running() const;
    bool capture(std::vector<uint8_t>& bgrData) const;
    bool wait_for_frame(uint64_t after_ns, uint64_t timeout_ns) const;
};

asst::MacSCKHelper::Impl::Impl()
    : m_queue(dispatch_queue_create(kOutputQueueLabel, NULL))
{
}

asst::MacSCKHelper::Impl::~Impl()
{
    reset();
    dispatch_release(m_queue);
}

void asst::MacSCKHelper::Impl::reset()
{
    dispatch_assert_queue_not(m_queue);

    __block SCStream* stream = nil;
    __block MacSCKOutput* output = nil;
    __block bool was_running = false;
    dispatch_sync(m_queue, ^{
        stream = m_stream;
        output = m_output;
        m_stream = nil;
        m_output = nil;
        ++m_generation;
        if (output) {
            was_running = output.state == MacSCKStreamStateRunning;
            output.state = MacSCKStreamStateStopped;
            [output notifyWaiterIfNeeded];
        }
    });

    const auto cleanup = ^{
        [stream release];
        [output release];
    };

    if (stream && was_running) {
        [stream stopCaptureWithCompletionHandler:^(NSError* _Nullable error) {
            if (error) {
                LogError << "Error stopping capture:" << error.localizedDescription.UTF8String;
            }
            cleanup();
        }];
    } else {
        cleanup();
    }
}

bool asst::MacSCKHelper::Impl::running() const
{
    dispatch_assert_queue_not(m_queue);
    __block bool result = false;
    dispatch_sync(m_queue, ^{
        result = m_output.state == MacSCKStreamStateRunning;
    });
    return result;
}

bool asst::MacSCKHelper::Impl::init(std::string_view bundle_id, std::string_view port, std::pair<int, int> size, std::array<int16_t, 8> rect)
{
    reset();

    __block uint64_t generation = 0;
    dispatch_sync(m_queue, ^{
        generation = m_generation;
    });

    constexpr int64_t kInitTimeout = 10ll * NSEC_PER_SEC;

    const auto queue = m_queue;
    const auto sem = dispatch_semaphore_create(0);
    const std::string target_bundle_id(bundle_id);
    const std::string target_port(port);

    enum class InitState {
        Pending,
        Succeeded,
        Abandoned
    };

    __block SCStream* stream = nil;
    __block MacSCKOutput* output = nil;
    __block InitState state = InitState::Pending;

    const auto finish = ^(bool ok) {
        dispatch_async(queue, ^{
            if (ok && state == InitState::Pending && output.state == MacSCKStreamStateStarting) {
                output.state = MacSCKStreamStateRunning;
                state = InitState::Succeeded;
                dispatch_semaphore_signal(sem);
                return;
            }
            const auto s = stream;
            const auto o = output;
            stream = nil;
            output = nil;
            if (s && ok && o.state != MacSCKStreamStateStopped) {
                [s stopCaptureWithCompletionHandler:^(NSError* _Nullable) {
                    [s release];
                    [o release];
                }];
            } else {
                [s release];
                [o release];
            }
            dispatch_semaphore_signal(sem);
        });
    };

    const auto handler = ^(SCShareableContent* _Nullable content, NSError* _Nullable error) {
        if (error) {
            LogError << "Cannot get shareable content:" << error.localizedDescription.UTF8String;
            finish(false);
            return;
        }

        const auto needle = ":" + target_port;
        const auto titleHasPort = [&](std::string_view title) {
            for (auto pos = title.find(needle); pos != std::string_view::npos; pos = title.find(needle, pos + 1)) {
                const auto end = pos + needle.size();
                if (end == title.size() || !std::isdigit(static_cast<unsigned char>(title[end]))) {
                    return true;
                }
            }
            return false;
        };

        SCWindow* targetWindow = nil;
        for (SCWindow* window in content.windows) {
            const auto bundleID = window.owningApplication.bundleIdentifier.UTF8String;
            const auto title = window.title.UTF8String;
            if (bundleID && bundleID == target_bundle_id && title && titleHasPort(title)) {
                targetWindow = window;
                break;
            }
        }
        if (!targetWindow) {
            LogError << "No window found with bundle ID:" << target_bundle_id << "port:" << target_port;
            finish(false);
            return;
        }

        // 命令行宿主可能尚未初始化 CoreGraphics，直接创建单窗口过滤器会触发 CGS_REQUIRE_INIT 断言
        (void)CGMainDisplayID();
        const auto filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:targetWindow];

        auto config = [[SCStreamConfiguration alloc] init];
        config.width = size.first;
        config.height = size.second;
        config.scalesToFit = YES;
        config.pixelFormat = kCVPixelFormatType_32BGRA;
        config.colorSpaceName = kCGColorSpaceSRGB;
        config.showsCursor = NO;
        config.minimumFrameInterval = CMTimeMake(1, 60);

        const auto window_height = rect[3];
        const auto content_width = rect[6];
        const auto content_height = rect[7];

        const auto titlebar_height = window_height - content_height;
        if (titlebar_height > 0) {
            LogTrace << "Titlebar logical height:" << titlebar_height;
            config.sourceRect = CGRectMake(0, titlebar_height, content_width, content_height);
        }

        output = [[MacSCKOutput alloc] initWithQueue:queue];
        stream = [[SCStream alloc] initWithFilter:filter configuration:config delegate:output];

        [config release];
        [filter release];

        [stream addStreamOutput:output type:SCStreamOutputTypeScreen sampleHandlerQueue:queue error:&error];

        if (error) {
            LogError << "Cannot add stream output:" << error.localizedDescription.UTF8String;
            finish(false);
            return;
        }

        [stream startCaptureWithCompletionHandler:^(NSError* _Nullable error) {
            if (error) {
                LogError << "Cannot start capture:" << error.localizedDescription.UTF8String;
                finish(false);
                return;
            }

            LogTrace << "Started capture for window:" << targetWindow.title.UTF8String;
            finish(true);
        }];
    };

    [SCShareableContent getShareableContentExcludingDesktopWindows:YES
                                               onScreenWindowsOnly:YES
                                                 completionHandler:handler];

    if (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, kInitTimeout)) != 0) {
        LogError << __FUNCTION__ << "Timed out initializing ScreenCaptureKit stream";
    }
    dispatch_release(sem);

    __block bool result = false;
    dispatch_sync(queue, ^{
        if (state == InitState::Succeeded && generation != m_generation) {
            LogWarn << "Stream was already released during initialization, stopping it";
            const auto s = stream;
            const auto o = output;
            stream = nil;
            output = nil;
            o.state = MacSCKStreamStateStopped;
            [s stopCaptureWithCompletionHandler:^(NSError* _Nullable) {
                [s release];
                [o release];
            }];
        }
        if (state != InitState::Succeeded || !stream) {
            state = InitState::Abandoned;
        }
        result = state == InitState::Succeeded;
        if (result) {
            m_stream = stream;
            m_output = output;
        }
    });

    return result;
}

bool asst::MacSCKHelper::Impl::wait_for_frame(uint64_t after_ns, uint64_t timeout_ns) const
{
    dispatch_assert_queue_not(m_queue);

    const auto sem = dispatch_semaphore_create(0);
    const auto isReady = ^{
        return m_output.state == MacSCKStreamStateRunning && m_output.buffer && m_output.frameTime >= after_ns;
    };

    __block bool ready = false;
    __block bool waiting = false;
    dispatch_sync(m_queue, ^{
        ready = isReady();
        if (!ready && m_output) {
            [m_output setWaiter:sem after:after_ns];
            waiting = true;
        }
    });

    if (waiting) {
        dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(timeout_ns)));
        dispatch_sync(m_queue, ^{
            [m_output clearWaiter:sem];
            ready = isReady();
        });
    }

    dispatch_release(sem);
    return ready;
}

struct BufferGuard {
    CVImageBufferRef buffer;
    bool locked = false;

    explicit BufferGuard(CVImageBufferRef buf) noexcept
        : buffer(buf)
    {
    }

    BufferGuard(const BufferGuard&) = delete;
    BufferGuard& operator=(const BufferGuard&) = delete;

    ~BufferGuard()
    {
        if (locked) {
            CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
        }
        if (buffer) {
            CFRelease(buffer);
        }
    }
};

bool asst::MacSCKHelper::Impl::capture(std::vector<uint8_t>& bgrData) const
{
    if (!running()) {
        LogError << __FUNCTION__ << "Stream is not running";
        return false;
    }

    constexpr uint64_t kFrameInterval = NSEC_PER_SEC / 60;
    constexpr uint64_t kFreshFrameTimeout = 2 * kFrameInterval;
    constexpr uint64_t kFirstFrameTimeout = 3ull * NSEC_PER_SEC;

    const auto request_time = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);

    if (!wait_for_frame(0, kFirstFrameTimeout)) {
        LogError << __FUNCTION__ << "No frame received from stream";
        return false;
    }

    wait_for_frame(request_time - kFrameInterval, kFreshFrameTimeout);

    __block CVImageBufferRef buffer = nullptr;
    dispatch_sync(m_queue, ^{
        if (m_output.state != MacSCKStreamStateRunning) {
            LogError << "Stream is not running";
            return;
        }
        if (isFrameStatusUnavailable(m_output.frameStatus)) {
            LogError << "Window content is unavailable, frame status:" << static_cast<long>(m_output.frameStatus);
            return;
        }
        if (m_output.buffer) {
            CFRetain(m_output.buffer);
            buffer = m_output.buffer;
        }
    });

    if (!buffer) {
        LogError << __FUNCTION__ << "No image buffer available";
        return false;
    }

    BufferGuard guard { buffer };

    long ret = CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    if (ret != kCVReturnSuccess) [[unlikely]] {
        LogError << __FUNCTION__ << "Failed to lock pixel buffer:" << ret;
        return false;
    }

    guard.locked = true;

    const auto width = CVPixelBufferGetWidth(buffer);
    const auto height = CVPixelBufferGetHeight(buffer);

    const auto dstRowBytes = width * 3;
    bgrData.resize(height * dstRowBytes);

    vImage_Buffer srcBuffer;
    srcBuffer.data = CVPixelBufferGetBaseAddress(buffer);
    srcBuffer.height = height;
    srcBuffer.width = width;
    srcBuffer.rowBytes = CVPixelBufferGetBytesPerRow(buffer);

    vImage_Buffer dstBuffer;
    dstBuffer.data = bgrData.data();
    dstBuffer.height = height;
    dstBuffer.width = width;
    dstBuffer.rowBytes = dstRowBytes;

    ret = vImageConvert_RGBA8888toRGB888(&srcBuffer, &dstBuffer, kvImageNoFlags);
    if (ret != kvImageNoError) [[unlikely]] {
        LogError << __FUNCTION__ << "Failed to convert buffer channels:" << ret;
        return false;
    }

    return true;
}

asst::MacSCKHelper::MacSCKHelper()
    : pImpl(std::make_unique<Impl>())
{
}

asst::MacSCKHelper::~MacSCKHelper() = default;

bool asst::MacSCKHelper::init(std::string_view bundle_id, std::string_view port, std::pair<int, int> size, std::array<int16_t, 8> rect)
{
    LogTraceFunction;
    return pImpl->init(bundle_id, port, size, rect);
}

bool asst::MacSCKHelper::capture(std::vector<uint8_t>& bgrData) const
{
    LogTraceFunction;
    return pImpl->capture(bgrData);
}

bool asst::MacSCKHelper::running() const
{
    return pImpl->running();
}

void asst::MacSCKHelper::reset()
{
    pImpl->reset();
}

#endif // ASST_WITH_MAC_SCK
