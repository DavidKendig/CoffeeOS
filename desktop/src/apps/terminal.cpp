// Terminal: the user's shell on a pseudo-terminal, with libvterm interpreting what it prints.
#include "apps/apps.h"
#include "core/version.h"
#include "shell/programs.h"

#include <pty.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vterm.h>

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <map>

using namespace kit;

namespace {

constexpr Color SCREEN{0x101410}, PHOSPHOR{0x7CE87C};
constexpr std::size_t SCROLLBACK = 5000;
constexpr int PAD = 6;

// The sixteen ANSI colours, tuned to sit with the green.
constexpr std::uint32_t ANSI[16] = {0x1C221C, 0xE05A4C, 0x5CC85C, 0xD8B848, 0x6A9CE0, 0xC07CD0, 0x56C0B8, 0xC8D0C8,
                                    0x5A665A, 0xFF7C6C, 0x7CE87C, 0xF2D468, 0x8CB8F4, 0xDCA0EC, 0x7CE0D8, 0xFFFFFF};

std::string utf8(const std::uint32_t* chars) {
    std::string s;
    for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && chars[i]; i++) {
        const std::uint32_t c = chars[i];
        if (c < 0x80) s += static_cast<char>(c);
        else if (c < 0x800) s += {static_cast<char>(0xC0 | c >> 6), static_cast<char>(0x80 | (c & 63))};
        else if (c < 0x10000) s += {static_cast<char>(0xE0 | c >> 12), static_cast<char>(0x80 | (c >> 6 & 63)), static_cast<char>(0x80 | (c & 63))};
        else if (c < 0x110000) s += {static_cast<char>(0xF0 | c >> 18), static_cast<char>(0x80 | (c >> 12 & 63)), static_cast<char>(0x80 | (c >> 6 & 63)), static_cast<char>(0x80 | (c & 63))};
    }
    return s;
}

class Screen : public Component {
public:
    std::function<void(bool failed)> onExit;
    std::function<void(const std::string&)> onTitle;
    std::function<void()> onScroll;

    Screen() : blink_(530, [this] {
          cursorOn_ = !cursorOn_;
          repaintLine(cursor_.row);
      }) {
        focusable = true;
        kit::Component::cursor = Cursor::Text;
        const cairo_matrix_t size{13, 0, 0, 13, 0, 0}, plain{1, 0, 0, 1, 0, 0};
        cairo_font_options_t* options = cairo_font_options_create();
        cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
        cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_SLIGHT);
        for (int style = 0; style < 4; style++) {
            cairo_font_face_t* face = cairo_toy_font_face_create(
                resolveFamily("Monospaced").c_str(), style & ITALIC ? CAIRO_FONT_SLANT_ITALIC : CAIRO_FONT_SLANT_NORMAL,
                style & BOLD ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
            fonts_[style] = cairo_scaled_font_create(face, &size, &plain, options);
            cairo_font_face_destroy(face);
        }
        cairo_font_options_destroy(options);
        cw_ = textWidth(FONT, "M");
        ch_ = metrics(FONT).height() + 1;

        vt_ = vterm_new(rows_, columns_);
        vterm_set_utf8(vt_, 1);
        vterm_output_set_callback(vt_, [](const char* s, size_t n, void* self) { static_cast<Screen*>(self)->send(s, n); }, this);
        screen_ = vterm_obtain_screen(vt_);
        static const VTermScreenCallbacks callbacks = [] {
            VTermScreenCallbacks c{};
            c.damage = [](VTermRect r, void* self) {
                for (int row = r.start_row; row < r.end_row; row++) static_cast<Screen*>(self)->repaintLine(row);
                return 1;
            };
            c.movecursor = [](VTermPos to, VTermPos from, int, void* self) {
                auto* s = static_cast<Screen*>(self);
                s->cursor_ = to;
                s->cursorOn_ = true;
                s->repaintLine(from.row);
                s->repaintLine(to.row);
                return 1;
            };
            c.settermprop = [](VTermProp p, VTermValue* v, void* self) { return static_cast<Screen*>(self)->property(p, *v); };
            c.bell = [](void*) {
                App::get().beep();
                return 1;
            };
            c.sb_pushline = [](int n, const VTermScreenCell* cells, void* self) { return static_cast<Screen*>(self)->keep(n, cells); };
            c.sb_popline = [](int n, VTermScreenCell* cells, void* self) { return static_cast<Screen*>(self)->giveBack(n, cells); };
            c.sb_clear = [](void* self) {
                static_cast<Screen*>(self)->history_.clear();
                return 1;
            };
            return c;
        }();
        vterm_screen_set_callbacks(screen_, &callbacks, this);
        vterm_screen_enable_altscreen(screen_, 1);
        VTermState* state = vterm_obtain_state(vt_);
        VTermColor fg = color(PHOSPHOR), bg = color(SCREEN);
        vterm_state_set_default_colors(state, &fg, &bg);
        for (int i = 0; i < 16; i++) {
            VTermColor c = color(ANSI[i]);
            vterm_state_set_palette_color(state, i, &c);
        }
        vterm_screen_reset(screen_, 1);
        blink_.start();
    }

    ~Screen() override {
        stop();
        vterm_free(vt_);
        for (cairo_scaled_font_t* f : fonts_) cairo_scaled_font_destroy(f);
    }

    void start(const std::vector<std::string>& command, const std::string& directory) {
        winsize size{static_cast<unsigned short>(rows_), static_cast<unsigned short>(columns_), 0, 0};
        child_ = forkpty(&pty_, nullptr, nullptr, &size);
        if (child_ == 0) {
            setenv("TERM", "xterm-256color", 1);
            setenv("COLORTERM", "truecolor", 1);
            if (chdir(directory.c_str()) != 0) (void)!chdir("/");
            std::vector<char*> argv;
            for (const std::string& a : command) argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);
            execvp(argv[0], argv.data());
            dprintf(2, "Could not start %s.\r\n", argv[0]);
            sleep(3);
            _exit(127);
        }
        if (child_ < 0) {
            show("Could not start a shell.\r\n");
            return;
        }
        App::get().addSource({pty_, [this] { receive(); }, nullptr});
    }

    void show(const std::string& text) { vterm_input_write(vt_, text.data(), text.size()); }

    pid_t child() const { return child_; }
    bool busy() const { return pty_ >= 0 && child_ > 0 && tcgetpgrp(pty_) != child_; }

    // ---- scrolling back: 0 is the live screen, n is n lines up
    int historySize() const { return static_cast<int>(history_.size()); }
    int rows() const { return rows_; }
    int back() const { return back_; }
    void setBack(int n) {
        n = std::clamp(n, 0, historySize());
        if (n == back_) return;
        back_ = n;
        repaint();
        if (onScroll) onScroll();
    }

    std::string selection() const {
        if (!selecting()) return {};
        const auto [from, to] = ordered();
        std::string out;
        for (int line = from.line; line <= to.line; line++) {
            std::string text;
            const int last = line == to.line ? to.column : columns_;
            for (int c = line == from.line ? from.column : 0; c < last; c++) {
                const VTermScreenCell cell = at(line, c);
                if (cell.chars[0] == static_cast<std::uint32_t>(-1)) continue;  // right half of a wide character
                text += cell.chars[0] ? utf8(cell.chars) : " ";
            }
            while (!text.empty() && text.back() == ' ') text.pop_back();
            out += text;
            if (line < to.line) out += "\n";
        }
        return out;
    }
    void copy() {
        if (selecting()) App::get().setClipboard(selection());
    }
    void paste() {
        std::string text = App::get().clipboard();
        std::string clean;
        for (const char c : text)
            if (c == '\n') clean += '\r';
            else if (static_cast<unsigned char>(c) >= 0x20 || c == '\t') clean += c;  // no escapes: a paste only types
        vterm_keyboard_start_paste(vt_);
        send(clean.data(), clean.size());
        vterm_keyboard_end_paste(vt_);
    }
    void clear() {
        history_.clear();
        setBack(0);
        if (onScroll) onScroll();
        send("\x0c", 1);
    }

    void layoutTree() override {
        const int c = std::max(10, (width() - 2 * PAD) / cw_), r = std::max(2, (height() - 2 * PAD) / ch_);
        if (c == columns_ && r == rows_) return;
        columns_ = c;
        rows_ = r;
        vterm_set_size(vt_, r, c);
        const winsize size{static_cast<unsigned short>(r), static_cast<unsigned short>(c), 0, 0};
        if (pty_ >= 0) ioctl(pty_, TIOCSWINSZ, &size);
        clearSelection();
        if (onScroll) onScroll();
        repaint();
    }

    void paint(Graphics& g) override {
        double x1, y1, x2, y2;
        cairo_clip_extents(g.cr(), &x1, &y1, &x2, &y2);
        g.setColor(SCREEN);
        g.fillRect(x1, y1, x2 - x1, y2 - y1);
        const int first = std::max(0, (static_cast<int>(y1) - PAD) / ch_);
        for (int row = first; row < rows_ && PAD + row * ch_ < y2; row++) paintRow(g, row);
    }

    void mousePressed(MouseEvent& e) override {
        const Spot s = spotAt(e);
        if (mouse_ && !(e.mods & SHIFT)) {
            report(e, true);
            return;
        }
        if (e.button == 2) {
            paste();
        } else if (e.button == 3) {
            if (Window* w = window()) w->release();
            MenuItem copyItem = item("Copy", [this] { copy(); }, "Ctrl+Shift+C", selecting());
            popupMenu({copyItem, item("Paste", [this] { paste(); }, "Ctrl+Shift+V"), separator(), item("Clear", [this] { clear(); })}, e.root);
        } else if (e.button == 1) {
            anchor_ = end_ = s;
            if (e.clicks == 2) {
                auto word = [&](int c) {
                    const std::uint32_t ch = at(s.line, c).chars[0];
                    return ch > ' ' && std::string("()[]{}<>'\"|;,").find(static_cast<char>(ch < 128 ? ch : 'a')) == std::string::npos;
                };
                while (anchor_.column > 0 && word(anchor_.column - 1)) anchor_.column--;
                while (end_.column < columns_ && word(end_.column)) end_.column++;
            } else if (e.clicks == 3) {
                anchor_.column = 0;
                end_.column = columns_;
            }
            repaint();
        }
    }
    void mouseDragged(MouseEvent& e) override {
        if (mouse_ && !(e.mods & SHIFT)) {
            if (mouse_ >= VTERM_PROP_MOUSE_DRAG) vterm_mouse_move(vt_, rowAt(e.y), columnAt(e.x), VTERM_MOD_NONE);
            return;
        }
        if (e.button != 1) return;
        end_ = spotAt(e);
        repaint();
    }
    void mouseReleased(MouseEvent& e) override {
        if (mouse_ && !(e.mods & SHIFT)) report(e, false);
    }
    bool mouseWheel(int, int dy, int mods) override {
        if (!dy) return false;
        if (mouse_ && !(mods & SHIFT)) {
            for (const bool pressed : {true, false}) vterm_mouse_button(vt_, dy < 0 ? 4 : 5, pressed, VTERM_MOD_NONE);
        } else if (alternate_) {
            for (int i = 0; i < 3; i++) vterm_keyboard_key(vt_, dy < 0 ? VTERM_KEY_UP : VTERM_KEY_DOWN, VTERM_MOD_NONE);
        } else {
            setBack(back_ - dy * 3);
        }
        return true;
    }

    void keyPressed(KeyEvent& e) override {
        e.consumed = true;
        const bool both = (e.mods & (CTRL | SHIFT)) == (CTRL | SHIFT);
        if (both && (e.sym == XK_C || e.sym == XK_c)) return copy();
        if (both && (e.sym == XK_V || e.sym == XK_v)) return paste();
        if ((e.mods & SHIFT) && e.sym == XK_Insert) return paste();
        if ((e.mods & SHIFT) && e.sym == XK_Page_Up) return setBack(back_ + rows_ - 1);
        if ((e.mods & SHIFT) && e.sym == XK_Page_Down) return setBack(back_ - rows_ + 1);
        const auto mods = static_cast<VTermModifier>((e.mods & SHIFT ? VTERM_MOD_SHIFT : 0) | (e.mods & ALT ? VTERM_MOD_ALT : 0) |
                                                     (e.mods & CTRL ? VTERM_MOD_CTRL : 0));
        static const std::map<KeySym, VTermKey> keys = {
            {XK_Return, VTERM_KEY_ENTER}, {XK_KP_Enter, VTERM_KEY_ENTER}, {XK_Tab, VTERM_KEY_TAB}, {XK_ISO_Left_Tab, VTERM_KEY_TAB},
            {XK_BackSpace, VTERM_KEY_BACKSPACE}, {XK_Escape, VTERM_KEY_ESCAPE}, {XK_Up, VTERM_KEY_UP}, {XK_Down, VTERM_KEY_DOWN},
            {XK_Left, VTERM_KEY_LEFT}, {XK_Right, VTERM_KEY_RIGHT}, {XK_Insert, VTERM_KEY_INS}, {XK_Delete, VTERM_KEY_DEL},
            {XK_Home, VTERM_KEY_HOME}, {XK_End, VTERM_KEY_END}, {XK_Page_Up, VTERM_KEY_PAGEUP}, {XK_Page_Down, VTERM_KEY_PAGEDOWN},
            {XK_KP_Home, VTERM_KEY_HOME}, {XK_KP_End, VTERM_KEY_END}, {XK_KP_Up, VTERM_KEY_UP}, {XK_KP_Down, VTERM_KEY_DOWN},
            {XK_KP_Left, VTERM_KEY_LEFT}, {XK_KP_Right, VTERM_KEY_RIGHT}, {XK_KP_Page_Up, VTERM_KEY_PAGEUP},
            {XK_KP_Page_Down, VTERM_KEY_PAGEDOWN}, {XK_KP_Delete, VTERM_KEY_DEL}, {XK_KP_Insert, VTERM_KEY_INS},
        };
        if (const auto k = keys.find(e.sym); k != keys.end()) {
            // BackSpace sends DEL on its own; with Ctrl, programs expect ^H.
            vterm_keyboard_key(vt_, k->second, k->second == VTERM_KEY_BACKSPACE ? VTERM_MOD_NONE : mods);
        } else if (e.sym >= XK_F1 && e.sym <= XK_F12) {
            vterm_keyboard_key(vt_, static_cast<VTermKey>(VTERM_KEY_FUNCTION(static_cast<int>(e.sym - XK_F1) + 1)), mods);
        } else if (!e.text.empty()) {
            // With Ctrl held, the text is already the control character.
            if (e.mods & ALT) send("\x1b", 1);
            send(e.text.data(), e.text.size());
        } else {
            e.consumed = e.sym == NoSymbol;
            return;
        }
        clearSelection();
        setBack(0);
        cursorOn_ = true;
    }

private:
    inline static const Font FONT{"Monospaced", PLAIN, 13};
    struct Spot {
        int line = 0, column = 0;  // lines count from the oldest one kept
        bool operator==(const Spot&) const = default;
        bool operator<(const Spot& o) const { return line != o.line ? line < o.line : column < o.column; }
    };

    static VTermColor color(Color c) {
        VTermColor v;
        vterm_color_rgb(&v, c.r, c.g, c.b);
        return v;
    }

    void stop() {
        if (pty_ >= 0) {
            App::get().removeSource(pty_);
            close(pty_);
            pty_ = -1;
        }
        if (child_ > 0) {
            kill(-child_, SIGHUP);
            kill(child_, SIGHUP);
            waitpid(child_, nullptr, WNOHANG);
            child_ = -1;
        }
    }

    void receive() {
        char data[65536];
        const ssize_t n = ::read(pty_, data, sizeof data);
        if (n > 0) {
            vterm_input_write(vt_, data, static_cast<std::size_t>(n));
            vterm_screen_flush_damage(screen_);
        } else if (n == 0 || errno != EINTR) {
            // The program lets go of the terminal a moment before it is gone.
            int status = 0;
            for (int i = 0; i < 20 && child_ > 0; i++) {
                if (waitpid(child_, &status, WNOHANG) == child_) child_ = -1;
                else usleep(10000);
            }
            stop();
            if (onExit) onExit(status != 0);
        }
    }

    void send(const char* text, std::size_t n) {
        while (pty_ >= 0 && n > 0) {
            const ssize_t sent = ::write(pty_, text, n);
            if (sent < 0 && errno == EINTR) continue;
            if (sent <= 0) return;
            text += sent;
            n -= static_cast<std::size_t>(sent);
        }
    }

    int property(VTermProp p, const VTermValue& v) {
        switch (p) {
        case VTERM_PROP_CURSORVISIBLE: cursorVisible_ = v.boolean; break;
        case VTERM_PROP_ALTSCREEN: alternate_ = v.boolean; break;
        case VTERM_PROP_MOUSE: mouse_ = v.number; break;
        case VTERM_PROP_TITLE:
            if (v.string.initial) title_.clear();
            title_.append(v.string.str, v.string.len);
            if (v.string.final && onTitle) onTitle(title_);
            break;
        default: return 0;
        }
        repaintLine(cursor_.row);
        return 1;
    }

    int keep(int n, const VTermScreenCell* cells) {
        history_.emplace_back(cells, cells + n);
        if (history_.size() > SCROLLBACK) {
            history_.pop_front();
            if (selecting()) clearSelection();
        } else if (back_ > 0) {
            back_++;  // what is being read stays still
        }
        if (onScroll) onScroll();
        return 1;
    }
    int giveBack(int n, VTermScreenCell* cells) {
        if (history_.empty()) return 0;
        const auto& line = history_.back();
        for (int i = 0; i < n; i++) {
            if (i < static_cast<int>(line.size())) cells[i] = line[static_cast<std::size_t>(i)];
            else {
                cells[i] = {};
                cells[i].width = 1;
                cells[i].fg = color(PHOSPHOR);
                cells[i].bg = color(SCREEN);
            }
        }
        history_.pop_back();
        if (onScroll) onScroll();
        return 1;
    }

    VTermScreenCell at(int line, int column) const {
        VTermScreenCell cell{};
        cell.width = 1;
        if (line < historySize()) {
            const auto& kept = history_[static_cast<std::size_t>(line)];
            if (column < static_cast<int>(kept.size())) return kept[static_cast<std::size_t>(column)];
            cell.fg = color(PHOSPHOR);
            cell.bg = color(SCREEN);
            return cell;
        }
        vterm_screen_get_cell(screen_, {line - historySize(), column}, &cell);
        return cell;
    }

    int rowAt(int y) const { return std::clamp((y - PAD) / ch_, 0, rows_ - 1); }
    int columnAt(int x) const { return std::clamp((x - PAD) / cw_, 0, columns_ - 1); }
    Spot spotAt(const MouseEvent& e) const {
        return {historySize() - back_ + rowAt(e.y), std::clamp((e.x - PAD + cw_ / 2) / cw_, 0, columns_)};
    }
    void report(const MouseEvent& e, bool pressed) {
        vterm_mouse_move(vt_, rowAt(e.y), columnAt(e.x), VTERM_MOD_NONE);
        vterm_mouse_button(vt_, e.button, pressed, VTERM_MOD_NONE);
    }

    bool selecting() const { return !(anchor_ == end_); }
    std::pair<Spot, Spot> ordered() const { return end_ < anchor_ ? std::pair{end_, anchor_} : std::pair{anchor_, end_}; }
    void clearSelection() {
        if (!selecting()) return;
        anchor_ = end_ = {};
        repaint();
    }

    void repaintLine(int row) {
        if (back_ > 0) repaint();
        else repaint({0, PAD + row * ch_, width(), ch_});
    }

    Color shown(VTermColor c) const {
        vterm_screen_convert_color_to_rgb(screen_, &c);
        return {c.rgb.red, c.rgb.green, c.rgb.blue};
    }

    void paintRow(Graphics& g, int row) {
        const int line = historySize() - back_ + row, y = PAD + row * ch_;
        const int base = y + metrics(FONT).ascent;
        const auto [from, to] = ordered();
        const bool cursorHere = cursorVisible_ && back_ == 0 && row == cursor_.row;
        for (int c = 0; c < columns_; c++) {
            const VTermScreenCell cell = at(line, c);
            if (cell.chars[0] == static_cast<std::uint32_t>(-1)) continue;
            const int x = PAD + c * cw_, w = cw_ * std::max(1, static_cast<int>(cell.width));
            Color fg = shown(cell.fg), bg = shown(cell.bg);
            if (cell.attrs.reverse) std::swap(fg, bg);
            if (cell.attrs.bold && fg == PHOSPHOR) fg = lighter(PHOSPHOR, 0.35);
            const Spot here{line, c};
            if (selecting() && !(here < from) && here < to) std::swap(fg, bg);
            const bool block = cursorHere && c == cursor_.col && focused() && cursorOn_;
            if (block) {
                bg = PHOSPHOR;
                fg = SCREEN;
            }
            if (!(bg == SCREEN)) {
                g.setColor(bg);
                g.fillRect(x, y, w, ch_);
            }
            if (cursorHere && c == cursor_.col && !focused()) {
                g.setColor(PHOSPHOR);
                g.drawRect(x, y, w - 1, ch_ - 1);
            }
            g.setColor(fg);
            if (cell.attrs.underline) g.fillRect(x, base + 1, w, 1);
            if (cell.attrs.strike) g.fillRect(x, base - 4, w, 1);
            if (cell.chars[0] > ' ' && !cell.attrs.conceal)
                paintCharacter(g, cell, (cell.attrs.bold ? BOLD : 0) | (cell.attrs.italic ? ITALIC : 0), x, base);
        }
    }

    void paintCharacter(Graphics& g, const VTermScreenCell& cell, int style, int x, int base) {
        const auto [known, fresh] = glyphs_.try_emplace({cell.chars[0], style}, 0UL);
        if (fresh) {
            cairo_glyph_t* found = nullptr;
            int n = 0;
            const std::string text = utf8(cell.chars);
            if (cairo_scaled_font_text_to_glyphs(fonts_[style], 0, 0, text.data(), static_cast<int>(text.size()), &found, &n, nullptr, nullptr, nullptr) == CAIRO_STATUS_SUCCESS && n == 1)
                known->second = found[0].index;
            cairo_glyph_free(found);
        }
        if (known->second && !cell.chars[1]) {
            const cairo_glyph_t glyph{known->second, static_cast<double>(x), static_cast<double>(base)};
            cairo_set_scaled_font(g.cr(), fonts_[style]);
            cairo_show_glyphs(g.cr(), &glyph, 1);
        } else {
            // Not in this font, or built from several characters: let Pango find one that has it.
            g.setFont({"Monospaced", style, 13});
            g.drawString(utf8(cell.chars), x, base);
        }
    }

    VTerm* vt_;
    VTermScreen* screen_;
    cairo_scaled_font_t* fonts_[4];
    std::map<std::pair<std::uint32_t, int>, unsigned long> glyphs_;
    int cw_, ch_, rows_ = 24, columns_ = 80;
    std::deque<std::vector<VTermScreenCell>> history_;
    int back_ = 0;
    VTermPos cursor_{0, 0};
    bool cursorVisible_ = true, cursorOn_ = true, alternate_ = false;
    int mouse_ = 0;
    std::string title_;
    Spot anchor_, end_;
    int pty_ = -1;
    pid_t child_ = -1;
    Timer blink_;
};

// The screen and its scrollbar.
class Console : public Component {
public:
    Console() {
        screen = add(new Screen());
        bar_ = add(new ScrollBar(true, [this] { screen->setBack(screen->historySize() - bar_->value()); }));
        bar_->unit = 1;
        screen->onScroll = [this] {
            bar_->setRange(screen->historySize() + screen->rows(), screen->rows());
            bar_->setValue(screen->historySize() - screen->back());
        };
        border = compound(loweredBevel(), emptyBorder(1, 1, 1, 1));
    }
    void layoutTree() override {
        const Rect r = inner();
        screen->setBounds({r.x, r.y, r.w - 16, r.h});
        bar_->setBounds({r.right() - 16, r.y, 16, r.h});
        Component::layoutTree();
    }
    Screen* screen;

private:
    ScrollBar* bar_;
};

class TerminalApp : public AppWindow {
public:
    // Arguments: [folder], or [--as program] -e command...
    explicit TerminalApp(std::vector<std::string> arguments)
        : AppWindow("Terminal", icons::terminal(16), {680, 430}), follow_(700, [this] { followDirectory(); }) {
        const Program* owner = nullptr;
        if (arguments.size() > 2 && arguments[0] == "--as") {
            owner = findProgram(arguments[1]);
            arguments.erase(arguments.begin(), arguments.begin() + 2);
        }
        auto* console = setBody(new Console());
        screen_ = console->screen;
        setFocus(screen_);
        screen_->onExit = [this](bool) { closed = true; };
        std::string folder = files::home();
        std::vector<std::string> command;
        if (arguments.size() > 1 && arguments[0] == "-e") {
            command.assign(arguments.begin() + 1, arguments.end());
            const std::string name = owner ? owner->name : files::name(command[0]);
            setTitle(name + " - Terminal");
            if (owner) {
                setIcon(owner->icon());
                setSize(860, 560);
            } else {
                screen_->onTitle = [this](const std::string& t) { setTitle(t.empty() ? "Terminal" : t + " - Terminal"); };
            }
            // A program that can't start says why: leave that on the screen.
            screen_->onExit = [this, name, began = std::time(nullptr)](bool failed) {
                if (failed && std::time(nullptr) - began < 5) screen_->show("\r\n[" + name + " has ended. Close this window when you have read this.]\r\n");
                else closed = true;
            };
        } else {
            if (!arguments.empty() && files::isDirectory(arguments[0])) folder = files::normalize(arguments[0]);
            const char* shell = std::getenv("SHELL");
            command = {shell && *shell ? shell : "/bin/bash", "-l"};
            std::string banner = std::string(version::NAME) + " Terminal " + version::NUMBER + "   (type 'coffeeos' for commands)\r\n\r\n";
            try {
                for (const char c : files::read("/etc/motd")) banner += c == '\n' ? "\r\n" : std::string(1, c);
                banner += "\r\n";
            } catch (const std::runtime_error&) {
                // No message today.
            }
            screen_->show(banner);
            follow_.start();
        }
        status(folder);
        command_ = std::move(command);
        folder_ = folder;
        // Started once the window has its size, so the shell's first prompt is laid out right.
        App::get().later([this] {
            screen_->start(command_, folder_);
            followDirectory();
        });
    }

protected:
    void closeRequested() override {
        if (screen_->busy() && ask(this, "Terminal", "A program is still running in this terminal.\nEnd it and close the window?", {"Close", "Cancel"}, Tone::Warning, 1) != 0) return;
        closed = true;
    }

private:
    // The title and status bar name the shell's current folder.
    void followDirectory() {
        if (!follow_.running() || screen_->child() <= 0) return;
        char path[4096];
        const ssize_t n = readlink(("/proc/" + std::to_string(screen_->child()) + "/cwd").c_str(), path, sizeof path);
        if (n <= 0) return;
        const std::string folder(path, static_cast<std::size_t>(n));
        status(folder);
        setTitle(files::name(folder) + " - Terminal");
    }

    Screen* screen_;
    std::vector<std::string> command_;
    std::string folder_;
    Timer follow_;
};

}  // namespace

std::unique_ptr<AppWindow> makeTerminal(const std::vector<std::string>& arguments) { return std::make_unique<TerminalApp>(arguments); }
