#include "settings.hpp"

#include <filesystem>
#include <stdexcept>

using namespace stream;

void check(bool condition) {
    if (!condition) throw std::runtime_error("Settings assertion failed");
}

int main() {
    check(fittedSize(3840, 2160, {}) == std::pair{1920, 1080});
    check(fittedSize(511, 317, {}) == std::pair{510, 316});
    check(fittedSize(2160, 3840, {}) == std::pair{606, 1080});
    check(validPath("gps-1"));
    check(!validPath("gps/1"));
    check(validAddress("192.168.9.255"));
    check(!validAddress("192.168.9.256"));
    check(!validAddress("192.168.09.1"));
    check(!validAddress("192.168.0."));
    ViewSettings gps;
    gps.path = "gps-1";
    gps.udp = true;
    check(!valid(gps));
    gps.udpHost = "127.0.0.1";
    gps.custom = {800, 800, 20, 1500};
    check(valid(gps));

    const auto path = std::filesystem::current_path() / "settings-roundtrip.cfg";
    Settings config;
    config.views.emplace("instrument:GPS #1", gps);
    config.bind = "127.0.0.1";
    saveSettings(path, config);
    const auto loaded = loadSettings(path);
    std::filesystem::remove(path);
    check(loaded.bind == config.bind && loaded.rtspPort == 8554);
    check(loaded.views.at("instrument:GPS #1").udpHost == gps.udpHost);
    auto restored = loaded.views.at("instrument:GPS #1");
    check(restored.profile == 1 && quality(restored).fps == 30);
    restored.profile = 3;
    const auto custom = quality(restored);
    check(custom.width == 800 && custom.height == 800 && custom.fps == 20 && custom.kbps == 1500);
}
