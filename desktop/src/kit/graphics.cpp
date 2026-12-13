#include "kit/graphics.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <list>
#include <memory>
#include <unordered_map>

namespace kit {

Rect Rect::intersect(const Rect& o) const {
    const int l = std::max(x, o.x), t = std::max(y, o.y);
    const int r = std::min(right(), o.right()), b = std::min(bottom(), o.bottom());
    return {l, t, std::max(0, r - l), std::max(0, b - t)};
}

Rect Rect::unite(const Rect& o) const {
    if (empty()) return o;
    if (o.empty()) return *this;
    const int l = std::min(x, o.x), t = std::min(y, o.y);
    return {l, t, std::max(right(), o.right()) - l, std::max(bottom(), o.bottom()) - t};
}

std::string Color::hex() const {
    char text[8];
    std::snprintf(text, sizeof text, "#%02X%02X%02X", r, g, b);
    return text;
}

Color mix(Color a, Color b, double t) {
    auto part = [t](int from, int to) { return static_cast<int>(std::lround(from + (to - from) * t)); };
    return {part(a.r, b.r), part(a.g, b.g), part(a.b, b.b)};
}

// ---- text ------------------------------------------------------------------------------

std::string resolveFamily(const std::string& family) {
    if (family.empty() || family == "Dialog" || family == "SansSerif" || family == "DialogInput")
        return "Liberation Sans";
    if (family == "Serif") return "Liberation Serif";
    if (family == "Monospaced") return "Liberation Mono";
    return family;
}

namespace {

PangoContext* textContext() {
    static PangoContext* context = [] {
        PangoContext* c = pango_font_map_create_context(pango_cairo_font_map_get_default());
        cairo_font_options_t* o = cairo_font_options_create();
        cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_GRAY);
        cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_SLIGHT);
        cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_ON);
        pango_cairo_context_set_font_options(c, o);
        cairo_font_options_destroy(o);
        return c;
    }();
    return context;
}

PangoFontDescription* describe(const Font& font) {
    PangoFontDescription* d = pango_font_description_new();
    pango_font_description_set_family(d, resolveFamily(font.family).c_str());
    pango_font_description_set_absolute_size(d, font.size * PANGO_SCALE);
    if (font.style & BOLD) pango_font_description_set_weight(d, PANGO_WEIGHT_BOLD);
    if (font.style & ITALIC) pango_font_description_set_style(d, PANGO_STYLE_ITALIC);
    return d;
}

std::string key(const Font& font) {
    return font.family + '\1' + static_cast<char>('0' + font.style) + std::to_string(font.size) + '\1';
}

// Shaping text costs far more than drawing it, and a desktop draws the same labels over and
// over, so recently used layouts are kept.
class LayoutCache {
public:
    PangoLayout* get(const Font& font, const std::string& text) {
        std::string k = key(font) + text;
        if (auto found = index_.find(k); found != index_.end()) {
            entries_.splice(entries_.begin(), entries_, found->second);
            return entries_.front().layout;
        }
        PangoLayout* layout = pango_layout_new(textContext());
        PangoFontDescription* d = describe(font);
        pango_layout_set_font_description(layout, d);
        pango_font_description_free(d);
        pango_layout_set_single_paragraph_mode(layout, TRUE);
        pango_layout_set_text(layout, text.c_str(), static_cast<int>(text.size()));
        entries_.push_front({k, layout});
        index_[std::move(k)] = entries_.begin();
        if (entries_.size() > 1024) {
            g_object_unref(entries_.back().layout);
            index_.erase(entries_.back().key);
            entries_.pop_back();
        }
        return layout;
    }

private:
    struct Entry {
        std::string key;
        PangoLayout* layout;
    };
    std::list<Entry> entries_;
    std::unordered_map<std::string, std::list<Entry>::iterator> index_;
};

LayoutCache& layouts() {
    static LayoutCache cache;
    return cache;
}

}  // namespace

FontMetrics metrics(const Font& font) {
    static std::unordered_map<std::string, FontMetrics> known;
    auto [at, fresh] = known.try_emplace(key(font));
    if (fresh) {
        PangoFontDescription* d = describe(font);
        PangoFontMetrics* m = pango_context_get_metrics(textContext(), d, nullptr);
        at->second = {PANGO_PIXELS(pango_font_metrics_get_ascent(m)), PANGO_PIXELS(pango_font_metrics_get_descent(m))};
        pango_font_metrics_unref(m);
        pango_font_description_free(d);
    }
    return at->second;
}

int textWidth(const Font& font, const std::string& text) {
    if (text.empty()) return 0;
    int w = 0;
    pango_layout_get_pixel_size(layouts().get(font, text), &w, nullptr);
    return w;
}

std::string elide(const Font& font, const std::string& text, int width) {
    if (textWidth(font, text) <= width) return text;
    std::string cut = text;
    while (!cut.empty()) {
        while (!cut.empty() && (cut.back() & 0xC0) == 0x80) cut.pop_back();  // whole UTF-8 characters
        if (!cut.empty()) cut.pop_back();
        if (textWidth(font, cut + "...") <= width) break;
    }
    return cut + "...";
}

// ---- Graphics --------------------------------------------------------------------------

void Graphics::clip(const Rect& r) {
    cairo_rectangle(cr_, r.x, r.y, r.w, r.h);
    cairo_clip(cr_);
}

void Graphics::setColor(Color c) {
    color_ = c;
    cairo_set_source_rgba(cr_, c.r / 255.0, c.g / 255.0, c.b / 255.0, c.a / 255.0);
}

void Graphics::fillRect(double x, double y, double w, double h) {
    if (w <= 0 || h <= 0) return;
    cairo_rectangle(cr_, x, y, w, h);
    cairo_fill(cr_);
}

void Graphics::drawRect(int x, int y, int w, int h) {
    if (w < 0 || h < 0) return;
    fillRect(x, y, w + 1, 1);
    if (h > 0) fillRect(x, y + h, w + 1, 1);
    fillRect(x, y + 1, 1, h - 1);
    if (w > 0) fillRect(x + w, y + 1, 1, h - 1);
}

void Graphics::drawLine(int x1, int y1, int x2, int y2) {
    if (x1 == x2 || y1 == y2) {
        fillRect(std::min(x1, x2), std::min(y1, y2), std::abs(x2 - x1) + 1, std::abs(y2 - y1) + 1);
        return;
    }
    cairo_save(cr_);
    cairo_set_line_width(cr_, 1);
    cairo_move_to(cr_, x1 + 0.5, y1 + 0.5);
    cairo_line_to(cr_, x2 + 0.5, y2 + 0.5);
    cairo_stroke(cr_);
    cairo_restore(cr_);
}

void Graphics::drawString(const std::string& text, int x, int baseline) {
    if (text.empty()) return;
    cairo_move_to(cr_, x, baseline);
    pango_cairo_show_layout_line(cr_, pango_layout_get_line_readonly(layouts().get(font_, text), 0));
    cairo_new_path(cr_);
}

void Graphics::drawHalo(const std::string& text, int x, int baseline, Color fill, Color halo) {
    setColor(halo);
    for (int dx = -1; dx <= 1; dx++)
        for (int dy = -1; dy <= 1; dy++)
            if (dx || dy) drawString(text, x + dx, baseline + dy);
    setColor(fill);
    drawString(text, x, baseline);
}

void Graphics::drawShadowed(const std::string& text, int x, int baseline, Color fill, Color shadow) {
    setColor(shadow);
    drawString(text, x + 1, baseline + 1);
    setColor(fill);
    drawString(text, x, baseline);
}

namespace {

void gradient(cairo_t* cr, double x1, double y1, double x2, double y2, const Rect& r, Color from, Color to) {
    cairo_pattern_t* p = cairo_pattern_create_linear(x1, y1, x2, y2);
    cairo_pattern_add_color_stop_rgba(p, 0, from.r / 255.0, from.g / 255.0, from.b / 255.0, from.a / 255.0);
    cairo_pattern_add_color_stop_rgba(p, 1, to.r / 255.0, to.g / 255.0, to.b / 255.0, to.a / 255.0);
    cairo_save(cr);
    cairo_set_source(cr, p);
    cairo_rectangle(cr, r.x, r.y, r.w, r.h);
    cairo_fill(cr);
    cairo_restore(cr);
    cairo_pattern_destroy(p);
}

}  // namespace

void Graphics::vGradient(int x, int y, int w, int h, Color top, Color bottom) {
    gradient(cr_, x, y, x, y + h, {x, y, w, h}, top, bottom);
}

void Graphics::hGradient(int x, int y, int w, int h, Color left, Color right) {
    gradient(cr_, x, y, x + w, y, {x, y, w, h}, left, right);
}

void Graphics::drawImage(cairo_surface_t* image, int x, int y) {
    cairo_save(cr_);
    cairo_set_source_surface(cr_, image, x, y);
    cairo_paint(cr_);
    cairo_restore(cr_);
}

void Graphics::drawPixels(const std::vector<const char*>& rows, int x, int y,
                          const std::function<Color(char)>& palette) {
    Saved saved(*this);
    for (std::size_t r = 0; r < rows.size(); r++) {
        const char* row = rows[r];
        for (int c = 0; row[c]; c++) {
            if (row[c] == ' ') continue;
            int run = 1;
            while (row[c + run] == row[c]) run++;
            setColor(palette(row[c]));
            fillRect(x + c, y + static_cast<int>(r), run, 1);
            c += run - 1;
        }
    }
}

// ---- icons and images --------------------------------------------------------------------

void Icon::paint(Graphics& g, int x, int y) const {
    if (!art) return;
    Graphics::Saved saved(g);
    g.translate(x, y);
    g.scale(size / 32.0);
    art(g);
}

std::vector<unsigned long> Icon::pixels(int side) const {
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, side, side);
    cairo_t* cr = cairo_create(s);
    Graphics g(cr);
    at(side).paint(g, 0, 0);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    std::vector<unsigned long> out(static_cast<std::size_t>(side) * side);
    for (int y = 0; y < side; y++) {
        const unsigned char* row = cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s);
        for (int x = 0; x < side; x++) {
            std::uint32_t p;
            std::memcpy(&p, row + x * 4, 4);
            const std::uint32_t a = p >> 24;
            auto plain = [&](int shift) { return a ? std::min<std::uint32_t>(255, (p >> shift & 255) * 255 / a) : 0; };
            out[static_cast<std::size_t>(y) * side + x] = a << 24 | plain(16) << 16 | plain(8) << 8 | plain(0);
        }
    }
    cairo_surface_destroy(s);
    return out;
}

Icon iconFromImage(cairo_surface_t* image) {
    if (!image) return {};
    std::shared_ptr<cairo_surface_t> held(cairo_surface_reference(image), cairo_surface_destroy);
    return {32, [held](Graphics& g) {
                const double w = cairo_image_surface_get_width(held.get());
                const double h = cairo_image_surface_get_height(held.get());
                if (w < 1 || h < 1) return;
                const double s = 32 / std::max(w, h);
                cairo_save(g.cr());
                cairo_translate(g.cr(), (32 - w * s) / 2, (32 - h * s) / 2);
                cairo_scale(g.cr(), s, s);
                cairo_set_source_surface(g.cr(), held.get(), 0, 0);
                cairo_pattern_set_filter(cairo_get_source(g.cr()), CAIRO_FILTER_GOOD);
                cairo_paint(g.cr());
                cairo_restore(g.cr());
            }};
}

namespace {

cairo_surface_t* surfaceFrom(GdkPixbuf* pixbuf) {
    const int w = gdk_pixbuf_get_width(pixbuf), h = gdk_pixbuf_get_height(pixbuf);
    const int channels = gdk_pixbuf_get_n_channels(pixbuf), stride = gdk_pixbuf_get_rowstride(pixbuf);
    const bool hasAlpha = gdk_pixbuf_get_has_alpha(pixbuf);
    const guchar* from = gdk_pixbuf_read_pixels(pixbuf);
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(s);
        return nullptr;
    }
    unsigned char* to = cairo_image_surface_get_data(s);
    const int toStride = cairo_image_surface_get_stride(s);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const guchar* p = from + static_cast<std::ptrdiff_t>(y) * stride + x * channels;
            const std::uint32_t a = hasAlpha ? p[3] : 255;
            const std::uint32_t v = a << 24 | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | p[2] * a / 255;
            std::memcpy(to + static_cast<std::ptrdiff_t>(y) * toStride + x * 4, &v, 4);
        }
    }
    cairo_surface_mark_dirty(s);
    return s;
}

}  // namespace

cairo_surface_t* loadImage(const std::string& path) {
    GdkPixbuf* pixbuf = gdk_pixbuf_new_from_file(path.c_str(), nullptr);
    if (!pixbuf) return nullptr;
    cairo_surface_t* s = surfaceFrom(pixbuf);
    g_object_unref(pixbuf);
    return s;
}

Icon iconFromFile(const std::string& path, int size) {
    // Vector icons are rendered at twice the size they are shown at, then scaled down.
    GdkPixbuf* pixbuf = gdk_pixbuf_new_from_file_at_size(path.c_str(), size * 2, size * 2, nullptr);
    if (!pixbuf) return {};
    cairo_surface_t* s = surfaceFrom(pixbuf);
    g_object_unref(pixbuf);
    Icon icon = iconFromImage(s);
    if (s) cairo_surface_destroy(s);
    return icon.at(size);
}

}  // namespace kit
