#include "platform.hpp"

#include <gio/gio.h>

namespace stream {
bool openWebLink(const char* httpsUrl) {
    return g_app_info_launch_default_for_uri(httpsUrl, nullptr, nullptr);
}
}
