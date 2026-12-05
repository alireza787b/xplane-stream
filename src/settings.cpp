#include "settings.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#endif

namespace stream {
Quality quality(const ViewSettings& view) {
    switch (view.profile) {
    case 0: return {1280, 720, 30, 3000};
    case 2: return {1920, 1080, 60, 10000};
    case 3: return view.custom;
    default: return {};
    }
}

std::pair<int, int> fittedSize(int width, int height, Quality limit) {
    if (width < 2 || height < 2) throw std::invalid_argument("Source has no image.");
    const auto scale = std::min({1.0, static_cast<double>(limit.width) / width,
                                      static_cast<double>(limit.height) / height});
    return {std::max(2, static_cast<int>(width * scale) & ~1),
            std::max(2, static_cast<int>(height * scale) & ~1)};
}

bool validAddress(const std::string& input) {
    std::string_view remaining{input};
    for (int i = 0; i < 4; ++i) {
        const auto dot = remaining.find('.');
        if ((i == 3) != (dot == std::string_view::npos)) return false;
        const auto part = remaining.substr(0, dot);
        if (part.empty() || part.size() > 3 || (part.size() > 1 && part.front() == '0')) return false;
        unsigned value{};
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value);
        if (error != std::errc{} || end != part.data() + part.size() || value > 255) return false;
        if (dot != std::string_view::npos) remaining.remove_prefix(dot + 1);
    }
    return true;
}

bool validPath(const std::string& value) {
    return !value.empty() && value.size() <= 64 && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

bool validNetwork(int port, const std::string& bind) {
    return port > 0 && port <= 65535 && (bind.empty() || validAddress(bind));
}

bool valid(const ViewSettings& view) {
    const auto limits = quality(view);
    return validPath(view.path) && view.profile >= 0 && view.profile <= 3 &&
        limits.width >= 2 && limits.width <= 3840 && limits.height >= 2 && limits.height <= 2160 &&
        limits.fps >= 1 && limits.fps <= 60 && limits.kbps >= 100 && limits.kbps <= 50000 &&
        (!view.udp || (validAddress(view.udpHost) && view.udpHost != "0.0.0.0" &&
                       view.udpPort > 0 && view.udpPort <= 65535));
}

Settings loadSettings(const std::filesystem::path& path) {
    Settings result;
    std::ifstream input(path);
    std::string line;
    if (!std::getline(input, line) || line != "X-Plane Stream 1") return result;
    while (std::getline(input, line) && result.views.size() < 256) {
        std::istringstream fields(line);
        std::string kind;
        fields >> kind;
        if (kind == "network") {
            std::string bind;
            int port{};
            if (fields >> port >> std::quoted(bind); fields && validNetwork(port, bind)) {
                result.rtspPort = port;
                result.bind = bind == "0.0.0.0" ? "" : bind;
            }
        }
        if (kind == "view") {
            ViewSettings view;
            std::string key;
            if (fields >> std::quoted(key) >> std::quoted(view.path) >> view.profile >>
                view.custom.width >> view.custom.height >> view.custom.fps >> view.custom.kbps >>
                view.udp >> std::quoted(view.udpHost) >> view.udpPort >> view.autostart;
                fields && !key.empty() && valid(view)) {
                result.views.emplace(key, view);
            }
        }
    }
    return result;
}

void saveSettings(const std::filesystem::path& path, const Settings& settings) {
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        output << "X-Plane Stream 1\nnetwork " << settings.rtspPort << ' ' << std::quoted(settings.bind) << '\n';
        for (const auto& [key, view] : settings.views) {
            output << "view " << std::quoted(key) << ' ' << std::quoted(view.path) << ' ' << view.profile
                   << ' ' << view.custom.width << ' ' << view.custom.height << ' ' << view.custom.fps
                   << ' ' << view.custom.kbps << ' ' << view.udp << ' ' << std::quoted(view.udpHost)
                   << ' ' << view.udpPort << ' ' << view.autostart << '\n';
        }
        output.close();
        if (!output) throw std::runtime_error("Can't save stream settings.");
    }
#ifdef _WIN32
    if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::runtime_error("Can't replace stream settings.");
    }
#else
    std::filesystem::rename(temporary, path);
#endif
}
}
