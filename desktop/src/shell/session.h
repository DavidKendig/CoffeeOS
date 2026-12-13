#pragma once

#include <string>
#include <vector>

// Runs the desktop until the user logs out. Options: --login (start locked, asking for the
// account's password) and --no-splash.
int runSession(const std::vector<std::string>& options);
