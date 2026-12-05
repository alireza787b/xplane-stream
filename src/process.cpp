#include "process.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace stream {
namespace {
#ifdef _WIN32
std::wstring wide(const std::string& value) {
    if (value.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                         static_cast<int>(value.size()), nullptr, 0);
    if (!size) throw std::runtime_error("Invalid process argument.");
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                        result.data(), size);
    return result;
}

std::wstring quoted(const std::wstring& value) {
    std::wstring result{L"\""};
    std::size_t slashes{};
    for (wchar_t c : value) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        result.append(slashes * (c == L'"' ? 2 : 1) + (c == L'"'), L'\\');
        slashes = 0;
        result += c;
    }
    result.append(slashes * 2, L'\\');
    return result + L"\"";
}

Descriptor inherited(Handle handle, bool writing) {
    if (!handle) {
        const SECURITY_ATTRIBUTES attrs{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        const auto result = CreateFileW(L"NUL", writing ? GENERIC_WRITE : GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, const_cast<SECURITY_ATTRIBUTES*>(&attrs),
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (result == INVALID_HANDLE_VALUE) throw std::runtime_error("Can't open NUL.");
        return Descriptor(result);
    }
    HANDLE result{};
    if (!DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &result, 0, TRUE,
                         DUPLICATE_SAME_ACCESS)) throw std::runtime_error("Can't pass pipe to helper.");
    return Descriptor(result);
}
#endif
}

Descriptor::~Descriptor() { reset(); }
Descriptor::Descriptor(Descriptor&& other) noexcept : value(std::exchange(other.value, invalidHandle)) {}
Descriptor& Descriptor::operator=(Descriptor&& other) noexcept {
    if (this != &other) {
        reset();
        value = std::exchange(other.value, invalidHandle);
    }
    return *this;
}

void Descriptor::reset() {
    if (value == invalidHandle) return;
#ifdef _WIN32
    CloseHandle(value);
#else
    close(value);
#endif
    value = invalidHandle;
}

Pipe::Pipe([[maybe_unused]] bool diagnostic) {
#ifdef _WIN32
    HANDLE in{}, out{};
    if (!CreatePipe(&in, &out, nullptr, 0)) throw std::runtime_error("Can't create helper pipe.");
#else
    int ends[2]{};
#ifdef __linux__
    if (pipe2(ends, O_CLOEXEC) != 0) throw std::runtime_error("Can't create helper pipe.");
#else
    if (pipe(ends) != 0) throw std::runtime_error("Can't create helper pipe.");
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
#endif
    const auto [in, out] = ends;
    if (diagnostic) fcntl(in, F_SETFL, O_NONBLOCK);
#endif
    read = Descriptor(in);
    write = Descriptor(out);
}

Child::~Child() { stop(); }

void Child::start(const std::filesystem::path& executable, const std::vector<std::string>& args,
                  Handle input, Handle output, Handle errors) {
    stop();
    if (!std::filesystem::is_regular_file(executable)) {
        throw std::runtime_error("A media helper is missing. Reinstall the plugin package.");
    }
#ifdef _WIN32
    std::wstring command = quoted(executable.native());
    for (const auto& arg : args) command += L" " + quoted(wide(arg));
    auto stdinHandle = inherited(input, false);
    auto stdoutHandle = inherited(output, true);
    auto stderrHandle = inherited(errors, true);
    const HANDLE handles[]{stdinHandle.get(), stdoutHandle.get(), stderrHandle.get()};

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = handles[0];
    startup.StartupInfo.hStdOutput = handles[1];
    startup.StartupInfo.hStdError = handles[2];

    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> storage(size);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size)) {
        throw std::runtime_error("Can't initialize media helper.");
    }
    const auto updated = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                    const_cast<HANDLE*>(handles), sizeof(handles), nullptr, nullptr);
    PROCESS_INFORMATION processInfo{};
    const auto created = updated && CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr,
        TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
        &startup.StartupInfo, &processInfo);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!created) throw std::runtime_error("Can't launch media helper (Windows error " +
                                          std::to_string(GetLastError()) + ").");
    process = Descriptor(processInfo.hProcess);
    Descriptor thread(processInfo.hThread);
    job = Descriptor(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.get() || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits,
            sizeof(limits)) || !AssignProcessToJobObject(job.get(), process.get()) ||
        ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        stop();
        throw std::runtime_error("Can't supervise media helper.");
    }
#else
    std::vector<std::string> arguments{executable.string()};
    arguments.insert(arguments.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& arg : arguments) argv.push_back(arg.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error) throw std::runtime_error(std::strerror(error));
    for (const auto [target, source] : {std::pair{0, input}, std::pair{1, output}, std::pair{2, errors}}) {
        if (error) break;
        error = source == invalidHandle ? posix_spawn_file_actions_addopen(&actions, target, "/dev/null",
                    target == 0 ? O_RDONLY : O_WRONLY, 0) :
                    posix_spawn_file_actions_adddup2(&actions, source, target);
    }
    if (!error) error = posix_spawn(&pid, executable.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (error) {
        pid = -1;
        throw std::runtime_error("Can't launch media helper: " + std::string(std::strerror(error)));
    }
#endif
}

bool Child::running() {
#ifdef _WIN32
    return process.get() && WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT;
#else
    if (pid < 0) return false;
    int status{};
    const auto result = waitpid(pid, &status, WNOHANG);
    if (result == 0 || (result < 0 && errno == EINTR)) return true;
    pid = -1;
    return false;
#endif
}

void Child::stop() {
#ifdef _WIN32
    if (running()) {
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 1000);
    }
    job.reset();
    process.reset();
#else
    if (running()) {
        kill(pid, SIGKILL);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
    }
    pid = -1;
#endif
}

std::string readAvailable(const Descriptor& pipe) {
    if (pipe.get() == invalidHandle) return {};
    std::string result;
    std::array<char, 2048> buffer{};
    while (result.size() < 16 * 1024) {
#ifdef _WIN32
        DWORD available{}, size{};
        if (!PeekNamedPipe(pipe.get(), nullptr, 0, nullptr, &available, nullptr) || !available ||
            !ReadFile(pipe.get(), buffer.data(), std::min(available, static_cast<DWORD>(buffer.size())),
                      &size, nullptr) || !size) break;
#else
        const auto size = read(pipe.get(), buffer.data(), buffer.size());
        if (size <= 0) break;
#endif
        result.append(buffer.data(), size);
    }
    return result;
}

unsigned long processId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return getpid();
#endif
}

std::vector<Interface> interfaces() {
    std::vector<Interface> result;
    char address[INET_ADDRSTRLEN]{};
#ifdef _WIN32
    ULONG bytes = 16384;
    std::vector<std::byte> storage(bytes);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    auto status = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &bytes);
    if (status == ERROR_BUFFER_OVERFLOW) {
        storage.resize(bytes);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        status = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &bytes);
    }
    if (status != NO_ERROR) return result;
    for (; adapters; adapters = adapters->Next) {
        if (adapters->OperStatus != IfOperStatusUp || adapters->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        char name[256]{};
        if (adapters->FriendlyName) {
            WideCharToMultiByte(CP_UTF8, 0, adapters->FriendlyName, -1, name, sizeof(name), nullptr, nullptr);
        }
        for (auto* endpoint = adapters->FirstUnicastAddress; endpoint; endpoint = endpoint->Next) {
            const auto* ip = reinterpret_cast<const sockaddr_in*>(endpoint->Address.lpSockaddr);
            if (ip && ip->sin_family == AF_INET && InetNtopA(AF_INET, &ip->sin_addr, address, sizeof(address))) {
                result.push_back({name, address});
            }
        }
    }
#else
    ifaddrs* list{};
    if (getifaddrs(&list) != 0) return result;
    for (auto* item = list; item; item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET || !(item->ifa_flags & IFF_UP) ||
            (item->ifa_flags & IFF_LOOPBACK)) continue;
        const auto* ip = reinterpret_cast<const sockaddr_in*>(item->ifa_addr);
        if (inet_ntop(AF_INET, &ip->sin_addr, address, sizeof(address))) result.push_back({item->ifa_name, address});
    }
    freeifaddrs(list);
#endif
    return result;
}
}
