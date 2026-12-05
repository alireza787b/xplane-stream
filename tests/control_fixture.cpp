#include "control_protocol.hpp"

#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    stream::ViewSettings view;
    view.path = "display-1";
    const auto custom = stream::editControlView(view, {{"fps", "45"}, {"width", "1440"}});
    if (custom.profile != 3 || custom.custom.fps != 45 || custom.custom.width != 1440 ||
        custom.custom.height != view.custom.height) return 2;
    const auto udp = stream::editControlView(custom, {{"transport", "udp"}, {"udp-host", "127.0.0.1"}});
    if (!udp.udp || udp.udpPort != 5000) return 3;
    try {
        stream::editControlView(view, {{"fps", "99999999999"}});
        return 4;
    } catch (const std::invalid_argument&) {}

    const auto prefs = std::filesystem::path(argv[1]);
    stream::Controller controller(prefs, prefs / "X-Plane Stream.cfg");
    controller.monitors({});
    std::cin.get();
}
