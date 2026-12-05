#include "controller.hpp"
#include "version.hpp"

#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMMenus.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"

#ifdef __APPLE__
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <functional>
#include <memory>
#include <string_view>

namespace {
using namespace stream;

constexpr auto name = "X-Plane Stream";
constexpr auto signature = "com.alireza787b.xplane-stream";
constexpr auto copyright = "Copyright 2026";
constexpr auto author = "Alireza787b";
constexpr auto repository = "https://github.com/alireza787b/xplane-stream";
constexpr auto documentation = "https://github.com/alireza787b/xplane-stream/tree/main/docs";
constexpr auto linkedin = "https://www.linkedin.com/in/alireza787b/";
constexpr std::array profiles{"Light", "Balanced", "Smooth", "Custom"};
constexpr std::array<float, 3> white{0.95f, 0.96f, 0.97f};
constexpr std::array<float, 3> secondary{0.70f, 0.76f, 0.81f};
constexpr std::array<float, 3> cyan{0.34f, 0.81f, 0.91f};
constexpr std::array<float, 3> green{0.42f, 0.86f, 0.63f};
constexpr std::array<float, 3> amber{1.00f, 0.76f, 0.41f};

std::unique_ptr<Controller> controller;
XPLMWindowID window{};
XPLMMenuID menu{};
int menuIndex{-1};
int aboutMenuItem{};
std::vector<Monitor> previousMonitors;
bool receivedMonitors{};
bool hasButtonCursor{};

struct Rect {
    int l, b, r, t;
    bool contains(int x, int y) const { return x >= l && x <= r && y >= b && y <= t; }
};

struct Control {
    Rect area;
    std::function<void()> action;
    std::string* field{};
    bool link{};
};

struct Panel {
    enum class Page { views, advanced, network, link, about };
    Page page{Page::views};
    int scroll{};
    int focus{-1};
    Rect frame{};
    Row current;
    ViewSettings settings;
    int networkIndex{};
    std::string port, width, height, fps, kbps, path, host, receiverPort;
    std::string status;
    std::vector<Control> controls;
} panel;

int measure(const std::string& value) {
    return static_cast<int>(XPLMMeasureString(xplmFont_Proportional, value.data(),
                                              static_cast<int>(value.size())));
}

void text(int x, int y, std::string value, std::array<float, 3> color = white, int maxWidth = 0) {
    // The simulator bitmap font exposes a limited character set.
    for (char& character : value) {
        if (static_cast<unsigned char>(character) < 32 || static_cast<unsigned char>(character) > 126) {
            character = '?';
        }
    }
    if (maxWidth && measure(value) > maxWidth) {
        while (!value.empty() && measure(value + "...") > maxWidth) value.pop_back();
        value += "...";
    }
    XPLMDrawString(color.data(), x, y, value.data(), nullptr, xplmFont_Proportional);
}

void button(Rect box, const std::string& label, std::function<void()> action,
            bool accent = false, std::string* edit = nullptr) {
    const auto index = static_cast<int>(panel.controls.size());
    const bool focused = panel.focus == index && XPLMHasKeyboardFocus(window);
    XPLMDrawTranslucentDarkBox(box.l, box.t, box.r, box.b);
    const int offset = edit ? 8 : std::max(5, (box.r - box.l - measure(label)) / 2);
    text(box.l + offset, (box.t + box.b) / 2 - 4, label, focused || accent ? cyan : white, box.r - box.l - offset - 5);
    panel.controls.push_back({box, std::move(action), edit});
}

void field(int x, int y, int width, const std::string& label, std::string& value) {
    text(x, y + 34, label, secondary);
    button({x, y, x + width, y + 26}, value, {}, false, &value);
}

void link(int x, int baseline, const std::string& label, const char* url) {
    const int width = measure(label);
    const bool focused = panel.focus == static_cast<int>(panel.controls.size()) &&
                         XPLMHasKeyboardFocus(window);
    text(x, baseline, label, focused ? white : cyan);
    panel.controls.push_back({{x - 3, baseline - 7, x + width + 3, baseline + 14}, [url] {
        panel.status.clear();
        if (!openWebLink(url)) panel.status = std::string("Open in your browser: ") + url;
    }, nullptr, true});
}

void drawFooter(Rect f) {
    text(f.l + 20, f.b + 17, copyright, secondary);
    link(f.l + 20 + measure(copyright) + 7, f.b + 17, author, linkedin);
}

void page(Panel::Page destination) {
    panel.page = destination;
    panel.focus = -1;
    panel.status.clear();
}

int number(const std::string& value) {
    int parsed{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    return error == std::errc{} && end == value.data() + value.size() ? parsed : -1;
}

void editView(const Row& row) {
    panel.current = row;
    panel.settings = row.settings;
    panel.path = row.settings.path;
    panel.host = row.settings.udpHost;
    panel.receiverPort = std::to_string(row.settings.udpPort);
    const auto& q = row.settings.custom;
    panel.width = std::to_string(q.width);
    panel.height = std::to_string(q.height);
    panel.fps = std::to_string(q.fps);
    panel.kbps = std::to_string(q.kbps);
    page(Panel::Page::advanced);
}

void applyView() {
    auto view = panel.settings;
    view.path = panel.path;
    if (view.profile == 3) {
        view.custom = {number(panel.width), number(panel.height), number(panel.fps), number(panel.kbps)};
    }
    if (view.udp) {
        view.udpHost = panel.host;
        view.udpPort = number(panel.receiverPort);
    }
    if (!valid(view)) {
        panel.status = "Check path, quality limits, and IPv4 receiver address.";
        return;
    }
    controller->configure(panel.current, view);
    page(Panel::Page::views);
}

void copy(const std::string& url) {
    try {
        panel.status = copyToClipboard(url) ? "Copied " + url : "Clipboard unavailable. " + url;
    } catch (const std::exception&) {
        panel.status = "Clipboard unavailable. " + url;
    }
}

std::string preferredHost(const Snapshot& info) {
    return info.bind.empty() ? "127.0.0.1" : info.bind;
}

void drawViews(const Snapshot& info, Rect f) {
    text(f.l + 20, f.t - 25, "STREAMS", cyan);
    const auto active = std::count_if(info.rows.begin(), info.rows.end(), [](const Row& row) { return row.live; });
    text(f.l + 91, f.t - 25, std::to_string(active) + " live", secondary);
    button({f.r - 202, f.t - 37, f.r - 112, f.t - 13}, "Network", [info] {
        panel.port = std::to_string(info.port);
        panel.networkIndex = 0;
        if (info.bind == "127.0.0.1") panel.networkIndex = 1;
        for (std::size_t i = 0; i < info.networks.size(); ++i) {
            if (info.networks[i].address == info.bind) panel.networkIndex = static_cast<int>(i + 2);
        }
        page(Panel::Page::network);
    });
    button({f.r - 103, f.t - 37, f.r - 20, f.t - 13}, "Stop all", [] { controller->stopAll(); });
    const int visible = std::max(1, (f.t - f.b - 108) / 55);
    panel.scroll = std::clamp(panel.scroll, 0, std::max(0, static_cast<int>(info.rows.size()) - visible));
    if (info.rows.empty()) text(f.l + 20, f.t - 75, "No simulator views available", white);
    for (int i = panel.scroll; i < static_cast<int>(info.rows.size()) && i < panel.scroll + visible; ++i) {
        const auto row = info.rows[i];
        const int y = f.t - 99 - (i - panel.scroll) * 55;
        XPLMDrawTranslucentDarkBox(f.l + 20, y + 48, f.r - 20, y);
        text(f.l + 32, y + 29, row.label, white, f.r - f.l - 370);
        text(f.l + 32, y + 11, std::to_string(row.window.bounds.width) + " x " +
            std::to_string(row.window.bounds.height) + "  |  " + row.status,
            row.live ? green : secondary, f.r - f.l - 370);
        if (!row.available) continue;
        button({f.r - 321, y + 10, f.r - 266, y + 38}, row.selected ? "On" : "Off",
               [row] { controller->toggle(row); }, row.selected);
        button({f.r - 257, y + 10, f.r - 162, y + 38}, profiles[row.settings.profile], [row] {
            auto next = row.settings;
            next.profile = (next.profile + 1) % 3;
            controller->configure(row, next);
        });
        button({f.r - 153, y + 10, f.r - 92, y + 38}, "Link", [row] {
            panel.current = row;
            panel.scroll = 0;
            page(Panel::Page::link);
        });
        button({f.r - 83, y + 10, f.r - 28, y + 38}, "Edit", [row] { editView(row); });
    }
    if (static_cast<int>(info.rows.size()) > visible) {
        button({f.r - 160, f.b + 17, f.r - 133, f.b + 39}, "^", [] { --panel.scroll; });
        button({f.r - 127, f.b + 17, f.r - 100, f.b + 39}, "v", [] { ++panel.scroll; });
    }
    drawFooter(f);
    button({f.r - 83, f.b + 9, f.r - 20, f.b + 33}, "About", [] { page(Panel::Page::about); });
}

void back(Rect f, const std::string& title) {
    text(f.l + 20, f.t - 25, title, cyan, f.r - f.l - 139);
    button({f.r - 84, f.t - 38, f.r - 20, f.t - 12}, "Back", [] { page(Panel::Page::views); });
}

void drawAdvanced(Rect f) {
    back(f, panel.current.label + " / STREAM SETTINGS");
    const int x = f.l + 20;
    const int top = f.t - 84;
    button({x, top, x + 117, top + 28}, panel.settings.udp ? "UDP push" : "RTSP / TCP",
           [] { panel.settings.udp = !panel.settings.udp; }, true);
    button({x + 126, top, x + 235, top + 28}, profiles[panel.settings.profile],
           [] { panel.settings.profile = (panel.settings.profile + 1) % profiles.size(); });
    button({x + 244, top, x + 391, top + 28}, panel.settings.autostart ? "Autostart on" : "Autostart off",
           [] { panel.settings.autostart = !panel.settings.autostart; }, panel.settings.autostart);
    field(x, f.t - 143, 166, "Stream path", panel.path);
    if (panel.settings.udp) {
        field(x + 185, f.t - 143, 157, "Receiver IPv4", panel.host);
        field(x + 361, f.t - 143, 83, "UDP port", panel.receiverPort);
    }
    if (panel.settings.profile == 3) {
        field(x, f.t - 211, 85, "Max width", panel.width);
        field(x + 101, f.t - 211, 85, "Max height", panel.height);
        field(x + 202, f.t - 211, 73, "FPS", panel.fps);
        field(x + 291, f.t - 211, 96, "Bitrate kb/s", panel.kbps);
    } else {
        const auto q = quality(panel.settings);
        text(x, f.t - 191, std::to_string(q.width) + " x " + std::to_string(q.height) + " max  /  " +
            std::to_string(q.fps) + " fps  /  " + std::to_string(q.kbps) + " kb/s", secondary);
    }
    button({f.r - 100, f.b + 47, f.r - 20, f.b + 75}, "Apply", applyView, true);
}

void drawNetwork(const Snapshot& info, Rect f) {
    back(f, "NETWORK");
    std::vector<Interface> choices{{"This computer and LAN", ""}, {"This computer only", "127.0.0.1"}};
    choices.insert(choices.end(), info.networks.begin(), info.networks.end());
    panel.networkIndex = std::clamp(panel.networkIndex, 0, static_cast<int>(choices.size()) - 1);
    const auto choice = choices.at(panel.networkIndex);
    text(f.l + 20, f.t - 60, "Listen on", secondary);
    button({f.l + 20, f.t - 95, f.l + 330, f.t - 69},
           choice.name + (panel.networkIndex >= 2 ? "  " + choice.address : ""),
           [count = choices.size()] { panel.networkIndex = (panel.networkIndex + 1) % count; }, true);
    field(f.l + 350, f.t - 95, 98, "RTSP port", panel.port);
    text(f.l + 20, f.t - 129, "LAN viewers can watch enabled streams without a password.", secondary);
    button({f.r - 100, f.b + 47, f.r - 20, f.b + 75}, "Apply", [choice] {
        const auto port = number(panel.port);
        if (!validNetwork(port, choice.address)) {
            panel.status = "Enter a port between 1 and 65535.";
            return;
        }
        controller->network(port, choice.address);
        page(Panel::Page::views);
    }, true);
}

void drawLinks(const Snapshot& info, Rect f) {
    back(f, panel.current.label + " / STREAM ADDRESS");
    const auto row = panel.current;
    std::vector<Interface> choices;
    if (row.settings.udp) {
        choices.push_back({"Receiver " + row.settings.udpHost, ""});
    } else {
        choices.push_back({"This computer", preferredHost(info)});
        for (const auto& entry : info.networks) {
            if (info.bind.empty() || info.bind == entry.address) {
                choices.push_back({"LAN  /  " + entry.name, entry.address});
            }
        }
    }
    const int count = std::max(1, (f.t - f.b - 107) / 40);
    panel.scroll = std::clamp(panel.scroll, 0, std::max(0, static_cast<int>(choices.size()) - count));
    for (int i = panel.scroll; i < static_cast<int>(choices.size()) && i < panel.scroll + count; ++i) {
        const auto& entry = choices[i];
        const auto url = viewerUrl(info, row, entry.address);
        const int y = f.t - 85 - (i - panel.scroll) * 40;
        text(f.l + 22, y + 14, entry.name, secondary, f.r - f.l - 125);
        text(f.l + 22, y - 2, url, white, f.r - f.l - 125);
        button({f.r - 99, y - 4, f.r - 20, y + 23}, "Copy", [url] { copy(url); }, true);
    }
}

void drawBrandMark(int left, int top, float size) {
    // The cockpit cue and offset feed from docs/assets/xplane-stream-mark.png.
    constexpr float tile[][2] = {
        {0, 17}, {2, 9}, {9, 2}, {17, 0}, {83, 0}, {91, 2}, {98, 9}, {100, 17},
        {100, 83}, {98, 91}, {91, 98}, {83, 100}, {17, 100}, {9, 98}, {2, 91}, {0, 83}
    };
    constexpr float cue[][2] = {
        {72, 19}, {72, 24}, {25, 19}, {27, 24}, {18, 26}, {23, 28}, {18, 52}, {23, 47},
        {37, 52}, {39, 47}, {46, 57}, {46, 51}, {55, 52}, {54, 47}, {66, 52}, {66, 47}
    };
    constexpr float feed[][2] = {
        {19, 56}, {25, 56}, {19, 72}, {25, 70}, {23, 77}, {26, 72},
        {73, 77}, {68, 72}, {73, 71}, {68, 66}, {82, 71}, {82, 66}
    };
    constexpr float pulse[][2] = {{68, 47}, {68, 52}, {82, 47}, {82, 52}};
    const auto draw = [=](GLenum mode, const auto& points) {
        glBegin(mode);
        for (const auto& [x, y] : points) glVertex2f(left + x * size / 100, top - y * size / 100);
        glEnd();
    };
    XPLMSetGraphicsState(0, 0, 0, 0, 0, 0, 0);
    glColor3ub(9, 17, 28);
    draw(GL_POLYGON, tile);
    glColor3ub(248, 251, 255);
    draw(GL_TRIANGLE_STRIP, cue);
    glColor3ub(32, 214, 255);
    draw(GL_TRIANGLE_STRIP, feed);
    draw(GL_TRIANGLE_STRIP, pulse);
}

void drawAbout(Rect f) {
    back(f, "About");
    const int center = (f.l + f.r) / 2;
    const int middle = (f.b + f.t) / 2;
    const std::string release = std::string("Version ") + version;
    const std::string details = std::string("Build ") + revision + "  /  Apache-2.0";
    constexpr auto purpose = "Video streaming for X-Plane 12";
    drawBrandMark(center - 27, middle + 101, 54);
    text(center - measure(purpose) / 2, middle + 23, purpose);
    text(center - measure(release) / 2, middle - 3, release);
    text(center - measure(details) / 2, middle - 23, details, secondary);

    constexpr auto projectLabel = "GitHub repository";
    constexpr auto guideLabel = "Documentation";
    constexpr int gap = 26;
    const int projectWidth = measure(projectLabel);
    const int left = center - (projectWidth + gap + measure(guideLabel)) / 2;
    link(left, middle - 55, projectLabel, repository);
    link(left + projectWidth + gap, middle - 55, guideLabel, documentation);
    drawFooter(f);
}

void draw(XPLMWindowID self, void*) {
    if (!controller) return;
    auto& f = panel.frame;
    XPLMGetWindowGeometry(self, &f.l, &f.t, &f.r, &f.b);
    panel.controls.clear();
    const auto info = controller->snapshot();
    switch (panel.page) {
    case Panel::Page::views: drawViews(info, f); break;
    case Panel::Page::advanced: drawAdvanced(f); break;
    case Panel::Page::network: drawNetwork(info, f); break;
    case Panel::Page::link: drawLinks(info, f); break;
    case Panel::Page::about: drawAbout(f); break;
    }
    const auto& message = panel.status.empty() && panel.page != Panel::Page::about ? info.message : panel.status;
    const bool footer = panel.page == Panel::Page::views || panel.page == Panel::Page::about;
    const int messageY = f.b + (footer ? 40 : 20);
    if (!message.empty()) text(f.l + 20, messageY, message, amber, f.r - f.l - 115);
}

int click(XPLMWindowID self, int x, int y, XPLMMouseStatus status, void*) {
    if (status != xplm_MouseDown || !panel.frame.contains(x, y)) return 0;
    for (std::size_t i = 0; i < panel.controls.size(); ++i) {
        if (!panel.controls[i].area.contains(x, y)) continue;
        panel.focus = static_cast<int>(i);
        XPLMTakeKeyboardFocus(self);
        const auto action = panel.controls[i].action;
        if (action) action();
        return 1;
    }
    return 0;
}

void key(XPLMWindowID self, char input, XPLMKeyFlags flags, char vk, void*, int losingFocus) {
    if (losingFocus || !(flags & xplm_DownFlag)) return;
    if (input == '\x1b') {
        if (panel.page == Panel::Page::views) XPLMSetWindowIsVisible(self, 0);
        else page(Panel::Page::views);
        XPLMTakeKeyboardFocus(nullptr);
        return;
    }
    if (panel.controls.empty()) return;
    if (input == '\t') {
        const int count = static_cast<int>(panel.controls.size());
        panel.focus = (panel.focus + ((flags & xplm_ShiftFlag) ? count - 1 : 1) + count) % count;
        return;
    }
    if (panel.focus < 0 || static_cast<std::size_t>(panel.focus) >= panel.controls.size()) return;
    const auto control = panel.controls[panel.focus];
    if (control.field) {
        if ((input == '\b' || vk == 0x08) && !control.field->empty()) control.field->pop_back();
        else if (input >= 32 && input < 127 && control.field->size() < 64) *control.field += input;
    } else if ((input == ' ' || input == '\r') && control.action) {
        control.action();
    }
}

XPLMCursorStatus cursor(XPLMWindowID, int x, int y, void*) {
    for (const auto& control : panel.controls) {
        if (control.link && control.area.contains(x, y) && hasButtonCursor) return xplm_CursorButton;
    }
    return xplm_CursorDefault;
}

int wheel(XPLMWindowID, int, int, int axis, int clicks, void*) {
    if (axis != 0 || (panel.page != Panel::Page::views && panel.page != Panel::Page::link)) return 0;
    panel.scroll = std::max(0, panel.scroll - clicks);
    return 1;
}

void show(void*, void* item) {
    page(item == &aboutMenuItem ? Panel::Page::about : Panel::Page::views);
    if (window) {
        XPLMSetWindowIsVisible(window, 1);
        XPLMBringWindowToFront(window);
        return;
    }
    int left{}, top{}, right{}, bottom{};
    XPLMGetScreenBoundsGlobal(&left, &top, &right, &bottom);
    const int x = left + std::max(20, (right - left - 640) / 2);
    const int y = top - std::max(40, (top - bottom - 370) / 3);
    XPLMCreateWindow_t config{};
    config.structSize = sizeof(config);
    config.left = x;
    config.top = y;
    config.right = x + 640;
    config.bottom = y - 370;
    config.visible = 1;
    config.drawWindowFunc = draw;
    config.handleMouseClickFunc = click;
    config.handleKeyFunc = key;
    config.handleCursorFunc = cursor;
    config.handleMouseWheelFunc = wheel;
    config.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    config.layer = xplm_WindowLayerFloatingWindows;
    window = XPLMCreateWindowEx(&config);
    if (window) {
        XPLMSetWindowTitle(window, name);
        XPLMSetWindowResizingLimits(window, 560, 320, 900, 600);
    }
}

float tick(float, float, int, void*) {
    if (!controller) return 1.0f;
    struct Query { std::vector<int> full; std::vector<Monitor> actual; } query;
    XPLMGetAllMonitorBoundsGlobal([](int index, int, int, int, int, void* context) {
        static_cast<Query*>(context)->full.push_back(index);
    }, &query);
    XPLMGetAllMonitorBoundsOS([](int index, int l, int t, int r, int b, void* context) {
        auto& q = *static_cast<Query*>(context);
        if (std::find(q.full.begin(), q.full.end(), index) == q.full.end()) return;
        q.actual.push_back({index, {l, std::min(b, t), std::abs(r - l), std::abs(t - b)}});
    }, &query);
    std::sort(query.actual.begin(), query.actual.end(), [](const Monitor& a, const Monitor& b) {
        return a.index < b.index;
    });
    if (!receivedMonitors || query.actual != previousMonitors) {
        controller->monitors(query.actual);
        previousMonitors = std::move(query.actual);
        receivedMonitors = true;
    }
    return 1.0f;
}

void log(const char* message) {
    XPLMDebugString("[X-Plane Stream] ");
    XPLMDebugString(message);
    XPLMDebugString("\n");
}
}  // namespace

PLUGIN_API int XPluginStart(char* outName, char* outSig, char* outDescription) {
    std::snprintf(outName, 256, "%s", name);
    std::snprintf(outSig, 256, "%s", signature);
    std::snprintf(outDescription, 256, "Version %s. Stream simulator views and instrument pop-outs over RTSP or UDP.",
                  version);
    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);
    auto parent = XPLMFindPluginsMenu();
    menuIndex = XPLMAppendMenuItem(parent, name, nullptr, 0);
    menu = XPLMCreateMenu(name, parent, menuIndex, show, nullptr);
    XPLMAppendMenuItem(menu, "Open streams", nullptr, 0);
    XPLMAppendMenuItem(menu, "About", &aboutMenuItem, 0);
    return 1;
}

PLUGIN_API int XPluginEnable() {
    try {
        int simulator{}, sdk{}, host{};
        XPLMGetVersions(&simulator, &sdk, &host);
        hasButtonCursor = sdk >= 420;
        if (simulator < 12040) {
            log("X-Plane 12.04 or later is required.");
            return 0;
        }
        std::array<char, 2048> pluginPath{}, simPath{};
        XPLMGetPluginInfo(XPLMGetMyID(), nullptr, pluginPath.data(), nullptr, nullptr);
        XPLMGetSystemPath(simPath.data());
        const auto pluginRoot = std::filesystem::path(reinterpret_cast<const char8_t*>(pluginPath.data())).parent_path().parent_path();
        const auto prefs = std::filesystem::path(reinterpret_cast<const char8_t*>(simPath.data())) / "Output" / "preferences";
        controller = std::make_unique<Controller>(pluginRoot / "bin", prefs / "X-Plane Stream.cfg");
        receivedMonitors = false;
        XPLMRegisterFlightLoopCallback(tick, 1.0f, nullptr);
        return 1;
    } catch (const std::exception& error) {
        log(error.what());
        return 0;
    }
}

PLUGIN_API void XPluginDisable() {
    XPLMUnregisterFlightLoopCallback(tick, nullptr);
    if (window) XPLMSetWindowIsVisible(window, 0);
    controller.reset();
}

PLUGIN_API void XPluginStop() {
    if (controller) XPluginDisable();
    if (window) XPLMDestroyWindow(window);
    if (menu) XPLMDestroyMenu(menu);
    if (menuIndex >= 0) XPLMRemoveMenuItem(XPLMFindPluginsMenu(), menuIndex);
    window = nullptr;
    menu = nullptr;
    menuIndex = -1;
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID, int, void*) {}
