// The widget tree. A Component owns its children; add() takes ownership of what it is given.
// Layouts follow Swing's: a border layout for frames, boxes, flows and grids inside.
#pragma once

#include "kit/graphics.h"

#include "kit/x11.h"

#include <memory>
#include <optional>

namespace kit {

class Component;
class Window;

enum Modifier { SHIFT = 1, CTRL = 2, ALT = 4, SUPER = 8 };
enum class Cursor { Arrow, Text, ResizeH, ResizeV, Cross, Hand };

struct MouseEvent {
    int x = 0, y = 0;  // relative to the component that receives it
    int button = 0;    // 1 left, 2 middle, 3 right
    int clicks = 1;
    int mods = 0;
    Point root;        // on the screen
};

struct KeyEvent {
    KeySym sym = 0;
    std::string text;  // UTF-8 the key types, empty for function keys
    int mods = 0;
    bool consumed = false;
};

struct Border {
    Insets insets;
    std::function<void(Graphics&, const Rect&)> paint;
};

Border emptyBorder(int top, int left, int bottom, int right);
Border loweredBevel();
Border raisedBevel();
Border lineBorder(Color (*color)());
Border titledBorder(const std::string& title);
Border compound(const Border& outer, const Border& inner);

class Layout {
public:
    virtual ~Layout() = default;
    virtual Size preferred(const Component& c) const = 0;  // including the component's insets
    virtual void arrange(Component& c) const = 0;
};

enum Constraint { CENTER = 0, NORTH, SOUTH, WEST, EAST };

std::unique_ptr<Layout> borderLayout(int hgap = 0, int vgap = 0);
enum class Flow { Left, Center, Right };
std::unique_ptr<Layout> flowLayout(Flow align, int hgap = 5, int vgap = 5);
std::unique_ptr<Layout> gridLayout(int rows, int columns, int hgap = 0, int vgap = 0);
// A column or row of children at their preferred size. `stretch` gives a column's children
// its full width; a child whose `glue` is set takes the space left over.
std::unique_ptr<Layout> columnLayout(int gap = 0, bool stretch = true);
std::unique_ptr<Layout> rowLayout(int gap = 0);
std::unique_ptr<Layout> centerLayout();  // one child, centred at its preferred size

class Component {
public:
    Component() = default;
    virtual ~Component() = default;
    Component(const Component&) = delete;
    Component& operator=(const Component&) = delete;

    // ---- the tree
    template <class T>
    T* add(T* child, int constraint = CENTER) {
        adopt(std::unique_ptr<Component>(child), constraint);
        return child;
    }
    void removeAll();
    const std::vector<std::unique_ptr<Component>>& children() const { return children_; }
    Component* parent() const { return parent_; }
    Window* window() const;
    int constraint() const { return constraint_; }

    // ---- geometry: bounds are relative to the parent
    const Rect& bounds() const { return bounds_; }
    int width() const { return bounds_.w; }
    int height() const { return bounds_.h; }
    void setBounds(const Rect& r);
    Rect inner() const { return Rect{0, 0, bounds_.w, bounds_.h}.inset(border.insets); }
    Point toWindow(Point p) const;
    Point toScreen(Point p) const;
    virtual Size preferredSize() const;
    void setPreferredSize(Size s) { preferred_ = s; }
    void setLayout(std::unique_ptr<Layout> l) { layout_ = std::move(l); }
    virtual void layoutTree();  // arranges the children, all the way down
    void revalidate();          // something changed size: lay the window out again

    // ---- state
    bool visible() const { return visible_; }
    void setVisible(bool v);
    bool enabled() const { return enabled_; }
    virtual void setEnabled(bool e);
    bool focused() const;

    Border border;
    std::optional<Color> background;  // unset: whatever is behind shows through
    std::string tooltip;
    Cursor cursor = Cursor::Arrow;
    bool focusable = false;
    bool glue = false;

    // ---- painting
    void repaint();
    void repaint(const Rect& r);
    void paintTree(Graphics& g, const Rect& dirty);
    virtual void paint(Graphics&) {}       // under the children
    virtual void paintAbove(Graphics&) {}  // over them

    // ---- input
    virtual void mousePressed(MouseEvent&) {}
    virtual void mouseReleased(MouseEvent&) {}
    virtual void mouseDragged(MouseEvent&) {}
    virtual void mouseMoved(MouseEvent&) {}
    virtual void mouseEntered() {}
    virtual void mouseExited() {}
    virtual bool mouseWheel(int /*dx*/, int /*dy*/, int /*mods*/) { return false; }
    virtual void keyPressed(KeyEvent&) {}
    virtual void focusGained() { repaint(); }
    virtual void focusLost() { repaint(); }
    virtual std::string tooltipAt(Point) const { return tooltip; }
    Component* childAt(Point p);  // the deepest visible component at p

protected:
    virtual void themeChanged() {}

private:
    friend class Window;
    friend class App;
    void adopt(std::unique_ptr<Component> child, int constraint);
    void forgetTree(Component* c);
    void themeTree();

    Component* parent_ = nullptr;
    Window* window_ = nullptr;  // only set on a window's root
    std::vector<std::unique_ptr<Component>> children_;
    std::unique_ptr<Layout> layout_;
    Rect bounds_;
    std::optional<Size> preferred_;
    int constraint_ = CENTER;
    bool visible_ = true;
    bool enabled_ = true;
};

// A fixed or stretching gap.
class Strut : public Component {
public:
    Strut(int w, int h, bool stretches = false) {
        setPreferredSize({w, h});
        glue = stretches;
    }
};

}  // namespace kit
