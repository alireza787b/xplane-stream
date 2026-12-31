#include "controller.hpp"
#include "control_protocol.hpp"
#include "control_server.hpp"
#include "version.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <functional>
#include <iomanip>
#include <locale>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;

namespace stream {
namespace {
using Clock = std::chrono::steady_clock;
#ifdef __APPLE__
// Let the helper report its bounded discovery, capture startup, and first-frame errors.
constexpr auto captureStartupTimeout = 55s;
#else
constexpr auto captureStartupTimeout = 10s;
#endif

std::filesystem::path executable(const std::filesystem::path& directory, const std::string& name) {
#ifdef _WIN32
    return directory / (name + ".exe");
#else
    return directory / name;
#endif
}

std::string lower(std::string value) {
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

std::string slug(const std::string& title) {
    const auto text = lower(title);
    if (text.find("gps") != std::string::npos) return "gps";
    if (text.find("g1000") != std::string::npos) return "g1000";
    if (text.find("gns") != std::string::npos) return "gps";
    std::string result;
    for (char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) result += c;
        else if (!result.empty() && result.back() != '-') result += '-';
        if (result.size() == 32) break;
    }
    if (!result.empty() && result.back() == '-') result.pop_back();
    return result.empty() ? "instrument" : result;
}

std::string token() {
    std::random_device random;
    std::ostringstream result;
    result.imbue(std::locale::classic());
    result << std::hex << std::setfill('0');
    for (int i = 0; i < 8; ++i) result << std::setw(8) << static_cast<std::uint32_t>(random());
    return result.str();
}

std::string hostFor(const Settings& settings) {
    return settings.bind.empty() ? "127.0.0.1" : settings.bind;
}

std::string rtspUrl(std::string host, int port, const std::string& path) {
    return "rtsp://" + host + ":" + std::to_string(port) + "/" + path;
}

std::string recentLine(std::string output, const std::string& secret, std::string fallback) {
    if (const auto offset = output.find(secret); !secret.empty() && offset != std::string::npos) {
        return fallback;
    }
    while (!output.empty() && (output.back() == '\n' || output.back() == '\r')) output.pop_back();
    if (output.empty()) return fallback;
    const auto split = output.find_last_of('\n');
    return output.substr(split == std::string::npos ? 0 : split + 1, 200);
}

void appendLog(std::string& previous, const Descriptor& pipe) {
    previous += readAvailable(pipe);
    if (previous.size() > 4096) previous.erase(0, previous.size() - 4096);
}

struct Server {
    Child process;
    Descriptor diagnostic;
    std::string logs;
    std::string secret;
    std::filesystem::path file;
    Clock::time_point started;
    bool ready{};

    ~Server() {
        process.stop();
        std::error_code error;
        if (!file.empty()) std::filesystem::remove(file, error);
    }

    void start(const std::filesystem::path& binary, const std::filesystem::path& directory,
               const Settings& settings) {
        secret = token();
        file = directory / ("rtsp-" + std::to_string(processId()) + ".yml");
        std::ofstream config(file, std::ios::trunc);
        if (!config) throw std::runtime_error("Can't create the RTSP server configuration.");
        config << "logLevel: info\nlogDestinations: [stdout]\n"
                  "rtmp: false\nhls: false\nwebrtc: false\nsrt: false\nmoq: false\n"
                  "rtspTransports: [tcp]\nrtspAddress: \"" << settings.bind << ':' << settings.rtspPort
               << "\"\nauthInternalUsers:\n"
                  "  - user: any\n    permissions:\n      - action: read\n"
                  "  - user: xpstream\n    pass: \"" << secret << "\"\n    ips: ["
               << hostFor(settings) << "]\n    permissions:\n      - action: publish\n"
                  "pathDefaults:\n  overridePublisher: false\npaths:\n  all_others:\n";
        config.close();
        if (!config) throw std::runtime_error("Can't write the RTSP server configuration.");
        auto path = file.u8string();
        Pipe log(true);
        process.start(binary, {std::string(path.begin(), path.end())},
                      invalidHandle, log.write.get(), log.write.get());
        diagnostic = std::move(log.read);
        started = Clock::now();
    }

    void poll(int port) {
        appendLog(logs, diagnostic);
        ready |= logs.find("[RTSP] started with listeners") != std::string::npos;
        if (process.running() && (ready || Clock::now() - started < 5s)) return;
        if (logs.find("address already in use") != std::string::npos ||
            logs.find("Only one usage") != std::string::npos) {
            throw std::runtime_error("RTSP port " + std::to_string(port) +
                " is in use. Try " + std::to_string(port == 65535 ? 8554 : port + 1) + " in Network.");
        }
        throw std::runtime_error(recentLine(logs, secret, "RTSP server stopped. Try enabling the view again."));
    }
};

struct Feed {
    Row row;
    Child capture, encoder;
    Descriptor captureDiagnostic, encoderDiagnostic;
    std::string captureLog, encoderLog;
    Clock::time_point started, heartbeat;
    bool software{};
    bool softwareRetried{};

    void stop() {
        capture.stop();
        encoder.stop();
        captureDiagnostic.reset();
        encoderDiagnostic.reset();
        row.selected = false;
        row.live = false;
    }

    void start(const std::filesystem::path& directory, const Settings& settings, const Server* server) {
        const auto limit = quality(row.settings);
        const auto [width, height] = fittedSize(row.window.bounds.width, row.window.bounds.height, limit);
        const auto size = std::to_string(width) + "x" + std::to_string(height);
        const auto fps = std::to_string(limit.fps);
        const auto rate = std::to_string(limit.kbps) + "k";
        std::vector<std::string> arguments{"-hide_banner", "-nostdin", "-loglevel", "error",
            "-stats_period", "1", "-progress", "pipe:1", "-f", "rawvideo", "-pixel_format", "bgra",
            "-video_size", size, "-framerate", fps, "-i", "pipe:0", "-an",
            "-pix_fmt", "yuv420p", "-bf", "0", "-g", fps, "-b:v", rate, "-maxrate", rate, "-bufsize", rate};
        if (software) {
            arguments.insert(arguments.end(), {"-c:v", "libx264", "-preset", "veryfast", "-tune", "zerolatency"});
        } else {
#ifdef __APPLE__
            arguments.insert(arguments.end(), {"-c:v", "h264_videotoolbox", "-realtime", "1", "-allow_sw", "0"});
#else
            // NVENC's no-reordering flag still permits FFmpeg to queue
            // completed frames. Drain each output immediately for live view.
            arguments.insert(arguments.end(), {"-c:v", "h264_nvenc", "-preset", "p2", "-tune", "ull",
                "-zerolatency", "1", "-delay", "0"});
#endif
        }
        if (row.settings.udp) {
            arguments.insert(arguments.end(), {"-f", "mpegts", "-mpegts_flags", "+resend_headers",
                "-muxdelay", "0", "-muxpreload", "0", "-flush_packets", "1",
                "udp://" + row.settings.udpHost + ":" + std::to_string(row.settings.udpPort) + "?pkt_size=1316"});
        } else {
            arguments.insert(arguments.end(), {"-f", "rtsp", "-rtsp_transport", "tcp", "-muxdelay", "0",
                rtspUrl("xpstream:" + server->secret + "@" + hostFor(settings), settings.rtspPort, row.settings.path)});
        }

        Pipe raw, captureStatus(true), encodeStatus(true);
        encoder.start(executable(directory, "ffmpeg"), arguments, raw.read.get(),
                      encodeStatus.write.get(), encodeStatus.write.get());
        try {
            capture.start(executable(directory, "xplane-stream-capture"),
                          {std::to_string(processId()), row.window.id, std::to_string(width),
                           std::to_string(height), fps}, invalidHandle, raw.write.get(), captureStatus.write.get());
        } catch (...) {
            encoder.stop();
            throw;
        }
        captureDiagnostic = std::move(captureStatus.read);
        encoderDiagnostic = std::move(encodeStatus.read);
        captureLog.clear();
        encoderLog.clear();
        started = heartbeat = Clock::now();
        row.live = false;
        row.status = software ? "Starting software encoder" : "Starting";
    }

    void poll(const std::filesystem::path& directory, const Settings& settings, const Server* server) {
        appendLog(captureLog, captureDiagnostic);
        const auto diagnostics = readAvailable(encoderDiagnostic);
        encoderLog += diagnostics;
        if (encoderLog.size() > 4096) encoderLog.erase(0, encoderLog.size() - 4096);
        if (!encoder.running()) {
            appendLog(captureLog, captureDiagnostic);
            if (!software && !softwareRetried && captureLog.empty()) {
                capture.stop();
                software = softwareRetried = true;
                start(directory, settings, server);
                return;
            }
            throw std::runtime_error(recentLine(captureLog, "",
                recentLine(encoderLog, server ? server->secret : "", "The encoder stopped. Try again.")));
        }
        if (!capture.running()) {
            appendLog(captureLog, captureDiagnostic);
            throw std::runtime_error(recentLine(captureLog, "", "The selected source stopped."));
        }
        if (!diagnostics.empty() && encoderLog.find("progress=continue") != std::string::npos) {
            row.live = true;
            heartbeat = Clock::now();
            row.status = software ? "Streaming (software)" : "Streaming";
        }
        const auto now = Clock::now();
        if (row.live ? now - heartbeat > 10s : now - started > captureStartupTimeout) {
            throw std::runtime_error("No video output. Restore the source and retry.");
        }
    }
};

int monitorFor(const Window& window, const std::vector<Monitor>& monitors) {
    if (!window.main) return -1;
    int match = -1;
    for (const auto& monitor : monitors) {
        const auto& b = monitor.bounds;
        if (std::abs(window.bounds.x - b.x) > 24 ||
            std::abs(window.bounds.width - b.width) > 24 ||
            std::abs(window.bounds.height - b.height) > 24) continue;
        if (match >= 0) return -1;
        match = monitor.index;
    }
    return match;
}
}  // namespace

struct Controller::State {
    std::filesystem::path binary, prefs;
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs;
    Snapshot published;

    Settings settings;
    std::map<std::string, std::unique_ptr<Feed>> feeds;
    std::set<std::string> attemptedAutostart;
    std::vector<Monitor> layout;
    bool layoutKnown{};
    std::uint64_t lastSource{};
    std::unique_ptr<Server> server;
    std::string message;
    bool stopping{};
    std::thread worker;

    State(std::filesystem::path binaryDir, std::filesystem::path preferencePath)
        : binary(std::move(binaryDir)), prefs(std::move(preferencePath)),
          worker([this] { run(); }) {}

    ~State() {
        {
            std::lock_guard guard(lock);
            stopping = true;
        }
        wake.notify_one();
        worker.join();
    }

    void enqueue(std::function<void()> job) {
        {
            std::lock_guard guard(lock);
            jobs.push_back(std::move(job));
        }
        wake.notify_one();
    }

    void discovery() {
        auto windows = findWindows(processId());
        std::sort(windows.begin(), windows.end(), [](const Window& a, const Window& b) {
            return std::tuple(!a.main, a.bounds.x, a.bounds.y, a.title, a.id) <
                std::tuple(!b.main, b.bounds.x, b.bounds.y, b.title, b.id);
        });
        std::map<std::string, unsigned> titleCount;
        int mainCount{};
        for (const auto& window : windows) {
            if (window.main) ++mainCount;
            else ++titleCount[window.title];
        }
        std::set<std::string> present;
        std::set<int> matchedDisplays;
        int visualNumber{};
        bool dirty{};
        for (const auto& window : windows) {
            const int monitor = monitorFor(window, layout);
            if (monitor >= 0) matchedDisplays.insert(monitor);
            if (window.main) ++visualNumber;
            const bool uniqueInstrument = !window.main && titleCount[window.title] == 1;
            const bool stableMain = window.main && (mainCount == 1 || monitor >= 0);
            std::string base;
            if (window.main) base = monitor >= 0 ? "display-" + std::to_string(monitor + 1) : "display";
            else base = slug(window.title);
            std::string key;
            if (stableMain) {
                key = monitor < 0 ? "main" : base + "@" + std::to_string(window.bounds.x) +
                    "," + std::to_string(window.bounds.y);
            } else if (uniqueInstrument) {
                key = "instrument:" + window.title;
            } else {
                key = "session:" + window.id;
            }
            if (!present.insert(key).second) {
                key = "session:" + window.id;
                present.insert(key);
            }
            bool fresh = !feeds.contains(key);
            if (fresh) feeds.emplace(key, std::make_unique<Feed>());
            auto& feed = *feeds.at(key);
            if (!fresh && feed.row.window.id != window.id) {
                feed.stop();
                feed.row.status = "Source reopened. Enable to resume.";
            }
            if (fresh || feed.row.window.id != window.id) feed.row.source = ++lastSource;
            feed.row.key = key;
            feed.row.window = window;
            feed.row.label = stableMain && monitor >= 0 ? "Display " + std::to_string(monitor + 1) :
                (window.main ? (mainCount == 1 ? "Simulator" : "Simulator view " + std::to_string(visualNumber)) : window.title);
            if (!fresh) continue;
            const auto prior = settings.views.find(key);
            if (prior != settings.views.end()) {
                feed.row.settings = prior->second;
            } else {
                auto& path = feed.row.settings.path;
                path = (monitor >= 0) ? base : base + "-1";
                for (int suffix = 2; usedByOther(path, key); ++suffix) {
                    path = (monitor >= 0 ? "display" : base) + "-" + std::to_string(suffix);
                }
                if (!key.starts_with("session:") && settings.views.size() < 256) {
                    settings.views.emplace(key, feed.row.settings);
                    dirty = true;
                }
            }
            feed.row.status = "Off";
        }
        for (const auto& monitor : layout) {
            if (matchedDisplays.contains(monitor.index)) continue;
            const auto key = "unavailable:" + std::to_string(monitor.index);
            present.insert(key);
            if (!feeds.contains(key)) feeds.emplace(key, std::make_unique<Feed>());
            auto& row = feeds.at(key)->row;
            row.key = key;
            row.label = "Display " + std::to_string(monitor.index + 1);
            row.window.bounds = monitor.bounds;
            row.window.main = true;
            row.status = "No independent window";
            row.available = false;
        }
        for (auto& [key, handle] : feeds) {
            auto& feed = *handle;
            if (layoutKnown && present.contains(key) && feed.row.available &&
                !key.starts_with("session:") && feed.row.settings.autostart && attemptedAutostart.insert(key).second) {
                feed.row.selected = true;
                feed.row.status = "Starting";
            }
        }
        for (auto it = feeds.begin(); it != feeds.end();) {
            if (present.contains(it->first)) {
                ++it;
                continue;
            }
            if (it->second->row.selected) message = it->second->row.label + " disconnected. Stream stopped.";
            attemptedAutostart.insert(it->first);
            it = feeds.erase(it);
        }
        if (dirty) saveSettings(prefs, settings);
    }

    bool usedByOther(const std::string& path, const std::string& key) const {
        return std::any_of(feeds.begin(), feeds.end(), [&](const auto& entry) {
            return entry.first != key && entry.second->row.settings.path == path;
        }) || std::any_of(settings.views.begin(), settings.views.end(), [&](const auto& entry) {
            return entry.first != key && entry.second.path == path;
        });
    }

    void select(Feed& feed, bool enabled) {
        if (feed.row.selected == enabled) return;
        if (enabled) {
            if (!valid(feed.row.settings)) throw std::runtime_error("Enter a valid receiver in the view settings.");
            if (usedByOther(feed.row.settings.path, feed.row.key)) throw std::runtime_error("Choose a unique stream path.");
            feed.row.selected = true;
            feed.row.status = "Starting";
            feed.software = feed.softwareRetried = false;
        } else {
            feed.stop();
            feed.row.status = "Off";
        }
        message.clear();
    }

    void configure(Feed& feed, const ViewSettings& view) {
        const auto& key = feed.row.key;
        if (!valid(view) || usedByOther(view.path, key)) {
            throw std::runtime_error("Check the quality, receiver, or duplicate stream path.");
        }
        if (feed.row.settings == view) return;
        if (!key.starts_with("session:") && (settings.views.size() < 256 || settings.views.contains(key))) {
            auto candidate = settings;
            candidate.views[key] = view;
            saveSettings(prefs, candidate);
            settings = std::move(candidate);
        }
        auto previous = feed.row.settings;
        previous.autostart = view.autostart;
        if (previous != view) {
            const bool resume = feed.row.selected;
            feed.stop();
            feed.row.selected = resume;
            feed.row.status = resume ? "Starting" : "Off";
        }
        feed.row.settings = view;
        message.clear();
    }

    void network(int port, const std::string& bind) {
        if (!validNetwork(port, bind)) throw std::runtime_error("Enter a valid RTSP port.");
        if (port == settings.rtspPort && bind == settings.bind) return;
        auto candidate = settings;
        candidate.rtspPort = port;
        candidate.bind = bind;
        saveSettings(prefs, candidate);
        settings = std::move(candidate);
        for (auto& [key, feed] : feeds) {
            if (feed->row.settings.udp || !feed->row.selected) continue;
            feed->stop();
            feed->row.selected = true;
            feed->row.status = "Starting";
        }
        server.reset();
        message.clear();
    }

    void stopAll() {
        for (auto& [key, feed] : feeds) {
            feed->stop();
            feed->row.status = feed->row.available ? "Off" : "No independent window";
            attemptedAutostart.insert(key);
        }
        server.reset();
        message.clear();
    }

    Snapshot snapshot(const std::vector<Interface>& networkList) const {
        Snapshot next;
        next.networks = networkList;
        next.bind = settings.bind;
        next.port = settings.rtspPort;
        next.message = message.empty() && feeds.empty() ? discoveryHint() : message;
        for (const auto& [key, feed] : feeds) next.rows.push_back(feed->row);
        std::sort(next.rows.begin(), next.rows.end(), [](const Row& a, const Row& b) {
            return std::tuple(!a.window.main, a.window.bounds.x, a.window.bounds.y, a.label, a.key) <
                std::tuple(!b.window.main, b.window.bounds.x, b.window.bounds.y, b.label, b.key);
        });
        next.ready = layoutKnown && std::any_of(next.rows.begin(), next.rows.end(), [](const Row& row) {
            return row.available && row.window.main;
        });
        return next;
    }

    std::string control(std::string_view request, const std::vector<Interface>& networkList) {
        try {
            std::istringstream input{std::string(request)};
            std::string command, id, path, extra;
            input >> command;
            if (command == "status" || command == "stop-all") {
                if (input >> extra) throw std::invalid_argument("Unexpected command arguments.");
                if (command == "status") return controlStatus(snapshot(networkList), version);
                stopAll();
            } else if (command == "network") {
                auto port = settings.rtspPort;
                auto bind = settings.bind;
                editControlNetwork(port, bind, readControlOptions(input));
                network(port, bind);
            } else if (command == "start" || command == "stop" || command == "set") {
                if (!(input >> id >> path)) throw std::invalid_argument("Choose a view from status.");
                const auto source = controlNumber(id);
                const auto item = std::find_if(feeds.begin(), feeds.end(), [&](const auto& entry) {
                    const auto& row = entry.second->row;
                    return row.available && row.source == source && row.settings.path == path;
                });
                if (item == feeds.end()) throw std::runtime_error("View changed or closed. List sources again.");
                auto& feed = *item->second;
                if (command == "set") configure(feed, editControlView(feed.row.settings, readControlOptions(input)));
                else {
                    if (input >> extra) throw std::invalid_argument("Unexpected command arguments.");
                    if (command == "start" && !layoutKnown) throw std::runtime_error("Wait for capture discovery.");
                    select(feed, command == "start");
                }
            } else throw std::invalid_argument("Unknown stream control command.");
            return R"({"ok":true})";
        } catch (const std::exception& error) {
            return controlError(error.what());
        }
    }

    void media() {
        const bool rtspActive = std::any_of(feeds.begin(), feeds.end(), [](const auto& entry) {
            return entry.second->row.selected && !entry.second->row.settings.udp;
        });
        if (!rtspActive) server.reset();
        if (rtspActive) {
            try {
                if (!server) {
                    server = std::make_unique<Server>();
                    server->start(executable(binary, "mediamtx"), prefs.parent_path(), settings);
                }
                server->poll(settings.rtspPort);
            } catch (const std::exception& error) {
                message = error.what();
                for (auto& [key, feed] : feeds) if (feed->row.selected && !feed->row.settings.udp) {
                    feed->stop();
                    feed->row.status = "RTSP error";
                }
                server.reset();
            }
        }
        for (auto& [key, feed] : feeds) {
            if (!feed->row.selected || (!feed->row.settings.udp && (!server || !server->ready))) continue;
            try {
                if (feed->captureDiagnostic.get() == invalidHandle) feed->start(binary, settings, server.get());
                else feed->poll(binary, settings, server.get());
            } catch (const std::exception& error) {
                feed->stop();
                feed->row.status = "Stream error";
                message = error.what();
            }
        }
    }

    void run() {
        auto nextDiscovery = Clock::time_point{};
        std::vector<Interface> networkList;
        std::unique_ptr<ControlServer> localControl;
        try {
            settings = loadSettings(prefs);
        } catch (const std::exception& error) {
            message = error.what();
        }
        try {
            localControl = std::make_unique<ControlServer>(prefs.parent_path() / "X-Plane Stream.endpoint", token());
        } catch (const std::exception& error) {
            message = error.what();
        }
        while (true) {
            std::deque<std::function<void()>> actions;
            {
                std::unique_lock guard(lock);
                wake.wait_for(guard, 100ms, [this] { return stopping || !jobs.empty(); });
                if (stopping) break;
                actions.swap(jobs);
            }

            auto safely = [&](auto action) {
                try { action(); } catch (const std::exception& error) { message = error.what(); }
            };
            for (auto& action : actions) safely(action);
            if (Clock::now() >= nextDiscovery) {
                safely([&] { discovery(); networkList = interfaces(); });
                nextDiscovery = Clock::now() + 1s;
            }
            safely([&] { media(); });
            if (localControl) safely([&] {
                localControl->poll([&](std::string_view request) { return control(request, networkList); });
            });
            auto next = snapshot(networkList);
            std::lock_guard guard(lock);
            published = std::move(next);
        }
        localControl.reset();
        feeds.clear();
        server.reset();
    }
};

Controller::Controller(std::filesystem::path directory, std::filesystem::path prefs)
    : state(std::make_unique<State>(std::move(directory), std::move(prefs))) {}
Controller::~Controller() = default;

Snapshot Controller::snapshot() {
    std::lock_guard guard(state->lock);
    return state->published;
}

void Controller::monitors(std::vector<Monitor> values) {
    state->enqueue([s = state.get(), values = std::move(values)] {
        if (s->layout != values) {
            for (const auto& [key, feed] : s->feeds) {
                if (!feed->row.selected || !feed->row.window.main) continue;
                feed->stop();
                feed->row.status = "Display changed";
                s->message = "Display layout changed. Check the source before enabling it again.";
                s->attemptedAutostart.insert(key);
                for (const auto& [savedKey, config] : s->settings.views) s->attemptedAutostart.insert(savedKey);
            }
        }
        s->layout = values;
        s->layoutKnown = true;
    });
}

void Controller::toggle(const Row& row) {
    state->enqueue([s = state.get(), key = row.key, id = row.window.id] {
        const auto item = s->feeds.find(key);
        if (item == s->feeds.end() || item->second->row.window.id != id) return;
        auto& feed = *item->second;
        s->select(feed, !feed.row.selected);
    });
}

void Controller::configure(const Row& row, ViewSettings view) {
    state->enqueue([s = state.get(), key = row.key, id = row.window.id, view = std::move(view)] {
        const auto item = s->feeds.find(key);
        if (item == s->feeds.end() || item->second->row.window.id != id) return;
        s->configure(*item->second, view);
    });
}

void Controller::network(int port, std::string bind) {
    state->enqueue([s = state.get(), port, bind = std::move(bind)] {
        s->network(port, bind);
    });
}

void Controller::stopAll() {
    state->enqueue([s = state.get()] { s->stopAll(); });
}

std::string viewerUrl(const Snapshot& snapshot, const Row& row, const std::string& host) {
    if (row.settings.udp) return "udp://@:" + std::to_string(row.settings.udpPort);
    return rtspUrl(host, snapshot.port, row.settings.path);
}
}  // namespace stream
