#include "kit/app.h"

#include "kit/menu.h"
#include "kit/x11.h"

#include <fontconfig/fontconfig.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <clocale>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace kit {

using Clock = std::chrono::steady_clock;

namespace {

App* theApp = nullptr;

// Windows of other programs come and go between a request and its answer, so errors about
// them are expected. COFFEEOS_DEBUG=1 prints them.
int onXError(Display* display, XErrorEvent* e) {
    static const bool debug = std::getenv("COFFEEOS_DEBUG") != nullptr;
    if (debug) {
        char text[160];
        XGetErrorText(display, e->error_code, text, sizeof text);
        std::fprintf(stderr, "X error: %s (request %d, resource 0x%lx)\n", text, e->request_code, e->resourceid);
    }
    return 0;
}

int modifiers(unsigned state) {
    return (state & ShiftMask ? SHIFT : 0) | (state & ControlMask ? CTRL : 0) | (state & Mod1Mask ? ALT : 0) |
           (state & Mod4Mask ? SUPER : 0);
}

}  // namespace

// ---- Timer ---------------------------------------------------------------------------------

Timer::Timer(int ms, std::function<void()> action, bool repeats)
    : ms_(ms), action_(std::move(action)), repeats_(repeats) {
    App::get().timers_.push_back(this);
}

Timer::~Timer() { App::get().timers_.remove(this); }

void Timer::start() {
    running_ = true;
    due_ = Clock::now() + std::chrono::milliseconds(ms_);
}

// ---- App -----------------------------------------------------------------------------------

App& App::get() { return *theApp; }

App& App::start(const char* windowClass) {
    if (theApp) return *theApp;
    std::setlocale(LC_CTYPE, "");
    FcInit();
    Display* display = XOpenDisplay(nullptr);
    if (!display) throw std::runtime_error("cannot open the display");
    XSetErrorHandler(onXError);
    theApp = new App();  // lives as long as the process
    App& a = *theApp;
    a.display_ = display;
    a.root_ = DefaultRootWindow(display);
    a.class_ = windowClass;
    XSetLocaleModifiers("");
    a.inputMethod_ = XOpenIM(display, nullptr, nullptr, nullptr);
    a.hidden_ = XCreateSimpleWindow(display, a.root_, -10, -10, 1, 1, 0, 0, 0);
    XSelectInput(display, a.hidden_, PropertyChangeMask);
    XSelectInput(display, a.root_, PropertyChangeMask | StructureNotifyMask);
    return a;
}

int App::screenWidth() const { return DisplayWidth(display_, DefaultScreen(display_)); }
int App::screenHeight() const { return DisplayHeight(display_, DefaultScreen(display_)); }

Atom App::atom(const char* name) {
    auto [at, fresh] = atoms_.try_emplace(name, None);
    if (fresh) at->second = XInternAtom(display_, name, False);
    return at->second;
}

void App::run() {
    while (!quit_) pass(60000);
}

void App::runUntil(const std::function<bool()>& done) {
    while (!quit_ && !done()) pass(60000);
}

void App::later(std::function<void()> action) { later_.push_back(std::move(action)); }

void App::removeSource(int fd) {
    std::erase_if(sources_, [fd](const Source& s) { return s.fd == fd; });
}

// One turn of the loop: handle what has arrived and redraw, or sleep until something happens.
// A turn that did something never sleeps, so whoever is waiting gets to look at the result.
void App::pass(int maxWait) {
    bool busy = !later_.empty();
    std::vector<std::function<void()>> tasks;
    tasks.swap(later_);
    for (auto& t : tasks) t();

    while (!quit_ && XPending(display_)) {
        XEvent event;
        XNextEvent(display_, &event);
        busy = true;
        dispatch(event);
        if (!later_.empty()) break;
    }
    for (const Source& s : std::vector<Source>(sources_))
        if (s.pending && s.pending()) {
            busy = true;
            s.dispatch();
        }

    const auto now = Clock::now();
    for (Timer* t : std::vector<Timer*>(timers_.begin(), timers_.end())) {
        // An earlier timer's action may have destroyed this one.
        if (std::find(timers_.begin(), timers_.end(), t) == timers_.end()) continue;
        if (!t->running_ || t->due_ > now) continue;
        if (t->repeats_) t->due_ = now + std::chrono::milliseconds(t->ms_);
        else t->running_ = false;
        const auto action = t->action_;
        busy = true;
        action();
    }

    for (const auto& [xid, window] : std::map<XWindow, Window*>(windows_))
        if (windows_.count(xid)) window->flush();
    XFlush(display_);
    if (busy || quit_ || !later_.empty() || XPending(display_)) return;

    auto wait = std::chrono::milliseconds(maxWait);
    for (const Timer* t : timers_)
        if (t->running_) wait = std::min(wait, std::chrono::ceil<std::chrono::milliseconds>(t->due_ - Clock::now()));
    std::vector<pollfd> fds{{ConnectionNumber(display_), POLLIN, 0}};
    for (const Source& s : sources_) {
        if (s.pending && s.pending()) wait = std::chrono::milliseconds(0);
        fds.push_back({s.fd, POLLIN, 0});
    }
    if (poll(fds.data(), fds.size(), static_cast<int>(std::max<long long>(0, wait.count()))) <= 0) return;
    for (std::size_t i = 1; i < fds.size(); i++) {
        if (!fds[i].revents) continue;
        const int fd = fds[i].fd;
        auto s = std::find_if(sources_.begin(), sources_.end(), [fd](const Source& x) { return x.fd == fd; });
        if (s != sources_.end()) {
            const auto action = s->dispatch;
            action();
        }
    }
}

void App::dispatch(XEvent& event) {
    switch (event.type) {
    case KeyPress:
    case KeyRelease: time_ = event.xkey.time; break;
    case ButtonPress:
    case ButtonRelease: time_ = event.xbutton.time; break;
    case MotionNotify: time_ = event.xmotion.time; break;
    case PropertyNotify: time_ = event.xproperty.time; break;
    }
    if (XFilterEvent(&event, None)) return;
    if (event.type == MappingNotify) XRefreshKeyboardMapping(&event.xmapping);
    if (filter && filter(event)) return;

    if (event.type == ConfigureNotify && event.xconfigure.window == root_) {
        XRRUpdateConfiguration(&event);
        if (screenChanged) screenChanged();
        return;
    }
    if (event.type == PropertyNotify && event.xproperty.window == root_) {
        if (event.xproperty.atom == atom("_COFFEEOS_SETTINGS") && settingsChanged) settingsChanged();
        return;
    }
    if (event.xany.window == hidden_) {
        if (event.type == SelectionRequest) {
            answerSelection(event.xselectionrequest);
        } else if (event.type == SelectionClear) {
            clipboard_.clear();
        } else if (event.type == SelectionNotify) {
            if (event.xselection.property == None) received_ = true;  // nothing to paste
        } else if (event.type == PropertyNotify && event.xproperty.atom == atom("_COFFEEOS_PASTE") &&
                   event.xproperty.state == PropertyNewValue) {
            // Large pastes arrive in pieces (INCR); an empty piece ends them.
            static bool pieces = false;
            Atom type;
            int format;
            unsigned long n, left;
            unsigned char* data = nullptr;
            XGetWindowProperty(display_, hidden_, event.xproperty.atom, 0, 64 * 1024 * 1024, True, AnyPropertyType,
                               &type, &format, &n, &left, &data);
            if (type == atom("INCR")) {
                pieces = true;
                incoming_.clear();
            } else {
                if (data && format == 8) incoming_.append(reinterpret_cast<char*>(data), n);
                if (!pieces || n == 0) {
                    received_ = true;
                    pieces = false;
                }
            }
            if (data) XFree(data);
        }
        return;
    }
    if (auto w = windows_.find(event.xany.window); w != windows_.end()) w->second->handle(event);
}

void App::announceSettings() {
    const long stamp = static_cast<long>(Clock::now().time_since_epoch().count() & 0x7FFFFFFF);
    XChangeProperty(display_, root_, atom("_COFFEEOS_SETTINGS"), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&stamp), 1);
}

void App::restyle() {
    for (const auto& [xid, window] : windows_) {
        window->root_.themeTree();
        window->repaint();
    }
}

void App::setClipboard(const std::string& text) {
    clipboard_ = text;
    XSetSelectionOwner(display_, atom("CLIPBOARD"), hidden_, time_);
    XSetSelectionOwner(display_, XA_PRIMARY, hidden_, time_);
}

std::string App::clipboard() {
    const Atom selection = atom("CLIPBOARD");
    const XWindow owner = XGetSelectionOwner(display_, selection);
    if (owner == hidden_) return clipboard_;
    if (owner == None) return {};
    received_ = false;
    incoming_.clear();
    XDeleteProperty(display_, hidden_, atom("_COFFEEOS_PASTE"));
    XConvertSelection(display_, selection, atom("UTF8_STRING"), atom("_COFFEEOS_PASTE"), hidden_, time_);
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (!received_ && !quit_ && Clock::now() < deadline) pass(50);
    return std::move(incoming_);
}

void App::answerSelection(const XSelectionRequestEvent& request) {
    XSelectionEvent reply{};
    reply.type = SelectionNotify;
    reply.requestor = request.requestor;
    reply.selection = request.selection;
    reply.target = request.target;
    reply.time = request.time;
    reply.property = request.property ? request.property : request.target;
    const Atom utf8 = atom("UTF8_STRING"), plain = atom("text/plain;charset=utf-8"), targets = atom("TARGETS");
    if (request.target == targets) {
        const Atom offered[] = {targets, utf8, plain, XA_STRING};
        XChangeProperty(display_, request.requestor, reply.property, XA_ATOM, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(offered), std::size(offered));
    } else if (request.target == utf8 || request.target == plain || request.target == XA_STRING) {
        const std::size_t limit = static_cast<std::size_t>(XExtendedMaxRequestSize(display_)) * 4 - 1024;
        XChangeProperty(display_, request.requestor, reply.property, request.target, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(clipboard_.data()),
                        static_cast<int>(std::min(clipboard_.size(), limit)));
    } else {
        reply.property = None;
    }
    XSendEvent(display_, request.requestor, False, 0, reinterpret_cast<XEvent*>(&reply));
}

// ---- Window ----------------------------------------------------------------------------------

void putImage(Display* display, XWindow window, GC gc, cairo_surface_t* image, const Rect& r) {
    cairo_surface_flush(image);
    XImage x{};
    x.width = cairo_image_surface_get_width(image);
    x.height = cairo_image_surface_get_height(image);
    x.format = ZPixmap;
    x.data = reinterpret_cast<char*>(cairo_image_surface_get_data(image));
    x.byte_order = LSBFirst;
    x.bitmap_unit = 32;
    x.bitmap_bit_order = LSBFirst;
    x.bitmap_pad = 32;
    x.depth = 24;
    x.bytes_per_line = cairo_image_surface_get_stride(image);
    x.bits_per_pixel = 32;
    XInitImage(&x);
    XPutImage(display, window, gc, &x, r.x, r.y, r.x, r.y, static_cast<unsigned>(r.w), static_cast<unsigned>(r.h));
}

namespace {
// The dialog that has this process's attention, if any. Other windows wait for it.
std::vector<Window*> modal;
}  // namespace

Window::Window(Kind kind)
    : kind_(kind), tooltipTimer_(450, [this] {
          if (!hover_ || kind_ == Kind::Popup || menuOpen()) return;
          const Point origin = screenPosition();
          const Point local = hover_->toWindow({0, 0});
          const std::string text = hover_->tooltipAt({tooltipAt_.x - origin.x - local.x, tooltipAt_.y - origin.y - local.y});
          if (text.empty()) return;
          class Tip : public Component {
          public:
              explicit Tip(std::string t) : text_(std::move(t)) {}
              Size preferredSize() const override { return {textWidth(SMALL_FONT, text_) + 8, metrics(SMALL_FONT).height() + 4}; }
              void paint(Graphics& g) override {
                  g.setColor(accentLight());
                  g.fillRect(0, 0, width(), height());
                  g.setColor(accent());
                  g.drawRect(0, 0, width() - 1, height() - 1);
                  g.setFont(SMALL_FONT);
                  g.setColor(BLACK);
                  g.drawString(text_, 4, 2 + metrics(SMALL_FONT).ascent);
              }
              std::string text_;
          };
          App& app = App::get();
          tooltip_ = std::make_unique<Window>(Kind::Popup);
          tooltip_->root().setLayout(borderLayout());
          tooltip_->root().add(new Tip(text));
          const Size s = tooltip_->root().preferredSize();
          int x = std::min(tooltipAt_.x + 4, app.screenWidth() - s.w), y = tooltipAt_.y + 20;
          if (y + s.h > app.screenHeight()) y = tooltipAt_.y - s.h - 6;
          tooltip_->setBounds({std::max(0, x), y, s.w, s.h});
          tooltip_->show();
      }, false) {
    App& app = App::get();
    Display* d = app.display();
    XSetWindowAttributes a{};
    a.background_pixmap = None;
    a.bit_gravity = NorthWestGravity;
    a.override_redirect = kind == Kind::Popup || kind == Kind::Raw;
    a.save_under = kind == Kind::Popup;
    a.event_mask = ExposureMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                   EnterWindowMask | LeaveWindowMask | StructureNotifyMask | FocusChangeMask;
    xid_ = XCreateWindow(d, app.root(), 0, 0, 320, 240, 0, CopyFromParent, InputOutput, CopyFromParent,
                         CWBackPixmap | CWBitGravity | CWOverrideRedirect | CWSaveUnder | CWEventMask, &a);
    app.windows_[xid_] = this;
    root_.window_ = this;
    root_.setLayout(borderLayout());

    if (app.inputMethod_)
        inputContext_ = XCreateIC(app.inputMethod_, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                                  XNClientWindow, xid_, nullptr);
    Atom protocols[] = {app.atom("WM_DELETE_WINDOW")};
    XSetWMProtocols(d, xid_, protocols, 1);
    XClassHint hint{const_cast<char*>(app.class_.c_str()), const_cast<char*>("CoffeeOS")};
    XSetClassHint(d, xid_, &hint);
    const long pid = getpid();
    XChangeProperty(d, xid_, app.atom("_NET_WM_PID"), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&pid), 1);
    const Atom type = app.atom(kind == Kind::Normal   ? "_NET_WM_WINDOW_TYPE_NORMAL"
                               : kind == Kind::Dialog ? "_NET_WM_WINDOW_TYPE_DIALOG"
                                                      : "_NET_WM_WINDOW_TYPE_POPUP_MENU");
    XChangeProperty(d, xid_, app.atom("_NET_WM_WINDOW_TYPE"), XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&type), 1);
}

Window::~Window() {
    App& app = App::get();
    std::erase(modal, this);
    tooltip_.reset();
    root_.removeAll();
    app.windows_.erase(xid_);
    if (inputContext_) XDestroyIC(inputContext_);
    if (image_) cairo_surface_destroy(image_);
    XDestroyWindow(app.display(), xid_);
}

void Window::show() {
    if (shown_) return;
    shown_ = true;
    applyHints();
    XMapRaised(App::get().display(), xid_);
    if (kind_ == Kind::Dialog) modal.push_back(this);
    repaint();
}

void Window::hide() {
    if (!shown_) return;
    shown_ = false;
    std::erase(modal, this);
    hideTooltip();
    XUnmapWindow(App::get().display(), xid_);
}

void Window::raise() { XRaiseWindow(App::get().display(), xid_); }

void Window::setBounds(const Rect& r) {
    const bool sized = r.w != bounds_.w || r.h != bounds_.h;
    bounds_ = {r.x, r.y, std::max(1, r.w), std::max(1, r.h)};
    XMoveResizeWindow(App::get().display(), xid_, r.x, r.y, static_cast<unsigned>(bounds_.w), static_cast<unsigned>(bounds_.h));
    if (sized) {
        applyHints();
        invalidateLayout();
    }
}

void Window::pack() {
    const Size s = root_.preferredSize();
    setSize(s.w, s.h);
}

Point Window::screenPosition() const {
    App& app = App::get();
    int x = 0, y = 0;
    XWindow child;
    XTranslateCoordinates(app.display(), xid_, app.root(), 0, 0, &x, &y, &child);
    return {x, y};
}

void Window::setTitle(const std::string& title) {
    if (title == title_) return;
    title_ = title;
    App& app = App::get();
    XChangeProperty(app.display(), xid_, app.atom("_NET_WM_NAME"), app.atom("UTF8_STRING"), 8, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(title.data()), static_cast<int>(title.size()));
    XStoreName(app.display(), xid_, title.c_str());
}

void Window::setIcon(const Icon& icon) {
    std::vector<unsigned long> data;
    for (int side : {16, 32}) {
        data.push_back(static_cast<unsigned long>(side));
        data.push_back(static_cast<unsigned long>(side));
        const auto pixels = icon.pixels(side);
        data.insert(data.end(), pixels.begin(), pixels.end());
    }
    App& app = App::get();
    XChangeProperty(app.display(), xid_, app.atom("_NET_WM_ICON"), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(data.data()), static_cast<int>(data.size()));
}

void Window::setOwner(const Window* owner) {
    if (owner) XSetTransientForHint(App::get().display(), xid_, owner->xid());
}

void Window::setFrameKind(FrameKind kind) {
    const long value = static_cast<long>(kind);
    App& app = App::get();
    XChangeProperty(app.display(), xid_, app.atom("_COFFEEOS_FRAME"), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&value), 1);
}

void Window::setResizable(bool resizable) {
    resizable_ = resizable;
    applyHints();
}

void Window::setMinimumSize(Size s) {
    minimum_ = s;
    applyHints();
}

void Window::applyHints() {
    if (kind_ == Kind::Popup || kind_ == Kind::Raw) return;
    XSizeHints h{};
    h.flags = PMinSize;
    h.min_width = resizable_ ? minimum_.w : bounds_.w;
    h.min_height = resizable_ ? minimum_.h : bounds_.h;
    if (!resizable_) {
        h.flags |= PMaxSize;
        h.max_width = bounds_.w;
        h.max_height = bounds_.h;
    }
    XSetWMNormalHints(App::get().display(), xid_, &h);
    XWMHints w{};
    w.flags = InputHint;
    w.input = True;
    XSetWMHints(App::get().display(), xid_, &w);
}

void Window::invalidateLayout() {
    layoutDirty_ = true;
    repaint();
}

void Window::repaint(const Rect& r) { dirty_ = dirty_.unite(r.intersect({0, 0, bounds_.w, bounds_.h})); }

void Window::flush() {
    if (!shown_ || (dirty_.empty() && !layoutDirty_)) return;
    if (layoutDirty_) {
        root_.setBounds({0, 0, bounds_.w, bounds_.h});
        // Laying out can itself change something (a scrollbar appears), so let it settle.
        for (int i = 0; i < 3 && layoutDirty_; i++) {
            layoutDirty_ = false;
            root_.layoutTree();
        }
        layoutDirty_ = false;
        dirty_ = {0, 0, bounds_.w, bounds_.h};
    }
    if (!image_ || cairo_image_surface_get_width(image_) != bounds_.w || cairo_image_surface_get_height(image_) != bounds_.h) {
        if (image_) cairo_surface_destroy(image_);
        image_ = cairo_image_surface_create(CAIRO_FORMAT_RGB24, bounds_.w, bounds_.h);
        dirty_ = {0, 0, bounds_.w, bounds_.h};
    }
    const Rect r = dirty_;
    dirty_ = {};
    cairo_t* cr = cairo_create(image_);
    Graphics g(cr);
    g.clip(r);
    g.setColor(control());
    g.fillRect(r);
    root_.paintTree(g, r);
    cairo_destroy(cr);
    Display* d = App::get().display();
    putImage(d, xid_, DefaultGC(d, DefaultScreen(d)), image_, r);
}

void Window::setFocus(Component* c) {
    if (focus_ == c) return;
    Component* old = focus_;
    focus_ = c;
    if (old) old->focusLost();
    if (focus_ == c && c) c->focusGained();
}

void Window::forget(const Component* c) {
    if (focus_ == c) focus_ = nullptr;
    if (pressed_ == c) pressed_ = nullptr;
    if (hover_ == c) {
        hover_ = nullptr;
        hideTooltip();
    }
}

void Window::release() { pressed_ = nullptr; }

void Window::setCursor(Cursor c) {
    if (c == cursor_) return;
    cursor_ = c;
    static std::map<Cursor, XCursorHandle> made;
    Display* d = App::get().display();
    auto [at, fresh] = made.try_emplace(c, None);
    if (fresh) {
        const unsigned shape = c == Cursor::Text      ? XC_xterm
                               : c == Cursor::ResizeH ? XC_sb_h_double_arrow
                               : c == Cursor::ResizeV ? XC_sb_v_double_arrow
                               : c == Cursor::Cross   ? XC_crosshair
                               : c == Cursor::Hand    ? XC_hand2
                                                      : XC_left_ptr;
        at->second = XCreateFontCursor(d, shape);
    }
    XDefineCursor(d, xid_, at->second);
}

void Window::hideTooltip() {
    tooltipTimer_.stop();
    tooltip_.reset();
}

void Window::handle(XEvent& event) {
    // A dialog blocks the windows behind it; clicking one brings the dialog forward.
    const bool input = event.type == ButtonPress || event.type == ButtonRelease || event.type == MotionNotify ||
                       event.type == KeyPress || event.type == ClientMessage;
    if (input && !modal.empty() && modal.back() != this && kind_ != Kind::Popup) {
        if (event.type != MotionNotify && event.type != ButtonRelease) modal.back()->raise();
        return;
    }
    switch (event.type) {
    case Expose: {
        const Rect r{event.xexpose.x, event.xexpose.y, event.xexpose.width, event.xexpose.height};
        const bool fits = image_ && !layoutDirty_ && cairo_image_surface_get_width(image_) == bounds_.w &&
                          cairo_image_surface_get_height(image_) == bounds_.h;
        Display* d = App::get().display();
        if (fits) putImage(d, xid_, DefaultGC(d, DefaultScreen(d)), image_, r);
        else repaint(r);
        break;
    }
    case ConfigureNotify:
        if (event.xconfigure.window == xid_ &&
            (event.xconfigure.width != bounds_.w || event.xconfigure.height != bounds_.h)) {
            bounds_.w = event.xconfigure.width;
            bounds_.h = event.xconfigure.height;
            invalidateLayout();
            resized();
        }
        break;
    case FocusIn:
    case FocusOut:
        if (event.xfocus.mode == NotifyGrab || event.xfocus.mode == NotifyUngrab ||
            event.xfocus.detail == NotifyPointer || event.xfocus.detail == NotifyInferior)
            break;
        active_ = event.type == FocusIn;
        if (inputContext_) active_ ? XSetICFocus(inputContext_) : XUnsetICFocus(inputContext_);
        if (focus_) active_ ? focus_->focusGained() : focus_->focusLost();
        activeChanged();
        break;
    case ClientMessage:
        if (static_cast<Atom>(event.xclient.data.l[0]) == App::get().atom("WM_DELETE_WINDOW")) closeRequested();
        break;
    case KeyPress:
        hideTooltip();
        sendKey(event.xkey);
        break;
    case ButtonPress:
    case ButtonRelease:
    case MotionNotify:
    case EnterNotify:
    case LeaveNotify: sendMouse(event); break;
    }
}

void Window::updateHover(Component* c, Point, Point screen) {
    tooltipAt_ = screen;
    if (c != hover_) {
        hideTooltip();
        Component* old = hover_;
        hover_ = c;
        if (old) old->mouseExited();
        if (hover_ == c && c) c->mouseEntered();
    }
    if (!tooltip_ && hover_) tooltipTimer_.start();
}

void Window::sendMouse(XEvent& event) {
    if (event.type == EnterNotify || event.type == LeaveNotify) {
        if (event.xcrossing.mode != NotifyNormal) return;
        if (event.type == LeaveNotify && !pressed_) {
            updateHover(nullptr, {}, {});
            hideTooltip();
        }
        return;
    }
    const bool motion = event.type == MotionNotify;
    const Point at = motion ? Point{event.xmotion.x, event.xmotion.y} : Point{event.xbutton.x, event.xbutton.y};
    const Point screen = motion ? Point{event.xmotion.x_root, event.xmotion.y_root}
                                : Point{event.xbutton.x_root, event.xbutton.y_root};
    MouseEvent e;
    e.root = screen;
    e.mods = modifiers(motion ? event.xmotion.state : event.xbutton.state);
    auto local = [&](Component* c) {
        const Point origin = c->toWindow({0, 0});
        e.x = at.x - origin.x;
        e.y = at.y - origin.y;
    };
    Component* under = root_.childAt(at);

    if (motion) {
        if (pressed_) {
            local(pressed_);
            e.button = button_;
            pressed_->mouseDragged(e);
            return;
        }
        updateHover(under, at, screen);
        local(under);
        setCursor(under->cursor);
        under->mouseMoved(e);
        return;
    }

    hideTooltip();
    const unsigned button = event.xbutton.button;
    if (event.type == ButtonPress && button >= 4 && button <= 7) {
        const int dx = button == 6 ? -1 : button == 7 ? 1 : 0, dy = button == 4 ? -1 : button == 5 ? 1 : 0;
        for (Component* c = under; c; c = c->parent())
            if (c->mouseWheel(dx, dy, e.mods)) break;
        return;
    }
    if (event.type == ButtonPress) {
        const bool again = event.xbutton.time - lastPressTime_ < 400 && static_cast<int>(button) == button_ &&
                           std::abs(at.x - lastPress_.x) < 5 && std::abs(at.y - lastPress_.y) < 5;
        clicks_ = again ? clicks_ + 1 : 1;
        lastPressTime_ = event.xbutton.time;
        lastPress_ = at;
        button_ = static_cast<int>(button);
        pressed_ = under;
        if (under->focusable && under->enabled()) setFocus(under);
        e.button = button_;
        e.clicks = clicks_;
        local(under);
        if (under->enabled()) under->mousePressed(e);
    } else if (pressed_) {
        Component* c = pressed_;
        pressed_ = nullptr;
        e.button = button_;
        e.clicks = clicks_;
        local(c);
        if (c->enabled()) c->mouseReleased(e);
        if (closed) return;
        updateHover(root_.childAt(at), at, screen);
    }
}

void Window::sendKey(XKeyEvent& event) {
    KeyEvent e;
    e.mods = modifiers(event.state);
    char text[128];
    int n = 0;
    if (inputContext_) {
        Status status;
        n = Xutf8LookupString(inputContext_, &event, text, sizeof text, &e.sym, &status);
        if (status == XBufferOverflow) n = 0;
    } else {
        n = XLookupString(&event, text, sizeof text, &e.sym, nullptr);
    }
    e.text.assign(text, static_cast<std::size_t>(std::max(0, n)));

    for (Component* c = focus_; c && !e.consumed; c = c->parent()) {
        c->keyPressed(e);
        if (closed) return;
    }
    if (!e.consumed && (e.sym == XK_Tab || e.sym == XK_ISO_Left_Tab) && !(e.mods & (CTRL | ALT))) {
        focusNext(e.mods & SHIFT);
        return;
    }
    if (!e.consumed) unhandledKey(e);
}

void Window::focusNext(bool backwards) {
    std::vector<Component*> order;
    const std::function<void(Component*)> collect = [&](Component* c) {
        if (!c->visible() || !c->enabled()) return;
        if (c->focusable) order.push_back(c);
        for (const auto& k : c->children()) collect(k.get());
    };
    collect(&root_);
    if (order.empty()) return;
    const auto at = std::find(order.begin(), order.end(), focus_);
    const std::size_t n = order.size();
    std::size_t i = at == order.end() ? (backwards ? 0 : n - 1) : static_cast<std::size_t>(at - order.begin());
    setFocus(order[backwards ? (i + n - 1) % n : (i + 1) % n]);
}

}  // namespace kit
