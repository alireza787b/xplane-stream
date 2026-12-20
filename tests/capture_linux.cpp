#include "platform.hpp"

#include <xcb/composite.h>
#include <xcb/xcb.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {
void check(xcb_connection_t* connection, xcb_void_cookie_t cookie) {
    std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(
        xcb_request_check(connection, cookie), std::free);
    if (error) throw std::runtime_error("X11 fixture error " + std::to_string(error->error_code));
}
}

int main() try {
    std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection(xcb_connect(nullptr, nullptr),
                                                                            xcb_disconnect);
    auto* x = connection.get();
    if (xcb_connection_has_error(x)) throw std::runtime_error("Cannot connect to Xvfb.");
    const auto* screen = xcb_setup_roots_iterator(xcb_get_setup(x)).data;
    const auto window = xcb_generate_id(x);
    const uint32_t background = 0x2050d0;
    check(x, xcb_create_window_checked(x, XCB_COPY_FROM_PARENT, window, screen->root,
        0, 0, 160, 120, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, XCB_CW_BACK_PIXEL, &background));

    constexpr std::string_view title = "X-Plane Capture Test";
    check(x, xcb_change_property_checked(x, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_NAME,
        XCB_ATOM_STRING, 8, title.size(), title.data()));
    check(x, xcb_composite_redirect_window_checked(x, window, XCB_COMPOSITE_REDIRECT_AUTOMATIC));
    check(x, xcb_map_window_checked(x, window));
    check(x, xcb_clear_area_checked(x, false, window, 0, 0, 0, 0));

    const auto pid = static_cast<unsigned long>(getpid());
    const auto id = std::to_string(window);
    const auto windows = stream::findWindows(pid);
    if (std::none_of(windows.begin(), windows.end(), [&](const stream::Window& entry) {
            return entry.id == id && entry.title == title;
        })) throw std::runtime_error("Discovery missed the fixture window.");

    bool received = false;
    stream::captureWindow(id, pid, 80, 60, 30, [&](auto frame) {
        constexpr std::array expected{std::byte{0xd0}, std::byte{0x50}, std::byte{0x20}, std::byte{0xff}};
        if (frame.size() != 80 * 60 * 4 ||
            !std::equal(expected.begin(), expected.end(), frame.begin())) {
            throw std::runtime_error("X11 capture returned unexpected BGRA data.");
        }
        received = true;
        return false;
    });
    if (!received) throw std::runtime_error("X11 capture produced no frames.");

    try {
        stream::captureWindow(id, pid + 1, 80, 60, 30, [&](auto) { return false; });
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()).find("no longer owned") != std::string_view::npos) return 0;
        throw;
    }
    throw std::runtime_error("X11 capture accepted a window from the wrong process.");
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
