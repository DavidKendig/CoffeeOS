// Menus: the bar at the top of a window, popups, and their submenus.
#pragma once

#include "kit/component.h"

namespace kit {

class Window;

struct MenuItem {
    std::string text;
    std::function<void()> action;
    Icon icon = {};
    std::string accelerator = {};  // "Ctrl+Shift+S"
    bool enabled = true;
    std::optional<bool> checked = {};
    std::vector<MenuItem> submenu = {};
    std::string tip = {};
    bool separator = false;
};
using Menu = std::vector<MenuItem>;

inline MenuItem separator() {
    MenuItem m;
    m.separator = true;
    return m;
}
inline MenuItem submenu(std::string text, Icon icon, Menu items) {
    MenuItem m;
    m.text = std::move(text);
    m.icon = std::move(icon);
    m.submenu = std::move(items);
    return m;
}

struct PopupStyle {
    int stripe = 0;  // width of a band down the left edge, drawn by paintStripe
    std::function<void(Graphics&, int w, int h)> paintStripe;
    int minWidth = 0;
    int highlighted = -1;
    bool above = false;  // `at` is the menu's bottom left corner, not its top left
};

// Shows a menu at a screen position and waits until it is dismissed. The chosen item's action
// runs after the menu has closed. Returns false when nothing was chosen.
bool popupMenu(const Menu& menu, Point at, const PopupStyle& style = {});
// Closes the open menu, if any, without choosing.
void dismissMenu();
bool menuOpen();

// True when the key press is the accelerator ("Ctrl+N", "F5").
bool matches(const std::string& accelerator, const KeyEvent& e);

class MenuBar : public Component {
public:
    // Menus are built each time they open, so their checks and enabled items are current.
    void addMenu(const std::string& title, std::function<Menu()> build);
    bool runAccelerator(const KeyEvent& e);
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void mouseMoved(MouseEvent&) override;

private:
    struct Entry {
        std::string title;
        std::function<Menu()> build;
    };
    int entryAt(int x) const;
    int xOf(int index) const;
    std::vector<Entry> entries_;
    int open_ = -1, next_ = -1;
};

}  // namespace kit
