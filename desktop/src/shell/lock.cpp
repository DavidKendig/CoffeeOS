#include "core/version.h"
#include "kit/icons.h"
#include "shell/desktop.h"

#include <ctime>

using namespace kit;

namespace {

// The session's own wallpaper, dimmed hard enough that nothing reads through it.
class Sheet : public Component {
public:
    explicit Sheet(const Settings& settings) : settings_(settings) { setLayout(centerLayout()); }
    ~Sheet() override {
        if (image_) cairo_surface_destroy(image_);
    }
    // Drawn once and kept, because the clock on it ticks every second.
    void paint(Graphics& g) override {
        if (!image_ || cairo_image_surface_get_width(image_) != width() || cairo_image_surface_get_height(image_) != height()) {
            if (image_) cairo_surface_destroy(image_);
            image_ = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width(), height());
            cairo_t* cr = cairo_create(image_);
            Graphics into(cr);
            draw(into);
            cairo_destroy(cr);
        }
        g.drawImage(image_, 0, 0);
    }

private:
    void draw(Graphics& g) const {
        paintWallpaper(g, width(), height(), settings_.wallpaper);
        g.setColor(BLACK.alpha(150));
        g.fillRect(0, 0, width(), height());
        const int size = std::min(width(), height()) / 2;
        logo::paintAt(g, (width() - logo::width(size)) / 2, (height() - logo::height(size)) / 2, size, {}, 0.14);
    }
    const Settings& settings_;
    cairo_surface_t* image_ = nullptr;
};

class Plate : public Component {
    void paint(Graphics& g) override {
        g.setColor(control());
        g.fillRect(0, 0, width(), height());
    }
};

class Cup : public Component {
public:
    Cup() { setPreferredSize({76, 84}); }
    void paint(Graphics& g) override { logo::paintAt(g, 4, 2, 80); }
};

}  // namespace

LockScreen::LockScreen(Settings& settings, bool login, std::function<void()> onUnlock)
    : Window(Kind::Raw), settings_(settings), login_(login), onUnlock_(std::move(onUnlock)), timer_(1000, [this] { tick(); }) {
    setTitle("CoffeeOS Lock Screen");
    auto* sheet = root().add(new Sheet(settings));
    auto* plate = sheet->add(new Plate());
    plate->setLayout(borderLayout(12, 10));
    plate->border = compound(raisedBevel(), emptyBorder(16, 18, 14, 18));
    plate->add(new Cup(), WEST);

    auto* middle = plate->add(new Component());
    middle->setLayout(borderLayout(0, 8));
    auto* heading = middle->add(new Component(), NORTH);
    heading->setLayout(columnLayout());
    heading->add(new Label(version::NAME, Font{"Dialog", BOLD, 24}));
    heading->add(new Label(login ? "Welcome." : "This session is locked.", USER_FONT));
    auto* clock = middle->add(new Component());
    clock->setLayout(columnLayout());
    clock->border = emptyBorder(4, 0, 4, 0);
    clock_ = clock->add(new Label("", Font{"Dialog", BOLD, 30}, Align::Center));
    clock_->setPreferredSize({260, 36});
    date_ = clock->add(new Label("", SMALL_FONT, Align::Center));
    date_->setPreferredSize({260, 16});

    auto* south = plate->add(new Component(), SOUTH);
    south->setLayout(columnLayout(2, false));
    auto* entry = south->add(new Component());
    entry->setLayout(flowLayout(Flow::Left, 6, 0));
    entry->add(new Label((login ? "Password for " : "Locked by ") + settings.userName + ":"));
    field_ = entry->add(new TextField("", 14));
    field_->password = true;
    field_->onEnter = [this] { attempt(); };
    entry->add(new Button("Unlock", [this] { attempt(); }));
    message_ = south->add(new Label("", SMALL_FONT));
    message_->setColor(0x8E1D18);
    message_->setPreferredSize({380, 16});
    south->add(new Label(login                       ? "Enter your account's password to start."
                         : settings.hasPassphrase() ? "Enter your passphrase to return to the session."
                                                    : "No passphrase is set: press any key to return to the session.",
                         Font{"Dialog", ITALIC, 11}));
    // With nothing to ask for, the field stays out of the way and any key opens the screen.
    if (asks()) setFocus(field_);
    else field_->setEnabled(false);
    tick();
}

bool LockScreen::engage() {
    App& app = App::get();
    Display* d = app.display();
    setBounds({0, 0, app.screenWidth(), app.screenHeight()});
    show();
    raise();
    flush();
    XSync(d, False);
    bool held = false;
    for (int i = 0; i < 40 && !held; i++) {
        held = XGrabKeyboard(d, xid(), True, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess &&
               XGrabPointer(d, xid(), True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, xid(), None, CurrentTime) == GrabSuccess;
        if (held) break;
        const timespec nap{0, 25'000'000};
        nanosleep(&nap, nullptr);
    }
    XSetInputFocus(d, xid(), RevertToPointerRoot, CurrentTime);
    timer_.start();
    return held;
}

void LockScreen::tick() {
    clock_->setText(clockText(settings_, false));
    date_->setText(dateText());
    raise();  // above anything that opened meanwhile
}

void LockScreen::unhandledKey(KeyEvent& e) {
    if (!asks()) onUnlock_();
    else if (e.sym == XK_Escape) {
        field_->setText("");
        message_->setText("");
    }
}

void LockScreen::attempt() {
    const std::string guess = field_->text();
    field_->setText("");
    if (!asks() || settings_.matchesPassphrase(guess) || (login_ && matchesAccountPassword(guess))) return onUnlock_();
    refusals_++;
    const std::string what = login_ ? "password" : "passphrase";
    message_->setText("That " + what + " was not recognised." + (refusals_ > 1 ? " (" + std::to_string(refusals_) + " attempts)" : ""));
    App::get().beep();
}
