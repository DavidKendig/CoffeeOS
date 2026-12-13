#include "core/files.h"
#include "core/version.h"
#include "kit/icons.h"
#include "kit/menu.h"
#include "shell/desktop.h"
#include "shell/programs.h"

#include <cmath>
#include <map>
#include <numbers>

using namespace kit;

namespace {

// The green slab in the corner: square at the screen's edges, rounded on the right.
class LaunchButton : public Button {
public:
    explicit LaunchButton(std::function<void()> open) : Button("Launch"), open_(std::move(open)) {
        focusable = false;
        tooltip = "Launch applications";
        setPreferredSize({112, TASKBAR_HEIGHT});
    }
    // The menu opens on the press, not the click, the way it always has.
    void mousePressed(MouseEvent& e) override {
        if (e.button != 1) return;
        selected = true;
        repaint();
        if (Window* w = window()) {
            w->release();
            w->flush();
        }
        open_();
        selected = false;
        repaint();
    }
    void paint(Graphics& g) override {
        const Color top = selected ? Color(0x226B21) : Color(0x62B045), bottom = selected ? Color(0x103A10) : Color(0x226B21), edge = 0x103A10;
        const double lift = hover_ && !selected ? 0.14 : 0;
        const int w = width(), h = height();
        cairo_t* cr = g.cr();
        auto slab = [&](double inset) {
            const double r = RADIUS - inset, right = w - inset, low = h - inset, pi = std::numbers::pi;
            cairo_move_to(cr, inset, inset);
            cairo_arc(cr, right - r, inset + r, r, -pi / 2, 0);
            cairo_arc(cr, right - r, low - r, r, 0, pi / 2);
            cairo_line_to(cr, inset, low);
            cairo_close_path(cr);
        };
        cairo_save(cr);
        slab(0);
        cairo_clip(cr);
        g.vGradient(0, 0, w, h, lighter(top, lift), lighter(bottom, lift));
        g.vGradient(0, 0, w, h / 2, WHITE.alpha(selected ? 22 : 68), WHITE.alpha(0));
        g.setColor(WHITE.alpha(selected ? 40 : 110));
        g.drawLine(0, 0, w - RADIUS, 0);
        g.drawLine(0, 0, 0, h - 1);
        cairo_restore(cr);
        slab(0.5);
        g.setColor(edge);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);

        const int shift = selected ? 1 : 0, size = 28;
        const double x = 8 + shift, y = (h - logo::height(size)) / 2 + shift;
        logo::paintAt(g, x + 1, y + 1, size, Color(0x0B, 0x2C, 0x0B, 0x88));
        logo::paintAt(g, x, y, size);
        g.setFont({"Dialog", BOLD, 13});
        const FontMetrics m = metrics(g.font());
        g.drawShadowed(text, static_cast<int>(x + logo::width(size)) + 6, (h + m.ascent - m.descent) / 2 + shift, WHITE, Color(0x0B, 0x2C, 0x0B, 0xAA));
    }

private:
    static constexpr int RADIUS = 12;
    std::function<void()> open_;
};

class Divider : public Component {
public:
    Divider() { setPreferredSize({7, 28}); }
    void paint(Graphics& g) override { etchedLine(g, 2, 4, height() - 9, true); }
};

// One button per window, sharing the space between them.
class WindowButtons : public Component {
public:
    void layoutTree() override {
        const int n = static_cast<int>(children().size());
        if (n == 0) return;
        const int w = std::min(200, (width() - 2 * (n - 1)) / n);
        int x = 0;
        for (const auto& k : children()) {
            k->setBounds({x, 0, w, height()});
            x += w + 2;
        }
    }
};

}  // namespace

// A caption and a row of LEDs.
class Taskbar::Gauge : public Component {
public:
    explicit Gauge(std::string caption) : caption_(std::move(caption)) { setPreferredSize({BAR + 28, 26}); }
    void set(double value, const std::string& tip) {
        value_ = std::clamp(value, 0.0, 1.0);
        tooltip = tip;
        repaint();
    }
    void paint(Graphics& g) override {
        const int h = height(), x = width() - BAR, bars = (BAR - 4) / 4;
        const Font font{"Dialog", BOLD, 10};
        const FontMetrics m = metrics(font);
        g.setFont(font);
        g.setColor(darkShadow());
        g.drawString(caption_, 0, (h + m.ascent - m.descent) / 2);
        bevel(g, x, 1, BAR, h - 2, false);
        g.setColor(BLACK);
        g.fillRect(x + 2, 3, BAR - 4, h - 6);
        const int lit = static_cast<int>(std::lround(bars * value_));
        for (int i = 0; i < bars; i++) {
            const double t = i / static_cast<double>(bars);
            g.setColor(i >= lit ? 0x182818 : t > 0.8 ? 0xE05040 : t > 0.6 ? 0xE0C040 : 0x50D050);
            g.fillRect(x + 3 + i * 4, 5, 3, h - 10);
        }
    }
    void mousePressed(MouseEvent& e) override {
        if (e.button == 1) launch("monitor");
    }

private:
    static constexpr int BAR = 52;
    std::string caption_;
    double value_ = 0;
};

Taskbar::Taskbar(Settings& settings, WindowManager& wm, std::function<void()> openLaunchMenu)
    : Window(Kind::Raw), settings_(settings), wm_(wm), clockTimer_(1000, [this] { tick(); }), messageTimer_(5000, [this] { message_->setText(""); }, false) {
    setTitle("CoffeeOS Taskbar");
    root().border = {{0, 0, 0, 4}, nullptr};
    class Surface : public Component {
        void paint(Graphics& g) override {
            g.vGradient(0, 0, width(), height(), lighter(control(), 0.45), control());
            g.setColor(light());
            g.drawLine(0, 0, width(), 0);
            g.setColor(shadow());
            g.drawLine(0, 1, width(), 1);
        }
    };
    root().border = {};
    auto* bar = root().add(new Surface());
    bar->setLayout(borderLayout(4, 0));
    bar->border = emptyBorder(0, 0, 0, 4);

    auto* left = bar->add(new Component(), WEST);
    left->setLayout(rowLayout(2));
    left->add(new LaunchButton(std::move(openLaunchMenu)));
    left->add(new Strut(4, 1));
    left->add(new Divider());
    const struct { const char* id; Icon icon; const char* tip; } quick[] = {
        {"filemanager", icons::folderOpen(18), "File Manager"}, {"terminal", icons::terminal(18), "Terminal"}};
    for (const auto& q : quick) {
        auto* b = left->add(new Button(q.icon, q.tip, [this, id = std::string(q.id), tip = std::string(q.tip)] {
            launch(id);
            message("Started " + tip + ".");
        }));
        b->margin = {0, 0, 0, 0};
        b->setPreferredSize({28, 28});
    }
    left->add(new Divider());

    auto* middle = bar->add(new Component());
    middle->setLayout(borderLayout());
    middle->border = emptyBorder(3, 0, 2, 0);
    windows_ = middle->add(new WindowButtons());

    auto* tray = bar->add(new Component(), EAST);
    tray->setLayout(rowLayout(4));
    tray->border = emptyBorder(3, 0, 2, 0);
    message_ = tray->add(new Label("", Font{"Dialog", ITALIC, 12}, Align::Right));
    message_->setPreferredSize({260, 26});
    cpuGauge_ = tray->add(new Gauge("CPU"));
    ramGauge_ = tray->add(new Gauge("RAM"));
    class Clock : public Label {
    public:
        Clock() : Label("", Font{"Dialog", BOLD, 12}, Align::Center) {}
        void mousePressed(MouseEvent& e) override {
            if (e.clicks == 2) launch("settings", "clock");
        }
    };
    clock_ = tray->add(new Clock());
    clock_->border = compound(loweredBevel(), emptyBorder(3, 10, 3, 10));
    clockTimer_.start();
    tick();
}

void Taskbar::tick() {
    cpu_.sample();
    const sys::Memory m = sys::memory();
    auto percent = [](double v) { return std::to_string(std::lround(v * 100)) + "%"; };
    cpuGauge_->set(cpu_.load(), "Processor: " + percent(cpu_.load()) + " busy across " + std::to_string(cpu_.cores().size()) + " logical cores. Click for the System Monitor.");
    ramGauge_->set(m.load(), "Memory: " + files::humanSize(m.used) + " of " + files::humanSize(m.total) + " used (" + percent(m.load()) + "). Click for the System Monitor.");
    const int before = clock_->preferredSize().w;
    clock_->setText(clockText(settings_, settings_.showSeconds));
    clock_->tooltip = dateText();
    if (clock_->preferredSize().w != before) clock_->revalidate();
}

void Taskbar::message(const std::string& text) {
    message_->setText(text);
    messageTimer_.start();
}

void Taskbar::refresh() {
    const auto clients = wm_.clients();
    std::vector<XWindow> now;
    for (const auto* c : clients) now.push_back(c->window);
    if (now != shown_) {
        shown_ = now;
        windows_->removeAll();
        for (const XWindow w : now) {
            auto* b = windows_->add(new Button("", [this, w] {
                for (auto* c : wm_.clients()) {
                    if (c->window != w) continue;
                    // Clicking the window in front puts it away; clicking any other brings it up.
                    const auto* f = wm_.focused();
                    const bool front = !c->minimized && f && (f == c || f->owner == w);
                    front ? wm_.minimize(c) : wm_.activate(c);
                }
            }));
            b->focusable = false;
            b->align = Align::Left;
            b->margin = {1, 4, 1, 4};
        }
    }
    const auto* focused = wm_.focused();
    for (std::size_t i = 0; i < clients.size(); i++) {
        auto* b = static_cast<Button*>(windows_->children()[i].get());
        const auto* c = clients[i];
        b->text = b->tooltip = c->title;
        b->icon = c->icon.at(16);
        b->font = {"Dialog", c->minimized ? ITALIC : PLAIN, 12};
        b->selected = focused && !c->minimized && (focused == c || focused->owner == c->window);
        b->repaint();
    }
}

// ---- the Launch menu --------------------------------------------------------------------------------

void showLaunchMenu(const std::function<void()>& lock, const std::function<void()>& shutDown) {
    auto entry = [](const std::string& text, const Icon& icon, std::function<void()> action, const std::string& tip = "") {
        MenuItem m;
        m.text = text;
        m.icon = icon;
        m.action = std::move(action);
        m.tip = tip;
        return m;
    };
    const std::pair<const char*, Icon> categories[] = {{"Office", icons::textDocument(16)}, {"Accessories", icons::calculator(16)}, {"Internet", icons::network(16)},
                                                       {"Development", icons::terminal(16)}, {"Games", icons::mine(16)},            {"System", icons::settings(16)}};
    // Icons of installed programs are files: read each of them once.
    static std::map<std::string, Icon> known;
    Menu menu;
    for (const auto& [category, icon] : categories) {
        Menu inside;
        for (const Program& p : programs()) {
            if (p.category != category) continue;
            auto [at, fresh] = known.try_emplace(p.id);
            if (fresh) at->second = p.icon();
            inside.push_back(entry(p.name, at->second, [id = p.id] { launch(id); }, p.description));
        }
        if (!inside.empty()) menu.push_back(submenu(category, icon, std::move(inside)));
    }
    menu.push_back(separator());
    Menu documents;
    const std::string folder = files::home() + "/Documents";
    for (const std::string& path : files::list(folder)) {
        documents.push_back(entry(files::name(path), files::isDirectory(path) ? icons::folder(16) : icons::document(16), [path] { openPath(nullptr, path); }));
        if (documents.size() == 20) break;
    }
    if (documents.empty()) {
        documents.push_back(entry("(empty)", {}, nullptr));
        documents.back().enabled = false;
    }
    documents.push_back(separator());
    documents.push_back(entry("Browse...", icons::folderOpen(16), [folder] { launch("filemanager", folder); }));
    menu.push_back(submenu("Documents", icons::document(16), std::move(documents)));
    menu.push_back(entry("Home Folder", icons::folderOpen(16), [] { launch("filemanager", files::home()); }));
    menu.push_back(separator());
    if (sys::live()) menu.push_back(entry("Install CoffeeOS...", icons::install(16), [] { launch("installer"); }));
    menu.push_back(entry("About CoffeeOS", icons::info(16), [] { launch("about"); }));
    menu.push_back(entry("Lock Screen", icons::lock(16), lock));
    menu.push_back(entry("Shut Down...", icons::power(16), shutDown));

    PopupStyle style;
    style.above = true;
    style.stripe = 28;
    style.paintStripe = [](Graphics& g, int w, int h) {
        g.vGradient(2, 2, w, h - 4, mix(accent(), BLACK, 0.25), accentLight());
        g.setColor(darker(accent(), 0.4));
        g.drawRect(2, 2, w - 1, h - 5);
        // A white halo under the logo: the stripe is too dark for blue on its own.
        logo::paintAt(g, 8, h - 29, 24, WHITE.alpha(190));
        logo::paintAt(g, 9, h - 28, 22);
        g.translate(2, h - 38);
        cairo_rotate(g.cr(), -std::numbers::pi / 2);
        g.setFont({"Dialog", BOLD, 15});
        g.drawShadowed(version::FULL, 0, 20, WHITE, BLACK.alpha(90));
    };
    popupMenu(menu, {0, App::get().screenHeight() - TASKBAR_HEIGHT}, style);
}
