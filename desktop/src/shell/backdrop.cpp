#include "shell/desktop.h"

#include "core/version.h"
#include "kit/icons.h"
#include "shell/programs.h"

#include <cmath>
#include <cstdint>
#include <ctime>
#include <numbers>

using namespace kit;

std::string clockText(const Settings& s, bool seconds) {
    char text[32];
    const std::time_t now = std::time(nullptr);
    const char* pattern = s.clock24h ? (seconds ? "%H:%M:%S" : "%H:%M") : (seconds ? "%-I:%M:%S %p" : "%-I:%M %p");
    std::strftime(text, sizeof text, pattern, std::localtime(&now));
    return text;
}

std::string dateText() {
    char text[64];
    const std::time_t now = std::time(nullptr);
    std::strftime(text, sizeof text, "%A, %-d %B %Y", std::localtime(&now));
    return text;
}

const std::vector<Wallpaper>& wallpapers() {
    static const std::vector<Wallpaper> all = {
        {"CHROME", "Chrome polygons", "Polygons_Chrome.png"},
        {"POLYGONS", "Colour polygons", "Polygons_Color.png"},
        {"HEXAGONS", "Colour hexagons", "Hexagons_Color.png"},
        {"HEXAGONS_DARK", "Dark hexagons", "Hexagons_Dark.png"},
        {"PLUM", "Solaris plum", "SolarisPlum.png"},
        {"FACETS", "Low-poly facets", nullptr},
        {"HORIZON", "Horizon gradient", nullptr},
        {"RAYS", "Sunburst", nullptr},
        {"GRID", "Blueprint grid", nullptr},
        {"WEAVE", "Woven texture", nullptr},
        {"FLAT", "Flat colour", nullptr},
    };
    return all;
}

namespace {

// Scaled to cover and cropped evenly, so the picture is never stretched.
bool paintPicture(Graphics& g, int w, int h, const std::string& file) {
    cairo_surface_t* picture = loadImage("/usr/share/coffeeos/wallpaper/" + file);
    if (!picture) return false;
    const double pw = cairo_image_surface_get_width(picture), ph = cairo_image_surface_get_height(picture);
    const double scale = std::max(w / pw, h / ph);
    cairo_t* cr = g.cr();
    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_clip(cr);
    cairo_translate(cr, (w - pw * scale) / 2, (h - ph * scale) / 2);
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, picture, 0, 0);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);  // no pale line along the edges
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(picture);
    return true;
}

// The same cell always gives the same number in [0,1), so the picture holds still.
double dither(int x, int y, int salt) {
    std::uint32_t n = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(salt) * 1274126177u;
    n = (n ^ (n >> 13)) * 1274126177u;
    n ^= n >> 16;
    return (n & 0x7FFFFFFF) / static_cast<double>(0x7FFFFFFF);
}

// A wandering grid cut into triangles, lit from above. Its blue-grey is fixed: in another
// colour it would stop being the Solaris desktop it is modelled on.
void paintFacets(Graphics& g, int w, int h) {
    constexpr Color DARK{0x66808F}, MID{0x93ABB7}, LIGHT{0xBACAD2};
    g.vGradient(0, 0, w, h, lighter(MID, 0.10), darker(MID, 0.12));
    const int columns = std::max(6, static_cast<int>(std::lround(w / 190.0))), rows = std::max(4, static_cast<int>(std::lround(h / 190.0)));
    const double cw = static_cast<double>(w) / columns, ch = static_cast<double>(h) / rows;
    struct Corner {
        double x, y;
    };
    auto corner = [&](int i, int j) {  // those on the border stay there
        return Corner{i * cw + (i == 0 || i == columns ? 0 : (dither(i, j, 1) - 0.5) * cw * 0.62),
                      j * ch + (j == 0 || j == rows ? 0 : (dither(i, j, 2) - 0.5) * ch * 0.62)};
    };
    cairo_t* cr = g.cr();
    auto shard = [&](Corner a, Corner b, Corner c, double jitter) {
        const double dx = ((a.x + b.x + c.x) / 3 - w * 0.52) / w, dy = ((a.y + b.y + c.y) / 3 - h * 0.30) / h;
        const double light = 1 - std::min(1.0, std::sqrt(dx * dx + dy * dy * 1.7) * 1.30);
        const double level = std::clamp(light * 0.78 + 0.16 + (jitter - 0.5) * 0.22, 0.0, 1.0);
        g.setColor(level < 0.5 ? mix(DARK, MID, level * 2) : mix(MID, LIGHT, (level - 0.5) * 2));
        cairo_move_to(cr, a.x, a.y);
        cairo_line_to(cr, b.x, b.y);
        cairo_line_to(cr, c.x, c.y);
        cairo_close_path(cr);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1);  // closes the seam an antialiased edge leaves
        cairo_stroke(cr);
    };
    for (int i = 0; i < columns; i++)
        for (int j = 0; j < rows; j++) {
            const Corner a = corner(i, j), b = corner(i + 1, j), c = corner(i + 1, j + 1), d = corner(i, j + 1);
            const double first = dither(i * 2, j, 4), second = dither(i * 2 + 1, j, 4);
            if (dither(i, j, 3) < 0.5) {
                shard(a, b, d, first);
                shard(b, c, d, second);
            } else {
                shard(a, b, c, first);
                shard(a, c, d, second);
            }
        }
}

}  // namespace

void paintWallpaper(Graphics& g, int w, int h, const std::string& style) {
    for (const Wallpaper& paper : wallpapers())
        if (paper.picture && style == paper.id && paintPicture(g, w, h, paper.picture)) return;
    if (style == "FACETS") return paintFacets(g, w, h);
    const Color deep = darker(accent(), 0.55), mid = darker(accent(), 0.15), pale = mix(accentLight(), accent(), 0.35);
    cairo_t* cr = g.cr();
    if (style == "RAYS") {
        g.vGradient(0, 0, w, h, mid, deep);
        g.setColor(WHITE.alpha(16));
        for (int i = 0; i < 24; i++) {
            const double a = std::numbers::pi * 2 * i / 24 + 0.12;
            cairo_move_to(cr, 0, h);
            cairo_line_to(cr, std::cos(a) * w * 2, h - std::sin(a) * h * 2);
            cairo_line_to(cr, std::cos(a + 0.06) * w * 2, h - std::sin(a + 0.06) * h * 2);
            cairo_close_path(cr);
            cairo_fill(cr);
        }
    } else if (style == "GRID") {
        g.setColor(deep);
        g.fillRect(0, 0, w, h);
        for (const auto& [step, strength] : {std::pair{24, 22}, std::pair{120, 38}}) {
            g.setColor(WHITE.alpha(strength));
            for (int x = 0; x < w; x += step) g.drawLine(x, 0, x, h);
            for (int y = 0; y < h; y += step) g.drawLine(0, y, w, y);
        }
    } else if (style == "WEAVE") {
        g.vGradient(0, 0, w, h, mid, deep);
        g.setColor(BLACK.alpha(26));
        for (int y = 0; y < h; y += 4) g.drawLine(0, y, w, y);
        g.setColor(WHITE.alpha(12));
        for (int x = 0; x < w; x += 4) g.drawLine(x, 0, x, h);
    } else if (style == "HORIZON") {
        g.vGradient(0, 0, w, h, deep, mid);
        const double cx = w * 0.5, cy = h * 1.05, r = std::max(w, h) * 0.75;
        cairo_pattern_t* p = cairo_pattern_create_radial(cx, cy, 0, cx, cy, r);
        cairo_pattern_add_color_stop_rgba(p, 0, pale.r / 255.0, pale.g / 255.0, pale.b / 255.0, 150 / 255.0);
        cairo_pattern_add_color_stop_rgba(p, 1, pale.r / 255.0, pale.g / 255.0, pale.b / 255.0, 0);
        cairo_set_source(cr, p);
        cairo_paint(cr);
        cairo_pattern_destroy(p);
    } else {  // FLAT
        g.setColor(mid);
        g.fillRect(0, 0, w, h);
    }
}

// ---- icons --------------------------------------------------------------------------------------

namespace {

// Click to select, drag to move, double-click to open.
class DesktopIcon : public Component {
public:
    static constexpr int WIDTH = 84, HEIGHT = 74;
    DesktopIcon(Icon icon, std::string label, std::function<void()> open) : icon_(std::move(icon)), label_(std::move(label)), open_(std::move(open)) {
        focusable = true;
        tooltip = label_;
    }
    void paint(Graphics& g) override {
        const Font font{"Dialog", BOLD, 11};
        const FontMetrics m = metrics(font);
        const int x = (WIDTH - 32) / 2;
        if (selected) {
            g.setColor(WHITE.alpha(60));
            g.fillRect(x - 4, 2, 40, 40);
        }
        icon_.at(32).paint(g, x, 6);
        const std::string text = elide(font, label_, WIDTH - 6);
        const int w = textWidth(font, text), left = (WIDTH - w) / 2, base = 56;
        g.setFont(font);
        if (selected) {
            g.setColor(accent());
            g.fillRect(left - 3, base - m.ascent - 1, w + 6, m.height() + 2);
            g.setColor(WHITE);
            g.drawString(text, left, base);
        } else {
            g.drawHalo(text, left, base, WHITE, BLACK.alpha(90));
        }
    }
    void mousePressed(MouseEvent& e) override {
        for (const auto& k : parent()->children())
            if (auto* icon = dynamic_cast<DesktopIcon*>(k.get()); icon && icon->selected != (icon == this)) {
                icon->selected = icon == this;
                icon->repaint();
            }
        grab_ = {e.x, e.y};
        if (e.button == 1 && e.clicks == 2) open_();
    }
    void mouseDragged(MouseEvent& e) override {
        if (std::abs(e.x - grab_.x) + std::abs(e.y - grab_.y) < 4 && !dragging_) return;
        dragging_ = true;
        const Rect b = bounds();
        repaint();
        setBounds({std::clamp(b.x + e.x - grab_.x, 0, parent()->width() - WIDTH), std::clamp(b.y + e.y - grab_.y, 0, parent()->height() - HEIGHT - TASKBAR_HEIGHT), WIDTH, HEIGHT});
        repaint();
    }
    void mouseReleased(MouseEvent&) override { dragging_ = false; }
    void keyPressed(KeyEvent& e) override {
        if (e.sym != XK_Return && e.sym != XK_KP_Enter) return;
        e.consumed = true;
        open_();
    }
    bool selected = false;

private:
    Icon icon_;
    std::string label_;
    std::function<void()> open_;
    Point grab_;
    bool dragging_ = false;
};

}  // namespace

class DesktopWindow::Backdrop : public Component {
public:
    explicit Backdrop(Settings& settings) : settings_(settings) {}
    ~Backdrop() override {
        if (image_) cairo_surface_destroy(image_);
    }
    std::function<void(Point)> onMenu;

    // The backdrop is drawn once and kept: icons move across it all the time.
    void paint(Graphics& g) override {
        const std::string now = settings_.theme + settings_.wallpaper + (settings_.showLogo ? "+" : "-") + std::to_string(width()) + "x" + std::to_string(height());
        if (now != drawn_) {
            if (image_) cairo_surface_destroy(image_);
            image_ = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width(), height());
            cairo_t* cr = cairo_create(image_);
            Graphics into(cr);
            draw(into, width(), height() - TASKBAR_HEIGHT);
            cairo_destroy(cr);
            drawn_ = now;
        }
        g.drawImage(image_, 0, 0);
    }
    void mousePressed(MouseEvent& e) override {
        for (const auto& k : children())
            if (auto* icon = dynamic_cast<DesktopIcon*>(k.get()); icon && icon->selected) {
                icon->selected = false;
                icon->repaint();
            }
        if (Window* w = window()) {
            w->setFocus(nullptr);
            if (e.button == 3) {
                w->release();
                onMenu(e.root);
            }
        }
    }

private:
    void draw(Graphics& g, int w, int h) const {
        paintWallpaper(g, w, h, settings_.wallpaper);
        if (!settings_.showLogo) return;
        const Font word{"Dialog", BOLD, 26}, small{"Dialog", PLAIN, 11};
        const int wordW = textWidth(word, version::NAME), smallW = textWidth(small, version::RELEASE);
        const int logo = 200, column = std::max({logo, wordW, smallW}), centre = w - 40 - column / 2, base = h - 30;
        logo::paintAt(g, centre - logo::width(logo) / 2, base - 46 - logo::height(logo), logo, {}, 0.20);
        g.setFont(word);
        g.drawShadowed(version::NAME, centre - wordW / 2, base - 20, WHITE.alpha(120), BLACK.alpha(90));
        g.setFont(small);
        g.drawShadowed(version::RELEASE, centre - smallW / 2, base, WHITE.alpha(90), BLACK.alpha(70));
    }
    Settings& settings_;
    cairo_surface_t* image_ = nullptr;
    std::string drawn_;
};

DesktopWindow::DesktopWindow(Settings& settings) : Window(Kind::Raw) {
    setTitle("CoffeeOS Desktop");
    backdrop_ = root().add(new Backdrop(settings));
    backdrop_->onMenu = [this](Point at) { onMenu(at); };
}

void DesktopWindow::addIcon(const Icon& icon, const std::string& label, int x, int y, std::function<void()> open) {
    backdrop_->add(new DesktopIcon(icon, label, std::move(open)))->setBounds({x, y, DesktopIcon::WIDTH, DesktopIcon::HEIGHT});
}

void DesktopWindow::unhandledKey(KeyEvent& e) {
    if (e.sym == XK_F1) launch("about");
}
