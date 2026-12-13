#include "kit/component.h"

#include "kit/app.h"
#include "kit/theme.h"

#include <algorithm>

namespace kit {

// ---- borders -----------------------------------------------------------------------------

Border emptyBorder(int top, int left, int bottom, int right) { return {{top, left, bottom, right}, nullptr}; }
Border loweredBevel() {
    return {{2, 2, 2, 2}, [](Graphics& g, const Rect& r) { deepBevel(g, r, false); }};
}
Border raisedBevel() {
    return {{2, 2, 2, 2}, [](Graphics& g, const Rect& r) { deepBevel(g, r, true); }};
}
Border lineBorder(Color (*color)()) {
    return {{1, 1, 1, 1}, [color](Graphics& g, const Rect& r) {
                g.setColor(color());
                g.drawRect(r.x, r.y, r.w - 1, r.h - 1);
            }};
}

Border titledBorder(const std::string& title) {
    return {{18, 6, 6, 6}, [title](Graphics& g, const Rect& r) {
                const int top = r.y + 8, w = textWidth(CONTROL_FONT, title);
                g.setColor(shadow());
                g.drawLine(r.x + 2, top, r.x + 5, top);
                g.drawLine(r.x + 9 + w, top, r.right() - 3, top);
                g.drawLine(r.x + 2, top, r.x + 2, r.bottom() - 3);
                g.drawLine(r.right() - 3, top, r.right() - 3, r.bottom() - 3);
                g.drawLine(r.x + 2, r.bottom() - 3, r.right() - 3, r.bottom() - 3);
                g.setColor(BLACK);
                g.setFont(CONTROL_FONT);
                g.drawString(title, r.x + 7, r.y + 13);
            }};
}

Border compound(const Border& outer, const Border& inner) {
    const Insets& a = outer.insets;
    const Insets& b = inner.insets;
    return {{a.top + b.top, a.left + b.left, a.bottom + b.bottom, a.right + b.right},
            [outer, inner](Graphics& g, const Rect& r) {
                if (outer.paint) outer.paint(g, r);
                if (inner.paint) inner.paint(g, r.inset(outer.insets));
            }};
}

// ---- layouts -------------------------------------------------------------------------------

namespace {

Size plus(const Insets& i, int w, int h) { return {w + i.left + i.right, h + i.top + i.bottom}; }

class BorderLayoutImpl : public Layout {
public:
    BorderLayoutImpl(int h, int v) : hgap_(h), vgap_(v) {}
    Size preferred(const Component& c) const override {
        int w = 0, h = 0, rowW = 0, rowH = 0;
        for (const auto& k : c.children()) {
            if (!k->visible()) continue;
            const Size s = k->preferredSize();
            if (k->constraint() == NORTH || k->constraint() == SOUTH) {
                w = std::max(w, s.w);
                h += s.h + vgap_;
            } else {
                rowW += s.w + (k->constraint() == CENTER ? 0 : hgap_);
                rowH = std::max(rowH, s.h);
            }
        }
        return plus(c.border.insets, std::max(w, rowW), h + rowH);
    }
    void arrange(Component& c) const override {
        Rect r = c.inner();
        for (int side : {NORTH, SOUTH, WEST, EAST, CENTER}) {
            for (const auto& k : c.children()) {
                if (!k->visible() || k->constraint() != side) continue;
                const Size s = k->preferredSize();
                switch (side) {
                case NORTH:
                    k->setBounds({r.x, r.y, r.w, s.h});
                    r.y += s.h + vgap_;
                    r.h -= s.h + vgap_;
                    break;
                case SOUTH:
                    k->setBounds({r.x, r.bottom() - s.h, r.w, s.h});
                    r.h -= s.h + vgap_;
                    break;
                case WEST:
                    k->setBounds({r.x, r.y, s.w, r.h});
                    r.x += s.w + hgap_;
                    r.w -= s.w + hgap_;
                    break;
                case EAST:
                    k->setBounds({r.right() - s.w, r.y, s.w, r.h});
                    r.w -= s.w + hgap_;
                    break;
                default:
                    k->setBounds({r.x, r.y, std::max(0, r.w), std::max(0, r.h)});
                }
            }
        }
    }

private:
    int hgap_, vgap_;
};

class FlowLayoutImpl : public Layout {
public:
    FlowLayoutImpl(Flow a, int h, int v) : align_(a), hgap_(h), vgap_(v) {}
    Size preferred(const Component& c) const override {
        int w = hgap_, h = 0;
        for (const auto& k : c.children()) {
            if (!k->visible()) continue;
            const Size s = k->preferredSize();
            w += s.w + hgap_;
            h = std::max(h, s.h);
        }
        return plus(c.border.insets, w, h + 2 * vgap_);
    }
    void arrange(Component& c) const override {
        const Rect r = c.inner();
        int total = -hgap_, tallest = 0;
        for (const auto& k : c.children()) {
            if (!k->visible()) continue;
            total += k->preferredSize().w + hgap_;
            tallest = std::max(tallest, k->preferredSize().h);
        }
        int x = align_ == Flow::Left ? r.x + hgap_ : align_ == Flow::Right ? r.right() - hgap_ - total
                                                                          : r.x + (r.w - total) / 2;
        for (const auto& k : c.children()) {
            if (!k->visible()) continue;
            const Size s = k->preferredSize();
            k->setBounds({x, r.y + vgap_ + (tallest - s.h) / 2, s.w, s.h});
            x += s.w + hgap_;
        }
    }

private:
    Flow align_;
    int hgap_, vgap_;
};

class GridLayoutImpl : public Layout {
public:
    GridLayoutImpl(int r, int c, int h, int v) : rows_(r), columns_(c), hgap_(h), vgap_(v) {}
    Size preferred(const Component& c) const override {
        const auto [rows, columns] = shape(c);
        int w = 0, h = 0;
        for (const auto& k : c.children()) {
            w = std::max(w, k->preferredSize().w);
            h = std::max(h, k->preferredSize().h);
        }
        return plus(c.border.insets, columns * w + (columns - 1) * hgap_, rows * h + (rows - 1) * vgap_);
    }
    void arrange(Component& c) const override {
        const auto [rows, columns] = shape(c);
        const Rect r = c.inner();
        const int w = (r.w - (columns - 1) * hgap_) / columns, h = (r.h - (rows - 1) * vgap_) / rows;
        int i = 0;
        for (const auto& k : c.children()) {
            k->setBounds({r.x + i % columns * (w + hgap_), r.y + i / columns * (h + vgap_), w, h});
            i++;
        }
    }

private:
    std::pair<int, int> shape(const Component& c) const {
        const int n = std::max(1, static_cast<int>(c.children().size()));
        if (rows_ > 0) return {rows_, (n + rows_ - 1) / rows_};
        return {(n + columns_ - 1) / columns_, columns_};
    }
    int rows_, columns_, hgap_, vgap_;
};

class BoxLayoutImpl : public Layout {
public:
    BoxLayoutImpl(bool v, int gap, bool stretch) : vertical_(v), gap_(gap), stretch_(stretch) {}
    Size preferred(const Component& c) const override {
        int along = 0, across = 0, n = 0;
        for (const auto& k : c.children()) {
            if (!k->visible()) continue;
            const Size s = k->preferredSize();
            along += vertical_ ? s.h : s.w;
            across = std::max(across, vertical_ ? s.w : s.h);
            n++;
        }
        along += std::max(0, n - 1) * gap_;
        return vertical_ ? plus(c.border.insets, across, along) : plus(c.border.insets, along, across);
    }
    void arrange(Component& c) const override {
        const Rect r = c.inner();
        const Size want = preferred(c);
        const Insets& in = c.border.insets;
        int spare = vertical_ ? r.h - (want.h - in.top - in.bottom) : r.w - (want.w - in.left - in.right);
        int glues = 0;
        for (const auto& k : c.children()) glues += k->visible() && k->glue;
        int at = vertical_ ? r.y : r.x;
        for (const auto& k : c.children()) {
            if (!k->visible()) continue;
            const Size s = k->preferredSize();
            int length = vertical_ ? s.h : s.w;
            if (k->glue && spare != 0) {
                const int share = spare / glues--;
                length = std::max(0, length + share);
                spare -= share;
            }
            if (vertical_) k->setBounds({r.x, at, stretch_ ? r.w : std::min(s.w, r.w), length});
            else k->setBounds({at, r.y + (r.h - s.h) / 2, length, s.h});
            at += length + gap_;
        }
    }

private:
    bool vertical_;
    int gap_;
    bool stretch_;
};

class CenterLayoutImpl : public Layout {
public:
    Size preferred(const Component& c) const override {
        const Size s = c.children().empty() ? Size{} : c.children().front()->preferredSize();
        return plus(c.border.insets, s.w, s.h);
    }
    void arrange(Component& c) const override {
        if (c.children().empty()) return;
        const Rect r = c.inner();
        const Size s = c.children().front()->preferredSize();
        c.children().front()->setBounds({r.x + (r.w - s.w) / 2, r.y + (r.h - s.h) / 2, s.w, s.h});
    }
};

}  // namespace

std::unique_ptr<Layout> borderLayout(int h, int v) { return std::make_unique<BorderLayoutImpl>(h, v); }
std::unique_ptr<Layout> flowLayout(Flow a, int h, int v) { return std::make_unique<FlowLayoutImpl>(a, h, v); }
std::unique_ptr<Layout> gridLayout(int r, int c, int h, int v) { return std::make_unique<GridLayoutImpl>(r, c, h, v); }
std::unique_ptr<Layout> columnLayout(int gap, bool stretch) { return std::make_unique<BoxLayoutImpl>(true, gap, stretch); }
std::unique_ptr<Layout> rowLayout(int gap) { return std::make_unique<BoxLayoutImpl>(false, gap, false); }
std::unique_ptr<Layout> centerLayout() { return std::make_unique<CenterLayoutImpl>(); }

// ---- Component -----------------------------------------------------------------------------

Window* Component::window() const {
    const Component* c = this;
    while (c->parent_) c = c->parent_;
    return c->window_;
}

void Component::adopt(std::unique_ptr<Component> child, int constraint) {
    child->parent_ = this;
    child->constraint_ = constraint;
    children_.push_back(std::move(child));
    revalidate();
}

void Component::forgetTree(Component* c) {
    if (Window* w = window()) w->forget(c);
    for (const auto& k : c->children_) forgetTree(k.get());
}

void Component::removeAll() {
    for (const auto& k : children_) forgetTree(k.get());
    children_.clear();
    revalidate();
}

void Component::setBounds(const Rect& r) { bounds_ = r; }

Point Component::toWindow(Point p) const {
    for (const Component* c = this; c; c = c->parent_) p = {p.x + c->bounds_.x, p.y + c->bounds_.y};
    return p;
}

Point Component::toScreen(Point p) const {
    p = toWindow(p);
    if (const Window* w = window()) {
        const Point origin = w->screenPosition();
        p = {p.x + origin.x, p.y + origin.y};
    }
    return p;
}

Size Component::preferredSize() const {
    if (preferred_) return *preferred_;
    if (layout_) return layout_->preferred(*this);
    return {border.insets.left + border.insets.right, border.insets.top + border.insets.bottom};
}

void Component::layoutTree() {
    if (layout_) layout_->arrange(*this);
    for (const auto& k : children_)
        if (k->visible_) k->layoutTree();
}

void Component::revalidate() {
    if (Window* w = window()) w->invalidateLayout();
}

void Component::setVisible(bool v) {
    if (visible_ == v) return;
    visible_ = v;
    revalidate();
}

void Component::setEnabled(bool e) {
    if (enabled_ == e) return;
    enabled_ = e;
    repaint();
}

bool Component::focused() const {
    const Window* w = window();
    return w && w->focus() == this && w->active();
}

void Component::repaint() { repaint({0, 0, bounds_.w, bounds_.h}); }

void Component::repaint(const Rect& r) {
    // Clip against every ancestor, so scrolled-out parts cost nothing.
    Rect area = r.intersect({0, 0, bounds_.w, bounds_.h});
    for (const Component* c = this; c; c = c->parent_) {
        if (!c->visible_) return;
        area = area.moved(c->bounds_.x, c->bounds_.y);
        if (c->parent_) area = area.intersect({0, 0, c->parent_->bounds_.w, c->parent_->bounds_.h});
    }
    if (Window* w = area.empty() ? nullptr : window()) w->repaint(area);
}

void Component::paintTree(Graphics& g, const Rect& dirty) {
    if (background) {
        g.setColor(*background);
        g.fillRect(dirty);
    }
    {
        Graphics::Saved saved(g);
        paint(g);
    }
    if (border.paint) {
        Graphics::Saved saved(g);
        border.paint(g, {0, 0, bounds_.w, bounds_.h});
    }
    for (const auto& k : children_) {
        if (!k->visible_) continue;
        const Rect part = dirty.intersect(k->bounds_);
        if (part.empty()) continue;
        Graphics::Saved saved(g);
        g.clip(part);
        g.translate(k->bounds_.x, k->bounds_.y);
        k->paintTree(g, part.moved(-k->bounds_.x, -k->bounds_.y));
    }
    Graphics::Saved saved(g);
    paintAbove(g);
}

Component* Component::childAt(Point p) {
    for (auto k = children_.rbegin(); k != children_.rend(); ++k) {
        if ((*k)->visible_ && (*k)->bounds_.contains(p))
            return (*k)->childAt({p.x - (*k)->bounds_.x, p.y - (*k)->bounds_.y});
    }
    return this;
}

void Component::themeTree() {
    themeChanged();
    for (const auto& k : children_) k->themeTree();
}

}  // namespace kit
