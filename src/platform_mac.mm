#include "platform.hpp"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include <cmath>
#include <utility>

namespace {
std::string message(NSString *value) {
    const char *text = value.UTF8String;
    return text ? text : "";
}

NSArray<NSDictionary *> *windowInfo(CGWindowListOption options, CGWindowID window) {
    return CFBridgingRelease(CGWindowListCopyWindowInfo(options, window));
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

}  // namespace stream
