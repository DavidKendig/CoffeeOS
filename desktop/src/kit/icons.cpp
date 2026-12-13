#include "kit/icons.h"

#include "kit/theme.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string_view>

namespace kit {
namespace {

constexpr Color MANILA{0xE8C46A}, MANILA_DARK{0xC1963C}, PAPER{0xFAFAF4}, INK{0x333333}, GLASS{0x9CC4E4};
constexpr Color YELLOW{0xF2C44C}, PHOSPHOR{0x5CE65C}, ORANGE{0xE8732C};
constexpr double PI = std::numbers::pi;

// Adds SVG path data to the current path (the commands the logo uses, and the rest of the
// straight and cubic ones).
void svgPath(cairo_t* cr, std::string_view d) {
    std::size_t i = 0;
    auto skip = [&] { while (i < d.size() && (std::isspace(static_cast<unsigned char>(d[i])) || d[i] == ',')) i++; };
    auto number = [&] {
        skip();
        std::string n;
        if (i < d.size() && (d[i] == '-' || d[i] == '+')) n += d[i++];
        bool dot = false;
        while (i < d.size() && (std::isdigit(static_cast<unsigned char>(d[i])) || (d[i] == '.' && !dot))) {
            dot |= d[i] == '.';
            n += d[i++];
        }
        // Path data is always written with '.', whatever the locale says.
        double whole = 0, scale = 1;
        bool fraction = false, negative = false;
        for (char c : n) {
            if (c == '-') negative = true;
            else if (c == '.') fraction = true;
            else if (c != '+') {
                whole = whole * 10 + (c - '0');
                if (fraction) scale *= 10;
            }
        }
        return (negative ? -whole : whole) / scale;
    };
    double x = 0, y = 0, startX = 0, startY = 0, controlX = 0, controlY = 0;
    char command = 0, last = 0;
    while (skip(), i < d.size()) {
        if (std::isalpha(static_cast<unsigned char>(d[i]))) command = d[i++];
        else if (command == 'M') command = 'L';
        else if (command == 'm') command = 'l';
        const bool relative = std::islower(static_cast<unsigned char>(command));
        const double ox = relative ? x : 0, oy = relative ? y : 0;
        switch (std::toupper(static_cast<unsigned char>(command))) {
        case 'M':
            x = ox + number();
            y = oy + number();
            cairo_move_to(cr, startX = x, startY = y);
            break;
        case 'L':
            x = ox + number();
            y = oy + number();
            cairo_line_to(cr, x, y);
            break;
        case 'H': cairo_line_to(cr, x = ox + number(), y); break;
        case 'V': cairo_line_to(cr, x, y = oy + number()); break;
        case 'C':
        case 'S': {
            double x1, y1;
            if (std::toupper(static_cast<unsigned char>(command)) == 'C') {
                x1 = ox + number();
                y1 = oy + number();
            } else {
                const bool smooth = std::string_view("CcSs").find(last) != std::string_view::npos;
                x1 = smooth ? 2 * x - controlX : x;
                y1 = smooth ? 2 * y - controlY : y;
            }
            controlX = ox + number();
            controlY = oy + number();
            x = ox + number();
            y = oy + number();
            cairo_curve_to(cr, x1, y1, controlX, controlY, x, y);
            break;
        }
        case 'Z':
            cairo_close_path(cr);
            x = startX;
            y = startY;
            break;
        default: return;
        }
        last = command;
    }
}

// Shapes fill with one colour and are outlined in another, 1.2 units wide.
void outline(Graphics& g, Color fill, Color line = INK, double width = 1.2) {
    g.setColor(fill);
    cairo_fill_preserve(g.cr());
    g.setColor(line);
    cairo_set_line_width(g.cr(), width);
    cairo_stroke(g.cr());
}

void box(Graphics& g, double x, double y, double w, double h) { cairo_rectangle(g.cr(), x, y, w, h); }

void roundBox(Graphics& g, double x, double y, double w, double h, double arc) {
    const double r = arc / 2;
    cairo_new_sub_path(g.cr());
    cairo_arc(g.cr(), x + w - r, y + r, r, -PI / 2, 0);
    cairo_arc(g.cr(), x + w - r, y + h - r, r, 0, PI / 2);
    cairo_arc(g.cr(), x + r, y + h - r, r, PI / 2, PI);
    cairo_arc(g.cr(), x + r, y + r, r, PI, 1.5 * PI);
    cairo_close_path(g.cr());
}

void oval(Graphics& g, double x, double y, double w, double h) {
    cairo_save(g.cr());
    cairo_translate(g.cr(), x + w / 2, y + h / 2);
    cairo_scale(g.cr(), w / 2, h / 2);
    cairo_new_sub_path(g.cr());
    cairo_arc(g.cr(), 0, 0, 1, 0, 2 * PI);
    cairo_close_path(g.cr());
    cairo_restore(g.cr());
}

void polygon(Graphics& g, std::initializer_list<std::pair<double, double>> points, bool close = true) {
    bool first = true;
    for (auto [x, y] : points) {
        if (first) cairo_move_to(g.cr(), x, y);
        else cairo_line_to(g.cr(), x, y);
        first = false;
    }
    if (close) cairo_close_path(g.cr());
}

void stroke(Graphics& g, Color c, double width, bool round = false) {
    g.setColor(c);
    cairo_set_line_width(g.cr(), width);
    cairo_set_line_cap(g.cr(), round ? CAIRO_LINE_CAP_ROUND : CAIRO_LINE_CAP_SQUARE);
    cairo_set_line_join(g.cr(), round ? CAIRO_LINE_JOIN_ROUND : CAIRO_LINE_JOIN_MITER);
    cairo_stroke(g.cr());
}

void line(Graphics& g, double x1, double y1, double x2, double y2) {
    cairo_move_to(g.cr(), x1, y1);
    cairo_line_to(g.cr(), x2, y2);
}

// A circular arc given the way Java gives it: degrees, counter-clockwise from three o'clock.
void arc(Graphics& g, double x, double y, double w, double h, double start, double extent) {
    cairo_save(g.cr());
    cairo_translate(g.cr(), x + w / 2, y + h / 2);
    cairo_scale(g.cr(), w / 2, h / 2);
    cairo_new_sub_path(g.cr());
    cairo_arc_negative(g.cr(), 0, 0, 1, -start * PI / 180, -(start + extent) * PI / 180);
    cairo_restore(g.cr());
}

void page(Graphics& g, std::optional<Color> lines) {
    polygon(g, {{7, 2}, {19, 2}, {25, 8}, {25, 30}, {7, 30}});
    outline(g, PAPER);
    polygon(g, {{19, 2}, {19, 8}, {25, 8}}, false);
    outline(g, 0xDDDDD0);
    if (lines) {
        for (int i = 0; i < 5; i++) line(g, 10, 13 + i * 3, i == 4 ? 17 : 22, 13 + i * 3);
        stroke(g, *lines, 1.6);
    }
}

void playTriangle(Graphics& g, double x, double y, double w, double h) {
    polygon(g, {{x, y}, {x + w, y + h / 2}, {x, y + h}});
}

}  // namespace

namespace icons {

Icon folder(int size) {
    return {size, [](Graphics& g) {
                polygon(g, {{2, 8}, {12, 8}, {15, 11}, {2, 11}});
                outline(g, MANILA_DARK);
                roundBox(g, 2, 10, 28, 18, 3);
                cairo_save(g.cr());
                cairo_clip_preserve(g.cr());
                cairo_new_path(g.cr());
                g.vGradient(0, 10, 32, 18, MANILA, MANILA_DARK);
                cairo_restore(g.cr());
                roundBox(g, 2, 10, 28, 18, 3);
                stroke(g, INK, 1.2);
            }};
}

Icon folderOpen(int size) {
    return {size, [](Graphics& g) {
                polygon(g, {{2, 9}, {12, 9}, {15, 12}, {28, 12}, {28, 27}, {2, 27}});
                outline(g, MANILA_DARK);
                polygon(g, {{5, 27}, {9, 15}, {31, 15}, {27, 27}});
                outline(g, MANILA);
            }};
}

Icon document(int size) {
    return {size, [](Graphics& g) { page(g, STEEL); }};
}

Icon textDocument(int size) {
    return {size, [](Graphics& g) {
                page(g, {});
                g.setColor(BLUE);
                g.setFont({"Serif", BOLD, 13});
                g.drawString("W", 11, 24);
                line(g, 10, 12, 22, 12);
                stroke(g, STEEL, 1.4);
            }};
}

Icon spreadsheet(int size) {
    return {size, [](Graphics& g) {
                page(g, {});
                g.setColor(GREEN);
                for (int r = 0; r < 4; r++)
                    for (int c = 0; c < 3; c++) g.fillRect(9 + c * 5, 12 + r * 4, 4, 3);
            }};
}

Icon presentation(int size) {
    return {size, [](Graphics& g) {
                page(g, {});
                line(g, 10, 9, 16, 9);
                stroke(g, STEEL, 1.4);
                box(g, 9.5, 12, 13, 10);
                outline(g, ORANGE, 0x8F3D12, 1);
                g.setColor(WHITE);
                g.fillRect(12, 17, 2, 3);
                g.fillRect(15, 14, 2, 6);
                g.fillRect(18, 16, 2, 4);
                line(g, 16, 22.6, 16, 25);
                polygon(g, {{12, 27.6}, {16, 24.6}, {20, 27.6}}, false);
                stroke(g, STEEL_DARK, 1.2);
            }};
}

Icon pdf(int size) {
    return {size, [](Graphics& g) {
                page(g, {});
                line(g, 10, 9, 16, 9);
                line(g, 10, 12.5, 22, 12.5);
                line(g, 10, 27, 22, 27);
                stroke(g, STEEL, 1.4);
                // The name on a red band, wider than the page it is wrapped around.
                box(g, 3.5, 15.2, 25, 9);
                outline(g, RED, 0x6E1A12, 1.1);
                g.setColor(WHITE);
                g.setFont({"Dialog", BOLD, 9});
                g.drawString("PDF", 7, 23);
            }};
}

Icon image(int size) {
    return {size, [](Graphics& g) {
                box(g, 3, 6, 26, 20);
                outline(g, GLASS);
                g.setColor(YELLOW);
                oval(g, 7, 9, 6, 6);
                cairo_fill(g.cr());
                polygon(g, {{4, 25}, {13, 15}, {19, 21}, {23, 17}, {28, 25}});
                outline(g, GREEN);
            }};
}

Icon terminal(int size) {
    return {size, [](Graphics& g) {
                roundBox(g, 2, 4, 28, 24, 3);
                outline(g, STEEL_DARK);
                g.setColor(BLACK);
                g.fillRect(4, 8, 24, 18);
                g.setColor(PHOSPHOR);
                g.setFont({"Monospaced", BOLD, 9});
                g.drawString(">_", 6, 18);
            }};
}

Icon calculator(int size) {
    return {size, [](Graphics& g) {
                roundBox(g, 5, 2, 22, 28, 3);
                outline(g, STEEL);
                box(g, 8, 5, 16, 6);
                outline(g, 0xC8E6B4);
                g.setColor(0xDDDDDD);
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 3; c++) g.fillRect(8 + c * 6, 14 + r * 5, 4, 4);
            }};
}

Icon computer(int size) {
    return {size, [](Graphics& g) {
                roundBox(g, 3, 4, 26, 18, 3);
                outline(g, STEEL);
                g.vGradient(6, 7, 20, 12, 0x28508C, 0x6E9ED4);
                box(g, 11, 22, 10, 4);
                outline(g, STEEL_DARK);
                box(g, 7, 26, 18, 3);
                outline(g, STEEL);
            }};
}

Icon trash(int size) {
    return {size, [](Graphics& g) {
                box(g, 9, 3, 14, 3);
                outline(g, STEEL_DARK);
                polygon(g, {{8, 7}, {24, 7}, {22, 29}, {10, 29}});
                outline(g, STEEL);
                line(g, 13, 11, 14, 25);
                line(g, 16, 11, 16, 25);
                line(g, 19, 11, 18, 25);
                stroke(g, STEEL_DARK, 1.3);
            }};
}

Icon paint(int size) {
    return {size, [](Graphics& g) {
                cairo_t* cr = g.cr();
                cairo_move_to(cr, 16, 3);
                cairo_curve_to(cr, 26, 3, 30, 10, 29, 17);
                cairo_curve_to(cr, 28, 23, 21, 20, 20, 24);
                cairo_curve_to(cr, 19, 28, 22, 29, 16, 29);
                cairo_curve_to(cr, 7, 29, 3, 23, 3, 16);
                cairo_curve_to(cr, 3, 8, 8, 3, 16, 3);
                cairo_close_path(cr);
                outline(g, 0xD8B88C);
                const struct { double x, y; Color c; } dots[] = {{9, 9, RED}, {16, 7, BLUE}, {22, 10, GREEN}, {8, 17, YELLOW}};
                for (const auto& dot : dots) {
                    oval(g, dot.x, dot.y, 5, 5);
                    outline(g, dot.c);
                }
            }};
}

Icon settings(int size) {
    return {size, [](Graphics& g) {
                for (int i = 0; i < 8; i++) {
                    const double a = PI * 2 * i / 8;
                    const struct { double r, a; } teeth[] = {{14, a}, {14, a + PI / 16}, {10, a + PI / 16}, {10, a + PI / 8}};
                    for (const auto& p : teeth) cairo_line_to(g.cr(), 16 + std::cos(p.a) * p.r, 16 + std::sin(p.a) * p.r);
                }
                cairo_close_path(g.cr());
                outline(g, STEEL);
                oval(g, 11, 11, 10, 10);
                outline(g, control());
            }};
}

Icon monitor(int size) {
    return {size, [](Graphics& g) {
                roundBox(g, 2, 5, 28, 22, 3);
                outline(g, STEEL_DARK);
                g.setColor(BLACK);
                g.fillRect(5, 8, 22, 16);
                const int ys[] = {20, 14, 18, 11, 16, 9, 13};
                for (int i = 0; i < 6; i++) line(g, 6 + i * 3, ys[i] + 2, 9 + i * 3, ys[i + 1] + 2);
                stroke(g, PHOSPHOR, 1.4);
            }};
}

Icon mine(int size) {
    return {size, [](Graphics& g) {
                line(g, 16, 3, 16, 29);
                line(g, 3, 16, 29, 16);
                line(g, 7, 7, 25, 25);
                line(g, 25, 7, 7, 25);
                stroke(g, INK, 2.4);
                oval(g, 8, 8, 16, 16);
                outline(g, 0x303030);
                g.setColor(WHITE);
                g.fillRect(12, 12, 3, 3);
            }};
}

Icon disk(int size) {
    return {size, [](Graphics& g) {
                box(g, 3, 3, 26, 26);
                outline(g, STEEL);
                box(g, 9, 3, 14, 10);
                outline(g, PAPER);
                g.setColor(STEEL_DARK);
                g.fillRect(18, 5, 3, 6);
                box(g, 7, 17, 18, 12);
                outline(g, PAPER);
            }};
}

Icon newDoc(int size) {
    return {size, [](Graphics& g) {
                page(g, STEEL);
                line(g, 21, 24, 29, 24);
                line(g, 25, 20, 25, 28);
                stroke(g, GREEN, 3);
            }};
}

Icon arrow(int size, int quarterTurns) {
    return {size, [quarterTurns](Graphics& g) {
                cairo_translate(g.cr(), 16, 16);
                cairo_rotate(g.cr(), PI / 2 * quarterTurns);
                cairo_translate(g.cr(), -16, -16);
                polygon(g, {{4, 16}, {14, 6}, {14, 12}, {28, 12}, {28, 20}, {14, 20}, {14, 26}});
                outline(g, STEEL);
            }};
}

Icon refresh(int size) {
    return {size, [](Graphics& g) {
                arc(g, 5, 5, 22, 22, 40, 280);
                g.setColor(GREEN);
                cairo_set_line_cap(g.cr(), CAIRO_LINE_CAP_BUTT);
                cairo_set_line_width(g.cr(), 3.5);
                cairo_stroke(g.cr());
                polygon(g, {{24, 2}, {30, 12}, {18, 12}});
                outline(g, GREEN, darker(GREEN, 0.3));
            }};
}

Icon glyph(int size, const std::string& letter, Color color, int style, bool underlined) {
    return {size, [=](Graphics& g) {
                g.setColor(color);
                g.setFont({"Serif", style, 24});
                const int w = textWidth(g.font(), letter), x = 16 - w / 2;
                g.drawString(letter, x, 24);
                if (underlined) g.fillRect(x - 1, 27, w + 2, 2);
            }};
}

Icon pencil(int size) {
    return {size, [](Graphics& g) {
                polygon(g, {{9, 26}, {21, 5}, {27, 9}, {15, 30}});
                outline(g, YELLOW);
                polygon(g, {{9, 26}, {15, 30}, {6, 31}});
                outline(g, INK);
            }};
}

Icon lineTool(int size) {
    return {size, [](Graphics& g) {
                line(g, 5, 27, 27, 5);
                stroke(g, STEEL_DARK, 2.4, true);
                box(g, 3, 25, 5, 5);
                outline(g, PAPER);
                box(g, 25, 3, 5, 5);
                outline(g, PAPER);
            }};
}

Icon rectangleTool(int size) {
    return {size, [](Graphics& g) {
                box(g, 6, 9, 21, 15);
                stroke(g, STEEL_DARK, 2.2);
            }};
}

Icon ellipseTool(int size) {
    return {size, [](Graphics& g) {
                oval(g, 5, 8, 22, 17);
                stroke(g, STEEL_DARK, 2.2);
            }};
}

Icon fillTool(int size) {
    return {size, [](Graphics& g) {
                polygon(g, {{6, 14}, {16, 5}, {26, 15}, {16, 25}});
                outline(g, STEEL);
                cairo_move_to(g.cr(), 26, 17);
                cairo_curve_to(g.cr(), 30, 22, 30, 28, 26, 30);
                cairo_curve_to(g.cr(), 22, 28, 22, 22, 26, 17);
                cairo_close_path(g.cr());
                outline(g, BLUE);
            }};
}

Icon eraser(int size) {
    return {size, [](Graphics& g) {
                polygon(g, {{4, 22}, {17, 6}, {28, 14}, {15, 29}});
                outline(g, 0xE49C9C);
                line(g, 10, 17, 22, 26);
                stroke(g, INK, 1.2);
            }};
}

Icon logo(int size) {
    return {size, [](Graphics& g) { logo::paint(g, 1, 1, 30); }};
}

Icon power(int size) {
    return {size, [](Graphics& g) {
                arc(g, 6, 8, 20, 20, 120, 300);
                line(g, 16, 4, 16, 15);
                stroke(g, RED, 3.5, true);
            }};
}

Icon lock(int size) {
    return {size, [](Graphics& g) {
                arc(g, 9, 6, 14, 16, 0, 180);
                stroke(g, STEEL_DARK, 3.5, true);
                roundBox(g, 5, 15, 22, 14, 4);
                outline(g, MANILA);
                g.setColor(INK);
                oval(g, 14, 18, 4, 4);
                cairo_fill(g.cr());
                g.fillRect(15, 21, 2, 5);
            }};
}

Icon info(int size) {
    return {size, [](Graphics& g) {
                oval(g, 3, 3, 26, 26);
                outline(g, BLUE);
                g.setColor(WHITE);
                g.setFont({"Serif", BOLD, 20});
                g.drawString("i", 14, 24);
            }};
}

Icon media(int size) {
    return {size, [](Graphics& g) {
                oval(g, 2, 2, 28, 28);
                outline(g, STEEL_DARK);
                arc(g, 6, 6, 20, 20, 55, 110);
                stroke(g, lighter(GLASS, 0.1), 1.4);
                playTriangle(g, 12, 9, 11, 14);
                outline(g, PHOSPHOR);
            }};
}

Icon mediaPlay(int size) {
    return {size, [](Graphics& g) {
                playTriangle(g, 9, 5, 16, 22);
                outline(g, GREEN);
            }};
}

Icon mediaPause(int size) {
    return {size, [](Graphics& g) {
                box(g, 9, 5, 5, 22);
                box(g, 18, 5, 5, 22);
                outline(g, STEEL_DARK);
            }};
}

Icon mediaStop(int size) {
    return {size, [](Graphics& g) {
                box(g, 7, 7, 18, 18);
                outline(g, RED);
            }};
}

Icon mediaPrevious(int size) {
    return {size, [](Graphics& g) {
                box(g, 7, 6, 4, 20);
                outline(g, STEEL_DARK);
                polygon(g, {{26, 6}, {26, 26}, {13, 16}});
                outline(g, STEEL_DARK);
            }};
}

Icon mediaNext(int size) {
    return {size, [](Graphics& g) {
                playTriangle(g, 6, 6, 13, 20);
                outline(g, STEEL_DARK);
                box(g, 21, 6, 4, 20);
                outline(g, STEEL_DARK);
            }};
}

Icon mediaHandover(int size) {
    return {size, [](Graphics& g) {
                box(g, 4, 6, 17, 20);
                outline(g, STEEL_DARK);
                g.setColor(PAPER);
                for (int y = 8; y < 25; y += 5) {
                    g.fillRect(6, y, 3, 3);
                    g.fillRect(16, y, 3, 3);
                }
                g.setColor(lighter(GLASS, 0.05));
                g.fillRect(10, 8, 5, 16);
                line(g, 21, 13, 29, 5);
                stroke(g, GREEN, 2.4, true);
                polygon(g, {{30, 3}, {30, 11}, {22, 3}});
                cairo_fill(g.cr());
            }};
}

Icon network(int size) {
    return {size, [](Graphics& g) {
                polygon(g, {{8, 16}, {8, 24}, {20, 24}}, false);
                stroke(g, INK, 2);
                for (auto [x, y] : {std::pair{2.0, 3.0}, std::pair{16.0, 14.0}}) {
                    roundBox(g, x, y, 14, 11, 2);
                    outline(g, STEEL);
                    g.vGradient(static_cast<int>(x) + 2, static_cast<int>(y) + 2, 10, 7, 0x28508C, 0x6E9ED4);
                }
                box(g, 18, 26, 10, 3);
                outline(g, STEEL);
            }};
}

Icon install(int size) {
    return {size, [](Graphics& g) {
                roundBox(g, 3, 18, 26, 11, 3);
                outline(g, STEEL);
                g.setColor(PHOSPHOR);
                g.fillRect(23, 23, 3, 3);
                polygon(g, {{13, 2}, {19, 2}, {19, 10}, {24, 10}, {16, 19}, {8, 10}, {13, 10}});
                outline(g, GREEN);
            }};
}

Icon lion(int size) {
    return {size, [](Graphics& g) {
                cairo_set_line_join(g.cr(), CAIRO_LINE_JOIN_ROUND);
                // The mane is a shield of points, the face a smaller one inside it.
                polygon(g, {{8, 4}, {12, 4.5}, {16, 2}, {20, 4.5}, {24, 4}, {25.5, 8}, {29.5, 10}, {27.5, 14.5}, {28.5, 19}, {24.5, 21.5}, {22.5, 26}, {16, 30},
                            {9.5, 26}, {7.5, 21.5}, {3.5, 19}, {4.5, 14.5}, {2.5, 10}, {6.5, 8}});
                outline(g, 0xE2571E, 0x6B2408, 1.3);
                polygon(g, {{10, 9}, {16, 7.5}, {22, 9}, {24, 14}, {21.5, 21}, {16, 25.5}, {10.5, 21}, {8, 14}});
                outline(g, 0xFBB05A, 0xA8430F, 1);
                // Brows running into the nose.
                polygon(g, {{9.5, 12.5}, {13.5, 14}, {15, 18.5}}, false);
                polygon(g, {{22.5, 12.5}, {18.5, 14}, {17, 18.5}}, false);
                stroke(g, 0xA8430F, 1.2, true);
                g.setColor(INK);
                oval(g, 11, 14.6, 2.4, 2.6);
                oval(g, 18.6, 14.6, 2.4, 2.6);
                cairo_fill(g.cr());
                oval(g, 12, 18.6, 8, 5.4);
                g.setColor(0xFFF3DF);
                cairo_fill(g.cr());
                polygon(g, {{13.6, 18.2}, {18.4, 18.2}, {16, 21}});
                outline(g, 0x6B2408, 0x6B2408, 0.8);
                line(g, 16, 21, 16, 22.8);
                stroke(g, 0x6B2408, 1);
            }};
}

Icon spark(int size) {
    return {size, [](Graphics& g) {
                roundBox(g, 2.5, 2.5, 27, 27, 9);
                outline(g, 0xF4EDE1);
                // Rays of uneven length, as if drawn by hand.
                const double reach[] = {10.5, 8.6, 10, 9, 10.6, 8.4, 10.2, 9.2, 10.4, 8.6, 10, 8.8};
                for (int i = 0; i < 12; i++) {
                    const double a = i * PI / 6 + 0.13;
                    line(g, 16 + std::cos(a) * 1.5, 16 + std::sin(a) * 1.5, 16 + std::cos(a) * reach[i], 16 + std::sin(a) * reach[i]);
                }
                stroke(g, 0xD2683F, 2.1, true);
            }};
}

Icon knot(int size) {
    return {size, [](Graphics& g) {
                roundBox(g, 2.5, 2.5, 27, 27, 9);
                outline(g, 0x10856A);
                // Six links, each a turn further round, every one hooked over the next.
                cairo_t* cr = g.cr();
                for (int i = 0; i < 6; i++) {
                    cairo_save(cr);
                    cairo_translate(cr, 16, 16);
                    cairo_rotate(cr, i * PI / 3);
                    cairo_move_to(cr, -2.9, 1.7);
                    cairo_line_to(cr, -2.9, -5.4);
                    cairo_curve_to(cr, -2.9, -10.6, 4.6, -10.8, 5.2, -6);
                    cairo_restore(cr);
                }
                stroke(g, WHITE, 1.7, true);
            }};
}

}  // namespace icons

// ---- the logo ----------------------------------------------------------------------------

namespace logo {
namespace {

constexpr double GRID = 128;
constexpr Color CUP{0x0074BD}, STEAM{0xEA2D2E};

const struct {
    Color color;
    const char* path;
} ART[] = {
    {CUP, "M47.617 98.12s-4.767 2.774 3.397 3.71c9.892 1.13 14.947.968 25.845-1.092 0 0 2.871 1.795 6.873 3.351"
          "-24.439 10.47-55.308-.607-36.115-5.969zm-2.988-13.665s-5.348 3.959 2.823 4.805c10.567 1.091 18.91 1.18"
          " 33.354-1.6 0 0 1.993 2.025 5.132 3.131-29.542 8.64-62.446.68-41.309-6.336z"},
    {STEAM, "M69.802 61.271c6.025 6.935-1.58 13.17-1.58 13.17s15.289-7.891 8.269-17.777c-6.559-9.215-11.587-13.792"
            " 15.635-29.58 0 .001-42.731 10.67-22.324 34.187z"},
    {CUP, "M102.123 108.229s3.529 2.91-3.888 5.159c-14.102 4.272-58.706 5.56-71.094.171-4.451-1.938 3.899-4.625"
          " 6.526-5.192 2.739-.593 4.303-.485 4.303-.485-4.953-3.487-32.013 6.85-13.743 9.815 49.821 8.076 90.817"
          "-3.637 77.896-9.468zM49.912 70.294s-22.686 5.389-8.033 7.348c6.188.828 18.518.638 30.011-.326 9.39-.789"
          " 18.813-2.474 18.813-2.474s-3.308 1.419-5.704 3.053c-23.042 6.061-67.544 3.238-54.731-2.958 10.832-5.239"
          " 19.644-4.643 19.644-4.643zm40.697 22.747c23.421-12.167 12.591-23.86 5.032-22.285-1.848.385-2.677.72"
          "-2.677.72s.688-1.079 2-1.543c14.953-5.255 26.451 15.503-4.823 23.725 0-.002.359-.327.468-.617z"},
    {STEAM, "M76.491 1.587S89.459 14.563 64.188 34.51c-20.266 16.006-4.621 25.13-.007 35.559-11.831-10.673-20.509"
            "-20.07-14.688-28.815C58.041 28.42 81.722 22.195 76.491 1.587z"},
    {CUP, "M52.214 126.021c22.476 1.437 57-.8 57.817-11.436 0 0-1.571 4.032-18.577 7.231-19.186 3.612-42.854"
          " 3.191-56.887.874 0 .001 2.875 2.381 17.647 3.331z"},
};

struct Box {
    double x, y, w, h;
};

const Box& artBox() {
    static const Box box = [] {
        cairo_surface_t* s = cairo_recording_surface_create(CAIRO_CONTENT_ALPHA, nullptr);
        cairo_t* cr = cairo_create(s);
        for (const auto& shape : ART) svgPath(cr, shape.path);
        double x1, y1, x2, y2;
        cairo_fill_extents(cr, &x1, &y1, &x2, &y2);
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        return Box{x1, y1, x2 - x1, y2 - y1};
    }();
    return box;
}

}  // namespace

double width(double size) { return artBox().w / GRID * size; }
double height(double size) { return artBox().h / GRID * size; }

void paint(Graphics& g, double x, double y, double size, std::optional<Color> tint, double opacity) {
    Graphics::Saved saved(g);
    if (opacity < 1) cairo_push_group(g.cr());
    cairo_save(g.cr());
    g.translate(x, y);
    g.scale(size / GRID);
    for (const auto& shape : ART) {
        svgPath(g.cr(), shape.path);
        g.setColor(tint.value_or(shape.color));
        cairo_fill(g.cr());
    }
    cairo_restore(g.cr());
    if (opacity < 1) {
        cairo_pop_group_to_source(g.cr());
        cairo_paint_with_alpha(g.cr(), opacity);
    }
}

void paintAt(Graphics& g, double x, double y, double size, std::optional<Color> tint, double opacity) {
    paint(g, x - artBox().x / GRID * size, y - artBox().y / GRID * size, size, tint, opacity);
}

}  // namespace logo
}  // namespace kit
