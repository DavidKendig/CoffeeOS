#include "kit/widgets.h"

#include "kit/x11.h"

#include <algorithm>
#include <cmath>

namespace kit {

namespace {

// UTF-8 steps: the index of the character before or after i.
std::size_t before(const std::string& s, std::size_t i) {
    while (i > 0 && (s[--i] & 0xC0) == 0x80) {}
    return i;
}
std::size_t after(const std::string& s, std::size_t i) {
    if (i < s.size()) i++;
    while (i < s.size() && (s[i] & 0xC0) == 0x80) i++;
    return i;
}

int baselineIn(const Font& f, int height) {
    const FontMetrics m = metrics(f);
    return (height + m.ascent - m.descent) / 2;
}

}  // namespace

// ---- Label -----------------------------------------------------------------------------------

Label::Label(std::string text, Font font, Align a) : align(a), font_(std::move(font)) { setText(text); }
Label::Label(Icon icon) : icon_(std::move(icon)) {}

void Label::setText(const std::string& text) {
    if (text == text_ && !lines_.empty()) return;
    const std::size_t had = lines_.size();
    text_ = text;
    lines_.clear();
    std::size_t at = 0;
    for (std::size_t nl; (nl = text.find('\n', at)) != std::string::npos; at = nl + 1) lines_.push_back(text.substr(at, nl - at));
    lines_.push_back(text.substr(at));
    if (had != lines_.size()) revalidate();
    repaint();
}

void Label::setColor(Color c) {
    color_ = c;
    repaint();
}

Size Label::preferredSize() const {
    const Size fixed = Component::preferredSize();
    const Insets& in = border.insets;
    if (fixed.w > in.left + in.right || fixed.h > in.top + in.bottom) return fixed;
    int w = 0;
    for (const std::string& line : lines_) w = std::max(w, textWidth(font_, line));
    int h = text_.empty() && icon_ ? 0 : static_cast<int>(lines_.size()) * (metrics(font_).height() + lineGap);
    if (icon_) {
        w += icon_.size + (w ? 4 : 0);
        h = std::max(h, icon_.size);
    }
    return {w + in.left + in.right, h + in.top + in.bottom};
}

void Label::paint(Graphics& g) {
    const Rect r = inner();
    int x = r.x;
    if (icon_) {
        const int total = icon_.size + (text_.empty() ? 0 : 4 + textWidth(font_, text_));
        if (align == Align::Center) x += (r.w - total) / 2;
        icon_.paint(g, x, r.y + (r.h - icon_.size) / 2);
        x += icon_.size + 4;
    }
    g.setFont(font_);
    g.setColor(!enabled() ? shadow() : color_.value_or(BLACK));
    const FontMetrics m = metrics(font_);
    const int lineHeight = m.height() + lineGap;
    int y = r.y + (r.h - static_cast<int>(lines_.size()) * lineHeight) / 2 + m.ascent;
    for (const std::string& line : lines_) {
        const std::string shown = lines_.size() == 1 ? elide(font_, line, r.right() - x) : line;
        int at = x;
        if (!icon_ && align != Align::Left) {
            const int spare = r.w - textWidth(font_, shown);
            at += align == Align::Center ? spare / 2 : spare;
        }
        g.drawString(shown, at, y);
        y += lineHeight;
    }
}

Label* statusCell(const std::string& text, int width) {
    auto* cell = new Label(text, SMALL_FONT);
    cell->border = compound(loweredBevel(), emptyBorder(0, 5, 0, 5));
    cell->setPreferredSize({width, 20});
    return cell;
}

// ---- buttons ---------------------------------------------------------------------------------

Button::Button(std::string t, std::function<void()> a) : text(std::move(t)), action(std::move(a)) { focusable = true; }
Button::Button(Icon i, std::string tip, std::function<void()> a) : icon(std::move(i)), action(std::move(a)) {
    tooltip = std::move(tip);
}

Size Button::preferredSize() const {
    const Size fixed = Component::preferredSize();
    if (fixed.w > 0) return fixed;
    const int gap = icon && !text.empty() ? 4 : 0;
    const int w = textWidth(font, text) + (icon ? icon.size : 0) + gap;
    const int h = std::max(text.empty() ? 0 : metrics(font).height(), icon ? icon.size : 0);
    return {w + margin.left + margin.right + 6, h + margin.top + margin.bottom + 6};
}

void Button::paint(Graphics& g) {
    const Rect r{0, 0, width(), height()};
    const bool pushed = down() || selected;
    if (flat) {
        if (enabled() && (hover_ || pushed)) {
            g.setColor(pushed ? shadow() : lighter(control(), 0.35));
            g.fillRect(r);
            bevel(g, 0, 0, r.w, r.h, !pushed);
        }
    } else {
        g.setColor(pushed ? shadow() : control());
        g.fillRect(r);
        if (!enabled()) {
            disabledBorder(g, {0, 0, r.w - 1, r.h - 1});
        } else {
            flushBorder(g, r);
            if (pushed) {
                g.setColor(shadow());
                g.drawLine(1, 1, 1, r.h - 3);
                g.drawLine(1, 1, r.w - 3, 1);
            }
            if (isDefault) {
                g.setColor(darkShadow());
                g.drawRect(1, 1, r.w - 4, r.h - 4);
            }
        }
    }
    const int gap = icon && !text.empty() ? 4 : 0;
    const int room = r.w - margin.left - margin.right - 6;
    const std::string shown = text.empty() ? text : elide(font, text, std::max(0, room - (icon ? icon.size + gap : 0)) + 1);
    const int tw = textWidth(font, shown), w = tw + (icon ? icon.size : 0) + gap;
    int x = align == Align::Left ? margin.left + 3 : (r.w - w) / 2;
    const int left = x;
    if (icon) {
        if (!enabled()) cairo_push_group(g.cr());
        icon.paint(g, x, (r.h - icon.size) / 2);
        if (!enabled()) {
            cairo_pop_group_to_source(g.cr());
            cairo_paint_with_alpha(g.cr(), 0.4);
        }
        x += icon.size + gap;
    }
    g.setFont(font);
    g.setColor(!enabled() ? shadow() : color.value_or(BLACK));
    g.drawString(shown, x, baselineIn(font, r.h));
    if (focused() && !text.empty()) {
        g.setColor(theme().p2);
        const int h = metrics(font).height();
        g.drawRect(left - 2, (r.h - h) / 2 - 1, w + 3, h + 1);
    }
}

void Button::click() {
    if (!enabled()) return;
    if (toggles) selected = !selected;
    repaint();
    // The action may close the window this button is in.
    if (const auto run = action) run();
}

void Button::mousePressed(MouseEvent& e) {
    if (e.button != 1) return;
    armed_ = pressed_ = true;
    repaint();
}
void Button::mouseDragged(MouseEvent& e) {
    const bool over = Rect{0, 0, width(), height()}.contains({e.x, e.y});
    if (over != armed_) {
        armed_ = over;
        repaint();
    }
}
void Button::mouseReleased(MouseEvent& e) {
    if (e.button != 1 || !pressed_) return;
    const bool fire = armed_;
    armed_ = pressed_ = false;
    repaint();
    if (fire) click();
}
void Button::mouseEntered() {
    hover_ = true;
    if (flat) repaint();
}
void Button::mouseExited() {
    hover_ = false;
    if (flat) repaint();
}
void Button::keyPressed(KeyEvent& e) {
    if (e.sym == XK_space || e.sym == XK_Return || e.sym == XK_KP_Enter) {
        e.consumed = true;
        click();
    }
}

Button* toolButton(const Icon& icon, const std::string& tip, std::function<void()> action) {
    auto* b = new Button(icon, tip, std::move(action));
    b->flat = true;
    b->setPreferredSize({32, 26});
    return b;
}

Button* toggleButton(const Icon& icon, const std::string& tip, std::function<void(bool)> changed) {
    auto* b = new Button(icon, tip, nullptr);
    b->flat = true;
    b->toggles = true;
    b->setPreferredSize({26, 26});
    b->action = [b, changed = std::move(changed)] { changed(b->selected); };
    return b;
}

void ButtonGroup::add(Button* b) { buttons_.push_back(b); }
void ButtonGroup::select(Button* b) {
    for (Button* k : buttons_) {
        k->selected = k == b;
        k->repaint();
    }
}
CheckBox::CheckBox(const std::string& t, std::function<void(bool)> changed) : Button(t) {
    toggles = true;
    action = [this, changed = std::move(changed)] {
        if (changed) changed(selected);
    };
}

Size CheckBox::preferredSize() const { return {4 + 13 + 4 + textWidth(font, text) + 4, 24}; }

void CheckBox::paint(Graphics& g) {
    const int x = 4, y = (height() - 13) / 2;
    if (enabled()) flushBorder(g, {x, y, 13, 13});
    else disabledBorder(g, {x, y, 12, 12});
    if (down()) {
        g.setColor(shadow());
        g.fillRect(x + 1, y + 1, 10, 10);
    }
    if (selected)
        g.drawPixels({"      X", "     XX", "XX  XX ", "XX XX  ", "XXXX   ", "XXX    ", "XX     "}, x + 3, y + 2,
                     [&](char) { return enabled() ? BLACK : shadow(); });
    g.setFont(font);
    g.setColor(enabled() ? BLACK : shadow());
    g.drawString(text, x + 17, baselineIn(font, height()));
    if (focused()) {
        g.setColor(theme().p2);
        g.drawRect(x + 15, height() / 2 - 8, textWidth(font, text) + 3, 15);
    }
}

RadioButton::RadioButton(const std::string& t, std::function<void()> chosen) : Button(t, std::move(chosen)) {}

Size RadioButton::preferredSize() const { return {4 + 13 + 4 + textWidth(font, text) + 4, 24}; }

void RadioButton::paint(Graphics& g) {
    const int x = 4, y = (height() - 13) / 2;
    g.drawPixels({"    aaaa      ", "  aaWWWWWaW   ", " a W      aW  ", " aW       aW  ", "aW         aW ", "aW         aW ",
                  "aW         aW ", "aW         aW ", " W        aW  ", " aW       aW  ", "  aa    aaW   ", "  WWaaaaWW    ",
                  "    WWWW      "},
                 x - 1, y, [](char c) { return c == 'a' ? darkShadow() : WHITE; });
    if (selected)
        g.drawPixels({" #### ", "######", "######", "######", "######", " #### "}, x + 2, y + 3, [](char) { return BLACK; });
    g.setFont(font);
    g.setColor(BLACK);
    g.drawString(text, x + 17, baselineIn(font, height()));
}

// ---- TextField ---------------------------------------------------------------------------------

TextField::TextField(std::string text, int columns) : text_(std::move(text)), columns_(columns) {
    focusable = true;
    cursor = Cursor::Text;
    caret_ = anchor_ = text_.size();
}

void TextField::setText(const std::string& text) {
    text_ = text;
    caret_ = anchor_ = text_.size();
    scroll_ = 0;
    repaint();
}

void TextField::selectAll() {
    anchor_ = 0;
    caret_ = text_.size();
    repaint();
}

std::string TextField::shownText() const {
    if (!password) return text_;
    std::string dots;
    for (std::size_t i = 0; i < text_.size(); i = after(text_, i)) dots += "*";
    return dots;
}

int TextField::xOf(std::size_t index) const {
    if (!password) return textWidth(font_, text_.substr(0, index));
    int n = 0;
    for (std::size_t i = 0; i < index; i = after(text_, i)) n++;
    return textWidth(font_, std::string(static_cast<std::size_t>(n), '*'));
}

std::size_t TextField::indexAt(int x) const {
    x += scroll_ - 4;
    std::size_t i = 0;
    while (i < text_.size()) {
        const std::size_t next = after(text_, i);
        if (x < (xOf(i) + xOf(next)) / 2) break;
        i = next;
    }
    return i;
}

Size TextField::preferredSize() const {
    const Size fixed = Component::preferredSize();
    if (fixed.w > 0) return fixed;
    return {columns_ * textWidth(font_, "m") + 8, metrics(font_).height() + 6};
}

void TextField::paint(Graphics& g) {
    const Rect r{0, 0, width(), height()};
    const bool live = enabled() && editable;
    g.setColor(live ? WHITE : control());
    g.fillRect(r);
    if (live) flushBorder(g, r);
    else disabledBorder(g, r);
    const Rect box{3, 2, r.w - 7, r.h - 5};
    g.clip(box);
    const std::string shown = shownText();
    const int caretX = xOf(caret_), room = box.w - 3;
    if (caretX - scroll_ > room) scroll_ = caretX - room;
    if (caretX < scroll_) scroll_ = caretX;
    if (align == Align::Center) scroll_ = -(room - textWidth(font_, shown)) / 2;
    const int x = 4 - scroll_, base = baselineIn(font_, r.h);
    if (caret_ != anchor_ && focused()) {
        const int a = xOf(std::min(caret_, anchor_)), b = xOf(std::max(caret_, anchor_));
        g.setColor(accentLight());
        g.fillRect(x + a, box.y, b - a, box.h);
    }
    g.setFont(font_);
    g.setColor(enabled() ? BLACK : shadow());
    g.drawString(shown, x, base);
    if (focused() && editable && caretOn_) {
        g.setColor(BLACK);
        g.fillRect(x + caretX, base - metrics(font_).ascent, 1, metrics(font_).height());
    }
}

void TextField::focusGained() {
    caretOn_ = true;
    blink_ = std::make_unique<Timer>(530, [this] {
        caretOn_ = !caretOn_;
        repaint();
    });
    blink_->start();
    repaint();
}

void TextField::focusLost() {
    blink_.reset();
    repaint();
    if (onFocusLost) onFocusLost();
}

void TextField::moveTo(std::size_t index, bool select) {
    caret_ = index;
    if (!select) anchor_ = index;
    caretOn_ = true;
    repaint();
}

void TextField::changed() {
    caretOn_ = true;
    repaint();
    if (onChange) onChange();
}

void TextField::replaceSelection(const std::string& with) {
    const std::size_t a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
    std::string line;
    for (char c : with) line += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
    text_.replace(a, b - a, line);
    caret_ = anchor_ = a + line.size();
    changed();
}

void TextField::mousePressed(MouseEvent& e) {
    if (e.button == 2 && editable) {
        moveTo(indexAt(e.x), false);
        replaceSelection(App::get().clipboard());
    } else if (e.button == 1) {
        if (e.clicks >= 2) selectAll();
        else moveTo(indexAt(e.x), e.mods & SHIFT);
    }
}

void TextField::mouseDragged(MouseEvent& e) {
    if (e.button == 1) moveTo(indexAt(e.x), true);
}

void TextField::keyPressed(KeyEvent& e) {
    const bool shift = e.mods & SHIFT, ctrl = e.mods & CTRL, picked = caret_ != anchor_;
    e.consumed = true;
    auto wordLeft = [&](std::size_t i) {
        while (i > 0 && text_[i - 1] == ' ') i--;
        while (i > 0 && text_[i - 1] != ' ') i--;
        return i;
    };
    auto wordRight = [&](std::size_t i) {
        while (i < text_.size() && text_[i] != ' ') i++;
        while (i < text_.size() && text_[i] == ' ') i++;
        return i;
    };
    switch (e.sym) {
    case XK_Left: moveTo(ctrl ? wordLeft(caret_) : before(text_, caret_), shift); return;
    case XK_Right: moveTo(ctrl ? wordRight(caret_) : after(text_, caret_), shift); return;
    case XK_Home: moveTo(0, shift); return;
    case XK_End: moveTo(text_.size(), shift); return;
    case XK_Return:
    case XK_KP_Enter:
        if (onEnter) onEnter();
        else e.consumed = false;
        return;
    case XK_BackSpace:
    case XK_Delete:
        if (!editable) return;
        if (!picked) anchor_ = e.sym == XK_Delete ? after(text_, caret_) : ctrl ? wordLeft(caret_) : before(text_, caret_);
        if (caret_ != anchor_) replaceSelection("");
        return;
    default: break;
    }
    if (ctrl && !(e.mods & ALT)) {
        const std::size_t a = std::min(caret_, anchor_), b = std::max(caret_, anchor_);
        const std::string chosen = text_.substr(a, b - a);
        switch (e.sym) {
        case XK_a: selectAll(); return;
        case XK_c:
        case XK_x:
            if (password || chosen.empty()) return;
            App::get().setClipboard(chosen);
            if (e.sym == XK_x && editable) replaceSelection("");
            return;
        case XK_v:
            if (editable) replaceSelection(App::get().clipboard());
            return;
        default: break;
        }
    } else if (!(e.mods & (ALT | SUPER)) && !e.text.empty() && static_cast<unsigned char>(e.text[0]) >= 0x20 && e.text[0] != 0x7F) {
        if (editable) replaceSelection(e.text);
        return;
    }
    e.consumed = false;
}

// ---- ComboBox ------------------------------------------------------------------------------------

ComboBox::ComboBox(std::vector<std::string> items, std::function<void(int)> chosen)
    : items_(std::move(items)), chosen_(std::move(chosen)) {
    focusable = true;
    select(0);
}

void ComboBox::select(int index) {
    selected_ = index >= 0 && index < static_cast<int>(items_.size()) ? index : -1;
    text_ = selected_ < 0 ? "" : items_[static_cast<std::size_t>(selected_)];
    repaint();
}

void ComboBox::select(const std::string& item) {
    const auto at = std::find(items_.begin(), items_.end(), item);
    selected_ = at == items_.end() ? -1 : static_cast<int>(at - items_.begin());
    text_ = item;
    repaint();
}

void ComboBox::choose(int index) {
    select(index);
    if (chosen_) chosen_(index);
}

Size ComboBox::preferredSize() const {
    const Size fixed = Component::preferredSize();
    if (fixed.w > 0) return fixed;
    int w = 0;
    for (const std::string& i : items_) w = std::max(w, textWidth(CONTROL_FONT, i));
    return {w + 30, 25};
}

void ComboBox::paint(Graphics& g) {
    const Rect r{0, 0, width(), height()};
    g.setColor(open_ ? shadow() : control());
    g.fillRect(r);
    if (enabled()) flushBorder(g, r);
    else disabledBorder(g, r);
    const int ax = r.w - 18, ay = r.h / 2 - 3;
    g.setColor(enabled() ? BLACK : shadow());
    for (int i = 0; i < 5; i++) g.fillRect(ax + i, ay + i, 10 - 2 * i, 1);
    if (focused()) {
        g.setColor(theme().p2);
        g.drawRect(3, 3, ax - 7, r.h - 8);
    }
    g.setFont(CONTROL_FONT);
    g.setColor(enabled() ? BLACK : shadow());
    g.drawString(elide(CONTROL_FONT, text_, ax - 8), 6, baselineIn(CONTROL_FONT, r.h));
}

void ComboBox::open() {
    Menu menu;
    for (int i = 0; i < static_cast<int>(items_.size()); i++) {
        MenuItem item;
        item.text = items_[static_cast<std::size_t>(i)];
        item.action = [this, i] { choose(i); };
        menu.push_back(std::move(item));
    }
    if (Window* w = window()) w->release();
    open_ = true;
    repaint();
    PopupStyle style;
    style.minWidth = width();
    style.highlighted = selected_;
    popupMenu(menu, toScreen({0, height()}), style);
    open_ = false;
    repaint();
}

void ComboBox::mousePressed(MouseEvent& e) {
    if (e.button == 1) open();
}

void ComboBox::keyPressed(KeyEvent& e) {
    const int n = static_cast<int>(items_.size());
    if (e.sym == XK_Down && selected_ + 1 < n) choose(selected_ + 1);
    else if (e.sym == XK_Up && selected_ > 0) choose(selected_ - 1);
    else if (e.sym == XK_space) open();
    else return;
    e.consumed = true;
}

// ---- Slider ----------------------------------------------------------------------------------------

Slider::Slider(int max, int value, std::function<void(int, bool)> changed)
    : max_(max), value_(value), changed_(std::move(changed)) {}

void Slider::setValue(int value) {
    value = std::clamp(value, 0, max_);
    if (value == value_) return;
    value_ = value;
    repaint();
}

Size Slider::preferredSize() const {
    const Size fixed = Component::preferredSize();
    return fixed.w > 0 ? fixed : Size{200, 22};
}

void Slider::paint(Graphics& g) {
    const int y = height() / 2;
    const int thumb = 7 + static_cast<int>(std::lround(static_cast<double>(value_) / max_ * (width() - 15)));
    if (enabled()) {
        flushBorder(g, {5, y, width() - 10, 7});
        g.setColor(shadow());
        g.drawLine(6, y + 1, width() - 8, y + 1);
        g.drawLine(6, y + 1, 6, y + 4);
    } else {
        g.setColor(shadow());
        g.drawRect(5, y, width() - 11, 5);
    }
    const bool on = enabled();
    g.drawPixels({" ############# ", "#WWWWWWWWWWWWW#", "#WW...W...W...#", "#W.x...x...x..#", "#W..W...W.....#",
                  "#W...x...x....#", "#WW...W...W...#", "#W.x...x...x..#", "#W............#", " #W..........# ",
                  "  #W........#  ", "   #W......#   ", "    #W....#    ", "     #W..#     ", "      #W#      ", "       #       "},
                 thumb - 7, y - 5, [on](char c) {
                     if (c == '#') return on ? BLACK : darkShadow();
                     if (c == 'x') return on ? darkShadow() : control();
                     if (c == 'W') return on ? WHITE : control();
                     return control();
                 });
}

void Slider::mousePressed(MouseEvent& e) {
    if (e.button == 1) mouseDragged(e);
}
void Slider::mouseDragged(MouseEvent& e) {
    setValue(static_cast<int>(std::lround((e.x - 7) / static_cast<double>(std::max(1, width() - 15)) * max_)));
    if (changed_) changed_(value_, true);
}
void Slider::mouseReleased(MouseEvent&) {
    if (changed_) changed_(value_, false);
}
bool Slider::mouseWheel(int, int dy, int) {
    if (!enabled() || !dy) return false;
    setValue(value_ - dy * std::max(1, max_ / 20));
    if (changed_) changed_(value_, false);
    return true;
}

// ---- ProgressBar and Spinner -------------------------------------------------------------------------

void ProgressBar::setValue(int percent) {
    percent_ = std::clamp(percent, 0, 100);
    repaint();
}

void ProgressBar::paint(Graphics& g) {
    const Rect r = inner();
    g.setColor(darkShadow());
    g.drawRect(r.x, r.y, r.w - 1, r.h - 1);
    g.setColor(theme().p2);
    g.fillRect(r.x + 1, r.y + 1, (r.w - 2) * percent_ / 100, r.h - 2);
}

Spinner::Spinner(int value, int min, int max, std::function<void(int)> changed)
    : value_(value), min_(min), max_(max), changed_(std::move(changed)) {}

void Spinner::paint(Graphics& g) {
    const Rect r{0, 0, width(), height()};
    g.setColor(WHITE);
    g.fillRect(r);
    g.setColor(control());
    g.fillRect(r.w - 19, 1, 18, r.h - 2);
    flushBorder(g, r);
    g.setColor(darkShadow());
    g.drawLine(r.w - 19, 1, r.w - 19, r.h - 3);
    g.drawLine(r.w - 18, r.h / 2 - 1, r.w - 3, r.h / 2 - 1);
    g.setColor(BLACK);
    for (int i = 0; i < 3; i++) {
        g.fillRect(r.w - 11 - i, r.h / 4 - 1 + i, 2 * i + 1, 1);
        g.fillRect(r.w - 11 - i, r.h * 3 / 4 - i, 2 * i + 1, 1);
    }
    const std::string text = std::to_string(value_);
    g.setFont(CONTROL_FONT);
    g.drawString(text, r.w - 23 - textWidth(CONTROL_FONT, text), baselineIn(CONTROL_FONT, r.h));
}

void Spinner::step(int by) {
    const int v = std::clamp(value_ + by, min_, max_);
    if (v == value_) return;
    value_ = v;
    repaint();
    if (changed_) changed_(v);
}
void Spinner::mousePressed(MouseEvent& e) {
    if (e.button == 1 && e.x > width() - 19) step(e.y < height() / 2 ? 1 : -1);
}
bool Spinner::mouseWheel(int, int dy, int) {
    step(-dy);
    return true;
}

// ---- ScrollBar -----------------------------------------------------------------------------------------

ScrollBar::ScrollBar(bool vertical, std::function<void()> moved)
    : vertical_(vertical), moved_(std::move(moved)), repeat_(60, [this] { scrollBy(repeatBy_); }) {}

void ScrollBar::setRange(int total, int page) {
    if (total == total_ && page == page_) return;
    total_ = total;
    page_ = page;
    value_ = std::clamp(value_, 0, std::max(0, total_ - page_));
    repaint();
}

void ScrollBar::setValue(int value) {
    value = std::clamp(value, 0, std::max(0, total_ - page_));
    if (value == value_) return;
    value_ = value;
    repaint();
    if (moved_) moved_();
}

Rect ScrollBar::thumb() const {
    const int track = length() - 32;
    if (!needed() || track < 18) return {};
    const int size = std::clamp(static_cast<int>(static_cast<long long>(track) * page_ / total_), 17, track);
    const int at = 16 + static_cast<int>(static_cast<long long>(track - size) * value_ / std::max(1, total_ - page_));
    return vertical_ ? Rect{0, at, 16, size} : Rect{at, 0, size, 16};
}

void ScrollBar::paint(Graphics& g) {
    const int n = length();
    // Draw the bar as if it were vertical; a horizontal one is the same picture transposed.
    if (!vertical_) {
        const cairo_matrix_t flip{0, 1, 1, 0, 0, 0};
        cairo_transform(g.cr(), &flip);
    }
    g.setColor(control());
    g.fillRect(0, 0, 16, n);
    g.setColor(shadow());
    g.drawRect(0, 0, 15, n - 1);
    g.drawLine(1, 16, 1, n - 17);
    auto arrow = [&](int y, bool up) {
        g.setColor(control());
        g.fillRect(0, y, 16, 16);
        flushBorder(g, {0, y, 17, 17});
        g.setColor(needed() ? BLACK : shadow());
        for (int i = 0; i < 4; i++) g.fillRect(7 - i, up ? y + 5 + i : y + 9 - i, 2 * i + 1, 1);
    };
    arrow(0, true);
    arrow(n - 16, false);
    const Rect t = thumb();
    if (t.empty()) return;
    const int y = vertical_ ? t.y : t.x, h = vertical_ ? t.h : t.w;
    g.setColor(theme().p2);
    g.fillRect(1, y, 14, h);
    g.setColor(accent());
    g.drawRect(0, y, 15, h - 1);
    g.setColor(accentLight());
    g.drawLine(1, y + 1, 14, y + 1);
    g.drawLine(1, y + 1, 1, y + h - 2);
    bumps(g, {4, y + 4, 9, h - 8}, accentLight(), accent());
}

void ScrollBar::mousePressed(MouseEvent& e) {
    if (e.button != 1) return;
    const int at = vertical_ ? e.y : e.x;
    const Rect t = thumb();
    if (!t.empty() && t.contains({e.x, e.y})) {
        grab_ = at - (vertical_ ? t.y : t.x);
        return;
    }
    if (at < 16) repeatBy_ = -unit;
    else if (at >= length() - 16) repeatBy_ = unit;
    else repeatBy_ = at < (vertical_ ? t.y : t.x) ? -page_ : page_;
    scrollBy(repeatBy_);
    repeat_.start();
}

void ScrollBar::mouseDragged(MouseEvent& e) {
    if (grab_ < 0) return;
    const Rect t = thumb();
    const int travel = length() - 32 - (vertical_ ? t.h : t.w);
    if (travel <= 0) return;
    const int at = (vertical_ ? e.y : e.x) - grab_ - 16;
    setValue(static_cast<int>(std::lround(static_cast<double>(at) / travel * (total_ - page_))));
}

void ScrollBar::mouseReleased(MouseEvent&) {
    grab_ = -1;
    repeat_.stop();
}

// ---- ScrollPane -----------------------------------------------------------------------------------------

ScrollPane::ScrollPane(Component* view, bool bordered) : view_(view) {
    if (bordered) {
        border = {{1, 1, 2, 2}, [](Graphics& g, const Rect& r) {
                      g.setColor(darkShadow());
                      g.drawRect(r.x, r.y, r.w - 2, r.h - 2);
                      g.setColor(WHITE);
                      g.drawLine(r.right() - 1, r.y + 1, r.right() - 1, r.bottom() - 1);
                      g.drawLine(r.x + 1, r.bottom() - 1, r.right() - 1, r.bottom() - 1);
                  }};
    }
    port_ = add(new Component());
    port_->add(view);
    vbar_ = add(new ScrollBar(true, [this] { place(); }));
    hbar_ = add(new ScrollBar(false, [this] { place(); }));
}

void ScrollPane::setHeaders(Component* columns, Component* rows, Component* corner) {
    if (columns) (columnPort_ = add(new Component()))->add(columns);
    if (rows) (rowPort_ = add(new Component()))->add(rows);
    if (corner) corner_ = add(corner);
}

Size ScrollPane::preferredSize() const {
    const Size fixed = Component::preferredSize();
    const Insets& in = border.insets;
    if (fixed.w > in.left + in.right) return fixed;
    const Size s = view_->preferredSize();
    return {s.w + in.left + in.right + 16, s.h + in.top + in.bottom};
}

void ScrollPane::layoutTree() {
    const Rect r = inner();
    const int top = columnPort_ ? columnPort_->children().front()->preferredSize().h : 0;
    const int left = rowPort_ ? rowPort_->children().front()->preferredSize().w : 0;
    const auto* s = dynamic_cast<const Scrollable*>(view_);
    const bool tracks = s && s->tracksWidth();
    const Rect all{r.x + left, r.y + top, std::max(0, r.w - left), std::max(0, r.h - top)};
    // A view that wraps to our width needs to know it before it can say how tall it is.
    if (tracks) view_->setBounds({view_->bounds().x, view_->bounds().y, std::max(0, all.w - 16), view_->height()});
    const Size want = view_->preferredSize();
    bool v = want.h > all.h;
    const bool h = !tracks && want.w > all.w - (v ? 16 : 0);
    if (h && want.h > all.h - 16) v = true;
    const Rect port{all.x, all.y, std::max(0, all.w - (v ? 16 : 0)), std::max(0, all.h - (h ? 16 : 0))};
    vbar_->setVisible(v);
    hbar_->setVisible(h);
    port_->setBounds(port);
    vbar_->setBounds({port.right(), port.y, 16, port.h});
    hbar_->setBounds({port.x, port.bottom(), port.w, 16});
    if (columnPort_) columnPort_->setBounds({port.x, r.y, port.w, top});
    if (rowPort_) rowPort_->setBounds({r.x, port.y, left, port.h});
    if (corner_) corner_->setBounds({r.x, r.y, left, top});
    const int w = tracks ? port.w : std::max(want.w, port.w);
    view_->setBounds({view_->bounds().x, view_->bounds().y, w, std::max(want.h, port.h)});
    vbar_->setRange(want.h, port.h);
    hbar_->setRange(want.w, port.w);
    if (s) vbar_->unit = s->rowHeight();
    place();
    Component::layoutTree();
}

void ScrollPane::place() {
    const Rect now{-hbar_->value(), -vbar_->value(), view_->width(), view_->height()};
    view_->setBounds(now);
    if (columnPort_)
        columnPort_->children().front()->setBounds({now.x, 0, std::max(now.w, columnPort_->width()), columnPort_->height()});
    if (rowPort_)
        rowPort_->children().front()->setBounds({0, now.y, rowPort_->width(), std::max(now.h, rowPort_->height())});
    repaint();
}

void ScrollPane::paint(Graphics& g) {
    if (!behind) return;
    g.setColor(*behind);
    g.fillRect(port_->bounds());
}

bool ScrollPane::mouseWheel(int dx, int dy, int mods) {
    if (mods & SHIFT) std::swap(dx, dy);
    if (dy && vbar_->visible()) vbar_->scrollBy(dy * 3 * vbar_->unit);
    else if (dx && hbar_->visible()) hbar_->scrollBy(dx * 48);
    else return false;
    return true;
}

Rect ScrollPane::viewport() const { return {hbar_->value(), vbar_->value(), port_->width(), port_->height()}; }

void ScrollPane::reveal(const Rect& r) {
    const Rect v = viewport();
    if (r.y < v.y) vbar_->setValue(r.y);
    else if (r.bottom() > v.bottom()) vbar_->setValue(r.bottom() - v.h);
    if (r.x < v.x) hbar_->setValue(r.x);
    else if (r.right() > v.right()) hbar_->setValue(r.right() - v.w);
}

// ---- TabbedPane -------------------------------------------------------------------------------------------

namespace {
constexpr int TAB_TOP = 4, TAB_HEIGHT = 20;
}

void TabbedPane::addTab(const std::string& title, const Icon& icon, Component* page) {
    const int x = tabs_.empty() ? 2 : tabs_.back().x + tabs_.back().w;
    tabs_.push_back({title, icon, page, x, 12 + 16 + 4 + textWidth(CONTROL_FONT, title) + 10});
    add(page);
    page->setVisible(tabs_.size() == 1);
}

void TabbedPane::select(int index) {
    if (index < 0 || index >= static_cast<int>(tabs_.size())) return;
    for (int i = 0; i < static_cast<int>(tabs_.size()); i++) tabs_[static_cast<std::size_t>(i)].page->setVisible(i == index);
    selected_ = index;
    revalidate();
}

Size TabbedPane::preferredSize() const {
    Size s;
    for (const Tab& t : tabs_) {
        const Size p = t.page->preferredSize();
        s = {std::max(s.w, p.w), std::max(s.h, p.h)};
    }
    return {s.w + 4, s.h + TAB_TOP + TAB_HEIGHT + 2};
}

void TabbedPane::layoutTree() {
    const int top = TAB_TOP + TAB_HEIGHT;
    for (const Tab& t : tabs_) t.page->setBounds({2, top, width() - 4, height() - top - 2});
    Component::layoutTree();
}

void TabbedPane::paint(Graphics& g) {
    const int line = TAB_TOP + TAB_HEIGHT - 1;
    g.setColor(WHITE);
    g.drawLine(0, line, width(), line);
    g.drawLine(0, line, 0, height());
    for (int i = 0; i < static_cast<int>(tabs_.size()); i++) {
        const Tab& t = tabs_[static_cast<std::size_t>(i)];
        const bool on = i == selected_;
        const int x = t.x, y = TAB_TOP, right = t.x + t.w, h = TAB_HEIGHT - (on ? 0 : 1);
        // The body, with its top left corner cut off.
        g.setColor(on ? control() : shadow());
        for (int k = 0; k < h; k++) g.fillRect(x + std::max(0, 6 - k), y + k, t.w - std::max(0, 6 - k), 1);
        g.setColor(darkShadow());
        g.drawLine(x + 6, y, right, y);
        for (int k = 0; k < 6; k++) g.fillRect(x + 5 - k, y + 1 + k, 1, 1);
        g.drawLine(x, y + 6, x, y + h - 1);
        g.drawLine(right, y + (on ? 0 : 1), right, y + h - 1);
        g.setColor(on ? WHITE : control());
        g.drawLine(x + 7, y + 1, right - 1, y + 1);
        for (int k = 0; k < 5; k++) g.fillRect(x + 6 - k, y + 1 + k, 1, 1);
        g.drawLine(x + 1, y + 6, x + 1, y + h - 1);
        if (on) {
            g.setColor(accent());
            g.drawLine(x + 7, y + 2, right - 1, y + 2);
            for (int k = 0; k < 5; k++) g.fillRect(x + 7 - k, y + 2 + k, 1, 1);
            g.drawLine(x + 2, y + 7, x + 2, y + h - 2);
            g.drawLine(right - 1, y + 2, right - 1, y + h - 2);
            g.drawLine(x + 2, y + h - 2, right - 1, y + h - 2);
        }
        t.icon.at(16).paint(g, x + 10, y + 1);
        g.setFont(CONTROL_FONT);
        g.setColor(BLACK);
        g.drawString(t.title, x + 30, y + 14);
    }
}

void TabbedPane::mousePressed(MouseEvent& e) {
    if (e.button != 1 || e.y > TAB_TOP + TAB_HEIGHT) return;
    for (int i = 0; i < static_cast<int>(tabs_.size()); i++) {
        const Tab& t = tabs_[static_cast<std::size_t>(i)];
        if (e.x >= t.x && e.x < t.x + t.w) select(i);
    }
}

// ---- SplitPane and ToolBar -----------------------------------------------------------------------------------

SplitPane::SplitPane(Component* left, Component* right, int divider) : left_(add(left)), right_(add(right)), divider_(divider) {
    cursor = Cursor::ResizeH;
}

void SplitPane::layoutTree() {
    divider_ = std::clamp(divider_, 40, std::max(40, width() - 100));
    left_->setBounds({0, 0, divider_, height()});
    right_->setBounds({divider_ + 6, 0, width() - divider_ - 6, height()});
    Component::layoutTree();
}

void SplitPane::paint(Graphics& g) {
    g.setColor(control());
    g.fillRect(divider_, 0, 6, height());
    bumps(g, {divider_ + 1, 2, 4, height() - 4}, WHITE, darkShadow());
}

void SplitPane::mousePressed(MouseEvent& e) { grab_ = e.x - divider_; }
void SplitPane::mouseDragged(MouseEvent& e) {
    divider_ = e.x - grab_;
    revalidate();
}

ToolBar::ToolBar() {
    setLayout(rowLayout());
    border = {{2, 3, 3, 3}, [](Graphics& g, const Rect& r) {
                  g.setColor(shadow());
                  g.drawLine(r.x, r.bottom() - 1, r.right(), r.bottom() - 1);
              }};
}

void ToolBar::gap() { add(new Strut(10, 20)); }

}  // namespace kit
