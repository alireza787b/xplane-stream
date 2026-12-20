#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace stream {
struct Bounds {
    int x{}, y{}, width{}, height{};
    bool operator==(const Bounds&) const = default;
};

struct Window {
    std::string id;
    std::string title;
    Bounds bounds;
    bool main{};
};

// Discovery returns only windows owned by pid. Call on the controller worker.
std::vector<Window> findWindows(unsigned long pid);
std::string discoveryHint();

// Capture runs in the helper. Send tightly packed BGRA frames at exactly the
// requested size in top-down row order. Throw an actionable error on source loss.
using FrameSink = std::function<bool(std::span<const std::byte>)>;
#ifdef __APPLE__
// Called only by the standalone helper, on its main thread.
bool initializeCaptureDesktop();
#endif
void captureWindow(const std::string& id, unsigned long pid, int width, int height,
                   int fps, const FrameSink& sink);
bool copyToClipboard(const std::string& value);
bool openWebLink(const char* httpsUrl);
}  // namespace stream
