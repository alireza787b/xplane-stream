#include "control_server.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <sddl.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace stream {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t clientLimit = 8;
constexpr std::size_t requestLimit = 1024;
using namespace std::chrono_literals;

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket invalidSocket = INVALID_SOCKET;
constexpr int sendFlags = 0;
struct SocketRuntime {
    SocketRuntime() {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) throw std::runtime_error("Can't initialize local stream control.");
    }
    ~SocketRuntime() { WSACleanup(); }
};
void closeSocket(NativeSocket socket) { closesocket(socket); }
bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
bool prepare(NativeSocket socket) {
    u_long enabled = 1;
    return SetHandleInformation(reinterpret_cast<HANDLE>(socket), HANDLE_FLAG_INHERIT, 0) &&
        ioctlsocket(socket, FIONBIO, &enabled) == 0;
}
#else
using NativeSocket = int;
constexpr NativeSocket invalidSocket = -1;
#ifdef __APPLE__
constexpr int sendFlags = 0;
#else
constexpr int sendFlags = MSG_NOSIGNAL;
#endif
struct SocketRuntime {};
void closeSocket(NativeSocket socket) { close(socket); }
bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool prepare(NativeSocket socket) {
#ifdef __APPLE__
    const int enabled = 1;
    if (setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) != 0) return false;
#endif
    return fcntl(socket, F_SETFD, FD_CLOEXEC) == 0 && fcntl(socket, F_SETFL, O_NONBLOCK) == 0;
}
#endif

struct Socket {
    NativeSocket value{invalidSocket};
    explicit Socket(NativeSocket socket) : value(socket) {}
    ~Socket() { if (value != invalidSocket) closeSocket(value); }
    Socket(Socket&& other) noexcept : value(std::exchange(other.value, invalidSocket)) {}
    Socket& operator=(Socket&& other) noexcept {
        std::swap(value, other.value);
        return *this;
    }
};

void publishEndpoint(const std::filesystem::path& path, const std::string& data) {
    auto temporary = path;
    temporary += "." + std::to_string(Clock::now().time_since_epoch().count()) + ".tmp";
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;GA;;;OW)(A;;GA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr)) {
        throw std::runtime_error("Can't secure the local stream control endpoint.");
    }
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, &security, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(descriptor);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Can't create the local stream control endpoint.");
    DWORD written{};
    const bool saved = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
        written == data.size();
    CloseHandle(file);
    if (saved && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
#else
    const int file = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file < 0) throw std::runtime_error("Can't create the local stream control endpoint.");
    const bool saved = write(file, data.data(), data.size()) == static_cast<ssize_t>(data.size());
    close(file);
    std::error_code error;
    if (saved) {
        std::filesystem::rename(temporary, path, error);
        if (!error) return;
    }
#endif
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    throw std::runtime_error("Can't publish the local stream control endpoint.");
}

struct Client {
    Socket socket;
    Clock::time_point deadline{Clock::now() + 4s};
    std::string request, reply;
    std::size_t sent{};

    bool poll(std::string_view prefix, const std::function<std::string(std::string_view)>& handleRequest) {
        if (Clock::now() >= deadline) return false;
        if (reply.empty()) {
            std::array<char, requestLimit> buffer;
            const auto received = recv(socket.value, buffer.data(), static_cast<int>(buffer.size()), 0);
            if (received <= 0) return received < 0 && wouldBlock();
            request.append(buffer.data(), static_cast<std::size_t>(received));
            const auto newline = request.find('\n');
            if (newline == std::string::npos) return request.size() < requestLimit;
            if (request.size() > requestLimit || newline + 1 != request.size() || !request.starts_with(prefix)) {
                return false;
            }
            reply = handleRequest(std::string_view(request).substr(prefix.size(), newline - prefix.size())) + '\n';
        }
        const auto chunk = static_cast<int>(std::min<std::size_t>(reply.size() - sent, 16384));
        const auto written = send(socket.value, reply.data() + sent, chunk, sendFlags);
        if (written <= 0) return written < 0 && wouldBlock();
        sent += static_cast<std::size_t>(written);
        return sent < reply.size();
    }
};
}

struct ControlServer::State {
    [[maybe_unused]] SocketRuntime runtime;
    Socket listener{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    std::vector<Client> clients;
    std::filesystem::path path;
    std::string prefix, endpoint;

    State(std::filesystem::path file, const std::string& secret) : path(std::move(file)),
        prefix("XPSTREAM/1 " + secret + " ") {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#ifdef _WIN32
        int size = sizeof(address);
#else
        socklen_t size = sizeof(address);
#endif
        auto* socketAddress = reinterpret_cast<sockaddr*>(&address);
        if (listener.value == invalidSocket || !prepare(listener.value) ||
            bind(listener.value, socketAddress, size) != 0 ||
            listen(listener.value, static_cast<int>(clientLimit)) != 0 ||
            getsockname(listener.value, socketAddress, &size) != 0) {
            throw std::runtime_error("Can't open the local stream control listener.");
        }
        endpoint = "XPSTREAM/1 " + std::to_string(ntohs(address.sin_port)) + " " + secret;
        publishEndpoint(path, endpoint + '\n');
    }

    ~State() {
        std::string current;
        {
            std::ifstream input(path);
            std::getline(input, current);
        }
        if (current == endpoint) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    }
};

ControlServer::ControlServer(std::filesystem::path endpoint, std::string secret)
    : state(std::make_unique<State>(std::move(endpoint), secret)) {}
ControlServer::~ControlServer() = default;

void ControlServer::poll(const std::function<std::string(std::string_view)>& handleRequest) {
    for (std::size_t i = state->clients.size(); i < clientLimit; ++i) {
        Socket client(accept(state->listener.value, nullptr, nullptr));
        if (client.value == invalidSocket) break;
        if (prepare(client.value)) state->clients.push_back(Client{std::move(client)});
    }
    std::erase_if(state->clients, [&](Client& client) { return !client.poll(state->prefix, handleRequest); });
}
}
