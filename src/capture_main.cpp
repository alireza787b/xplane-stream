#include "platform.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <csignal>
#endif

namespace {
template<class T>
T number(std::string_view input, T minimum, T maximum) {
    T value{};
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), value);
    if (error != std::errc{} || end != input.data() + input.size() ||
        value < minimum || value > maximum) {
        throw std::runtime_error("Invalid capture argument");
    }
    return value;
}
}

int main(int argc, char** argv) {
    try {
#ifdef __APPLE__
        if (argc == 2 && std::string_view(argv[1]) == "--check-window-server") {
            if (stream::initializeCaptureDesktop()) return 0;
            std::cerr << "Capture: No macOS desktop session.\n";
            return 77;
        }
#endif
        if (argc != 6) {
            throw std::runtime_error("Usage: xplane-stream-capture PID WINDOW_ID WIDTH HEIGHT FPS");
        }
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#else
        std::signal(SIGPIPE, SIG_IGN);
#endif
        const auto pid = number<unsigned long>(argv[1], 1, 0xffffffffUL);
        const int width = number<int>(argv[3], 2, 3840);
        const int height = number<int>(argv[4], 2, 2160);
        const int fps = number<int>(argv[5], 1, 60);
        stream::captureWindow(argv[2], pid, width, height, fps, [](auto frame) {
            return std::fwrite(frame.data(), 1, frame.size(), stdout) == frame.size() &&
                   std::fflush(stdout) == 0;
        });
    } catch (const std::exception& error) {
        std::cerr << "Capture: " << error.what() << '\n';
        return 1;
    }
}
