// About CoffeeOS: the banner, and what this machine is running.
#include "apps/apps.h"
#include "core/version.h"
#include "sys/machine.h"

using namespace kit;

namespace {

class Banner : public Component {
public:
    Banner() { setPreferredSize({440, 118}); }
    void paint(Graphics& g) override {
        const int w = width(), h = height();
        g.hGradient(0, 0, w, h, darker(accent(), 0.45), mix(accentLight(), WHITE, 0.35));
        g.setColor(WHITE.alpha(40));
        for (int y = 0; y < h; y += 4) g.drawLine(0, y, w, y);
        logo::paint(g, 20, 10, 92);
        g.setFont({"Dialog", BOLD, 34});
        g.drawShadowed(version::NAME, 124, 58, WHITE, BLACK.alpha(110));
        g.setFont({"Dialog", BOLD, 12});
        g.setColor(WHITE.alpha(230));
        g.drawString(std::string("Desktop Environment  ·  ") + version::RELEASE, 126, 78);
        g.setFont({"Dialog", PLAIN, 11});
        g.setColor(WHITE.alpha(190));
        g.drawString("Written in C++, in the manner of the age", 126, 94);
        g.setColor(darkShadow());
        g.drawLine(0, h - 1, w, h - 1);
    }
};

class AboutApp : public AppWindow {
public:
    AboutApp() : AppWindow("About CoffeeOS", icons::info(16), {470, 480}) {
        setResizable(false);
        const sys::Hardware hw = sys::hardware();
        const std::string text = std::string("CoffeeOS Desktop Environment, ") + version::RELEASE +
                                 "\n\n"
                                 "A small Linux for testing servers, built on Void Linux.\n"
                                 "The window manager, the applications and every icon\n"
                                 "on screen are one C++ program.\n\n"
                                 "  System      " + hw.os + "\n"
                                 "  Kernel      " + sys::kernel() + "\n"
                                 "  Processor   " + hw.cpu + "\n"
                                 "  Memory      " + files::humanSize(sys::memory().used) + " of " +
                                 files::humanSize(sys::memory().total) + "\n"
                                 "  Theme       Metal, " + theme().label + "\n"
                                 "  User        " + settings().userName + "\n\n"
                                 "The Java logo is the official artwork, drawn here\n"
                                 "from its own vector paths.";
        auto* page = setBody(new Component());
        page->setLayout(borderLayout());
        page->add(new Banner(), NORTH);
        auto* details = page->add(new Label(text, Font{"Monospaced", PLAIN, 11}));
        details->lineGap = 2;
        details->border = emptyBorder(4, 10, 0, 10);
        auto* buttons = page->add(new Component(), SOUTH);
        buttons->setLayout(flowLayout(Flow::Right, 6, 6));
        auto* ok = buttons->add(new Button("OK", [this] { closed = true; }));
        ok->isDefault = true;
        setFocus(ok);
        status("Press F1 anywhere on the desktop to see this again.");
    }
};

}  // namespace

std::unique_ptr<AppWindow> makeAbout() { return std::make_unique<AboutApp>(); }
