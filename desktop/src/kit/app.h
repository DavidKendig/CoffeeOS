// The X11 side: one App per process, with its event loop, timers and clipboard, and the
// Windows it shows.
#pragma once

#include "kit/component.h"
#include "kit/theme.h"

#include "kit/x11.h"

#include <chrono>
#include <list>
#include <map>

namespace kit {

class Window;

class Timer {
public:
    Timer(int ms, std::function<void()> action, bool repeats = true);
    ~Timer();
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
    void start();
    void stop() { running_ = false; }
    bool running() const { return running_; }

private:
    friend class App;
    int ms_;
    std::function<void()> action_;
    bool repeats_;
    bool running_ = false;
    std::chrono::steady_clock::time_point due_;
};

// Something besides the X connection that the loop waits for.
struct Source {
    int fd;
    std::function<void()> dispatch;
    std::function<bool()> pending;  // optional: true when data is already buffered
};

class App {
public:
    // Opens the display; throws std::runtime_error when there is none.
    static App& start(const char* windowClass);
    static App& get();

    Display* display() const { return display_; }
    XWindow root() const { return root_; }
    int screenWidth() const;
    int screenHeight() const;
    Atom atom(const char* name);
    const std::string& windowClass() const { return class_; }

    void run();                                       // until quit()
    void quit() { quit_ = true; }
    void runUntil(const std::function<bool()>& done);  // a nested loop, for dialogs and menus
    void pass(int maxWait);                           // one turn, sleeping at most that many ms
    bool quitting() const { return quit_; }
    void later(std::function<void()> action);         // on the next pass of the loop
    void addSource(Source source) { sources_.push_back(std::move(source)); }
    void removeSource(int fd);

    // Seen before any window sees it; return true to swallow it.
    std::function<bool(XEvent&)> filter;
    // The Control Panel changed something: reload settings, then repaint.
    std::function<void()> settingsChanged;
    std::function<void()> screenChanged;  // the display has a new size
    void announceSettings();  // tells every CoffeeOS process
    void restyle();           // repaints this process's windows in the current theme

    void setClipboard(const std::string& text);
    std::string clipboard();
    Time lastEventTime() const { return time_; }

    void beep() { XBell(display_, 0); }

private:
    friend class Timer;
    friend class Window;
    App() = default;
    void dispatch(XEvent& event);
    void answerSelection(const XSelectionRequestEvent& request);

    Display* display_ = nullptr;
    XWindow root_ = 0;
    XWindow hidden_ = 0;  // owns the clipboard
    XIM inputMethod_ = nullptr;
    std::string class_;
    std::map<std::string, Atom> atoms_;
    std::map<XWindow, Window*> windows_;
    std::list<Timer*> timers_;
    std::vector<Source> sources_;
    std::vector<std::function<void()>> later_;
    std::string clipboard_;
    std::string incoming_;
    bool received_ = false;
    bool quit_ = false;
    Time time_ = CurrentTime;
};

// A window on screen with a component tree in it.
class Window {
public:
    enum class Kind {
        Normal,  // framed by the window manager
        Dialog,  // the same, and centred on its owner
        Popup,   // menus and tooltips: no frame, not managed
        Raw      // the desktop, taskbar and lock screen: no frame, not managed
    };
    explicit Window(Kind kind);
    virtual ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    Component& root() { return root_; }
    XWindow xid() const { return xid_; }

    void show();
    void hide();
    bool shown() const { return shown_; }
    void raise();
    void setBounds(const Rect& r);
    void setSize(int w, int h) { setBounds({bounds_.x, bounds_.y, w, h}); }
    void pack();  // shrinks or grows to the content's preferred size
    const Rect& bounds() const { return bounds_; }
    Point screenPosition() const;

    void setTitle(const std::string& title);
    const std::string& title() const { return title_; }
    void setIcon(const Icon& icon);
    void setOwner(const Window* owner);
    void setFrameKind(FrameKind kind);
    void setResizable(bool resizable);
    void setMinimumSize(Size s);

    void invalidateLayout();
    void repaint(const Rect& r);
    void repaint() { repaint({0, 0, bounds_.w, bounds_.h}); }
    void flush();  // draws what is pending now, instead of when the loop goes idle

    Component* focus() const { return focus_; }
    void setFocus(Component* c);
    bool active() const { return active_; }
    void forget(const Component* c);
    void setCursor(Cursor c);
    void release();  // ends a press whose drag the window manager or a menu took over

    virtual void closeRequested() { closed = true; }
    virtual void unhandledKey(KeyEvent&) {}
    virtual void resized() {}
    virtual void activeChanged() {}
    bool closed = false;

protected:
    virtual void handle(XEvent& event);

private:
    friend class App;
    void sendMouse(XEvent& event);
    void sendKey(XKeyEvent& event);
    void updateHover(Component* c, Point windowPoint, Point screen);
    void hideTooltip();
    void focusNext(bool backwards);
    void applyHints();

    Kind kind_;
    XWindow xid_ = 0;
    XIC inputContext_ = nullptr;
    Component root_;
    Rect bounds_{0, 0, 320, 240};
    std::string title_;
    bool shown_ = false, active_ = false, resizable_ = true, layoutDirty_ = true;
    Size minimum_{1, 1};
    Rect dirty_;
    cairo_surface_t* image_ = nullptr;

    Component* focus_ = nullptr;
    Component* pressed_ = nullptr;
    Component* hover_ = nullptr;
    int button_ = 0, clicks_ = 0;
    Point lastPress_;
    Time lastPressTime_ = 0;
    Cursor cursor_ = Cursor::Arrow;
    Timer tooltipTimer_;
    std::unique_ptr<Window> tooltip_;
    Point tooltipAt_;
};

// Copies part of an image surface to a window. Used by Window and by the window manager.
void putImage(Display* display, XWindow window, GC gc, cairo_surface_t* image, const Rect& r);

}  // namespace kit
