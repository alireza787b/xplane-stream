#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace stream {
class ControlServer {
public:
    ControlServer(std::filesystem::path endpoint, std::string secret);
    ~ControlServer();

    // Called on the controller worker. Network I/O is nonblocking.
    void poll(const std::function<std::string(std::string_view)>& handleRequest);

private:
    struct State;
    std::unique_ptr<State> state;
};
}
