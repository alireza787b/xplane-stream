#pragma once

#include "platform.hpp"
#include "process.hpp"
#include "settings.hpp"

#include <filesystem>
#include <cstdint>
#include <memory>
#include <vector>

namespace stream {
struct Monitor {
    int index;
    Bounds bounds;
    bool operator==(const Monitor&) const = default;
};

struct Row {
    Window window;
    std::string key;
    std::string label;
    ViewSettings settings;
    std::string status;
    bool selected{};
    bool live{};
    bool available{true};
    std::uint64_t source{};
};

struct Snapshot {
    std::vector<Row> rows;
    std::vector<Interface> networks;
    std::string bind;
    std::string message;
    int port{8554};
    bool ready{};
};

class Controller {
public:
    Controller(std::filesystem::path binaryDir, std::filesystem::path prefs);
    ~Controller();

    Snapshot snapshot();
    void monitors(std::vector<Monitor> values);
    void toggle(const Row& row);
    void configure(const Row& row, ViewSettings settings);
    void network(int port, std::string bind);
    void stopAll();
private:
    struct State;
    std::unique_ptr<State> state;
};

std::string viewerUrl(const Snapshot& snapshot, const Row& row, const std::string& host);
}
