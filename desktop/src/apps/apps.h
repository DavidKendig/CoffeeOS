// One factory per application. Each takes the file or folder it was started with, if any.
#pragma once

#include "apps/app_window.h"

std::unique_ptr<AppWindow> makeAbout();
std::unique_ptr<AppWindow> makeCalculator();
std::unique_ptr<AppWindow> makeFileManager(const std::string& folder);
std::unique_ptr<AppWindow> makeInstaller();
std::unique_ptr<AppWindow> makeMediaPlayer(const std::string& file);
std::unique_ptr<AppWindow> makeMines();
std::unique_ptr<AppWindow> makeMonitor();
std::unique_ptr<AppWindow> makePaint(const std::string& file);
std::unique_ptr<AppWindow> makeSettings(const std::string& tab);
std::unique_ptr<AppWindow> makeTerminal(const std::vector<std::string>& arguments);
