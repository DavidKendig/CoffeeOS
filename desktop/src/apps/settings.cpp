// Control Panel: appearance, desktop, clock, account and updates.
#include "apps/apps.h"
#include "core/version.h"
#include "shell/desktop.h"
#include "shell/programs.h"
#include "sys/updates.h"

using namespace kit;

namespace {

// A small window in the chosen colours.
class Preview : public Component {
public:
    Preview() { setPreferredSize({180, 120}); }
    void show(const Flavor& f) {
        flavor_ = &f;
        repaint();
    }
    void paint(Graphics& g) override {
        const int w = width(), h = height(), x = 14, y = 18, ww = w - 28, hh = h - 40;
        g.setColor(darker(flavor_->p1, 0.4));
        g.fillRect(0, 0, w, h);
        g.setColor(flavor_->s3);
        g.fillRect(x, y, ww, hh);
        bevel(g, x, y, ww, hh, true);
        g.hGradient(x + 2, y + 2, ww - 4, 16, flavor_->p1, flavor_->p2);
        g.setColor(WHITE);
        g.setFont({"Dialog", BOLD, 10});
        g.drawString("Document", x + 6, y + 14);
        g.fillRect(x + 6, y + 24, ww - 12, hh - 32);
        g.setColor(mix(flavor_->p2, WHITE, 0.4));
        for (int i = 0; i < 4; i++) g.fillRect(x + 12, y + 32 + i * 8, ww - 30 - i * 6, 3);
    }

private:
    const Flavor* flavor_ = &flavors().front();
};

class SettingsApp : public AppWindow {
public:
    explicit SettingsApp(const std::string& tab) : AppWindow("Control Panel", icons::settings(16), {540, 400}), poll_(500, [this] { showUpdates(); }) {
        auto* page = setBody(new Component());
        page->setLayout(borderLayout());
        tabs_ = page->add(new TabbedPane());
        tabs_->addTab("Appearance", icons::paint(16), appearance());
        tabs_->addTab("Desktop", icons::computer(16), desktop());
        tabs_->addTab("Clock", icons::info(16), clock());
        tabs_->addTab("Account", icons::logo(16), account());
        tabs_->addTab("Updates", icons::refresh(16), updates());
        auto* buttons = page->add(new Component(), SOUTH);
        buttons->setLayout(flowLayout(Flow::Right, 6, 6));
        buttons->add(new Button("Apply", [this] { apply(); }));
        buttons->add(new Button("Close", [this] { closed = true; }));
        load();
        tabs_->select(tab == "desktop" ? 1 : tab == "clock" ? 2 : tab == "account" ? 3 : tab == "updates" ? 4 : 0);
        status("Changes take effect when you press Apply.");
    }

private:
    static Component* column(int inset) {
        auto* c = new Component();
        c->setLayout(columnLayout(0, false));
        c->border = emptyBorder(inset, inset, inset, inset);
        return c;
    }

    Component* appearance() {
        auto* page = new Component();
        page->setLayout(gridLayout(1, 2, 8, 8));
        page->border = emptyBorder(8, 8, 8, 8);
        auto* themes = page->add(column(0));
        themes->border = titledBorder("Colour scheme");
        for (const Flavor& f : flavors()) {
            auto* b = themes->add(new RadioButton(f.label));
            b->action = [this, b, &f] {
                themes_.select(b);
                preview_->show(f);
            };
            themes_.add(b);
            themeButtons_.push_back(b);
        }
        auto* box = page->add(new Component());
        box->setLayout(centerLayout());
        box->border = titledBorder("Preview");
        preview_ = box->add(new Preview());
        return page;
    }

    Component* desktop() {
        auto* page = column(12);
        auto* row = page->add(new Component());
        row->setLayout(flowLayout(Flow::Left, 6, 0));
        row->add(new Label("Backdrop:"));
        std::vector<std::string> names;
        for (const Wallpaper& w : wallpapers()) names.push_back(w.name);
        wallpaper_ = row->add(new ComboBox(names, nullptr));
        page->add(new Strut(0, 8));
        logo_ = page->add(new CheckBox("Show the Java watermark on the backdrop"));
        outline_ = page->add(new CheckBox("Drag windows as an outline (faster)"));
        splash_ = page->add(new CheckBox("Show the splash screen at start-up"));
        return page;
    }

    Component* clock() {
        auto* page = column(12);
        day_ = page->add(new CheckBox("24-hour clock"));
        seconds_ = page->add(new CheckBox("Show seconds"));
        page->add(new Strut(0, 10));
        page->add(new Label("The taskbar clock updates once a second either way.", SMALL_FONT));
        return page;
    }

    Component* account() {
        auto* page = new Component();
        page->setLayout(borderLayout(8, 8));
        page->border = emptyBorder(12, 12, 12, 12);
        auto* portrait = page->add(new Label(icons::logo(64)), WEST);
        portrait->border = loweredBevel();
        auto* text = page->add(new Component());
        text->setLayout(borderLayout(0, 8));
        auto* top = text->add(column(0), NORTH);
        auto* fields = top->add(new Component());
        fields->setLayout(flowLayout(Flow::Left, 6, 6));
        fields->add(new Label("User name:"));
        name_ = fields->add(new TextField("", 14));
        top->add(new Label("The name appears on the lock screen and on the\nAbout screen.", SMALL_FONT));

        auto* lock = text->add(column(0));
        lock->border = titledBorder("Screen lock");
        lockState_ = lock->add(new Label("", SMALL_FONT));
        lockState_->setPreferredSize({400, 16});
        auto* buttons = lock->add(new Component());
        buttons->setLayout(flowLayout(Flow::Left, 6, 4));
        buttons->add(new Button("Set Passphrase...", [this] { setPassphrase(); }));
        buttons->add(new Button("Clear", [this] {
            settings().clearPassphrase();
            if (store()) status("The screen lock no longer asks for a passphrase.");
            showLock();
        }));
        buttons->add(new Button("Lock Now", [] { askDesktop("lock"); }));
        return page;
    }

    Component* updates() {
        auto* page = column(12);
        page->add(new Label(std::string("Installed: ") + version::FULL));
        page->add(new Strut(0, 6));
        page->add(new Label("CoffeeOS checks its GitHub releases when it starts, and installs\nwhat is new before the desktop opens.", SMALL_FONT));
        page->add(new Strut(0, 10));
        atBoot_ = page->add(new CheckBox("Check for updates at start-up"));
        auto* row = page->add(new Component());
        row->setLayout(flowLayout(Flow::Left, 4, 8));
        checkNow_ = row->add(new Button("Check Now", [this] {
            if (!sys::checkForUpdates()) error("The update service could not be started.");
            else poll_.start();
        }));
        updateState_ = page->add(new Label("", SMALL_FONT));
        updateState_->setPreferredSize({480, 16});
        progress_ = page->add(new ProgressBar());
        progress_->setPreferredSize({300, 14});
        showUpdates();
        return page;
    }

    void showUpdates() {
        const sys::UpdateStatus s = sys::updateStatus();
        updateState_->setText(s.message.empty() ? "No check has run since start-up." : s.message);
        progress_->setVisible(s.busy());
        progress_->setValue(s.percent);
        checkNow_->setEnabled(!s.busy());
        if (s.busy()) poll_.start();
        else poll_.stop();
    }

    void showLock() {
        lockState_->setText(settings().hasPassphrase()
                                ? "A passphrase is set. The lock screen asks for it before unlocking."
                                : "No passphrase set. The lock screen hides the session; any key opens it.");
    }

    void setPassphrase() {
        auto* form = new Component();
        form->setLayout(gridLayout(2, 2, 6, 6));
        form->add(new Label("New passphrase:"));
        auto* first = form->add(new TextField("", 12));
        form->add(new Label("Repeat it:"));
        auto* second = form->add(new TextField("", 12));
        first->password = second->password = true;
        std::string chosen;
        const bool ok = askForm(this, "Screen lock passphrase", form, first, [&] {
            if (first->text() != second->text()) {
                tell(this, "Screen lock passphrase", "Those two do not match.", Tone::Warning);
                return false;
            }
            chosen = first->text();
            return true;
        });
        if (!ok) return;
        if (chosen.empty()) {
            status("An empty passphrase leaves the lock screen open to any key.");
            return;
        }
        settings().setPassphrase(chosen);
        if (store()) status("The screen lock will ask for the new passphrase.");
        showLock();
    }

    bool store() {
        try {
            settings().save();
        } catch (const std::runtime_error& e) {
            error(e.what());
            return false;
        }
        App::get().announceSettings();
        return true;
    }

    void load() {
        const Settings& s = settings();
        for (std::size_t i = 0; i < flavors().size(); i++)
            if (s.theme == flavors()[i].id) themes_.select(themeButtons_[i]);
        preview_->show(flavorById(s.theme));
        for (std::size_t i = 0; i < wallpapers().size(); i++)
            if (s.wallpaper == wallpapers()[i].id) wallpaper_->select(static_cast<int>(i));
        logo_->selected = s.showLogo;
        outline_->selected = s.outlineDrag;
        splash_->selected = s.showSplash;
        day_->selected = s.clock24h;
        seconds_->selected = s.showSeconds;
        name_->setText(s.userName);
        atBoot_->selected = sys::updatesAtBoot();
        showLock();
    }

    void apply() {
        Settings& s = settings();
        for (std::size_t i = 0; i < flavors().size(); i++)
            if (themeButtons_[i]->selected) s.theme = flavors()[i].id;
        s.wallpaper = wallpapers()[static_cast<std::size_t>(std::max(0, wallpaper_->selected()))].id;
        s.showLogo = logo_->selected;
        s.outlineDrag = outline_->selected;
        s.showSplash = splash_->selected;
        s.clock24h = day_->selected;
        s.showSeconds = seconds_->selected;
        s.userName = name_->text().empty() ? fullName() : name_->text();
        const bool stored = store();
        if (atBoot_->selected != sys::updatesAtBoot() && !sys::setUpdatesAtBoot(atBoot_->selected)) {
            error("The update setting could not be changed.");
            atBoot_->selected = sys::updatesAtBoot();
            return;
        }
        if (stored) status("Settings applied.");
    }

    TabbedPane* tabs_;
    ButtonGroup themes_;
    std::vector<RadioButton*> themeButtons_;
    Preview* preview_;
    ComboBox* wallpaper_;
    CheckBox *logo_, *outline_, *splash_, *day_, *seconds_, *atBoot_;
    TextField* name_;
    Label *lockState_, *updateState_;
    Button* checkNow_;
    ProgressBar* progress_;
    Timer poll_;
};

}  // namespace

std::unique_ptr<AppWindow> makeSettings(const std::string& tab) { return std::make_unique<SettingsApp>(tab); }
