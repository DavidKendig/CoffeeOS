#include "kit/theme.h"

namespace kit {

const std::vector<Flavor>& flavors() {
    static const std::vector<Flavor> all = {
        {"STEEL", "Steel", 0x666699, 0x9999CC, 0xCCCCFF, 0x666666, 0x999999, 0xCCCCCC},
        {"EMERALD", "Emerald", 0x417D41, 0x84B084, 0xC0DCC0, 0x666666, 0x999999, 0xCBCFCB},
        {"OCHRE", "Ochre", 0x846B42, 0xC0A878, 0xE6DBBC, 0x6B6B5F, 0x9E9E90, 0xD1D1C4},
        {"SLATE", "Slate", 0x51687E, 0x8FA3B8, 0xC6D3E0, 0x63676B, 0x969A9E, 0xC9CDD1},
    };
    return all;
}

const Flavor& flavorById(const std::string& id) {
    for (const Flavor& f : flavors())
        if (id == f.id) return f;
    return flavors().front();
}

namespace {
const Flavor* current = nullptr;
}

const Flavor& theme() { return current ? *current : flavors().front(); }
void setTheme(const Flavor& flavor) { current = &flavorById(flavor.id); }

void bevel(Graphics& g, int x, int y, int w, int h, bool raised) {
    g.setColor(raised ? light() : shadow());
    g.drawLine(x, y, x + w - 1, y);
    g.drawLine(x, y, x, y + h - 1);
    g.setColor(raised ? shadow() : light());
    g.drawLine(x, y + h - 1, x + w - 1, y + h - 1);
    g.drawLine(x + w - 1, y, x + w - 1, y + h - 1);
}

void deepBevel(Graphics& g, const Rect& r, bool raised) {
    const int l = r.x, t = r.y, right = r.right() - 1, b = r.bottom() - 1;
    if (raised) {
        g.setColor(WHITE);
        g.fillRect(l, t, r.w - 1, 2);
        g.fillRect(l, t, 2, r.h - 1);
        g.setColor(darkShadow());
        g.drawLine(l, b, right, b);
        g.drawLine(right, t, right, b);
        g.setColor(mix(shadow(), BLACK, 0.06));
        g.drawLine(l + 1, b - 1, right - 1, b - 1);
        g.drawLine(right - 1, t + 1, right - 1, b - 1);
    } else {
        g.setColor(mix(shadow(), BLACK, 0.06));
        g.drawLine(l, t, right, t);
        g.drawLine(l, t, l, b);
        g.setColor(darkShadow());
        g.drawLine(l + 1, t + 1, right - 1, t + 1);
        g.drawLine(l + 1, t + 1, l + 1, b - 1);
        g.setColor(WHITE);
        g.fillRect(l + 1, b - 1, r.w - 1, 2);
        g.fillRect(right - 1, t + 1, 2, r.h - 1);
    }
}

void flushBorder(Graphics& g, const Rect& r) {
    g.setColor(darkShadow());
    g.drawRect(r.x, r.y, r.w - 2, r.h - 2);
    g.setColor(WHITE);
    g.drawLine(r.x + 1, r.y + 1, r.right() - 3, r.y + 1);
    g.drawLine(r.x + 1, r.y + 1, r.x + 1, r.bottom() - 3);
    g.drawLine(r.x + 1, r.bottom() - 1, r.right() - 1, r.bottom() - 1);
    g.drawLine(r.right() - 1, r.y + 1, r.right() - 1, r.bottom() - 1);
}

void disabledBorder(Graphics& g, const Rect& r) {
    g.setColor(shadow());
    g.drawRect(r.x, r.y, r.w - 1, r.h - 1);
}

void bumps(Graphics& g, const Rect& r, Color light, Color dark) {
    if (r.empty()) return;
    // A 4x4 tile: light at (0,0) and (2,2), dark one pixel down and right of each.
    cairo_surface_t* tile = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 4, 4);
    cairo_t* cr = cairo_create(tile);
    Graphics t(cr);
    t.setColor(light);
    t.fillRect(0, 0, 1, 1);
    t.fillRect(2, 2, 1, 1);
    t.setColor(dark);
    t.fillRect(1, 1, 1, 1);
    t.fillRect(3, 3, 1, 1);
    cairo_destroy(cr);
    cairo_save(g.cr());
    cairo_set_source_surface(g.cr(), tile, r.x, r.y);
    cairo_pattern_set_extend(cairo_get_source(g.cr()), CAIRO_EXTEND_REPEAT);
    cairo_pattern_set_filter(cairo_get_source(g.cr()), CAIRO_FILTER_NEAREST);
    cairo_rectangle(g.cr(), r.x, r.y, r.w, r.h);
    cairo_fill(g.cr());
    cairo_restore(g.cr());
    cairo_surface_destroy(tile);
}

void gripBumps(Graphics& g, int x, int y, int w, int h) {
    for (int row = 0; row < h; row += 4) {
        for (int col = (row / 4) % 2 == 0 ? 0 : 2; col < w; col += 4) {
            g.setColor(light());
            g.fillRect(x + col, y + row, 1, 1);
            g.setColor(shadow());
            g.fillRect(x + col + 1, y + row + 1, 1, 1);
        }
    }
}

void etchedLine(Graphics& g, int x, int y, int length, bool vertical) {
    g.setColor(shadow());
    if (vertical) {
        g.drawLine(x, y, x, y + length);
        g.setColor(light());
        g.drawLine(x + 1, y, x + 1, y + length);
    } else {
        g.drawLine(x, y, x + length, y);
        g.setColor(light());
        g.drawLine(x, y + 1, x + length, y + 1);
    }
}

FrameColors frameColors(bool active, FrameKind kind) {
    const Flavor& t = theme();
    if (!active) return {t.s1, t.s2, BLACK, t.s3, WHITE, t.s1, BLACK};
    switch (kind) {
    case FrameKind::Error:
        return {0x993333, 0xCC6666, BLACK, 0xFF9999, WHITE, 0xCC6666, 0x330000};
    case FrameKind::Question:
        return {0x336633, 0x669966, BLACK, 0x99CC99, WHITE, 0x669966, 0x003300};
    case FrameKind::Warning:
        return {0x996633, 0xCC9966, BLACK, 0xFFCC99, WHITE, 0xCC9966, 0x663300};
    case FrameKind::Normal:
        break;
    }
    return {t.p1, t.p2, BLACK, t.p3, WHITE, t.p1, BLACK};
}

}  // namespace kit
