#include "kit/menu.h"

#include "kit/app.h"

#include "kit/x11.h"

#include <algorithm>

namespace kit {

namespace {

class MenuList;

// The chain of open menus, outermost first.
struct Tracker {
    std::vector<std::unique_ptr<Window>> windows;
    std::vector<MenuList*> lists;
    std::function<void()> chosen;
    bool done = false;
    Point openedAt;
    bool moved = false;
};
Tracker* tracker = nullptr;

constexpr int ROW = 21, SEPARATOR = 4;

std::string shownAccelerator(const std::string& a) {
    // Metal joins modifiers with '+' and the key with '-': Ctrl+Shift-S.
    const std::size_t last = a.rfind('+');
    return last == std::string::npos ? a : a.substr(0, last) + "-" + a.substr(last + 1);
}

class MenuList : public Component {
public:
    MenuList(const Menu& menu, const PopupStyle& style, int depth) : menu_(menu), style_(style), depth_(depth) {
        border.insets = {2, 2 + style.stripe + (style.stripe ? 1 : 0), 2, 2};
        for (const MenuItem& m : menu_) {
            icons_ |= static_cast<bool>(m.icon);
            checks_ |= m.checked.has_value();
            accelerators_ = std::max(accelerators_, textWidth(SMALL_FONT, shownAccelerator(m.accelerator)));
            arrows_ |= !m.submenu.empty();
        }
        hot = style.highlighted;
    }

    Size preferredSize() const override {
        int w = 0, h = 0;
        for (const MenuItem& m : menu_) {
            w = std::max(w, textWidth(CONTROL_FONT, m.text));
            h += m.separator ? SEPARATOR : ROW;
        }
        w += textX() + 8 + (accelerators_ ? accelerators_ + 24 : 0) + (arrows_ ? 14 : 0);
        return {std::max(style_.minWidth, w + border.insets.left + border.insets.right),
                h + border.insets.top + border.insets.bottom};
    }

    void paint(Graphics& g) override {
        // Two-tone edge: dark outside, light tucked inside on the top and left.
        g.setColor(accent());
        g.drawRect(0, 0, width() - 1, height() - 1);
        g.setColor(WHITE);
        g.drawLine(1, 1, width() - 2, 1);
        g.drawLine(1, 1, 1, height() - 2);
        if (style_.paintStripe) {
            Graphics::Saved saved(g);
            style_.paintStripe(g, style_.stripe, height());
        }
        for (int i = 0; i < static_cast<int>(menu_.size()); i++) {
            const MenuItem& m = menu_[static_cast<std::size_t>(i)];
            const Rect r = rowOf(i);
            if (m.separator) {
                g.setColor(accent());
                g.drawLine(r.x, r.y + 1, r.right() - 1, r.y + 1);
                g.setColor(WHITE);
                g.drawLine(r.x, r.y + 2, r.right() - 1, r.y + 2);
                continue;
            }
            if (i == hot && m.enabled) {
                g.setColor(theme().p2);
                g.fillRect(r);
            }
            const int x = r.x, base = r.y + 15;
            if (m.checked && *m.checked) {
                g.setColor(BLACK);
                g.drawPixels({"       X", "      XX", "XX   XX ", "XX  XX  ", "XX XX   ", "XXXX    ", "XXX     "}, x + 5, r.y + 7,
                             [](char) { return BLACK; });
            }
            if (m.icon) m.icon.at(16).paint(g, x + 5 + (checks_ ? 14 : 0), r.y + 2);
            g.setFont(CONTROL_FONT);
            g.setColor(m.enabled ? BLACK : shadow());
            g.drawString(m.text, x + textX(), base);
            if (!m.accelerator.empty()) {
                const std::string a = shownAccelerator(m.accelerator);
                g.setFont(SMALL_FONT);
                g.setColor(i == hot ? BLACK : m.enabled ? accent() : shadow());
                g.drawString(a, r.right() - 8 - accelerators_, base);
            }
            if (!m.submenu.empty()) {
                g.setColor(BLACK);
                for (int k = 0; k < 4; k++) g.fillRect(r.right() - 12 + k, r.y + 7 + k, 1, 7 - 2 * k);
            }
        }
    }

    Rect rowOf(int index) const {
        int y = border.insets.top;
        for (int i = 0; i < index; i++) y += menu_[static_cast<std::size_t>(i)].separator ? SEPARATOR : ROW;
        const bool thin = menu_[static_cast<std::size_t>(index)].separator;
        return {border.insets.left, y, width() - border.insets.left - border.insets.right, thin ? SEPARATOR : ROW};
    }

    int indexAt(Point p) const {
        for (int i = 0; i < static_cast<int>(menu_.size()); i++)
            if (rowOf(i).contains(p)) return menu_[static_cast<std::size_t>(i)].separator ? -1 : i;
        return -1;
    }

    void setHot(int i, bool openSub);
    void choose(int i);
    void step(int by) {
        const int n = static_cast<int>(menu_.size());
        int i = hot;
        for (int k = 0; k < n; k++) {
            i = i < 0 ? (by > 0 ? 0 : n - 1) : (i + by + n) % n;
            const MenuItem& m = menu_[static_cast<std::size_t>(i)];
            if (!m.separator && m.enabled) break;
        }
        setHot(i, false);
    }

    void mouseMoved(MouseEvent& e) override { setHot(indexAt({e.x, e.y}), true); }
    void mouseDragged(MouseEvent& e) override { mouseMoved(e); }
    void mouseReleased(MouseEvent& e) override {
        const int i = indexAt({e.x, e.y});
        if (i >= 0) choose(i);
    }

    const Menu& menu() const { return menu_; }
    int depth() const { return depth_; }
    int hot = -1;

private:
    int textX() const { return 7 + (checks_ ? 14 : 0) + (icons_ ? 19 : 0); }
    const Menu& menu_;
    PopupStyle style_;
    int depth_;
    bool icons_ = false, checks_ = false, arrows_ = false;
    int accelerators_ = 0;
};

void closeBelow(int depth) {
    while (static_cast<int>(tracker->windows.size()) > depth) {
        tracker->lists.pop_back();
        tracker->windows.pop_back();
    }
}

MenuList* openList(const Menu& menu, Point at, const PopupStyle& style, int beside) {
    App& app = App::get();
    auto window = std::make_unique<Window>(Window::Kind::Popup);
    auto* list = window->root().add(new MenuList(menu, style, static_cast<int>(tracker->windows.size())));
    const Size s = list->preferredSize();
    if (style.above) at.y -= s.h;
    if (at.x + s.w > app.screenWidth()) at.x = beside >= 0 ? beside - s.w : app.screenWidth() - s.w;
    if (at.y + s.h > app.screenHeight()) at.y = app.screenHeight() - s.h;
    window->setBounds({std::max(0, at.x), std::max(0, at.y), s.w, s.h});
    window->show();
    tracker->windows.push_back(std::move(window));
    tracker->lists.push_back(list);
    return list;
}

void MenuList::setHot(int i, bool openSub) {
    if (i == hot && (i < 0 || !openSub || static_cast<int>(tracker->windows.size()) > depth_ + 1)) return;
    // Crossing the gap on the way to an open submenu shouldn't close it.
    if (i < 0 && static_cast<int>(tracker->windows.size()) > depth_ + 1) return;
    hot = i;
    repaint();
    closeBelow(depth_ + 1);
    if (i < 0 || !openSub) return;
    const MenuItem& m = menu_[static_cast<std::size_t>(i)];
    if (!m.submenu.empty() && m.enabled) {
        const Rect r = rowOf(i);
        const Point at = toScreen({width() - 2, r.y - 2});
        openList(m.submenu, at, {}, toScreen({2, 0}).x);
    }
}

void MenuList::choose(int i) {
    const MenuItem& m = menu_[static_cast<std::size_t>(i)];
    if (!m.enabled || m.separator) return;
    if (!m.submenu.empty()) {
        setHot(i, true);
        return;
    }
    tracker->chosen = m.action ? m.action : [] {};
    tracker->done = true;
}

void menuKey(XKeyEvent& event) {
    const KeySym sym = XLookupKeysym(&event, 0);
    MenuList* list = tracker->lists.back();
    switch (sym) {
    case XK_Escape:
        if (tracker->lists.size() > 1) closeBelow(static_cast<int>(tracker->lists.size()) - 1);
        else tracker->done = true;
        break;
    case XK_Down: list->step(1); break;
    case XK_Up: list->step(-1); break;
    case XK_Right:
        if (list->hot >= 0 && !list->menu()[static_cast<std::size_t>(list->hot)].submenu.empty()) {
            list->setHot(list->hot, true);
            if (tracker->lists.back() != list) tracker->lists.back()->step(1);
        }
        break;
    case XK_Left:
        if (tracker->lists.size() > 1) closeBelow(static_cast<int>(tracker->lists.size()) - 1);
        break;
    case XK_Return:
    case XK_KP_Enter:
    case XK_space:
        if (list->hot >= 0) {
            list->choose(list->hot);
            if (!tracker->done && tracker->lists.back() != list) tracker->lists.back()->step(1);
        }
        break;
    default: break;
    }
}

}  // namespace

bool menuOpen() { return tracker != nullptr; }

void dismissMenu() {
    if (tracker) tracker->done = true;
}

bool popupMenu(const Menu& menu, Point at, const PopupStyle& style) {
    if (tracker || menu.empty()) return false;
    App& app = App::get();
    Display* d = app.display();
    Tracker mine;
    mine.openedAt = at;
    tracker = &mine;
    openList(menu, at, style, -1);

    // Input goes to the menus until one closes; clicks in this program's own windows still
    // reach the filter below with their window, so the menu bar can follow the pointer.
    const XWindow grabber = mine.windows.front()->xid();
    for (int i = 0; i < 20; i++) {
        if (XGrabPointer(d, grabber, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, GrabModeAsync,
                         GrabModeAsync, None, None, CurrentTime) == GrabSuccess)
            break;
        timespec nap{0, 5'000'000};
        nanosleep(&nap, nullptr);
    }
    XGrabKeyboard(d, grabber, True, GrabModeAsync, GrabModeAsync, CurrentTime);

    const auto previous = app.filter;
    app.filter = [&](XEvent& e) {
        if (e.type == KeyPress) {
            menuKey(e.xkey);
            return true;
        }
        if (e.type == ButtonPress || e.type == ButtonRelease || e.type == MotionNotify) {
            const Point p = e.type == MotionNotify ? Point{e.xmotion.x_root, e.xmotion.y_root}
                                                   : Point{e.xbutton.x_root, e.xbutton.y_root};
            for (std::size_t i = mine.windows.size(); i-- > 0;) {
                Window& w = *mine.windows[i];
                if (!w.bounds().contains(p)) continue;
                MouseEvent m;
                m.x = p.x - w.bounds().x;
                m.y = p.y - w.bounds().y;
                m.root = p;
                MenuList* list = mine.lists[i];
                if (e.type == MotionNotify) {
                    mine.moved = true;
                    list->mouseMoved(m);
                } else if (e.type == ButtonRelease && e.xbutton.button <= 3) {
                    // The release that ends the click which opened the menu doesn't choose.
                    if (mine.moved) list->mouseReleased(m);
                } else if (e.type == ButtonPress) {
                    mine.moved = true;
                    list->mouseMoved(m);
                }
                return true;
            }
            if (e.type == ButtonPress && e.xbutton.button <= 3) {
                mine.done = true;
                return true;
            }
            return false;  // motion over the menu bar
        }
        return previous ? previous(e) : false;
    };
    app.runUntil([&] { return mine.done; });
    app.filter = previous;
    XUngrabPointer(d, CurrentTime);
    XUngrabKeyboard(d, CurrentTime);
    mine.lists.clear();
    mine.windows.clear();
    tracker = nullptr;
    XFlush(d);
    if (!mine.chosen) return false;
    app.later(mine.chosen);
    return true;
}

bool matches(const std::string& accelerator, const KeyEvent& e) {
    if (accelerator.empty()) return false;
    int mods = 0;
    std::size_t at = 0;
    for (std::size_t plus; (plus = accelerator.find('+', at)) != std::string::npos && plus + 1 < accelerator.size();
         at = plus + 1) {
        const std::string m = accelerator.substr(at, plus - at);
        mods |= m == "Ctrl" ? CTRL : m == "Shift" ? SHIFT : m == "Alt" ? ALT : SUPER;
    }
    if (mods != (e.mods & (CTRL | SHIFT | ALT | SUPER))) return false;
    const std::string name = accelerator.substr(at);
    const KeySym want = XStringToKeysym(name.c_str());
    KeySym lower, upper;
    XConvertCase(e.sym, &lower, &upper);
    return want != NoSymbol && (want == lower || want == upper);
}

// ---- MenuBar ---------------------------------------------------------------------------------

void MenuBar::addMenu(const std::string& title, std::function<Menu()> build) {
    entries_.push_back({title, std::move(build)});
    setVisible(true);
    revalidate();
}

Size MenuBar::preferredSize() const { return {xOf(static_cast<int>(entries_.size())), 23}; }

int MenuBar::xOf(int index) const {
    int x = 0;
    for (int i = 0; i < index; i++) x += textWidth(CONTROL_FONT, entries_[static_cast<std::size_t>(i)].title) + 12;
    return x;
}

int MenuBar::entryAt(int x) const {
    for (int i = 0; i < static_cast<int>(entries_.size()); i++)
        if (x >= xOf(i) && x < xOf(i + 1)) return i;
    return -1;
}

void MenuBar::paint(Graphics& g) {
    g.setColor(shadow());
    g.drawLine(0, height() - 1, width(), height() - 1);
    g.setFont(CONTROL_FONT);
    for (int i = 0; i < static_cast<int>(entries_.size()); i++) {
        const int x = xOf(i);
        if (i == open_) {
            g.setColor(theme().p2);
            g.fillRect(x, 1, xOf(i + 1) - x, height() - 2);
        }
        g.setColor(BLACK);
        g.drawString(entries_[static_cast<std::size_t>(i)].title, x + 6, 16);
    }
}

void MenuBar::mousePressed(MouseEvent& e) {
    next_ = entryAt(e.x);
    if (Window* w = window()) w->release();
    while (next_ >= 0) {
        open_ = next_;
        next_ = -1;
        repaint();
        // The actions in this menu refer to it while it is open.
        const Menu menu = entries_[static_cast<std::size_t>(open_)].build();
        if (popupMenu(menu, toScreen({xOf(open_), height()}))) next_ = -1;
    }
    open_ = -1;
    repaint();
}

void MenuBar::mouseMoved(MouseEvent& e) {
    if (open_ < 0 || !menuOpen()) return;
    const int over = entryAt(e.x);
    if (over >= 0 && over != open_) {
        next_ = over;
        dismissMenu();
    }
}

bool MenuBar::runAccelerator(const KeyEvent& e) {
    const std::function<bool(const Menu&)> run = [&](const Menu& menu) {
        for (const MenuItem& m : menu) {
            if (!m.submenu.empty() && run(m.submenu)) return true;
            if (m.enabled && m.action && matches(m.accelerator, e)) {
                App::get().later(m.action);
                return true;
            }
        }
        return false;
    };
    for (const Entry& entry : entries_)
        if (run(entry.build())) return true;
    return false;
}

}  // namespace kit
