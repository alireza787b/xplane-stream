#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace stream {
#ifdef _WIN32
using Handle = void*;
inline constexpr Handle invalidHandle = nullptr;
#else
using Handle = int;
inline constexpr Handle invalidHandle = -1;
#endif

class Descriptor {
public:
    explicit Descriptor(Handle handle = invalidHandle) : value(handle) {}
    ~Descriptor();
    Descriptor(Descriptor&& other) noexcept;
    Descriptor& operator=(Descriptor&& other) noexcept;
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    Handle get() const { return value; }
    void reset();
private:
    Handle value;
};

struct Pipe {
    Pipe(bool diagnostic = false);
    Descriptor read, write;
};

class Child {
public:
    Child() = default;
    ~Child();
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;

    void start(const std::filesystem::path& executable, const std::vector<std::string>& args,
               Handle input, Handle output, Handle errors);
    bool running();
    void stop();

private:
#ifdef _WIN32
    Descriptor process, job;
#else
    int pid{-1};
#endif
};

std::string readAvailable(const Descriptor& pipe);
unsigned long processId();

struct Interface { std::string name, address; };
std::vector<Interface> interfaces();
}
