#include "shell/wm.h"

#include "kit/icons.h"
#include "kit/menu.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

using namespace kit;

namespace {

constexpr int BORDER = 4, TITLE = 23, SNAP = 10;

// The title bar's buttons, pixel for pixel: 1 dark, 3 the bar, W white, # black.
const std::vector<const char*> MINIMIZE_ART = {
    "            #   ", "       ##  #11  ", "       #1W#11W  ", "       #1#11W   ", "       #111W    ", "       #111##   ",
    "       #11111W  ", "#######WWWWWWW  ", "#111111         ", "#1WWW11W        ", "#1W  #1W        ", "#1W  #1W        ",
    "#11###1W        ", "#111111W        ", " WWWWWWW        ", "                "};
const std::vector<const char*> MAXIMIZE_ART = {
    "        ######  ", "        #11111W ", "         W#111W ", "         #1111W ", "#########11W11W ", "#111111111WW11W ",
    "#1WWWW#111W  WW ", "#1W  #1111W     ", "#1W #11W11W     ", "#1W#11W #1W     ", "#1#11W  #1W     ", "#111W   #1W     ",
    "#1111####1W     ", "#111111111W     ", " WWWWWWWWWW     ", "                "};
const std::vector<const char*> RESTORE_ART = {
    "            #   ", "       ##  #11  ", "       #1W#11W  ", "       #1#11W   ", "#######111W###  ", "#1111111111##1W ",
    "#1WWWWW111111#W ", "#1W    WWWWW#1W ", "#1W         #1W ", "#1W         #1W ", "#1W         #1W ", "#1W         #1W ",
    "#11##########1W ", "#1111111111111W ", " WWWWWWWWWWWWWW ", "                "};
const std::vector<const char*> CLOSE_ART = {
    "##############  ", "#1111111111111W ", "#1          11W ", "#1  #    #  #1W ", "#1 #11  #11 #1W ", "#1  111#11W #1W ",
    "#1   1111W  #1W ", "#1   #111W  #1W ", "#1  #11111  #1W ", "#1 #11WW111 #1W ", "#1  1W   1WW#1W ", "#1        W #1W ",
    "#11##########1W ", "#1111111111111W ", " WWWWWWWWWWWWWW ", "                "};

int redirectError(Display*, XErrorEvent*) {
    throw std::runtime_error("another window manager is already running");
}

}  // namespace

// ---- starting up --------------------------------------------------------------------------------

WindowManager::WindowManager() : display_(XOpenDisplay(nullptr)) {
    if (!display_) throw std::runtime_error("cannot open the display");
    root_ = DefaultRootWindow(display_);
    const auto handler = XSetErrorHandler(redirectError);
    XSelectInput(display_, root_, SubstructureRedirectMask | SubstructureNotifyMask | StructureNotifyMask | PropertyChangeMask);
    XSync(display_, False);
    XSetErrorHandler(handler);
    area_ = screen_ = {0, 0, DisplayWidth(display_, 0), DisplayHeight(display_, 0)};

    const std::pair<int, unsigned> shapes[] = {
        {NONE, XC_left_ptr}, {MOVE, XC_left_ptr}, {LEFT, XC_left_side}, {RIGHT, XC_right_side}, {TOP, XC_top_side}, {BOTTOM, XC_bottom_side},
        {TOP | LEFT, XC_top_left_corner}, {TOP | RIGHT, XC_top_right_corner}, {BOTTOM | LEFT, XC_bottom_left_corner}, {BOTTOM | RIGHT, XC_bottom_right_corner}};
    for (const auto& [edge, shape] : shapes) cursors_[edge] = XCreateFontCursor(display_, shape);
    XDefineCursor(display_, root_, cursors_[NONE]);

    // What programs look for to see who manages windows, and what it understands.
    check_ = XCreateSimpleWindow(display_, root_, -1, -1, 1, 1, 0, 0, 0);
    for (const XWindow w : {root_, check_}) set(w, atom("_NET_SUPPORTING_WM_CHECK"), XA_WINDOW, {static_cast<long>(check_)});
    XChangeProperty(display_, check_, atom("_NET_WM_NAME"), atom("UTF8_STRING"), 8, PropModeReplace, reinterpret_cast<const unsigned char*>("CoffeeOS"), 8);
    std::vector<long> supported;
    for (const char* name : {"_NET_SUPPORTED", "_NET_SUPPORTING_WM_CHECK", "_NET_CLIENT_LIST", "_NET_CLIENT_LIST_STACKING", "_NET_ACTIVE_WINDOW", "_NET_CLOSE_WINDOW",
                             "_NET_WM_NAME", "_NET_WM_ICON", "_NET_WM_STATE", "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_FULLSCREEN",
                             "_NET_WM_STATE_HIDDEN", "_NET_WM_STATE_FOCUSED", "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_NORMAL", "_NET_WM_WINDOW_TYPE_DIALOG", "_NET_WM_MOVERESIZE",
                             "_NET_FRAME_EXTENTS", "_NET_REQUEST_FRAME_EXTENTS", "_NET_WORKAREA", "_NET_NUMBER_OF_DESKTOPS", "_NET_CURRENT_DESKTOP", "_NET_WM_DESKTOP", "_NET_WM_PING"})
        supported.push_back(static_cast<long>(atom(name)));
    set(root_, atom("_NET_SUPPORTED"), XA_ATOM, supported);
    set(root_, atom("_NET_NUMBER_OF_DESKTOPS"), XA_CARDINAL, {1});
    set(root_, atom("_NET_CURRENT_DESKTOP"), XA_CARDINAL, {0});

    // Windows that were there before us (after the desktop restarts itself).
    XWindow parent, *children = nullptr;
    unsigned n = 0;
    if (XQueryTree(display_, root_, &root_, &parent, &children, &n)) {
        for (unsigned i = 0; i < n; i++) {
            XWindowAttributes a;
            if (XGetWindowAttributes(display_, children[i], &a) && !a.override_redirect && a.map_state == IsViewable) manage(children[i], true);
        }
        if (children) XFree(children);
    }
    publishList();
    App::get().addSource({ConnectionNumber(display_), [this] { dispatch(); }, [this] { return !dragging_ && XPending(display_) > 0; }});
}

WindowManager::~WindowManager() {
    App::get().removeSource(ConnectionNumber(display_));
    while (!clients_.empty()) unmanage(clients_.back().get(), false);
    XSetInputFocus(display_, PointerRoot, RevertToPointerRoot, CurrentTime);
    XCloseDisplay(display_);
}

Atom WindowManager::atom(const char* name) {
    auto [at, fresh] = atoms_.try_emplace(name, None);
    if (fresh) at->second = XInternAtom(display_, name, False);
    return at->second;
}

// ---- reading and writing properties --------------------------------------------------------------

std::vector<long> WindowManager::cardinals(XWindow w, Atom property, long limit) const {
    Atom type;
    int format;
    unsigned long n = 0, left;
    unsigned char* data = nullptr;
    std::vector<long> out;
    if (XGetWindowProperty(display_, w, property, 0, limit, False, AnyPropertyType, &type, &format, &n, &left, &data) == Success && data) {
        if (format == 32) out.assign(reinterpret_cast<long*>(data), reinterpret_cast<long*>(data) + n);
        XFree(data);
    }
    return out;
}

std::string WindowManager::text(XWindow w, Atom property) const {
    XTextProperty p;
    std::string out;
    if (!XGetTextProperty(display_, w, &p, property) || !p.value) return out;
    char** list = nullptr;
    int n = 0;
    if (Xutf8TextPropertyToTextList(display_, &p, &list, &n) >= Success && n > 0 && list) {
        out = list[0];
        XFreeStringList(list);
    }
    XFree(p.value);
    return out;
}

void WindowManager::set(XWindow w, Atom property, Atom type, const std::vector<long>& values) {
    XChangeProperty(display_, w, property, type, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(values.data()), static_cast<int>(values.size()));
}

void WindowManager::readTitle(Client* c) {
    c->title = text(c->window, atom("_NET_WM_NAME"));
    if (c->title.empty()) c->title = text(c->window, XA_WM_NAME);
}

void WindowManager::readHints(Client* c) {
    long supplied;
    if (!XGetWMNormalHints(display_, c->window, &c->hints, &supplied)) c->hints = {};
    const XSizeHints& h = c->hints;
    c->resizable = !((h.flags & PMinSize) && (h.flags & PMaxSize) && h.min_width == h.max_width && h.min_height == h.max_height);
    if (XWMHints* w = XGetWMHints(display_, c->window)) {
        c->wantsInput = !(w->flags & InputHint) || w->input;
        XFree(w);
    }
    // Motif's hint is how programs that draw their own title bar ask for no frame.
    const auto motif = cardinals(c->window, atom("_MOTIF_WM_HINTS"));
    c->decorated = !(motif.size() >= 3 && (motif[0] & 2) && motif[2] == 0);
}

void WindowManager::readIcon(Client* c) {
    if (Icon own = houseIcon ? houseIcon(c->wmClass) : Icon{}) {
        c->icon = own;
        return;
    }
    const auto data = cardinals(c->window, atom("_NET_WM_ICON"), 1 << 20);
    // The smallest picture that is at least 32 pixels, or failing that the largest.
    std::size_t best = 0;
    long bestW = 0, bestH = 0;
    for (std::size_t at = 0; at + 2 < data.size();) {
        const long w = data[at], h = data[at + 1];
        if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || at + 2 + static_cast<std::size_t>(w * h) > data.size()) break;
        if (bestW == 0 || (bestW < 32 ? w > bestW : w >= 32 && w < bestW)) best = at + 2, bestW = w, bestH = h;
        at += 2 + static_cast<std::size_t>(w * h);
    }
    if (!bestW) {
        c->icon = iconFor ? iconFor(c->wmClass) : icons::document(32);
        return;
    }
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(bestW), static_cast<int>(bestH));
    unsigned char* pixels = cairo_image_surface_get_data(s);
    const int stride = cairo_image_surface_get_stride(s);
    for (long y = 0; y < bestH; y++)
        for (long x = 0; x < bestW; x++) {
            const auto p = static_cast<std::uint32_t>(data[best + static_cast<std::size_t>(y * bestW + x)]);
            const std::uint32_t a = p >> 24;
            const std::uint32_t v = a << 24 | ((p >> 16 & 255) * a / 255) << 16 | ((p >> 8 & 255) * a / 255) << 8 | (p & 255) * a / 255;
            std::memcpy(pixels + y * stride + x * 4, &v, 4);
        }
    cairo_surface_mark_dirty(s);
    c->icon = iconFromImage(s);
    cairo_surface_destroy(s);
}

void WindowManager::publishState(Client* c) {
    std::vector<long> state;
    auto add = [&](bool on, const char* name) {
        if (on) state.push_back(static_cast<long>(atom(name)));
    };
    add(c->maximized, "_NET_WM_STATE_MAXIMIZED_VERT");
    add(c->maximized, "_NET_WM_STATE_MAXIMIZED_HORZ");
    add(c->fullscreen, "_NET_WM_STATE_FULLSCREEN");
    add(c->minimized, "_NET_WM_STATE_HIDDEN");
    add(c == focus_, "_NET_WM_STATE_FOCUSED");
    set(c->window, atom("_NET_WM_STATE"), XA_ATOM, state);
    set(c->window, atom("WM_STATE"), atom("WM_STATE"), {c->minimized ? IconicState : NormalState, 0});
    const Insets e = edges(c);
    set(c->window, atom("_NET_FRAME_EXTENTS"), XA_CARDINAL, {e.left, e.right, e.top, e.bottom});
}

void WindowManager::publishList() {
    std::vector<long> opened, stacked;
    for (const auto& c : clients_) opened.push_back(static_cast<long>(c->window));
    for (const Client* c : stack_) stacked.push_back(static_cast<long>(c->window));
    set(root_, atom("_NET_CLIENT_LIST"), XA_WINDOW, opened);
    set(root_, atom("_NET_CLIENT_LIST_STACKING"), XA_WINDOW, stacked);
    if (changed) changed();
}

// ---- taking windows in and letting them go ---------------------------------------------------------

WindowManager::Client* WindowManager::find(XWindow w) const {
    for (const auto& c : clients_)
        if (c->window == w || c->frame == w) return c.get();
    return nullptr;
}

std::vector<WindowManager::Client*> WindowManager::clients() const {
    std::vector<Client*> out;
    for (const auto& c : clients_)
        if (!c->owner) out.push_back(c.get());
    return out;
}

bool WindowManager::hasDialog(const Client* c) const {
    return std::any_of(clients_.begin(), clients_.end(), [c](const auto& k) { return k->owner == c->window; });
}

void WindowManager::manage(XWindow w, bool starting) {
    XWindowAttributes a;
    if (find(w) || !XGetWindowAttributes(display_, w, &a) || a.override_redirect) return;
    auto owned = std::make_unique<Client>();
    Client* c = owned.get();
    c->window = w;
    XClassHint hint{};
    if (XGetClassHint(display_, w, &hint)) {
        c->wmClass = hint.res_class ? hint.res_class : "";
        if (c->wmClass == "CoffeeOS" && hint.res_name) c->wmClass = hint.res_name;
        XFree(hint.res_name);
        XFree(hint.res_class);
    }
    readTitle(c);
    readHints(c);
    readIcon(c);
    XWindow owner = None;
    if (XGetTransientForHint(display_, w, &owner) && owner != root_ && owner != w) c->owner = owner;
    for (const long type : cardinals(w, atom("_NET_WM_WINDOW_TYPE"))) c->dialog |= static_cast<Atom>(type) == atom("_NET_WM_WINDOW_TYPE_DIALOG");
    if (const auto kind = cardinals(w, atom("_COFFEEOS_FRAME")); !kind.empty() && kind[0] >= 0 && kind[0] <= 3) c->kind = static_cast<FrameKind>(kind[0]);
    Atom* protocols = nullptr;
    int n = 0;
    if (XGetWMProtocols(display_, w, &protocols, &n)) {
        for (int i = 0; i < n; i++) {
            c->deletes |= protocols[i] == atom("WM_DELETE_WINDOW");
            c->takesFocus |= protocols[i] == atom("WM_TAKE_FOCUS");
        }
        XFree(protocols);
    }

    const Insets e = edges(c);
    c->bounds = {a.x - (starting ? e.left : 0), a.y - (starting ? e.top : 0), a.width + e.left + e.right, a.height + e.top + e.bottom};
    const bool positioned = starting || ((c->hints.flags & (USPosition | PPosition)) && !c->dialog && (a.x > 0 || a.y > 0));
    place(c, positioned);

    XSetWindowAttributes f{};
    f.override_redirect = True;
    f.background_pixmap = None;
    f.border_pixel = 0;
    f.event_mask = SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | ExposureMask | LeaveWindowMask;
    c->frame = XCreateWindow(display_, root_, c->bounds.x, c->bounds.y, static_cast<unsigned>(c->bounds.w), static_cast<unsigned>(c->bounds.h), 0, CopyFromParent, InputOutput,
                             CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWBorderPixel | CWEventMask, &f);
    XAddToSaveSet(display_, w);
    XSelectInput(display_, w, PropertyChangeMask);
    XSetWindowBorderWidth(display_, w, 0);
    if (a.map_state != IsUnmapped) c->ignoreUnmap++;
    XReparentWindow(display_, w, c->frame, e.left, e.top);
    // A click anywhere in a window gives it the focus, then goes on to the window.
    XGrabButton(display_, AnyButton, AnyModifier, w, False, ButtonPressMask, GrabModeSync, GrabModeAsync, None, None);

    clients_.push_back(std::move(owned));
    stack_.push_back(c);
    set(w, atom("_NET_WM_DESKTOP"), XA_CARDINAL, {0});

    bool maximized = false, fullscreen = false;
    for (const long s : cardinals(w, atom("_NET_WM_STATE"))) {
        maximized |= static_cast<Atom>(s) == atom("_NET_WM_STATE_MAXIMIZED_VERT");
        fullscreen |= static_cast<Atom>(s) == atom("_NET_WM_STATE_FULLSCREEN");
    }
    moveResize(c, c->bounds);
    XMapWindow(display_, w);
    XMapWindow(display_, c->frame);
    if (maximized) setMaximized(c, true);
    if (fullscreen) setFullscreen(c, true);
    raise(c);
    focus(c);
    publishList();
}

void WindowManager::unmanage(Client* c, bool gone) {
    if (!gone) {
        const Insets e = edges(c);
        XUngrabButton(display_, AnyButton, AnyModifier, c->window);
        XSelectInput(display_, c->window, NoEventMask);
        XReparentWindow(display_, c->window, root_, c->bounds.x + e.left, c->bounds.y + e.top);
        XRemoveFromSaveSet(display_, c->window);
        XDeleteProperty(display_, c->window, atom("_NET_WM_STATE"));
        set(c->window, atom("WM_STATE"), atom("WM_STATE"), {WithdrawnState, 0});
    }
    XDestroyWindow(display_, c->frame);
    const bool hadFocus = focus_ == c;
    const XWindow owner = c->owner;
    if (hadFocus) focus_ = nullptr;
    if (lastPress_ == c) lastPress_ = nullptr;
    std::erase(stack_, c);
    std::erase_if(clients_, [c](const auto& k) { return k.get() == c; });
    if (hadFocus) {
        // A closed dialog hands the focus back to its window.
        Client* back = owner ? find(owner) : nullptr;
        if (back && !back->minimized) activate(back);
        else focusTop();
    }
    publishList();
}

// ---- geometry --------------------------------------------------------------------------------------

Insets WindowManager::edges(const Client* c) const {
    if (c->fullscreen || !c->decorated) return {};
    if (c->maximized) return {TITLE, 0, 0, 0};
    return {BORDER + TITLE, BORDER, BORDER, BORDER};
}

// Dialogs open over their window; everything else steps down the screen, as it always has.
void WindowManager::place(Client* c, bool positioned) {
    c->bounds.w = std::min(c->bounds.w, area_.w);
    c->bounds.h = std::min(c->bounds.h, area_.h);
    if (c->dialog || c->owner) {
        const Client* owner = c->owner ? find(c->owner) : nullptr;
        const Rect over = owner && !owner->minimized ? owner->bounds : area_;
        c->bounds.x = over.x + (over.w - c->bounds.w) / 2;
        c->bounds.y = over.y + (over.h - c->bounds.h) / 2;
    } else if (!positioned) {
        const int step = 26, slots = std::max(1, (area_.h - c->bounds.h - 40) / step), slot = cascade_++ % slots;
        c->bounds.x = area_.x + 30 + slot * step;
        c->bounds.y = area_.y + 20 + slot * step;
        if (c->bounds.right() > area_.right()) c->bounds.x = std::max(area_.x, area_.x + (area_.w - c->bounds.w) / 2);
    }
    c->bounds.x = std::clamp(c->bounds.x, area_.x, std::max(area_.x, area_.right() - c->bounds.w));
    c->bounds.y = std::clamp(c->bounds.y, area_.y, std::max(area_.y, area_.bottom() - c->bounds.h));
}

void WindowManager::moveResize(Client* c, Rect r) {
    const Insets e = edges(c);
    r.w = std::max(r.w, e.left + e.right + 1);
    r.h = std::max(r.h, e.top + e.bottom + 1);
    c->bounds = r;
    const Rect inside = r.inset(e);
    XMoveResizeWindow(display_, c->frame, r.x, r.y, static_cast<unsigned>(r.w), static_cast<unsigned>(r.h));
    XMoveResizeWindow(display_, c->window, e.left, e.top, static_cast<unsigned>(inside.w), static_cast<unsigned>(inside.h));
    // Programs learn where they are on the screen, not in the frame.
    XEvent event{};
    event.xconfigure.type = ConfigureNotify;
    event.xconfigure.event = event.xconfigure.window = c->window;
    event.xconfigure.x = inside.x;
    event.xconfigure.y = inside.y;
    event.xconfigure.width = inside.w;
    event.xconfigure.height = inside.h;
    XSendEvent(display_, c->window, False, StructureNotifyMask, &event);
    publishState(c);
    paint(c);
}

// Applies the program's size limits and steps to a size for its window.
void WindowManager::constrain(const Client* c, int& w, int& h) const {
    const XSizeHints& s = c->hints;
    if ((s.flags & PResizeInc) && s.width_inc > 1 && s.height_inc > 1) {
        const int baseW = s.flags & PBaseSize ? s.base_width : 0, baseH = s.flags & PBaseSize ? s.base_height : 0;
        w = baseW + (w - baseW) / s.width_inc * s.width_inc;
        h = baseH + (h - baseH) / s.height_inc * s.height_inc;
    }
    if (s.flags & PMaxSize) {
        if (s.max_width > 0) w = std::min(w, s.max_width);
        if (s.max_height > 0) h = std::min(h, s.max_height);
    }
    w = std::max({w, 120, s.flags & PMinSize ? s.min_width : 1});
    h = std::max({h, 40, s.flags & PMinSize ? s.min_height : 1});
}

void WindowManager::setWorkArea(const Rect& screen, const Rect& area) {
    screen_ = screen;
    area_ = area;
    set(root_, atom("_NET_WORKAREA"), XA_CARDINAL, {area.x, area.y, area.w, area.h});
    for (const auto& c : clients_) {
        if (c->fullscreen) moveResize(c.get(), screen_);
        else if (c->maximized) moveResize(c.get(), area_);
        else {
            Rect r = c->bounds;  // nothing is left out of reach when the screen shrinks
            r.x = std::min(r.x, area_.right() - 60);
            r.y = std::clamp(r.y, area_.y, std::max(area_.y, area_.bottom() - 24));
            if (!(r == c->bounds)) moveResize(c.get(), r);
        }
    }
}

void WindowManager::setMaximized(Client* c, bool on) {
    if (c->maximized == on || c->fullscreen || (on && !c->resizable)) return;
    if (on) c->restore = c->bounds;
    c->maximized = on;
    moveResize(c, on ? area_ : c->restore);
}

void WindowManager::toggleMaximized(Client* c) { setMaximized(c, !c->maximized); }

void WindowManager::setFullscreen(Client* c, bool on) {
    if (c->fullscreen == on) return;
    if (on && !c->maximized) c->restore = c->bounds;
    c->fullscreen = on;
    moveResize(c, on ? screen_ : c->maximized ? area_ : c->restore);
    restack();
}

void WindowManager::tile() {
    std::vector<Client*> all;
    for (Client* c : clients())
        if (!c->minimized && !c->fullscreen && !c->dialog) all.push_back(c);
    if (all.empty()) return;
    const int n = static_cast<int>(all.size()), columns = static_cast<int>(std::ceil(std::sqrt(n))), rows = (n + columns - 1) / columns;
    const int w = area_.w / columns, h = area_.h / rows;
    for (int i = 0; i < n; i++) {
        Client* c = all[static_cast<std::size_t>(i)];
        c->maximized = false;
        Rect r{area_.x + i % columns * w, area_.y + i / columns * h, w, h};
        if (!c->resizable) r.w = c->bounds.w, r.h = c->bounds.h;
        moveResize(c, r);
    }
}

// ---- stacking and focus -------------------------------------------------------------------------------

void WindowManager::setShellWindows(XWindow desktop, XWindow taskbar) {
    desktop_ = desktop;
    taskbar_ = taskbar;
    restack();
}

void WindowManager::restack() {
    // Top to bottom: a focused full-screen window, the taskbar, the windows, the desktop.
    std::vector<XWindow> order;
    const bool covered = focus_ && focus_->fullscreen;
    if (covered) order.push_back(focus_->frame);
    if (taskbar_) order.push_back(taskbar_);
    for (auto c = stack_.rbegin(); c != stack_.rend(); ++c)
        if (!(covered && *c == focus_)) order.push_back((*c)->frame);
    if (desktop_) order.push_back(desktop_);
    if (order.size() > 1) {
        XLowerWindow(display_, order.front());
        XRestackWindows(display_, order.data(), static_cast<int>(order.size()));
    }
}

void WindowManager::raise(Client* c) {
    auto lift = [this](Client* k) {
        std::erase(stack_, k);
        stack_.push_back(k);
    };
    lift(c);
    for (const auto& k : clients_)
        if (k->owner == c->window) lift(k.get());
    restack();
}

void WindowManager::focus(Client* c) {
    if (c && c->minimized) return;
    Client* old = focus_;
    focus_ = c;
    if (!c) {
        XSetInputFocus(display_, desktop_ ? desktop_ : root_, RevertToPointerRoot, CurrentTime);
    } else {
        if (c->wantsInput) XSetInputFocus(display_, c->window, RevertToPointerRoot, CurrentTime);
        if (c->takesFocus) {
            XEvent e{};
            e.xclient.type = ClientMessage;
            e.xclient.window = c->window;
            e.xclient.message_type = atom("WM_PROTOCOLS");
            e.xclient.format = 32;
            e.xclient.data.l[0] = static_cast<long>(atom("WM_TAKE_FOCUS"));
            e.xclient.data.l[1] = static_cast<long>(App::get().lastEventTime());
            XSendEvent(display_, c->window, False, NoEventMask, &e);
        }
    }
    set(root_, atom("_NET_ACTIVE_WINDOW"), XA_WINDOW, {c ? static_cast<long>(c->window) : 0});
    if (old == c) return;
    for (Client* k : {old, c})
        if (k) publishState(k), paint(k);
    if (changed) changed();
}

void WindowManager::focusTop() {
    for (auto c = stack_.rbegin(); c != stack_.rend(); ++c)
        if (!(*c)->minimized) return focus(*c);
    focus(nullptr);
}

void WindowManager::activate(Client* c) {
    for (const auto& k : clients_) {
        if (k.get() != c && k->owner != c->window) continue;
        if (!k->minimized) continue;
        k->minimized = false;
        XMapWindow(display_, k->window);
        XMapWindow(display_, k->frame);
        publishState(k.get());
    }
    raise(c);
    // With a dialog open, that is what can be used.
    Client* target = c;
    for (Client* k : stack_)
        if (k->owner == c->window && !k->minimized) target = k;
    focus(target);
    if (changed) changed();
}

void WindowManager::minimize(Client* c) {
    if (Client* owner = c->owner ? find(c->owner) : nullptr) return minimize(owner);
    for (const auto& k : clients_) {
        if ((k.get() != c && k->owner != c->window) || k->minimized) continue;
        k->minimized = true;
        k->ignoreUnmap++;
        XUnmapWindow(display_, k->frame);
        XUnmapWindow(display_, k->window);
        publishState(k.get());
        if (focus_ == k.get()) focus_ = nullptr;
    }
    if (!focus_) focusTop();
    if (changed) changed();
}

void WindowManager::minimizeAll() {
    for (Client* c : clients()) minimize(c);
}

void WindowManager::cycle(bool backwards) {
    std::vector<Client*> all;
    for (Client* c : stack_)
        if (!c->owner) all.push_back(c);
    if (all.empty()) return;
    if (!backwards) {
        // The next one down the stack; repeating walks through them all.
        Client* next = all.size() > 1 ? all.front() : all.back();
        activate(next);
    } else {
        activate(all.size() > 1 ? all[all.size() - 2] : all.back());
    }
}

void WindowManager::close(Client* c) {
    if (!c->deletes) {
        XKillClient(display_, c->window);
        return;
    }
    XEvent e{};
    e.xclient.type = ClientMessage;
    e.xclient.window = c->window;
    e.xclient.message_type = atom("WM_PROTOCOLS");
    e.xclient.format = 32;
    e.xclient.data.l[0] = static_cast<long>(atom("WM_DELETE_WINDOW"));
    e.xclient.data.l[1] = CurrentTime;
    XSendEvent(display_, c->window, False, NoEventMask, &e);
}

void WindowManager::closeAll() {
    for (Client* c : clients()) close(c);
}

// ---- the frame -------------------------------------------------------------------------------------------

Rect WindowManager::buttonRect(const Client* c, Button b) const {
    const int inset = c->maximized ? 0 : BORDER, y = inset + 3;
    int x = c->bounds.w - inset - 3 - 16;
    if (b == CLOSE) return {x, y, 16, 16};
    x -= 10 + 16;
    if (c->resizable && !c->dialog) {
        if (b == MAXIMIZE) return {x, y, 16, 16};
        x -= 2 + 16;
    } else if (b == MAXIMIZE) {
        return {};
    }
    if (b == MINIMIZE && !c->dialog && !c->owner) return {x, y, 16, 16};
    if (b == MENU) return {inset + 5, y, 16, 16};
    return {};
}

WindowManager::Button WindowManager::buttonAt(const Client* c, Point p) const {
    if (edges(c).top == 0) return NO_BUTTON;
    for (const Button b : {CLOSE, MAXIMIZE, MINIMIZE, MENU})
        if (buttonRect(c, b).contains(p)) return b;
    return NO_BUTTON;
}

int WindowManager::edgeAt(const Client* c, Point p) const {
    const Insets e = edges(c);
    if (e.left == 0 || !c->resizable) return p.y < e.top ? MOVE : NONE;
    const int w = c->bounds.w, h = c->bounds.h, corner = 14;
    const bool rim = p.x < e.left || p.x >= w - e.right || p.y < e.left || p.y >= h - e.bottom;
    if (!rim) return p.y < e.top ? MOVE : NONE;
    int edge = NONE;
    if (p.x < corner) edge |= LEFT;
    else if (p.x >= w - corner) edge |= RIGHT;
    if (p.y < corner) edge |= TOP;
    else if (p.y >= h - corner) edge |= BOTTOM;
    return edge;
}

void WindowManager::paint(Client* c) {
    const Insets e = edges(c);
    if (e.top == 0) return;
    const int w = c->bounds.w, h = c->bounds.h, inset = c->maximized ? 0 : BORDER;
    const FrameColors colors = frameColors(c == focus_, c->kind);
    GC gc = DefaultGC(display_, 0);
    // Only the rim is drawn; the program covers the rest.
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    cairo_t* cr = cairo_create(s);
    Graphics g(cr);
    if (inset) {
        g.setColor(colors.border);
        g.fillRect(0, 0, w, h);
        if (c->resizable) {
            const int far = 14;
            g.setColor(colors.borderLight);
            g.drawLine(far + 1, 2, w - far, 2);
            g.drawLine(2, far + 1, 2, h - far);
            g.drawLine(w - 2, far + 1, w - 2, h - far);
            g.drawLine(far + 1, h - 2, w - far, h - 2);
            g.setColor(colors.borderDark);
            g.drawLine(far, 1, w - far - 1, 1);
            g.drawLine(1, far, 1, h - far - 1);
            g.drawLine(w - 3, far, w - 3, h - far - 1);
            g.drawLine(far, h - 3, w - far - 1, h - 3);
        }
    }
    const int barW = w - 2 * inset;
    g.setColor(colors.title);
    g.fillRect(inset, inset, barW, TITLE - 1);
    g.setColor(colors.titleDark);
    g.drawLine(inset, inset + TITLE - 1, inset + barW - 1, inset + TITLE - 1);
    g.fillRect(inset, inset, 1, 1);
    g.fillRect(inset + barW - 1, inset, 1, 1);

    c->icon.at(16).paint(g, inset + 5, inset + 3);
    int right = w - inset;
    for (const Button b : {CLOSE, MAXIMIZE, MINIMIZE})
        if (const Rect r = buttonRect(c, b); !r.empty()) right = r.x;
    const int left = inset + 26;
    const std::string title = elide(CONTROL_FONT, c->title, right - left - 12);
    g.setFont(CONTROL_FONT);
    g.setColor(colors.text);
    g.drawString(title, left, inset + 16);
    const int from = left + textWidth(CONTROL_FONT, title) + 5;
    bumps(g, {from, inset + 3, right - 6 - from, 16}, colors.titleLight, colors.titleDark);

    const std::pair<Button, const std::vector<const char*>*> art[] = {{CLOSE, &CLOSE_ART}, {MAXIMIZE, c->maximized ? &RESTORE_ART : &MAXIMIZE_ART}, {MINIMIZE, &MINIMIZE_ART}};
    for (const auto& [b, picture] : art) {
        const Rect r = buttonRect(c, b);
        if (r.empty()) continue;
        const bool down = c->pressed == b && c->over;
        g.setColor(colors.title);
        g.fillRect(r);
        g.drawPixels(*picture, r.x, r.y, [&](char k) {
            if (k == '#') return down ? colors.titleDark : BLACK;
            if (k == 'W') return down ? colors.title : WHITE;
            return down ? BLACK : colors.titleDark;
        });
    }
    cairo_destroy(cr);
    putImage(display_, c->frame, gc, s, {0, 0, w, e.top});
    if (inset) {
        putImage(display_, c->frame, gc, s, {0, e.top, inset, h - e.top});
        putImage(display_, c->frame, gc, s, {w - inset, e.top, inset, h - e.top});
        putImage(display_, c->frame, gc, s, {0, h - inset, w, inset});
    }
    cairo_surface_destroy(s);
}

void WindowManager::repaintFrames() {
    for (const auto& c : clients_) paint(c.get());
}

void WindowManager::windowMenu(Client* c) {
    const XWindow w = c->window;
    // The window may be gone by the time something is chosen.
    auto with = [this, w](void (WindowManager::*act)(Client*)) {
        return [this, w, act] {
            if (Client* k = find(w)) (this->*act)(k);
        };
    };
    auto entry = [](const char* text, std::function<void()> action, bool enabled) {
        MenuItem m;
        m.text = text;
        m.action = std::move(action);
        m.enabled = enabled;
        return m;
    };
    const Menu menu = {entry("Restore", with(&WindowManager::toggleMaximized), c->maximized), entry("Minimize", with(&WindowManager::minimize), !c->dialog),
                       entry("Maximize", with(&WindowManager::toggleMaximized), !c->maximized && c->resizable && !c->dialog), separator(), entry("Close", with(&WindowManager::close), true)};
    const Insets e = edges(c);
    const Point at{c->bounds.x + e.left, c->bounds.y + e.top};
    App::get().later([menu, at] { popupMenu(menu, at); });
}

void WindowManager::pressFrame(Client* c, const XButtonEvent& e) {
    const Point p{e.x, e.y};
    activate(c);
    if (e.button == Button3 && p.y < edges(c).top) return windowMenu(c);
    if (e.button != Button1) return;
    const Button b = buttonAt(c, p);
    const bool again = lastPress_ == c && e.time - lastPressTime_ < 400;
    lastPress_ = c;
    lastPressTime_ = e.time;
    if (b == MENU) {
        if (again) close(c);  // double-clicking a window's icon closes it
        else windowMenu(c);
    } else if (b != NO_BUTTON) {
        c->pressed = b;
        c->over = true;
        paint(c);
    } else if (const int edge = edgeAt(c, p); edge == MOVE && again) {
        lastPress_ = nullptr;
        toggleMaximized(c);
    } else if (edge != NONE) {
        drag(c, edge, {e.x_root, e.y_root});
    }
}

namespace {

// The outline of a window being dragged: four thin windows, one along each edge. Drawing on the
// screen itself would mean stopping every other program meanwhile, and that would stop the
// remote-control software whose mouse may be doing the dragging.
class Outline {
public:
    explicit Outline(Display* d) : display_(d) {
        XSetWindowAttributes a{};
        a.override_redirect = True;
        a.background_pixel = accent().rgb();
        for (XWindow& w : edges_) w = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 1, 1, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &a);
    }
    ~Outline() {
        for (const XWindow w : edges_) XDestroyWindow(display_, w);
    }
    void show(const Rect& r) {
        constexpr int T = 3;
        const Rect sides[] = {{r.x, r.y, r.w, T}, {r.x, r.bottom() - T, r.w, T}, {r.x, r.y, T, r.h}, {r.right() - T, r.y, T, r.h}};
        for (int i = 0; i < 4; i++) {
            XMoveResizeWindow(display_, edges_[i], sides[i].x, sides[i].y, static_cast<unsigned>(sides[i].w), static_cast<unsigned>(sides[i].h));
            XMapRaised(display_, edges_[i]);
        }
    }

private:
    Display* display_;
    XWindow edges_[4];
};

}  // namespace

// Moves or resizes until the button is let go: the window itself, or an outline of it.
void WindowManager::drag(Client* c, int edge, Point from) {
    const bool moving = edge == MOVE;
    if (c->maximized || c->fullscreen || (!moving && !c->resizable)) return;
    if (XGrabPointer(display_, root_, False, ButtonReleaseMask | ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, None, cursors_[edge], CurrentTime) != GrabSuccess) return;
    XGrabKeyboard(display_, root_, False, GrabModeAsync, GrabModeAsync, CurrentTime);
    const Rect start = c->bounds;
    const Insets in = edges(c);
    const XWindow window = c->window;
    Rect now = start;
    bool cancelled = false;
    std::unique_ptr<Outline> outline;
    if (outlineDrag) outline = std::make_unique<Outline>(display_);

    dragging_ = true;
    for (bool done = false; !done;) {
        XEvent e;
        if (!XCheckMaskEvent(display_, ButtonReleaseMask | PointerMotionMask | KeyPressMask | ExposureMask, &e)) {
            // Between movements the rest of the desktop carries on, redrawing what the window
            // or its outline has uncovered.
            XFlush(display_);
            App::get().pass(50);
            continue;
        }
        if (e.type == ButtonRelease) {
            done = true;
        } else if (e.type == KeyPress) {
            done = cancelled = XLookupKeysym(&e.xkey, 0) == XK_Escape;
        } else if (e.type == Expose) {
            if (Client* k = find(e.xexpose.window)) paint(k);
        } else if (e.type == MotionNotify) {
            while (XCheckTypedEvent(display_, MotionNotify, &e)) {}
            const int dx = e.xmotion.x_root - from.x, dy = e.xmotion.y_root - from.y;
            Rect r = start;
            if (moving) {
                r.x += dx;
                r.y += dy;
                if (std::abs(r.x - area_.x) < SNAP) r.x = area_.x;
                if (std::abs(r.y - area_.y) < SNAP) r.y = area_.y;
                if (std::abs(r.right() - area_.right()) < SNAP) r.x = area_.right() - r.w;
                if (std::abs(r.bottom() - area_.bottom()) < SNAP) r.y = area_.bottom() - r.h;
                // A title bar never goes off the top, or out of reach at the sides.
                r.y = std::clamp(r.y, area_.y, area_.bottom() - 24);
                r.x = std::clamp(r.x, area_.x - r.w + 60, area_.right() - 60);
            } else {
                int w = start.w + (edge & LEFT ? -dx : edge & RIGHT ? dx : 0) - in.left - in.right;
                int h = start.h + (edge & TOP ? -dy : edge & BOTTOM ? dy : 0) - in.top - in.bottom;
                constrain(c, w, h);
                r.w = w + in.left + in.right;
                r.h = h + in.top + in.bottom;
                if (edge & LEFT) r.x = start.right() - r.w;
                if (edge & TOP) r.y = start.bottom() - r.h;
            }
            if (r == now) continue;
            now = r;
            if (outline) outline->show(now);
            else moveResize(c, now);
        }
    }
    dragging_ = false;
    outline.reset();
    XUngrabPointer(display_, CurrentTime);
    XUngrabKeyboard(display_, CurrentTime);
    if (cancelled) now = start;
    if (Client* k = find(window); k && !(now == k->bounds)) moveResize(k, now);
    XFlush(display_);
}

// ---- events ------------------------------------------------------------------------------------------------

void WindowManager::addShortcut(KeySym key, unsigned modifiers, std::function<void()> action) {
    shortcuts_.push_back({key, modifiers, std::move(action)});
    const KeyCode code = XKeysymToKeycode(display_, key);
    // Caps Lock and Num Lock shouldn't matter.
    for (const unsigned lock : {0u, static_cast<unsigned>(LockMask), static_cast<unsigned>(Mod2Mask), static_cast<unsigned>(LockMask | Mod2Mask)})
        XGrabKey(display_, code, modifiers | lock, root_, True, GrabModeAsync, GrabModeAsync);
}

void WindowManager::dispatch() {
    while (!dragging_ && XPending(display_)) {
        XEvent e;
        XNextEvent(display_, &e);
        handle(e);
    }
    XFlush(display_);
}

void WindowManager::message(const XClientMessageEvent& e) {
    if (e.message_type == atom("_COFFEEOS_COMMAND") && e.format == 8) {
        const std::string command(e.data.b, strnlen(e.data.b, sizeof e.data.b));
        if (onCommand) App::get().later([this, command] { onCommand(command); });
        return;
    }
    if (e.message_type == atom("_NET_REQUEST_FRAME_EXTENTS")) return set(e.window, atom("_NET_FRAME_EXTENTS"), XA_CARDINAL, {BORDER, BORDER, BORDER + TITLE, BORDER});
    Client* c = find(e.window);
    if (!c) return;
    if (e.message_type == atom("_NET_ACTIVE_WINDOW")) {
        activate(c);
    } else if (e.message_type == atom("_NET_CLOSE_WINDOW")) {
        close(c);
    } else if (e.message_type == atom("WM_CHANGE_STATE") && e.data.l[0] == IconicState) {
        minimize(c);
    } else if (e.message_type == atom("_NET_WM_STATE")) {
        for (const long which : {e.data.l[1], e.data.l[2]}) {
            auto wanted = [&](bool now) { return e.data.l[0] == 2 ? !now : e.data.l[0] == 1; };
            if (static_cast<Atom>(which) == atom("_NET_WM_STATE_FULLSCREEN")) setFullscreen(c, wanted(c->fullscreen));
            else if (static_cast<Atom>(which) == atom("_NET_WM_STATE_MAXIMIZED_VERT")) setMaximized(c, wanted(c->maximized));
        }
    } else if (e.message_type == atom("_NET_WM_MOVERESIZE")) {
        // Programs with their own title bar ask us to do the dragging: 0-7 are the edges, clockwise.
        constexpr int EDGES[] = {TOP | LEFT, TOP, TOP | RIGHT, RIGHT, BOTTOM | RIGHT, BOTTOM, BOTTOM | LEFT, LEFT, MOVE};
        if (e.data.l[2] >= 0 && e.data.l[2] <= 8) {
            XUngrabPointer(display_, CurrentTime);
            drag(c, EDGES[e.data.l[2]], {static_cast<int>(e.data.l[0]), static_cast<int>(e.data.l[1])});
        }
    }
}

void WindowManager::handle(XEvent& e) {
    switch (e.type) {
    case MapRequest:
        if (Client* c = find(e.xmaprequest.window)) activate(c);
        else manage(e.xmaprequest.window, false);
        break;
    case UnmapNotify:
        if (Client* c = find(e.xunmap.window); c && c->window == e.xunmap.window) {
            if (c->ignoreUnmap > 0) c->ignoreUnmap--;
            else unmanage(c, false);
        }
        break;
    case DestroyNotify:
        if (Client* c = find(e.xdestroywindow.window); c && c->window == e.xdestroywindow.window) unmanage(c, true);
        break;
    case ConfigureRequest: {
        const XConfigureRequestEvent& r = e.xconfigurerequest;
        Client* c = find(r.window);
        if (!c) {
            XWindowChanges changes{r.x, r.y, r.width, r.height, r.border_width, r.above, r.detail};
            XConfigureWindow(display_, r.window, static_cast<unsigned>(r.value_mask), &changes);
            break;
        }
        Rect b = c->bounds;
        if (!c->maximized && !c->fullscreen) {
            const Insets in = edges(c);
            if (r.value_mask & CWWidth) b.w = r.width + in.left + in.right;
            if (r.value_mask & CWHeight) b.h = r.height + in.top + in.bottom;
            if (r.value_mask & CWX) b.x = r.x - in.left;
            if (r.value_mask & CWY) b.y = std::max(area_.y, r.y - in.top);
        }
        moveResize(c, b);
        break;
    }
    case PropertyNotify: {
        Client* c = find(e.xproperty.window);
        if (!c) break;
        const Atom a = e.xproperty.atom;
        if (a == atom("_NET_WM_NAME") || a == XA_WM_NAME) readTitle(c);
        else if (a == atom("_NET_WM_ICON")) readIcon(c);
        else if (a == XA_WM_NORMAL_HINTS || a == XA_WM_HINTS || a == atom("_MOTIF_WM_HINTS")) {
            const bool framed = c->decorated;
            const Rect inside = c->bounds.inset(edges(c));
            readHints(c);
            if (framed != c->decorated) {
                const Insets in = edges(c);
                moveResize(c, {inside.x - in.left, std::max(area_.y, inside.y - in.top), inside.w + in.left + in.right, inside.h + in.top + in.bottom});
            }
        } else break;
        paint(c);
        if (changed) changed();
        break;
    }
    case Expose:
        if (Client* c = find(e.xexpose.window); c && e.xexpose.count == 0) paint(c);
        break;
    case ButtonPress:
        if (Client* c = find(e.xbutton.window)) {
            if (e.xbutton.window == c->window) {
                if (c != focus_ || stack_.back() != c) activate(c);
                XAllowEvents(display_, ReplayPointer, CurrentTime);
            } else {
                pressFrame(c, e.xbutton);
            }
        }
        break;
    case ButtonRelease:
        if (Client* c = find(e.xbutton.window); c && c->pressed) {
            const int b = c->pressed;
            const bool fire = c->over;
            c->pressed = 0;
            paint(c);
            if (!fire) break;
            if (b == CLOSE) close(c);
            else if (b == MAXIMIZE) toggleMaximized(c);
            else if (b == MINIMIZE) minimize(c);
        }
        break;
    case MotionNotify:
        if (Client* c = find(e.xmotion.window); c && e.xmotion.window == c->frame) {
            const Point p{e.xmotion.x, e.xmotion.y};
            if (c->pressed) {
                const bool over = buttonRect(c, static_cast<Button>(c->pressed)).contains(p);
                if (over != c->over) {
                    c->over = over;
                    paint(c);
                }
            } else {
                const int edge = buttonAt(c, p) != NO_BUTTON || c->maximized ? NONE : edgeAt(c, p);
                XDefineCursor(display_, c->frame, cursors_[edge]);
            }
        }
        break;
    case KeyPress:
        for (const Shortcut& s : shortcuts_) {
            if (XKeysymToKeycode(display_, s.key) != e.xkey.keycode) continue;
            if (s.modifiers != (e.xkey.state & (ShiftMask | ControlMask | Mod1Mask | Mod4Mask))) continue;
            App::get().later(s.action);
            break;
        }
        break;
    case ClientMessage: message(e.xclient); break;
    }
}
