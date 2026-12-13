#include "shell/session.h"

#include "core/files.h"
#include "core/version.h"
#include "kit/dialogs.h"
#include "kit/icons.h"
#include "media/media.h"
#include "shell/desktop.h"
#include "shell/programs.h"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>

using namespace kit;

namespace {

void writeReadme(const std::string& path) {
    const std::string title = std::string(version::FULL) + " -- Getting Started";
    files::write(path, title +
                           "\n\n"
                           "Office: WordCraft, GridCraft, DeckCraft and PdfCraft, from ArtCraft.\n"
                           "Assistants: Claude and ChatGPT, which run in a Terminal as 'claude' and 'codex'.\n"
                           "Internet: Brave.\n"
                           "Remote desktop: RustDesk, in the Launch menu under Office.\n"
                           "Languages: C++, Rust, Python and Java, ready to compile and run.\n"
                           "Servers: type 'coffeeos' in a Terminal for the commands that switch services such as SSH on and off.\n"
                           "More software: sudo xbps-install -S <package>, from Void Linux.\n"
                           "Updates: CoffeeOS checks its GitHub releases when it starts. See Control Panel, Updates.\n");
}

void writeChime(const std::string& path) {
    const auto bytes = media::chime();
    files::write(path, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

// What a new home folder starts with.
void seedHome() {
    const std::string home = files::home(), mark = home + "/.config/coffeeos/welcomed";
    if (files::exists(mark)) return;
    const std::pair<const char*, void (*)(const std::string&)> samples[] = {{"/Documents/readme.txt", writeReadme}, {"/Music/chime.mid", writeChime}};
    try {
        for (const char* folder : {"/Documents", "/Pictures", "/Music"}) files::mkdirs(home + folder);
        for (const auto& [path, make] : samples)
            if (!files::exists(home + path)) make(home + path);
        files::mkdirs(files::parent(mark));
        files::write(mark, "");
    } catch (const std::exception& e) {
        // Samples are a convenience; a failure here must not stop the desktop.
        std::fprintf(stderr, "coffeeos: could not write the samples: %s\n", e.what());
    }
}

bool sameName(const std::string& a, const std::string& b) {
    return !a.empty() && a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
        return std::tolower(x) == std::tolower(y);
    });
}

const Program* ownerOf(const std::string& wmClass) {
    for (const Program& p : programs())
        if (sameName(p.wmClass, wmClass) || sameName(p.id, wmClass) || sameName(p.name, wmClass)) return &p;
    return nullptr;
}

Icon houseIcon(const std::string& owner) {
    const Program* p = ownerOf(owner);
    return p && p->houseIcon ? p->icon() : Icon{};
}

Icon iconFor(const std::string& owner) {
    // Our own dialogs carry the class of their application: coffeeos-paint.
    if (const Program* p = ownerOf(owner.starts_with("coffeeos-") ? owner.substr(9) : owner)) return p->icon();
    return owner.starts_with("coffeeos") ? icons::logo(32) : icons::document(32);
}

// Present while the screen is locked, so that a desktop which had to start again locks first.
std::string lockMark() {
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    return std::string(runtime ? runtime : "/tmp") + "/coffeeos-locked";
}

class Session {
public:
    explicit Session(bool login)
        : taskbar_(settings_, wm_, [this] { openLaunchMenu(); }), desktop_(settings_), login_(login),
          updates_(3000, [this] { followUpdates(); }), ending_(200, [this] { waitForWindows(); }) {
        App& app = App::get();
        wm_.outlineDrag = settings_.outlineDrag;
        wm_.houseIcon = houseIcon;
        wm_.iconFor = iconFor;
        wm_.changed = [this] { taskbar_.refresh(); };
        wm_.onCommand = [this](const std::string& command) { run(command); };
        app.settingsChanged = [this] { applySettings(); };
        app.screenChanged = [this] { fitScreen(); };
        fitScreen();
        desktop_.show();
        taskbar_.show();
        XSync(app.display(), False);
        wm_.setShellWindows(desktop_.xid(), taskbar_.xid());
        if (!wm_.focused()) XSetInputFocus(app.display(), desktop_.xid(), RevertToPointerRoot, CurrentTime);

        addIcons();
        addShortcuts();
        lastUpdate_ = sys::updateStatus().message;
        updates_.start();
        if (login_ || files::exists(lockMark())) lock();
        taskbar_.refresh();
        taskbar_.message("CoffeeOS ready. " + std::to_string(programs().size()) + " applications installed.");
    }

private:
    void start(const std::string& id, const std::string& argument = "") {
        if (launch(id, argument)) taskbar_.message("Started " + findProgram(id)->name + ".");
    }

    void addIcons() {
        desktop_.addIcon(icons::computer(32), "My Computer", 20, 20, [this] { start("filemanager", "/"); });
        desktop_.addIcon(icons::folderOpen(32), "Home", 20, 110, [this] { start("filemanager", files::home()); });
        desktop_.addIcon(icons::terminal(32), "Terminal", 20, 200, [this] { start("terminal"); });
        desktop_.addIcon(icons::trash(32), "Wastebasket", 20, 290, [this] {
            files::mkdirs(files::wastebasket());
            start("filemanager", files::wastebasket());
        });
        if (sys::live()) desktop_.addIcon(icons::install(32), "Install", 110, 20, [this] { start("installer"); });
        desktop_.onMenu = [this](Point at) { popupMenu(desktopMenu(), at); };
    }

    void fitScreen() {
        App& app = App::get();
        const int w = app.screenWidth(), h = app.screenHeight();
        desktop_.setBounds({0, 0, w, h});
        taskbar_.setBounds({0, h - TASKBAR_HEIGHT, w, TASKBAR_HEIGHT});
        if (lock_) lock_->setBounds({0, 0, w, h});
        wm_.setWorkArea({0, 0, w, h}, {0, 0, w, h - TASKBAR_HEIGHT});
    }

    void applySettings() {
        settings_.load();
        setTheme(flavorById(settings_.theme));
        wm_.outlineDrag = settings_.outlineDrag;
        App::get().restyle();
        wm_.repaintFrames();
        taskbar_.settingsChanged();
    }

    Menu desktopMenu() {
        auto entry = [](const char* text, const Icon& icon, std::function<void()> action) {
            MenuItem m;
            m.text = text;
            m.icon = icon;
            m.action = std::move(action);
            return m;
        };
        return {entry("New Terminal", icons::terminal(16), [this] { start("terminal"); }),
                entry("New Document", icons::newDoc(16), [this] { start("wordcraft"); }),
                separator(),
                entry("Arrange Windows", icons::computer(16), [this] { wm_.tile(); }),
                entry("Minimise All", icons::arrow(16, 3), [this] { wm_.minimizeAll(); }),
                separator(),
                entry("Change Backdrop...", icons::paint(16), [this] { start("settings", "desktop"); }),
                entry("Control Panel", icons::settings(16), [this] { start("settings"); }),
                separator(),
                entry("About CoffeeOS", icons::info(16), [this] { start("about"); })};
    }

    void openLaunchMenu() {
        if (!menuOpen()) showLaunchMenu([this] { lock(); }, [this] { askToShutDown(); });
    }

    void addShortcuts() {
        auto add = [this](KeySym key, unsigned modifiers, std::function<void()> action) {
            wm_.addShortcut(key, modifiers, [this, action = std::move(action)] {
                if (!lock_) action();  // the lock screen is the only thing listening
            });
        };
        constexpr unsigned CTRL_ALT = ControlMask | Mod1Mask;
        add(XK_t, CTRL_ALT, [this] { start("terminal"); });
        add(XK_d, CTRL_ALT, [this] { wm_.minimizeAll(); });
        add(XK_l, CTRL_ALT, [this] { lock(); });
        add(XK_Delete, CTRL_ALT, [this] { start("monitor"); });
        add(XK_Escape, ControlMask, [this] { openLaunchMenu(); });
        add(XK_Tab, Mod1Mask, [this] { wm_.cycle(false); });
        add(XK_Tab, Mod1Mask | ShiftMask, [this] { wm_.cycle(true); });
        add(XK_F4, Mod1Mask, [this] {
            if (auto* c = wm_.focused()) wm_.close(c);
        });
    }

    void run(const std::string& command) {
        if (command == "lock") lock();
        else if (lock_) return;
        else if (command == "shutdown") askToShutDown();
        else if (command == "restart") endSession(true);
        else if (command == "minimise") wm_.minimizeAll();
        else if (command == "tile") wm_.tile();
    }

    // ---- the lock screen

    void lock() {
        dismissMenu();
        App::get().later([this] {
            if (lock_) return;
            lock_ = std::make_unique<LockScreen>(settings_, login_, [this] { App::get().later([this] { unlock(); }); });
            if (lock_->engage()) {
                try {
                    files::write(lockMark(), "");
                } catch (const std::runtime_error&) {
                    // The lock holds without its mark.
                }
                return;
            }
            // Something holds the keyboard: a lock that doesn't hold is worse than none.
            lock_.reset();
            taskbar_.message("The screen could not be locked.");
        });
    }
    void unlock() {
        if (!lock_) return;
        Display* d = App::get().display();
        XUngrabKeyboard(d, CurrentTime);
        XUngrabPointer(d, CurrentTime);
        lock_.reset();
        unlink(lockMark().c_str());
        XSync(d, False);
        if (auto* c = wm_.focused()) wm_.activate(c);
        else XSetInputFocus(d, desktop_.xid(), RevertToPointerRoot, CurrentTime);
        taskbar_.message("Welcome back, " + settings_.userName + ".");
    }

    // ---- ending the session: every program gets to ask about unsaved work first

    void askToShutDown() {
        if (lock_ || ending_.running() || asking_) return;
        asking_ = true;
        const int choice = ask(&desktop_, "Shut Down",
                               "End the CoffeeOS session?\n\nUnsaved documents will prompt before closing.",
                               {"Shut Down", "Restart", "Cancel"}, Tone::Question, 2, icons::power(32));
        asking_ = false;
        if (choice == 0 || choice == 1) endSession(choice == 1);
    }

    void endSession(bool restart) {
        if (ending_.running()) return;
        restart_ = restart;
        patience_ = 0;
        wm_.closeAll();
        ending_.start();
    }

    void waitForWindows() {
        const auto open = wm_.clients();
        if (open.empty()) {
            ending_.stop();
            powerOff();
            return;
        }
        // A window showing a dialog is waiting for an answer. One that is simply still there
        // after a while was told to stay.
        const bool waiting = std::any_of(open.begin(), open.end(), [this](const auto* c) { return wm_.hasDialog(c); });
        patience_ = waiting ? 0 : patience_ + 1;
        if (patience_ < 20) return;
        ending_.stop();
        taskbar_.message("Shut down cancelled: " + open.front()->title + " is still open.");
    }

    void powerOff() {
        taskbar_.message(restart_ ? "Restarting..." : "Shutting down...");
        taskbar_.flush();
        const char* helper = "/usr/libexec/coffeeos/power";
        if (access(helper, X_OK) == 0) spawn({"sudo", "-n", helper, restart_ ? "reboot" : "poweroff"});
        else App::get().quit();
    }

    void followUpdates() {
        const sys::UpdateStatus s = sys::updateStatus();
        if (s.busy() || s.message == lastUpdate_) return;
        lastUpdate_ = s.message;
        if (s.state == "updated")
            taskbar_.message(s.desktop || s.reboot ? "Updated. Restart to use the new version." : s.message);
    }

    Settings settings_;
    WindowManager wm_;
    Taskbar taskbar_;
    DesktopWindow desktop_;
    std::unique_ptr<LockScreen> lock_;
    bool login_, restart_ = false, asking_ = false;
    int patience_ = 0;
    std::string lastUpdate_;
    Timer updates_, ending_;
};

}  // namespace

int runSession(const std::vector<std::string>& options) {
    auto has = [&](const char* name) { return std::find(options.begin(), options.end(), name) != options.end(); };
    App& app = App::start("coffeeos-desktop");
    const Settings settings;
    setTheme(flavorById(settings.theme));
    XSetWindowBackground(app.display(), app.root(), darker(accent(), 0.55).rgb());
    XClearWindow(app.display(), app.root());
    seedHome();
    if (!has("--no-splash") && runSplash(settings)) {
        // The update brought a new desktop: become it.
        std::vector<char*> argv;
        for (const char* a : {"coffeeos", "session", "--no-splash"}) argv.push_back(const_cast<char*>(a));
        if (has("--login")) argv.push_back(const_cast<char*>("--login"));
        argv.push_back(nullptr);
        XCloseDisplay(app.display());
        execv("/usr/bin/coffeeos", argv.data());
        return 1;
    }
    Session session(has("--login"));
    app.run();
    return 0;
}
