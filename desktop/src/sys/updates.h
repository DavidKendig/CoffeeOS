// The updater, seen from the desktop. A root service (system/usr/libexec/coffeeos/update)
// checks CoffeeOS's GitHub releases at boot and writes what it is doing to a small file.
#pragma once

#include <string>

namespace sys {

struct UpdateStatus {
    std::string state;    // "", checking, installing, current, updated, failed, offline or off
    std::string message;  // one line for the user
    int percent = 0;
    bool desktop = false;  // this program itself was replaced
    bool reboot = false;   // the new kernel starts with the next boot

    bool busy() const { return state == "checking" || state == "installing"; }
};
UpdateStatus updateStatus();

bool updatesAtBoot();
// Both go through sudo, which lets members of wheel run exactly these without a password.
bool setUpdatesAtBoot(bool on);
bool checkForUpdates();  // returns at once; follow updateStatus()

}  // namespace sys
