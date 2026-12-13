#include "core/version.h"
#include "kit/icons.h"
#include "shell/desktop.h"

#include <chrono>

#include <unistd.h>

using namespace kit;

namespace {

class Art : public Component {
public:
    void paint(Graphics& g) override {
        const int w = width(), h = height();
        g.vGradient(0, 0, w, h, 0x244678, 0x8FA8C8);
        g.setColor(WHITE.alpha(30));
        for (int y = 0; y < h; y += 3) g.drawLine(0, y, w, y);
        logo::paint(g, 30, 26, 120);
        g.setFont({"Dialog", BOLD, 42});
        g.drawShadowed(version::NAME, 158, 92, WHITE, BLACK.alpha(120));
        g.setFont({"Dialog", BOLD, 13});
        g.setColor(WHITE);
        g.drawString("Desktop Environment", 162, 114);
        g.setFont({"Dialog", PLAIN, 11});
        g.setColor(WHITE.alpha(200));
        g.drawString(version::RELEASE, 162, 132);
        g.setFont({"Dialog", PLAIN, 10});
        g.setColor(WHITE.alpha(170));
        g.drawString("A C++ desktop on Void Linux.", 24, h - 12);
    }
};

class Splash : public Window {
public:
    Splash() : Window(Kind::Raw) {
        auto* page = root().add(new Component());
        page->setLayout(borderLayout());
        page->border = compound(lineBorder(darkShadow), raisedBevel());
        page->add(new Art());
        auto* south = page->add(new Component(), SOUTH);
        south->setLayout(columnLayout(2));
        south->border = emptyBorder(4, 8, 8, 8);
        step_ = south->add(new Label("Starting...", SMALL_FONT));
        bar_ = south->add(new ProgressBar());
        bar_->setPreferredSize({400, 8});
        App& app = App::get();
        constexpr int W = 440, H = 280;
        setBounds({(app.screenWidth() - W) / 2, (app.screenHeight() - H) / 2, W, H});
        show();
        XSetInputFocus(app.display(), xid(), RevertToPointerRoot, CurrentTime);
    }
    void progress(int percent, const std::string& message) {
        bar_->setValue(percent);
        step_->setText(message);
        flush();
    }
    bool skipped = false;

protected:
    void unhandledKey(KeyEvent& e) override { skipped |= e.sym == XK_Escape; }

private:
    Label* step_;
    ProgressBar* bar_;
};

void wait(int ms) {
    bool over = false;
    Timer timer(ms, [&] { over = true; }, false);
    timer.start();
    App::get().runUntil([&] { return over; });
}

}  // namespace

bool runSplash(const Settings& settings) {
    Splash splash;
    const std::pair<int, const char*> steps[] = {{12, "Mounting volumes..."}, {28, "Loading Metal look and feel..."}, {44, "Starting window manager..."}, {60, "Registering applications..."}};
    for (const auto& [percent, message] : steps) {
        splash.progress(percent, message);
        wait(settings.showSplash ? 190 : 0);
    }

    // The update service started with the machine. Let it finish, so that what opens next is
    // the newest version; but never keep anyone waiting for a network that isn't there.
    bool replaced = false;
    if (sys::updatesAtBoot() && access("/usr/libexec/coffeeos/update", X_OK) == 0) {
        using Clock = std::chrono::steady_clock;
        const auto limit = Clock::now() + std::chrono::seconds(25);
        splash.progress(66, "Checking GitHub for updates...");
        for (;;) {
            const sys::UpdateStatus s = sys::updateStatus();
            if (s.state == "installing") {
                splash.progress(s.percent, s.message + "   (Esc: carry on without waiting)");
            } else if (!s.state.empty() && s.state != "checking") {
                replaced = s.state == "updated" && s.desktop;
                splash.progress(78, s.message);
                wait(s.state == "current" ? 300 : 1200);
                break;
            } else if (Clock::now() > limit) {
                break;
            }
            if (splash.skipped) break;
            wait(200);
        }
    }
    if (!replaced) {
        for (const auto& [percent, message] : {std::pair{84, "Reading desktop preferences..."}, std::pair{92, "Painting the backdrop..."}, std::pair{100, "Ready."}}) {
            splash.progress(percent, message);
            wait(settings.showSplash ? 190 : 0);
        }
    }
    return replaced;
}
