#include "platform.hpp"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {
using Clock = std::chrono::steady_clock;
constexpr auto permissionHelp =
    "Allow screen recording for X-Plane or its capture helper in System Settings > "
    "Privacy & Security > Screen Recording (Screen & System Audio Recording on newer macOS), "
    "then reopen X-Plane.";

std::string message(NSString *value) {
    const char *text = value.UTF8String;
    return text ? text : "";
}

bool hasVisibleSource(CGWindowID window, unsigned long pid) {
    for (NSDictionary *info in CFBridgingRelease(CGWindowListCopyWindowInfo(
             kCGWindowListOptionIncludingWindow, window))) {
        if ([info[(__bridge NSString *)kCGWindowOwnerPID] unsignedLongValue] == pid &&
            [info[(__bridge NSString *)kCGWindowIsOnscreen] boolValue]) {
            return true;
        }
    }
    return false;
}

// Keep the helper's main dispatch queue serviced during asynchronous SDK calls.
void waitFor(dispatch_semaphore_t done) {
    const auto deadline = Clock::now() + std::chrono::seconds(20);
    while (dispatch_semaphore_wait(done, DISPATCH_TIME_NOW) != 0) {
        if (Clock::now() >= deadline) {
            throw std::runtime_error(std::string("ScreenCaptureKit timed out. ") + permissionHelp);
        }
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
    }
}

SCWindow *resolveWindow(CGWindowID window, unsigned long pid) {
    __block SCShareableContent *content = nil;
    __block NSError *failure = nil;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [SCShareableContent getShareableContentExcludingDesktopWindows:YES
                                              onScreenWindowsOnly:YES
                                                completionHandler:^(SCShareableContent *result, NSError *error) {
        content = result;
        failure = error;
        dispatch_semaphore_signal(done);
    }];
    waitFor(done);
    if (failure) {
        throw std::runtime_error(message(failure.localizedDescription) + " " + permissionHelp);
    }
    for (SCWindow *candidate in content.windows) {
        if (candidate.windowID == window && candidate.owningApplication &&
            static_cast<unsigned long>(candidate.owningApplication.processID) == pid) {
            return candidate;
        }
    }
    throw std::runtime_error("The selected X-Plane window is unavailable. Restore it and refresh sources.");
}
}  // namespace

// Retain only the newest complete surface. A slow encoder cannot grow the queue.
@interface XPSWindowFrames : NSObject <SCStreamOutput, SCStreamDelegate> {
    CVPixelBufferRef _latest;
}
@property (atomic, copy) NSString *failure;
- (CVPixelBufferRef)takeLatest CF_RETURNS_RETAINED;
@end

@implementation XPSWindowFrames
- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error {
    self.failure = error.localizedDescription ?: @"ScreenCaptureKit stopped the window stream.";
}
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sample
        ofType:(SCStreamOutputType)type {
    if (type != SCStreamOutputTypeScreen || !CMSampleBufferIsValid(sample)) return;
    NSArray *attachments = (__bridge NSArray *)CMSampleBufferGetSampleAttachmentsArray(sample, false);
    NSDictionary *frameInfo = attachments.firstObject;
    NSNumber *status = frameInfo[SCStreamFrameInfoStatus];
    if (status.integerValue == SCFrameStatusBlank || status.integerValue == SCFrameStatusSuspended ||
        status.integerValue == SCFrameStatusStopped) {
        self.failure = @"Window capture was interrupted. Restore X-Plane and restart this stream.";
        return;
    }
    if (!status || status.integerValue != SCFrameStatusComplete) return;
    CVPixelBufferRef image = CMSampleBufferGetImageBuffer(sample);
    if (!image) return;
    @synchronized (self) {
        if (_latest) CVPixelBufferRelease(_latest);
        _latest = CVPixelBufferRetain(image);
    }
}
- (CVPixelBufferRef)takeLatest {
    @synchronized (self) {
        CVPixelBufferRef result = _latest;
        _latest = nullptr;
        return result;
    }
}
- (void)dealloc {
    if (_latest) CVPixelBufferRelease(_latest);
}
@end

namespace {
// Consumes the buffer and copies rows so encoder input never includes IOSurface padding.
void unpack(CVPixelBufferRef buffer, int width, int height, std::vector<std::byte>& pixels) {
    const size_t rowSize = static_cast<size_t>(width) * 4;
    if (CVPixelBufferGetWidth(buffer) != static_cast<size_t>(width) ||
        CVPixelBufferGetHeight(buffer) != static_cast<size_t>(height) ||
        CVPixelBufferGetPixelFormatType(buffer) != kCVPixelFormatType_32BGRA ||
        CVPixelBufferGetBytesPerRow(buffer) < rowSize ||
        CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) {
        CVPixelBufferRelease(buffer);
        throw std::runtime_error("ScreenCaptureKit returned an unreadable or resized frame.");
    }
    const auto *base = static_cast<const std::byte *>(CVPixelBufferGetBaseAddress(buffer));
    const auto stride = CVPixelBufferGetBytesPerRow(buffer);
    if (base) {
        for (int y = 0; y < height; ++y) {
            std::memcpy(pixels.data() + y * rowSize, base + y * stride, rowSize);
        }
    }
    CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferRelease(buffer);
    if (!base) throw std::runtime_error("ScreenCaptureKit returned an empty pixel buffer.");
}
}  // namespace

namespace stream {
bool initializeCaptureDesktop() {
    @autoreleasepool {
        if (!NSThread.isMainThread) {
            throw std::logic_error("The macOS capture desktop must be initialized on the helper's main thread.");
        }
        auto session = CGSessionCopyCurrentDictionary();
        if (!session) return false;
        CFRelease(session);

        // A spawned executable does not inherit X-Plane's WindowServer connection.
        NSApplication *application = NSApplication.sharedApplication;
        if (!application || (application.activationPolicy != NSApplicationActivationPolicyProhibited &&
                             ![application setActivationPolicy:NSApplicationActivationPolicyProhibited])) {
            throw std::runtime_error("Can't initialize the macOS capture helper's window server connection.");
        }
        return true;
    }
}

void captureWindow(const std::string& id, unsigned long pid, int width, int height,
                   int fps, const FrameSink& sink) {
    @autoreleasepool {
        CGWindowID window = 0;
        const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), window);
        if (error != std::errc{} || end != id.data() + id.size() || !window) {
            throw std::runtime_error("Invalid macOS window ID.");
        }
        if (!initializeCaptureDesktop()) {
            throw std::runtime_error("No macOS desktop session. Start X-Plane from a signed-in desktop.");
        }
        SCWindow *target = resolveWindow(window, pid);
        SCContentFilter *filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:target];
        SCStreamConfiguration *config = [SCStreamConfiguration new];
        config.width = width;
        config.height = height;
        config.minimumFrameInterval = CMTimeMake(1, fps);
        config.pixelFormat = kCVPixelFormatType_32BGRA;
        config.queueDepth = 3;
        config.showsCursor = NO;
        config.capturesAudio = NO;
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 140000
        if (@available(macOS 14.0, *)) config.ignoreShadowsSingleWindow = YES;
#endif
        XPSWindowFrames *frames = [XPSWindowFrames new];
        SCStream *capture = [[SCStream alloc] initWithFilter:filter configuration:config delegate:frames];
        dispatch_queue_t queue = dispatch_queue_create("org.xplane-stream.window", DISPATCH_QUEUE_SERIAL);
        NSError *outputError = nil;
        if (![capture addStreamOutput:frames type:SCStreamOutputTypeScreen
                   sampleHandlerQueue:queue error:&outputError]) {
            throw std::runtime_error("Cannot attach window capture output: " + message(outputError.localizedDescription));
        }
        __block NSError *startError = nil;
        dispatch_semaphore_t started = dispatch_semaphore_create(0);
        [capture startCaptureWithCompletionHandler:^(NSError *failure) {
            startError = failure;
            dispatch_semaphore_signal(started);
        }];
        waitFor(started);
        if (startError) throw std::runtime_error(message(startError.localizedDescription) + " " + permissionHelp);

        const auto start = Clock::now();
        const auto period = std::chrono::nanoseconds(1'000'000'000 / fps);
        auto nextFrame = start;
        auto nextCheck = start;
        bool haveFrame = false;
        std::vector<std::byte> packed(static_cast<size_t>(width) * height * 4);
        try {
            for (;;) {
                @autoreleasepool {
                    if (NSString *failure = frames.failure) throw std::runtime_error(message(failure));
                    const auto now = Clock::now();
                    if (now >= nextCheck) {
                        if (!hasVisibleSource(window, pid)) {
                            throw std::runtime_error("The selected X-Plane window was closed or hidden.");
                        }
                        nextCheck = now + std::chrono::seconds(1);
                    }
                    if (CVPixelBufferRef latest = [frames takeLatest]) {
                        unpack(latest, width, height, packed);
                        haveFrame = true;
                    }
                    if (haveFrame && !sink(packed)) break;
                    if (!haveFrame && now - start > std::chrono::seconds(10)) {
                        throw std::runtime_error(std::string("No frames from X-Plane. ") + permissionHelp);
                    }
                    nextFrame = std::max(nextFrame + period, Clock::now());
                    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.001, true);
                    std::this_thread::sleep_until(nextFrame);
                }
            }
        } catch (...) {
            [capture stopCaptureWithCompletionHandler:nil];
            throw;
        }
        [capture stopCaptureWithCompletionHandler:nil];
    }
}
}  // namespace stream
