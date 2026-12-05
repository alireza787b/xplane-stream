#include "control_protocol.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace stream {
namespace {
constexpr std::array profiles{"light", "balanced", "smooth", "custom"};

int number(std::string_view input) {
    const auto value = controlNumber(input);
    if (value > INT_MAX) throw std::invalid_argument("Number is out of range.");
    return static_cast<int>(value);
}

bool choice(std::string_view value, std::string_view yes, std::string_view no) {
    if (value == yes) return true;
    if (value == no) return false;
    throw std::invalid_argument("Expected " + std::string(yes) + " or " + std::string(no) + ".");
}

std::string jsonString(std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string out = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') out += '\\';
        if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + '"';
}

void jsonQuality(std::ostream& out, Quality quality) {
    out << "{\"width\":" << quality.width << ",\"height\":" << quality.height
        << ",\"fps\":" << quality.fps << ",\"kbps\":" << quality.kbps << '}';
}
}

unsigned long long controlNumber(std::string_view input) {
    unsigned long long value{};
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), value);
    if (error != std::errc{} || end != input.data() + input.size()) {
        throw std::invalid_argument("Expected a whole number.");
    }
    return value;
}

ControlOptions readControlOptions(std::istream& input) {
    ControlOptions options;
    for (std::string arg; input >> arg;) {
        const auto equal = arg.find('=');
        if (equal == std::string::npos || equal == 0 || equal + 1 == arg.size() ||
            !options.emplace(arg.substr(0, equal), arg.substr(equal + 1)).second) {
            throw std::invalid_argument("Expected each setting once, with a value.");
        }
    }
    if (options.empty()) throw std::invalid_argument("Specify at least one setting.");
    return options;
}

ViewSettings editControlView(ViewSettings view, const ControlOptions& options) {
    const bool custom = options.contains("width") || options.contains("height") ||
                        options.contains("fps") || options.contains("kbps");
    if (custom) view.profile = 3;
    for (const auto& [key, value] : options) {
        if (key == "profile") {
            const auto found = std::find(profiles.begin(), profiles.end(), value);
            if (found == profiles.end()) throw std::invalid_argument("Choose light, balanced, smooth, or custom.");
            view.profile = static_cast<int>(found - profiles.begin());
        } else if (key == "path") view.path = value;
        else if (key == "width") view.custom.width = number(value);
        else if (key == "height") view.custom.height = number(value);
        else if (key == "fps") view.custom.fps = number(value);
        else if (key == "kbps") view.custom.kbps = number(value);
        else if (key == "autostart") view.autostart = choice(value, "on", "off");
        else if (key == "transport") view.udp = choice(value, "udp", "rtsp");
        else if (key == "udp-host") {
            if (!validAddress(value) || value == "0.0.0.0") throw std::invalid_argument("Enter a receiver IPv4 address.");
            view.udpHost = value;
        } else if (key == "udp-port") {
            view.udpPort = number(value);
            if (!validNetwork(view.udpPort, "")) throw std::invalid_argument("Enter a UDP port from 1 to 65535.");
        } else throw std::invalid_argument("Unknown view setting: " + key);
    }
    if (custom && view.profile != 3) throw std::invalid_argument("Width, height, fps, and kbps require Custom.");
    if (!valid(view)) throw std::invalid_argument("Check the stream path, quality limits, and UDP destination.");
    return view;
}

void editControlNetwork(int& port, std::string& bind, const ControlOptions& options) {
    for (const auto& [key, value] : options) {
        if (key == "port") port = number(value);
        else if (key == "bind") {
            if (value == "lan" || value == "0.0.0.0") bind.clear();
            else bind = value == "local" ? "127.0.0.1" : value;
        } else throw std::invalid_argument("Unknown network setting: " + key);
    }
    if (!validNetwork(port, bind)) throw std::invalid_argument("Enter a valid RTSP port and IPv4 bind address.");
}

std::string controlStatus(const Snapshot& snapshot, std::string_view version) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::boolalpha << "{\"ok\":true,\"ready\":" << snapshot.ready << ",\"version\":" << jsonString(version)
        << ",\"network\":{\"port\":" << snapshot.port << ",\"bind\":" << jsonString(snapshot.bind)
        << ",\"interfaces\":[";
    bool comma{};
    for (const auto& entry : snapshot.networks) {
        if (comma) out << ',';
        comma = true;
        out << "{\"name\":" << jsonString(entry.name) << ",\"address\":" << jsonString(entry.address) << '}';
    }
    out << "]},\"message\":" << jsonString(snapshot.message) << ",\"views\":[";
    comma = false;
    for (const auto& row : snapshot.rows) {
        if (comma) out << ',';
        comma = true;
        const auto& view = row.settings;
        out << "{\"id\":" << row.source << ",\"name\":" << jsonString(row.label)
            << ",\"path\":" << jsonString(view.path) << ",\"main\":" << row.window.main
            << ",\"available\":" << row.available << ",\"enabled\":" << row.selected
            << ",\"live\":" << row.live << ",\"status\":" << jsonString(row.status)
            << ",\"width\":" << row.window.bounds.width << ",\"height\":" << row.window.bounds.height
            << ",\"profile\":" << jsonString(profiles.at(view.profile))
            << ",\"transport\":" << jsonString(view.udp ? "udp" : "rtsp")
            << ",\"udp_host\":" << jsonString(view.udpHost) << ",\"udp_port\":" << view.udpPort
            << ",\"autostart\":" << view.autostart << ",\"quality\":";
        jsonQuality(out, quality(view));
        out << ",\"custom\":";
        jsonQuality(out, view.custom);
        const auto host = snapshot.bind.empty() ? "127.0.0.1" : snapshot.bind;
        out << ",\"url\":" << jsonString(row.available ? viewerUrl(snapshot, row, host) : "") << '}';
    }
    out << "]}";
    return out.str();
}

std::string controlError(std::string_view message) {
    return "{\"ok\":false,\"error\":" + jsonString(message) + "}";
}
}
