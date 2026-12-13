// Drawing: colours, fonts and a Graphics object with Java2D's pixel conventions (a 1-pixel
// line covers exactly the pixels you name), on top of Cairo and Pango.
#pragma once

#include <cairo/cairo.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kit {

struct Point {
    int x = 0, y = 0;
    bool operator==(const Point&) const = default;
};

struct Size {
    int w = 0, h = 0;
    bool operator==(const Size&) const = default;
};

struct Insets {
    int top = 0, left = 0, bottom = 0, right = 0;
};

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(Point p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
    Rect intersect(const Rect& o) const;
    Rect unite(const Rect& o) const;
    Rect inset(const Insets& i) const { return {x + i.left, y + i.top, w - i.left - i.right, h - i.top - i.bottom}; }
    Rect moved(int dx, int dy) const { return {x + dx, y + dy, w, h}; }
    bool operator==(const Rect&) const = default;
};

struct Color {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    constexpr Color() = default;
    constexpr Color(std::uint32_t rgb) : r(rgb >> 16 & 255), g(rgb >> 8 & 255), b(rgb & 255) {}
    constexpr Color(int red, int green, int blue, int alpha = 255)
        : r(static_cast<std::uint8_t>(red)), g(static_cast<std::uint8_t>(green)),
          b(static_cast<std::uint8_t>(blue)), a(static_cast<std::uint8_t>(alpha)) {}
    constexpr Color alpha(int value) const { return {r, g, b, value}; }
    std::uint32_t rgb() const { return std::uint32_t{r} << 16 | std::uint32_t{g} << 8 | b; }
    std::string hex() const;  // "#RRGGBB"
    bool operator==(const Color&) const = default;
};

inline constexpr Color WHITE{0xFFFFFF}, BLACK{0x000000};

Color mix(Color a, Color b, double t);
inline Color lighter(Color c, double t) { return mix(c, WHITE, t); }
inline Color darker(Color c, double t) { return mix(c, BLACK, t); }

enum FontStyle { PLAIN = 0, BOLD = 1, ITALIC = 2 };

// The logical families "Dialog", "Serif" and "Monospaced" map to the Liberation fonts;
// anything else is looked up by name. Sizes are in pixels.
struct Font {
    std::string family = "Dialog";
    int style = PLAIN;
    int size = 12;
    bool operator==(const Font&) const = default;
};

std::string resolveFamily(const std::string& family);

struct FontMetrics {
    int ascent = 0, descent = 0;
    int height() const { return ascent + descent; }
};

FontMetrics metrics(const Font& font);
int textWidth(const Font& font, const std::string& text);
// Shortens text with "..." until it fits.
std::string elide(const Font& font, const std::string& text, int width);

class Graphics {
public:
    explicit Graphics(cairo_t* cr) : cr_(cr) {}
    cairo_t* cr() const { return cr_; }

    // Saves the state and restores it when it goes out of scope.
    class Saved {
    public:
        explicit Saved(Graphics& g) : g_(g), font_(g.font_), color_(g.color_) { cairo_save(g.cr_); }
        ~Saved() {
            cairo_restore(g_.cr_);
            g_.font_ = font_;
            g_.color_ = color_;
        }
        Saved(const Saved&) = delete;
        Saved& operator=(const Saved&) = delete;

    private:
        Graphics& g_;
        Font font_;
        Color color_;
    };

    void translate(double x, double y) { cairo_translate(cr_, x, y); }
    void scale(double s) { cairo_scale(cr_, s, s); }
    void clip(const Rect& r);

    void setColor(Color c);
    Color color() const { return color_; }
    void setFont(const Font& f) { font_ = f; }
    const Font& font() const { return font_; }

    void fillRect(double x, double y, double w, double h);
    void fillRect(const Rect& r) { fillRect(r.x, r.y, r.w, r.h); }
    void drawRect(int x, int y, int w, int h);  // like Java: covers w+1 by h+1 pixels
    void drawLine(int x1, int y1, int x2, int y2);
    void drawString(const std::string& text, int x, int baseline);
    void drawShadowed(const std::string& text, int x, int baseline, Color fill, Color shadow);
    // Ringed on every side, for text on a picture that may be light or dark.
    void drawHalo(const std::string& text, int x, int baseline, Color fill, Color halo);
    void vGradient(int x, int y, int w, int h, Color top, Color bottom);
    void hGradient(int x, int y, int w, int h, Color left, Color right);
    void drawImage(cairo_surface_t* image, int x, int y);
    // A pixel pattern: each character picks a colour from palette; a space is transparent.
    void drawPixels(const std::vector<const char*>& rows, int x, int y,
                    const std::function<Color(char)>& palette);

private:
    cairo_t* cr_;
    Font font_;
    Color color_;
};

// An icon is a drawing on a 32x32 grid, scaled to any size.
struct Icon {
    int size = 0;
    std::function<void(Graphics&)> art;

    explicit operator bool() const { return static_cast<bool>(art); }
    void paint(Graphics& g, int x, int y) const;
    Icon at(int newSize) const { return {newSize, art}; }
    // 0xAARRGGBB pixels, not premultiplied, for _NET_WM_ICON.
    std::vector<unsigned long> pixels(int side) const;
};

// Wraps a picture file or surface as an icon. Empty when the file can't be read.
Icon iconFromImage(cairo_surface_t* image);
Icon iconFromFile(const std::string& path, int size);

// Reads PNG, JPEG or GIF through gdk-pixbuf. Null when unreadable.
// The caller owns the surface.
cairo_surface_t* loadImage(const std::string& path);

}  // namespace kit
