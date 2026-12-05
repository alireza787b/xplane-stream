#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <utility>

namespace stream {
struct Quality {
    int width{1920};
    int height{1080};
    int fps{30};
    int kbps{6000};
    bool operator==(const Quality&) const = default;
};

struct ViewSettings {
    std::string path;
    int profile{1};
    Quality custom;
    bool udp{};
    std::string udpHost;
    int udpPort{5000};
    bool autostart{};
    bool operator==(const ViewSettings&) const = default;
};

struct Settings {
    int rtspPort{8554};
    // Empty binds all interfaces. A specific IPv4 address limits the listener.
    std::string bind;
    std::map<std::string, ViewSettings> views;
};

Quality quality(const ViewSettings& view);
std::pair<int, int> fittedSize(int width, int height, Quality limit);
bool validAddress(const std::string& value);
bool validPath(const std::string& value);
bool valid(const ViewSettings& view);
bool validNetwork(int port, const std::string& bind);
Settings loadSettings(const std::filesystem::path& path);
void saveSettings(const std::filesystem::path& path, const Settings& settings);
}
