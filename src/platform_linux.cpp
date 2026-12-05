#include "platform.hpp"

#include <xcb/composite.h>
#include <xcb/res.h>
#include <xcb/xcb.h>

#include <algorithm>
#include <bit>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <spawn.h>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <unordered_set>

extern char** environ;

namespace stream {
namespace {
template<class T> using Reply = std::unique_ptr<T, decltype(&std::free)>;
template<class T> Reply<T> reply(T* ptr) { return {ptr, &std::free}; }
using Connection = std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)>;

Connection connectX11() {
    Connection connection{xcb_connect(nullptr, nullptr), &xcb_disconnect};
    if (xcb_connection_has_error(connection.get())) connection.reset();
    return connection;
}

bool hasLocalPid(xcb_connection_t* connection) {
    if (!xcb_get_extension_data(connection, &xcb_res_id)->present) return false;
    const auto version = reply(xcb_res_query_version_reply(
        connection, xcb_res_query_version(connection, 1, 2), nullptr));
    return version && (version->server_major > 1 ||
                       (version->server_major == 1 && version->server_minor >= 2));
}

bool isOwned(xcb_connection_t* connection, xcb_window_t window, unsigned long pid) {
    const xcb_res_client_id_spec_t spec{window, XCB_RES_CLIENT_ID_MASK_LOCAL_CLIENT_PID};
    const auto ids = reply(xcb_res_query_client_ids_reply(
        connection, xcb_res_query_client_ids(connection, 1, &spec), nullptr));
    if (!ids) return false;
    for (auto id = xcb_res_query_client_ids_ids_iterator(ids.get()); id.rem;
         xcb_res_client_id_value_next(&id)) {
        if (id.data->spec.mask == XCB_RES_CLIENT_ID_MASK_LOCAL_CLIENT_PID &&
            xcb_res_client_id_value_value_length(id.data) == 1)
            return *xcb_res_client_id_value_value(id.data) == pid;
    }
    return false;
}

xcb_atom_t atom(xcb_connection_t* connection, const char* name) {
    const auto value = reply(xcb_intern_atom_reply(
        connection, xcb_intern_atom(connection, true, std::strlen(name), name), nullptr));
    return value ? value->atom : static_cast<xcb_atom_t>(XCB_ATOM_NONE);
}

Reply<xcb_get_property_reply_t> property(xcb_connection_t* connection, xcb_window_t window,
                                        xcb_atom_t name, xcb_atom_t type, uint32_t length) {
    if (name == XCB_ATOM_NONE) return reply<xcb_get_property_reply_t>(nullptr);
    return reply(xcb_get_property_reply(
        connection, xcb_get_property(connection, false, window, name, type, 0, length), nullptr));
}

std::string titleOf(xcb_connection_t* connection, xcb_window_t window,
                    xcb_atom_t netName, xcb_atom_t utf8) {
    auto name = property(connection, window, netName, utf8, 256);
    if (!name || name->format != 8 || name->type != utf8)
        name = property(connection, window, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 256);
    if (!name || name->format != 8 || xcb_get_property_value_length(name.get()) == 0)
        return "X-Plane window";
    return {static_cast<const char*>(xcb_get_property_value(name.get())),
            static_cast<size_t>(xcb_get_property_value_length(name.get()))};
}

std::vector<xcb_window_t> children(xcb_connection_t* connection, xcb_window_t window) {
    const auto tree = reply(xcb_query_tree_reply(connection, xcb_query_tree(connection, window),
                                                nullptr));
    if (!tree) return {};
    const auto* first = xcb_query_tree_children(tree.get());
    return {first, first + xcb_query_tree_children_length(tree.get())};
}

void findClientWindows(xcb_connection_t* connection, xcb_window_t window, xcb_atom_t wmState,
                       xcb_atom_t netPid, int depth, std::vector<xcb_window_t>& candidates) {
    const auto state = property(connection, window, wmState, wmState, 0);
    const auto pid = property(connection, window, netPid, XCB_ATOM_CARDINAL, 0);
    if ((state && state->type == wmState) || (pid && pid->type == XCB_ATOM_CARDINAL)) {
        candidates.push_back(window);
        return;
    }
    if (depth == 0) return;
    const auto descendants = children(connection, window);
    if (depth == 8) candidates.push_back(window);
    for (auto child : descendants)
        findClientWindows(connection, child, wmState, netPid, depth - 1, candidates);
}

Reply<xcb_get_geometry_reply_t> geometry(xcb_connection_t* connection, xcb_drawable_t drawable) {
    return reply(xcb_get_geometry_reply(connection, xcb_get_geometry(connection, drawable),
                                        nullptr));
}

Reply<xcb_get_window_attributes_reply_t> attributes(xcb_connection_t* connection,
                                                    xcb_window_t window) {
    return reply(xcb_get_window_attributes_reply(
        connection, xcb_get_window_attributes(connection, window), nullptr));
}

bool visible(const xcb_get_window_attributes_reply_t& attributes) {
    return attributes.map_state == XCB_MAP_STATE_VIEWABLE &&
           attributes._class == XCB_WINDOW_CLASS_INPUT_OUTPUT;
}

bool hasComposite(xcb_connection_t* connection) {
    if (!xcb_get_extension_data(connection, &xcb_composite_id)->present) return false;
    const auto version = reply(xcb_composite_query_version_reply(
        connection, xcb_composite_query_version(connection, 0, 4), nullptr));
    return version && (version->major_version > 0 || version->minor_version >= 2);
}

class Pixmap {
public:
    explicit Pixmap(xcb_connection_t* connection) : connection_(connection) {}
    ~Pixmap() { reset(); }
    Pixmap(const Pixmap&) = delete;
    Pixmap& operator=(const Pixmap&) = delete;

    bool nameWindow(xcb_window_t window) {
        reset();
        const auto candidate = xcb_generate_id(connection_);
        const auto error = reply(xcb_request_check(connection_,
            xcb_composite_name_window_pixmap_checked(connection_, window, candidate)));
        if (error) return false;
        id_ = candidate;
        return true;
    }

    xcb_pixmap_t id() const { return id_; }

private:
    void reset() {
        if (id_ != XCB_NONE) xcb_free_pixmap(connection_, id_);
        id_ = XCB_NONE;
    }

    xcb_connection_t* connection_;
    xcb_pixmap_t id_{};
};

struct Color {
    explicit Color(uint32_t channelMask)
        : mask(channelMask), shift(std::countr_zero(mask)), maximum(mask >> (shift % 32)) {}

    std::byte operator()(uint32_t pixel) const {
        return static_cast<std::byte>((((pixel & mask) >> shift) * uint64_t{255} + maximum / 2)
                                      / maximum);
    }

    uint32_t mask;
    int shift;
    uint32_t maximum;
};

const xcb_visualtype_t* getVisual(const xcb_setup_t* setup, xcb_visualid_t id) {
    for (auto screen = xcb_setup_roots_iterator(setup); screen.rem; xcb_screen_next(&screen)) {
        for (auto depth = xcb_screen_allowed_depths_iterator(screen.data); depth.rem;
             xcb_depth_next(&depth)) {
            for (auto visual = xcb_depth_visuals_iterator(depth.data); visual.rem;
                 xcb_visualtype_next(&visual)) {
                if (visual.data->visual_id == id) return visual.data;
            }
        }
    }
    return nullptr;
}

xcb_format_t imageFormat(const xcb_setup_t* setup, uint8_t depth) {
    for (auto format = xcb_setup_pixmap_formats_iterator(setup); format.rem;
         xcb_format_next(&format)) {
        if (format.data->depth == depth) return *format.data;
    }
    throw std::runtime_error("X11 server does not report a pixel format for the X-Plane window");
}

void copyFrame(const xcb_setup_t* setup, xcb_get_image_reply_t& image,
               const xcb_get_geometry_reply_t& size, const xcb_visualtype_t& visual,
               int width, int height, std::vector<std::byte>& destination) {
    const auto format = imageFormat(setup, image.depth);
    const unsigned bytes = format.bits_per_pixel / 8;
    const unsigned pad = format.scanline_pad;
    if (bytes < 2 || bytes > 4 || format.bits_per_pixel % 8 || pad == 0 || pad % 8)
        throw std::runtime_error("Unsupported X11 image format");
    const unsigned stride = ((size.width * format.bits_per_pixel + pad - 1) / pad) * (pad / 8);
    const int dataLength = xcb_get_image_data_length(&image);
    if (dataLength < 0 || stride * static_cast<size_t>(size.height) > static_cast<size_t>(dataLength))
        throw std::runtime_error("Incomplete X11 image data");
    const uint8_t* source = xcb_get_image_data(&image);
    const Color blue(visual.blue_mask), green(visual.green_mask), red(visual.red_mask);
    const bool littleEndian = setup->image_byte_order == XCB_IMAGE_ORDER_LSB_FIRST;
    const bool direct = bytes == 4 && littleEndian && blue.mask == 0xff &&
                        green.mask == 0xff00 && red.mask == 0xff0000;
    auto* out = destination.data();
    for (int y = 0; y < height; ++y) {
        const auto* row = source + static_cast<size_t>(y * size.height / height) * stride;
        for (int x = 0; x < width; ++x) {
            const auto* pixel = row + (x * size.width / width) * bytes;
            if (direct) {
                std::memcpy(out, pixel, 3);
            } else {
                uint32_t value{};
                for (unsigned index = 0; index < bytes; ++index) {
                    const unsigned shift = 8 * (littleEndian ? index : bytes - 1 - index);
                    value |= static_cast<uint32_t>(pixel[index]) << shift;
                }
                out[0] = blue(value);
                out[1] = green(value);
                out[2] = red(value);
            }
            out[3] = std::byte{0xff};
            out += 4;
        }
    }
}
}  // namespace

std::vector<Window> findWindows(unsigned long pid) {
    auto connection = connectX11();
    if (!connection || !hasLocalPid(connection.get()) || !hasComposite(connection.get())) return {};
    auto* x = connection.get();
    const auto clientList = atom(x, "_NET_CLIENT_LIST");
    const auto wmState = atom(x, "WM_STATE");
    const auto netPid = atom(x, "_NET_WM_PID");
    const auto netName = atom(x, "_NET_WM_NAME");
    const auto utf8 = atom(x, "UTF8_STRING");
    std::unordered_set<xcb_window_t> seen;
    std::vector<Window> result;
    for (auto screen = xcb_setup_roots_iterator(xcb_get_setup(x)); screen.rem;
         xcb_screen_next(&screen)) {
        const auto root = screen.data->root;
        std::vector<xcb_window_t> candidates;
        const auto list = property(x, root, clientList, XCB_ATOM_WINDOW, 16384);
        if (list && list->type == XCB_ATOM_WINDOW && list->format == 32 && list->value_len) {
            const auto* windows = static_cast<const xcb_window_t*>(xcb_get_property_value(list.get()));
            candidates.assign(windows, windows + list->value_len);
        } else {
            for (const auto window : children(x, root))
                findClientWindows(x, window, wmState, netPid, 8, candidates);
        }
        for (const auto window : candidates) {
            if (window == root || !seen.insert(window).second || !isOwned(x, window, pid)) continue;
            const auto info = attributes(x, window);
            const auto size = geometry(x, window);
            const auto location = reply(xcb_translate_coordinates_reply(
                x, xcb_translate_coordinates(x, window, root, 0, 0), nullptr));
            if (!info || !visible(*info) || info->override_redirect || !size || !location) continue;
            auto title = titleOf(x, window, netName, utf8);
            const bool visual = title.starts_with("X-Plane") || title.starts_with("X-System");
            if (title == "X-Plane Stream") continue;
            result.push_back({std::to_string(window), std::move(title),
                              {location->dst_x, location->dst_y, size->width, size->height}, visual});
        }
    }
    auto area = [](const Window& window) {
        return static_cast<uint64_t>(window.bounds.width) * window.bounds.height;
    };
    std::sort(result.begin(), result.end(), [&](const Window& first, const Window& second) {
        if (area(first) != area(second)) return area(first) > area(second);
        return first.id < second.id;
    });
    if (!result.empty()) result.front().main = true;
    return result;
}

std::string discoveryHint() {
    auto connection = connectX11();
    if (!connection)
        return "No X11 display available. Run X-Plane in a local X11 session.";
    if (!hasLocalPid(connection.get()) || !hasComposite(connection.get()))
        return "The X11 server must provide Composite 0.2 and X-Resource 1.2 with local PID lookup.";
    return "No visible X11 window with a verified X-Plane process ID. Use a local X11 session "
           "where X-Plane and the X server share a PID namespace. Native Wayland is unsupported.";
}

void captureWindow(const std::string& id, unsigned long pid, int width, int height,
                   int fps, const FrameSink& sink) {
    if (width <= 0 || height <= 0 || fps <= 0)
        throw std::runtime_error("Invalid X11 capture size or frame rate");
    xcb_window_t window{};
    const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), window);
    if (error != std::errc{} || end != id.data() + id.size() || window == XCB_NONE)
        throw std::runtime_error("Invalid X11 window ID");
    auto connection = connectX11();
    if (!connection || !hasLocalPid(connection.get()) || !hasComposite(connection.get()))
        throw std::runtime_error(discoveryHint());
    auto* x = connection.get();
    if (!isOwned(x, window, pid))
        throw std::runtime_error("The selected X11 window is no longer owned by X-Plane");
    const auto info = attributes(x, window);
    if (!info || !visible(*info))
        throw std::runtime_error("The selected X-Plane window is no longer visible");
    const auto* setup = xcb_get_setup(x);
    const auto* visual = getVisual(setup, info->visual);
    if (!visual || visual->_class != XCB_VISUAL_CLASS_TRUE_COLOR ||
        !visual->blue_mask || !visual->green_mask || !visual->red_mask)
        throw std::runtime_error("The selected X-Plane window does not use a TrueColor visual");

    Pixmap pixmap(x);
    if (!pixmap.nameWindow(window)) {
        const auto redirectError = reply(xcb_request_check(x, xcb_composite_redirect_window_checked(
            x, window, XCB_COMPOSITE_REDIRECT_AUTOMATIC)));
        if (redirectError || !pixmap.nameWindow(window))
            throw std::runtime_error("Could not capture the X-Plane window with X11 Composite");
    }
    const auto period = std::chrono::nanoseconds(1'000'000'000 / fps);
    auto next = std::chrono::steady_clock::now();
    std::vector<std::byte> destination(static_cast<size_t>(width) * height * 4);
    for (;;) {
        const auto current = attributes(x, window);
        if (!current || !visible(*current) || !isOwned(x, window, pid))
            throw std::runtime_error("The X-Plane window was closed, hidden or replaced");
        // A window can get new backing storage on resize or remap even at the same size.
        if (!pixmap.nameWindow(window))
            throw std::runtime_error("The X-Plane window lost its X11 Composite backing storage");
        const auto size = geometry(x, pixmap.id());
        if (!size || !size->width || !size->height)
            throw std::runtime_error("Could not determine the captured X-Plane window size");
        const auto image = reply(xcb_get_image_reply(
            x, xcb_get_image(x, XCB_IMAGE_FORMAT_Z_PIXMAP, pixmap.id(), 0, 0,
                             size->width, size->height, 0xffffffff), nullptr));
        if (!image) throw std::runtime_error("Could not read the X-Plane X11 window pixels");
        copyFrame(setup, *image, *size, *visual, width, height, destination);
        if (!sink(destination)) return;
        next = std::max(next + period, std::chrono::steady_clock::now());
        std::this_thread::sleep_until(next);
    }
}

namespace {
bool runClipboard(char* const args[], const std::string& value) {
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) != 0) return false;
    posix_spawn_file_actions_t actions;
    const int init = posix_spawn_file_actions_init(&actions);
    pid_t pid{};
    const bool spawned = init == 0 &&
        posix_spawn_file_actions_adddup2(&actions, sockets[0], STDIN_FILENO) == 0 &&
        posix_spawnp(&pid, args[0], &actions, nullptr, args, environ) == 0;
    if (init == 0) posix_spawn_file_actions_destroy(&actions);
    close(sockets[0]);
    size_t written{};
    while (spawned && written < value.size()) {
        const auto count = send(sockets[1], value.data() + written, value.size() - written,
                                MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        written += static_cast<size_t>(count);
    }
    close(sockets[1]);
    if (!spawned) return false;
    int status{};
    pid_t waited;
    do { waited = waitpid(pid, &status, 0); } while (waited < 0 && errno == EINTR);
    return waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0 && written == value.size();
}
}  // namespace

bool copyToClipboard(const std::string& value) {
    char copyCommand[] = "wl-copy";
    char* waylandArgs[] = {copyCommand, nullptr};
    if (std::getenv("WAYLAND_DISPLAY") && runClipboard(waylandArgs, value)) return true;

    char clipCommand[] = "xclip";
    char selection[] = "-selection";
    char clipboard[] = "clipboard";
    char input[] = "-in";
    char* xArgs[] = {clipCommand, selection, clipboard, input, nullptr};
    return std::getenv("DISPLAY") && runClipboard(xArgs, value);
}
}  // namespace stream
