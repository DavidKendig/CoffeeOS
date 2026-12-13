// The desktop's own windows: the backdrop with its icons, the taskbar, the Launch menu, the
// lock screen and the splash.
#pragma once

#include "core/settings.h"
#include "kit/widgets.h"
#include "shell/wm.h"
#include "sys/machine.h"
#include "sys/updates.h"

constexpr int TASKBAR_HEIGHT = 34;

struct Wallpaper {
    const char *id, *name;
    const char* picture;  // in /usr/share/coffeeos/wallpaper; null for those drawn in code
};
const std::vector<Wallpaper>& wallpapers();
// A picture that can't be read leaves a plain colour. Reading one takes a moment: keep the result.
void paintWallpaper(kit::Graphics& g, int w, int h, const std::string& style);

class DesktopWindow : public kit::Window {
public:
    explicit DesktopWindow(Settings& settings);
    void addIcon(const kit::Icon& icon, const std::string& label, int x, int y, std::function<void()> open);
    std::function<void(kit::Point)> onMenu;

protected:
    void unhandledKey(kit::KeyEvent& e) override;

private:
    class Backdrop;
    Backdrop* backdrop_;
};

class Taskbar : public kit::Window {
public:
    Taskbar(Settings& settings, WindowManager& wm, std::function<void()> openLaunchMenu);
    void refresh();  // the window list changed
    void message(const std::string& text);  // shown for a few seconds
    void settingsChanged() { tick(); }

private:
    void tick();
    Settings& settings_;
    WindowManager& wm_;
    sys::CpuMeter cpu_;
    kit::Component* windows_;
    kit::Label *message_, *clock_;
    class Gauge;
    Gauge *cpuGauge_, *ramGauge_;
    kit::Timer clockTimer_, messageTimer_;
    std::vector<XWindow> shown_;
};

// Shows the menu above the taskbar and waits for a choice.
void showLaunchMenu(const std::function<void()>& lock, const std::function<void()>& shutDown);

// Covers the screen and keeps the keyboard and mouse until it is satisfied.
class LockScreen : public kit::Window {
public:
    // With `login`, the account's password opens it (and is asked for even without a passphrase).
    LockScreen(Settings& settings, bool login, std::function<void()> onUnlock);
    bool engage();  // false when something else holds the keyboard

protected:
    void unhandledKey(kit::KeyEvent& e) override;

private:
    void attempt();
    void tick();
    bool asks() const { return login_ || settings_.hasPassphrase(); }
    Settings& settings_;
    bool login_;
    std::function<void()> onUnlock_;
    kit::TextField* field_;
    kit::Label *clock_, *date_, *message_;
    kit::Timer timer_;
    int refusals_ = 0;
};

// Shows the splash while the desktop starts and the boot-time update check finishes.
// Returns true when the update replaced this very program, which should then start again.
bool runSplash(const Settings& settings);

std::string clockText(const Settings& settings, bool seconds);
std::string dateText();
