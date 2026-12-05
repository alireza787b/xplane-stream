#include "platform.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <thread>

using namespace std::chrono_literals;

int main() {
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.hInstance = instance;
    type.lpfnWndProc = DefWindowProcW;
    type.lpszClassName = L"XPlaneStreamDiscoveryTest";
    if (!RegisterClassW(&type)) return 1;
    const auto window = CreateWindowExW(0, type.lpszClassName, L"X-Plane Discovery Test",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 320, 220, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    const auto enumerate = [] { return stream::findWindows(GetCurrentProcessId()); };
    auto active = std::async(std::launch::async, enumerate);
    while (active.wait_for(1ms) != std::future_status::ready) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    }
    const auto windows = active.get();
    const auto id = std::to_string(reinterpret_cast<std::uintptr_t>(window));
    if (std::none_of(windows.begin(), windows.end(), [&](const stream::Window& entry) {
            return entry.id == id && entry.title == "X-Plane Discovery Test";
        })) {
        std::cerr << "Discovery missed the responsive test window.\n";
        return 1;
    }

    // Reproduce simulator shutdown. The window-owning thread waits without pumping
    // messages while a background discovery pass attempts to read the title.
    auto shuttingDown = std::async(std::launch::async, enumerate);
    if (shuttingDown.wait_for(2s) != std::future_status::ready) {
        std::cerr << "Discovery blocked on a window whose owner stopped pumping messages.\n";
        return 1;
    }
    DestroyWindow(window);
    return 0;
}
