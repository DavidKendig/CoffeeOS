// The everyday widgets: labels, buttons, fields, sliders, tabs and scroll panes, drawn the
// way Metal drew them.
#pragma once

#include "kit/app.h"
#include "kit/menu.h"

namespace kit {

enum class Align { Left, Center, Right };

// Text (one line or several), an icon, or both.
class Label : public Component {
public:
    explicit Label(std::string text = "", Font font = CONTROL_FONT, Align align = Align::Left);
    explicit Label(Icon icon);
    void setText(const std::string& text);
    const std::string& text() const { return text_; }
    void setColor(Color c);
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    Align align = Align::Left;
    int lineGap = 0;

private:
    std::string text_;
    std::vector<std::string> lines_;
    Font font_;
    std::optional<Color> color_;
    Icon icon_;
};

// A sunken status-bar cell. Keeps its width whatever its text, and shortens what won't fit.
Label* statusCell(const std::string& text, int width);

class Button : public Component {
public:
    explicit Button(std::string text, std::function<void()> action = nullptr);
    Button(Icon icon, std::string tip, std::function<void()> action);
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void mouseReleased(MouseEvent&) override;
    void mouseDragged(MouseEvent&) override;
    void mouseEntered() override;
    void mouseExited() override;
    void keyPressed(KeyEvent&) override;
    void click();

    std::string text;
    Icon icon;
    Font font = CONTROL_FONT;
    std::optional<Color> color;
    std::function<void()> action;
    Insets margin{2, 14, 2, 14};
    Align align = Align::Center;
    bool flat = false;      // toolbar style: an outline appears under the pointer
    bool toggles = false;   // stays down
    bool selected = false;
    bool isDefault = false;  // Enter presses it

protected:
    bool down() const { return armed_ && pressed_; }
    bool armed_ = false, pressed_ = false, hover_ = false;
};

Button* toolButton(const Icon& icon, const std::string& tip, std::function<void()> action);
Button* toggleButton(const Icon& icon, const std::string& tip, std::function<void(bool)> changed);

// Radio buttons and tool palettes: choosing one releases the others.
class ButtonGroup {
public:
    void add(Button* b);
    void select(Button* b);

private:
    std::vector<Button*> buttons_;
};

class CheckBox : public Button {
public:
    explicit CheckBox(const std::string& text, std::function<void(bool)> changed = nullptr);
    Size preferredSize() const override;
    void paint(Graphics& g) override;
};

class RadioButton : public Button {
public:
    explicit RadioButton(const std::string& text, std::function<void()> chosen = nullptr);
    Size preferredSize() const override;
    void paint(Graphics& g) override;
};

class TextField : public Component {
public:
    explicit TextField(std::string text = "", int columns = 0);
    void setText(const std::string& text);
    const std::string& text() const { return text_; }
    void selectAll();
    void setFont(const Font& f) { font_ = f; }
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void mouseDragged(MouseEvent&) override;
    void keyPressed(KeyEvent&) override;
    void focusGained() override;
    void focusLost() override;

    std::function<void()> onEnter;
    std::function<void()> onChange;
    std::function<void()> onFocusLost;
    Align align = Align::Left;
    bool password = false;
    bool editable = true;

private:
    std::string shownText() const;
    int xOf(std::size_t index) const;
    std::size_t indexAt(int x) const;
    void replaceSelection(const std::string& with);
    void moveTo(std::size_t index, bool select);
    void changed();

    std::string text_;
    int columns_;
    Font font_ = USER_FONT;
    std::size_t caret_ = 0, anchor_ = 0;
    int scroll_ = 0;
    bool caretOn_ = true;
    std::unique_ptr<Timer> blink_;
};

class ComboBox : public Component {
public:
    ComboBox(std::vector<std::string> items, std::function<void(int)> chosen);
    void select(int index);              // without calling back
    void select(const std::string& item);  // shows it even when it isn't in the list
    int selected() const { return selected_; }
    const std::string& text() const { return text_; }
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void keyPressed(KeyEvent&) override;

private:
    void open();
    void choose(int index);
    std::vector<std::string> items_;
    std::function<void(int)> chosen_;
    int selected_ = -1;
    std::string text_;
    bool open_ = false;
};

class Slider : public Component {
public:
    Slider(int max, int value, std::function<void(int value, bool dragging)> changed);
    void setValue(int value);
    int value() const { return value_; }
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void mouseDragged(MouseEvent&) override;
    void mouseReleased(MouseEvent&) override;
    bool mouseWheel(int dx, int dy, int mods) override;

private:
    int max_, value_;
    std::function<void(int, bool)> changed_;
};

class ProgressBar : public Component {
public:
    void setValue(int percent);
    Size preferredSize() const override { return {148, 14}; }
    void paint(Graphics& g) override;

private:
    int percent_ = 0;
};

// A number with two small arrows.
class Spinner : public Component {
public:
    Spinner(int value, int min, int max, std::function<void(int)> changed);
    Size preferredSize() const override { return {52, 24}; }
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    bool mouseWheel(int dx, int dy, int mods) override;

private:
    void step(int by);
    int value_, min_, max_;
    std::function<void(int)> changed_;
};

class ScrollBar : public Component {
public:
    ScrollBar(bool vertical, std::function<void()> moved);
    void setRange(int total, int page);  // keeps the value inside it
    void setValue(int value);
    int value() const { return value_; }
    bool needed() const { return total_ > page_; }
    int unit = 16;
    Size preferredSize() const override { return {16, 16}; }
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void mouseDragged(MouseEvent&) override;
    void mouseReleased(MouseEvent&) override;
    void scrollBy(int amount) { setValue(value_ + amount); }

private:
    Rect thumb() const;
    int length() const { return vertical_ ? height() : width(); }
    bool vertical_;
    std::function<void()> moved_;
    int total_ = 0, page_ = 0, value_ = 0;
    int grab_ = -1;
    Timer repeat_;
    int repeatBy_ = 0;
};

// A window onto a larger component. The view says how it wants to be sized through Scrollable.
class Scrollable {
public:
    virtual ~Scrollable() = default;
    virtual bool tracksWidth() const { return false; }  // as wide as the pane, never wider
    virtual int rowHeight() const { return 16; }
};

class ScrollPane : public Component {
public:
    explicit ScrollPane(Component* view, bool bordered = true);
    void setHeaders(Component* columns, Component* rows, Component* corner);
    void layoutTree() override;
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    bool mouseWheel(int dx, int dy, int mods) override;
    Component* view() const { return view_; }
    ScrollBar& vertical() { return *vbar_; }
    ScrollBar& horizontal() { return *hbar_; }
    void reveal(const Rect& r);  // scrolls until r, in the view's coordinates, is showing
    Rect viewport() const;       // the part of the view that is showing
    std::optional<Color> behind;

private:
    void place();
    Component *port_, *view_;
    Component *columnPort_ = nullptr, *rowPort_ = nullptr, *corner_ = nullptr;
    ScrollBar *vbar_, *hbar_;
};

class TabbedPane : public Component {
public:
    void addTab(const std::string& title, const Icon& icon, Component* page);
    void select(int index);
    int selected() const { return selected_; }
    void layoutTree() override;
    Size preferredSize() const override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;

private:
    struct Tab {
        std::string title;
        Icon icon;
        Component* page;
        int x, w;
    };
    std::vector<Tab> tabs_;
    int selected_ = 0;
};

class SplitPane : public Component {
public:
    SplitPane(Component* left, Component* right, int divider);
    void layoutTree() override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void mouseDragged(MouseEvent&) override;

private:
    Component *left_, *right_;
    int divider_, grab_ = 0;
};

// A row of tool buttons with a line under it.
class ToolBar : public Component {
public:
    ToolBar();
    void gap();  // a wider space between groups
};

}  // namespace kit
