#include "sys/updates.h"

#include <cstdlib>
#include <fstream>

namespace sys {

namespace {
bool control(const char* what) {
    return std::system((std::string("sudo -n /usr/libexec/coffeeos/update-control ") + what + " >/dev/null 2>&1").c_str()) == 0;
}
}  // namespace

UpdateStatus updateStatus() {
    UpdateStatus s;
    std::ifstream in("/run/coffeeos/update");
    for (std::string line; std::getline(in, line);) {
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "state") s.state = value;
        else if (key == "message") s.message = value;
        else if (key == "percent") s.percent = std::atoi(value.c_str());
        else if (key == "desktop") s.desktop = value == "1";
        else if (key == "reboot") s.reboot = value == "1";
    }
    return s;
}

bool updatesAtBoot() {
    std::ifstream in("/etc/coffeeos/update.conf");
    for (std::string line; std::getline(in, line);)
        if (line == "check_at_boot=no") return false;
    return true;
}

bool setUpdatesAtBoot(bool on) { return control(on ? "on" : "off"); }
bool checkForUpdates() { return control("now"); }

}  // namespace sys
