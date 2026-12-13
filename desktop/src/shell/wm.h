// The window manager: puts a Metal frame around every program's windows, and moves, resizes,
// stacks and focuses them. It speaks EWMH, so programs from anywhere behave.
//
// It has its own connection to the X server, because the toolkit's windows in this process
// (the Shut Down dialog, say) must ask to be managed like any other program's.
#pragma once

#include "kit/app.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class WindowManager {
public:
    struct Client {
        XWindow window = 0, frame = 0;
        kit::Rect bounds;         // of the frame, on the screen
        kit::Rect restore;        // before it was maximised or went full screen
        std::string title, wmClass;
        kit::Icon icon;
        kit::FrameKind kind = kit::FrameKind::Normal;
        XWindow owner = 0;        // the window this one is a dialog of
        XSizeHints hints{};
        bool decorated = true, dialog = false, resizable = true;
        bool maximized = false, fullscreen = false, minimized = false;
        bool deletes = false, takesFocus = false, wantsInput = true;
        int ignoreUnmap = 0;      // unmappings we caused ourselves
        int pressed = 0;          // the title button held down
        bool over = false;        // and whether the pointer is still on it
    };

    // Throws std::runtime_error when another window manager is running.
    WindowManager();
    ~WindowManager();

    // In the order they were opened; dialogs and other helpers aside.
    std::vector<Client*> clients() const;
    Client* focused() const { return focus_; }
    bool hasDialog(const Client* c) const;

    void activate(Client* c);  // restores, raises and focuses
    void minimize(Client* c);
    void toggleMaximized(Client* c);
    void close(Client* c);     // asks; the program may refuse
    void closeAll();
    void minimizeAll();
    void tile();
    void cycle(bool backwards);
    void setWorkArea(const kit::Rect& screen, const kit::Rect& area);
    // The desktop goes below every window and the taskbar above all but full-screen ones.
    void setShellWindows(XWindow desktop, XWindow taskbar);
    void restack();
    void repaintFrames();

    std::function<void()> changed;                          // the list, a title or the focus
    std::function<kit::Icon(const std::string& wmClass)> houseIcon;  // instead of the window's own; may be empty
    std::function<kit::Icon(const std::string& wmClass)> iconFor;    // for windows that bring none
    std::function<void(const std::string& command)> onCommand;     // from askDesktop()
    bool outlineDrag = true;

    struct Shortcut {
        KeySym key;
        unsigned modifiers;
        std::function<void()> action;
    };
    void addShortcut(KeySym key, unsigned modifiers, std::function<void()> action);

private:
    enum Edge { NONE = 0, LEFT = 1, RIGHT = 2, TOP = 4, BOTTOM = 8, MOVE = 16 };
    enum Button { NO_BUTTON, MENU, MINIMIZE, MAXIMIZE, CLOSE };

    void dispatch();
    void handle(XEvent& e);
    void manage(XWindow w, bool starting);
    void unmanage(Client* c, bool gone);
    Client* find(XWindow w) const;  // by its own window or its frame

    Atom atom(const char* name);
    std::vector<long> cardinals(XWindow w, Atom property, long limit = 64) const;
    std::string text(XWindow w, Atom property) const;
    void set(XWindow w, Atom property, Atom type, const std::vector<long>& values);
    void readTitle(Client* c);
    void readHints(Client* c);
    void readIcon(Client* c);
    void publishState(Client* c);
    void publishList();

    kit::Insets edges(const Client* c) const;
    void place(Client* c, bool positioned);
    void moveResize(Client* c, kit::Rect frame);
    void constrain(const Client* c, int& w, int& h) const;
    void setMaximized(Client* c, bool on);
    void setFullscreen(Client* c, bool on);
    void focus(Client* c);
    void focusTop();
    void raise(Client* c);

    void paint(Client* c);
    kit::Rect buttonRect(const Client* c, Button b) const;
    Button buttonAt(const Client* c, kit::Point p) const;
    int edgeAt(const Client* c, kit::Point p) const;
    void pressFrame(Client* c, const XButtonEvent& e);
    void drag(Client* c, int edge, kit::Point from);
    void windowMenu(Client* c);
    void message(const XClientMessageEvent& e);

    Display* display_;
    XWindow root_, check_;
    std::map<std::string, Atom> atoms_;
    std::vector<std::unique_ptr<Client>> clients_;
    std::vector<Client*> stack_;  // bottom to top
    Client* focus_ = nullptr;
    kit::Rect screen_, area_;
    XWindow desktop_ = 0, taskbar_ = 0;
    std::vector<Shortcut> shortcuts_;
    std::map<int, XCursorHandle> cursors_;
    bool dragging_ = false;  // drag() is reading the events itself
    int cascade_ = 0;
    Client* lastPress_ = nullptr;
    Time lastPressTime_ = 0;
};
