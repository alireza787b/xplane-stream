#include "platform.hpp"

#import <AppKit/AppKit.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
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

NSArray<NSDictionary *> *windowInfo(CGWindowListOption options, CGWindowID window) {
    return CFBridgingRelease(CGWindowListCopyWindowInfo(options, window));
}

bool hasVisibleSource(CGWindowID window, unsigned long pid) {
    for (NSDictionary *info in windowInfo(kCGWindowListOptionIncludingWindow, window)) {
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
std::vector<Window> findWindows(unsigned long pid) {
    @autoreleasepool {
        std::vector<Window> result;
        std::size_t mainIndex = 0;
        std::pair<bool, double> best{false, 0};
        for (NSDictionary *info in windowInfo(kCGWindowListOptionOnScreenOnly |
                                               kCGWindowListExcludeDesktopElements, kCGNullWindowID)) {
            if ([info[(__bridge NSString *)kCGWindowOwnerPID] unsignedLongValue] != pid ||
                [info[(__bridge NSString *)kCGWindowLayer] intValue] != 0 ||
                [info[(__bridge NSString *)kCGWindowAlpha] doubleValue] <= 0) continue;
            CGRect rect{};
            NSDictionary *bounds = info[(__bridge NSString *)kCGWindowBounds];
            if (!bounds || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)bounds, &rect) ||
                rect.size.width < 128 || rect.size.height < 96) continue;
            NSString *title = info[(__bridge NSString *)kCGWindowName];
            if ([title isEqualToString:@"X-Plane Stream"]) continue;
            NSNumber *window = info[(__bridge NSString *)kCGWindowNumber];
            if (!window.unsignedIntValue) continue;
            Window entry;
            entry.id = std::to_string(window.unsignedIntValue);
            entry.title = title.length ? message(title) : "X-Plane window " + entry.id;
            entry.bounds = {static_cast<int>(std::lround(rect.origin.x)),
                            static_cast<int>(std::lround(rect.origin.y)),
                            static_cast<int>(std::lround(rect.size.width)),
                            static_cast<int>(std::lround(rect.size.height))};
            const std::pair<bool, double> rank{
                title && [title.lowercaseString hasPrefix:@"x-plane"],
                rect.size.width * rect.size.height};
            entry.main = rank.first;
            if (rank > best) {
                best = rank;
                mainIndex = result.size();
            }
            result.push_back(std::move(entry));
        }
        if (!result.empty()) result[mainIndex].main = true;
        return result;
    }
}

std::string discoveryHint() {
    return "Open or restore an X-Plane window, then refresh sources.";
}

bool openWebLink(const char* httpsUrl) {
    @autoreleasepool {
        NSString* address = [NSString stringWithUTF8String:httpsUrl];
        NSURL* url = [NSURL URLWithString:address];
        return url && [NSWorkspace.sharedWorkspace openURL:url];
    }
}

bool copyToClipboard(const std::string& value) {
    @autoreleasepool {
        NSString *text = [[NSString alloc] initWithBytes:value.data() length:value.size()
                                                encoding:NSUTF8StringEncoding];
        if (!text) return false;
        NSPasteboard *clipboard = NSPasteboard.generalPasteboard;
        [clipboard clearContents];
        return [clipboard setString:text forType:NSPasteboardTypeString];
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
