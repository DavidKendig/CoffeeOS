#include "kit/views.h"

#include "kit/x11.h"

#include <algorithm>

namespace kit {

// ---- ListView --------------------------------------------------------------------------------

ListView::ListView(bool asIcons) : icons_(asIcons), cell_(asIcons ? Size{96, 72} : Size{0, 18}) {
    focusable = true;
    background = WHITE;
}

void ListView::setItems(std::vector<ListItem> items) {
    items_ = std::move(items);
    selected_ = -1;
    revalidate();
}

Size ListView::preferredSize() const {
    const Size fixed = Component::preferredSize();
    if (fixed.w > 0) return fixed;
    const int rows = (count() + perRow() - 1) / perRow();
    int w = 100;
    if (!icons_)
        for (const ListItem& i : items_) w = std::max(w, textWidth(USER_FONT, i.text) + 28);
    return {w, rows * cell_.h};
}

Rect ListView::cellOf(int i) const {
    if (!icons_) return {0, i * cell_.h, width(), cell_.h};
    return {i % perRow() * cell_.w, i / perRow() * cell_.h, cell_.w, cell_.h};
}

int ListView::indexAt(Point p) const {
    for (int i = 0; i < count(); i++)
        if (cellOf(i).contains(p)) return i;
    return -1;
}

void ListView::select(int index, bool tell) {
    if (index < -1 || index >= count()) return;
    selected_ = index;
    repaint();
    if (index >= 0 && parent())
        if (auto* pane = dynamic_cast<ScrollPane*>(parent()->parent())) pane->reveal(cellOf(index));
    if (tell && onSelect) onSelect(index);
}

void ListView::paint(Graphics& g) {
    double x1, y1, x2, y2;
    cairo_clip_extents(g.cr(), &x1, &y1, &x2, &y2);
    for (int i = 0; i < count(); i++) {
        const Rect r = cellOf(i);
        if (r.bottom() < y1 || r.y > y2) continue;
        const ListItem& item = items_[static_cast<std::size_t>(i)];
        if (i == selected_) {
            g.setColor(accentLight());
            g.fillRect(r);
            if (focused()) {
                g.setColor(theme().p2);
                g.drawRect(r.x, r.y, r.w - 1, r.h - 1);
            }
        }
        g.setColor(BLACK);
        if (icons_) {
            item.icon.at(32).paint(g, r.x + (r.w - 32) / 2, r.y + 10);
            g.setFont(SMALL_FONT);
            const std::string t = elide(SMALL_FONT, item.text, r.w - 6);
            g.drawString(t, r.x + (r.w - textWidth(SMALL_FONT, t)) / 2, r.y + 58);
        } else {
            int x = r.x + 2;
            if (item.icon) {
                item.icon.at(16).paint(g, x, r.y + 1);
                x += 20;
            }
            g.setFont(USER_FONT);
            g.drawString(elide(USER_FONT, item.text, r.right() - x), x, r.y + 13);
        }
    }
}

void ListView::mousePressed(MouseEvent& e) {
    const int i = indexAt({e.x, e.y});
    select(i);
    if (e.button == 3 && onMenu) {
        if (Window* w = window()) w->release();
        onMenu(i, e.root);
    } else if (e.button == 1 && e.clicks == 2 && i >= 0 && onOpen) {
        onOpen(i);
    }
}

void ListView::keyPressed(KeyEvent& e) {
    int i = selected_;
    switch (e.sym) {
    case XK_Down: i = std::min(count() - 1, i < 0 ? 0 : i + perRow()); break;
    case XK_Up: i = i < perRow() ? std::max(i, 0) : i - perRow(); break;
    case XK_Right: i = std::min(count() - 1, i + 1); break;
    case XK_Left: i = std::max(0, i - 1); break;
    case XK_Home: i = 0; break;
    case XK_End: i = count() - 1; break;
    case XK_Return:
    case XK_KP_Enter:
        if (i < 0 || !onOpen) return;
        e.consumed = true;
        onOpen(i);
        return;
    default: return;
    }
    e.consumed = true;
    if (count() > 0) select(i);
}

std::string ListView::tooltipAt(Point p) const {
    const int i = indexAt(p);
    return i < 0 ? std::string() : items_[static_cast<std::size_t>(i)].tip;
}

// ---- TableView ---------------------------------------------------------------------------------

void paintHeaderCell(Graphics& g, const Rect& r, const std::string& text, bool lit) {
    g.setColor(lit ? accentLight() : control());
    g.fillRect(r);
    g.setColor(WHITE);
    g.drawLine(r.x, r.y, r.right() - 2, r.y);
    g.drawLine(r.x, r.y, r.x, r.bottom() - 2);
    g.setColor(darkShadow());
    g.drawLine(r.x, r.bottom() - 1, r.right() - 1, r.bottom() - 1);
    g.drawLine(r.right() - 1, r.y, r.right() - 1, r.bottom() - 1);
    const Font font{"Dialog", BOLD, 11};
    const std::string t = elide(font, text, r.w - 4);
    const FontMetrics m = metrics(font);
    g.setFont(font);
    g.setColor(BLACK);
    g.drawString(t, r.x + (r.w - textWidth(font, t)) / 2, r.y + (r.h + m.ascent - m.descent) / 2);
}

class TableHeader : public Component {
public:
    explicit TableHeader(TableView* table) : table_(table) {}
    Size preferredSize() const override { return {100, 19}; }
    void paint(Graphics& g) override {
        int x = 0;
        for (int c = 0; c < static_cast<int>(table_->columns_.size()); c++) {
            const int w = table_->columnWidth(c);
            paintHeaderCell(g, {x, 0, w, height()}, table_->columns_[static_cast<std::size_t>(c)].title);
            x += w;
        }
    }
    void mouseMoved(MouseEvent& e) override { cursor = edgeAt(e.x) >= 0 ? Cursor::ResizeH : Cursor::Arrow; }
    void mousePressed(MouseEvent& e) override { dragging_ = edgeAt(e.x); }
    void mouseDragged(MouseEvent& e) override {
        if (dragging_ < 0) return;
        int x = 0;
        for (int c = 0; c < dragging_; c++) x += table_->columnWidth(c);
        table_->columns_[static_cast<std::size_t>(dragging_)].width = std::clamp(e.x - x, 30, std::max(30, width() - x - 40));
        repaint();
        table_->repaint();
    }

private:
    int edgeAt(int px) const {
        int x = 0;
        for (int c = 0; c + 1 < static_cast<int>(table_->columns_.size()); c++) {
            x += table_->columnWidth(c);
            if (std::abs(px - x) < 4) return c;
        }
        return -1;
    }
    TableView* table_;
    int dragging_ = -1;
};

TableView::TableView(std::vector<Column> columns, int rowHeight, Font font, bool grid)
    : columns_(std::move(columns)), rowHeight_(rowHeight), font_(std::move(font)), grid_(grid) {
    focusable = true;
}

ScrollPane* TableView::inScrollPane() {
    auto* pane = new ScrollPane(this);
    pane->setHeaders(new TableHeader(this), nullptr, nullptr);
    return pane;
}

void TableView::setRows(std::vector<std::vector<std::string>> rows, std::vector<Icon> icons) {
    const bool resized = rows.size() != rows_.size();
    rows_ = std::move(rows);
    icons_ = std::move(icons);
    if (selected_ >= static_cast<int>(rows_.size())) selected_ = -1;
    if (resized) revalidate();
    else repaint();
}

Size TableView::preferredSize() const {
    int w = 0;
    for (const Column& c : columns_) w += c.width;
    return {w, static_cast<int>(rows_.size()) * rowHeight_};
}

int TableView::columnWidth(int c) const {
    if (c + 1 < static_cast<int>(columns_.size())) return columns_[static_cast<std::size_t>(c)].width;
    int used = 0;
    for (int i = 0; i < c; i++) used += columns_[static_cast<std::size_t>(i)].width;
    return std::max(40, width() - used);
}

void TableView::select(int row, bool tell) {
    if (row < -1 || row >= static_cast<int>(rows_.size())) return;
    selected_ = row;
    repaint();
    if (row >= 0 && parent())
        if (auto* pane = dynamic_cast<ScrollPane*>(parent()->parent()))
            pane->reveal({pane->viewport().x, row * rowHeight_, 1, rowHeight_});
    if (tell && onSelect) onSelect(row);
}

void TableView::paint(Graphics& g) {
    double x1, y1, x2, y2;
    cairo_clip_extents(g.cr(), &x1, &y1, &x2, &y2);
    const FontMetrics m = metrics(font_);
    for (int r = std::max(0, static_cast<int>(y1) / rowHeight_); r < static_cast<int>(rows_.size()); r++) {
        const int y = r * rowHeight_;
        if (y > y2) break;
        g.setColor(r == selected_ ? accentLight() : WHITE);
        g.fillRect(0, y, width(), rowHeight_);
        int x = 0;
        const auto& row = rows_[static_cast<std::size_t>(r)];
        for (int c = 0; c < static_cast<int>(columns_.size()); c++) {
            const int w = columnWidth(c);
            int left = x + 2;
            if (c == 0 && r < static_cast<int>(icons_.size()) && icons_[static_cast<std::size_t>(r)]) {
                icons_[static_cast<std::size_t>(r)].at(16).paint(g, left, y + (rowHeight_ - 16) / 2);
                left += 20;
            }
            if (c < static_cast<int>(row.size())) {
                const std::string t = elide(font_, row[static_cast<std::size_t>(c)], x + w - left - 2);
                if (columns_[static_cast<std::size_t>(c)].align == Align::Right) left = x + w - 3 - textWidth(font_, t);
                g.setFont(font_);
                g.setColor(BLACK);
                g.drawString(t, left, y + (rowHeight_ + m.ascent - m.descent) / 2);
            }
            x += w;
            if (grid_) {
                g.setColor(shadow());
                g.drawLine(x - 1, y, x - 1, y + rowHeight_ - 1);
            }
        }
        if (grid_) {
            g.setColor(shadow());
            g.drawLine(0, y + rowHeight_ - 1, width(), y + rowHeight_ - 1);
        }
    }
}

void TableView::mousePressed(MouseEvent& e) {
    int r = e.y / rowHeight_;
    if (r >= static_cast<int>(rows_.size())) r = -1;
    select(r);
    if (e.button == 3 && onMenu) {
        if (Window* w = window()) w->release();
        onMenu(r, e.root);
    } else if (e.button == 1 && e.clicks == 2 && r >= 0 && onOpen) {
        onOpen(r);
    }
}

void TableView::keyPressed(KeyEvent& e) {
    const int n = static_cast<int>(rows_.size());
    if (n == 0) return;
    if (e.sym == XK_Down) select(std::min(n - 1, selected_ + 1));
    else if (e.sym == XK_Up) select(std::max(0, selected_ - 1));
    else if (e.sym == XK_Home) select(0);
    else if (e.sym == XK_End) select(n - 1);
    else if ((e.sym == XK_Return || e.sym == XK_KP_Enter) && onOpen && selected_ >= 0) onOpen(selected_);
    else return;
    e.consumed = true;
}

// ---- TreeView ------------------------------------------------------------------------------------

namespace {
constexpr int TREE_ROW = 16, TREE_STEP = 20;
}

TreeView::TreeView(std::unique_ptr<TreeNode> root) : root_(std::move(root)) {
    background = WHITE;
    focusable = true;
}

void TreeView::expand(TreeNode& node, bool open) {
    if (open && load) load(node);
    if (!open) {
        // Collapsing drops the children, so the selection must not point into them.
        const std::function<bool(const TreeNode&)> holds = [&](const TreeNode& n) {
            for (const auto& c : n.children)
                if (c.get() == selected_ || holds(*c)) return true;
            return false;
        };
        if (holds(node)) selected_ = &node;
        node.children.clear();
    }
    node.expanded = open;
    revalidate();
}

std::vector<TreeView::Row> TreeView::rows() const {
    std::vector<Row> out;
    const std::function<void(TreeNode&, int, bool, std::vector<bool>)> walk = [&](TreeNode& n, int depth, bool last,
                                                                                   std::vector<bool> lines) {
        out.push_back({&n, depth, last, lines});
        if (!n.expanded) return;
        if (depth > 0) lines.push_back(!last);
        for (std::size_t i = 0; i < n.children.size(); i++)
            walk(*n.children[i], depth + 1, i + 1 == n.children.size(), lines);
    };
    walk(*root_, 0, true, {});
    return out;
}

Size TreeView::preferredSize() const {
    const auto all = rows();
    int w = 0;
    for (const Row& r : all) w = std::max(w, r.depth * TREE_STEP + 44 + textWidth(USER_FONT, r.node->text));
    return {w, static_cast<int>(all.size()) * TREE_ROW + 4};
}

void TreeView::paint(Graphics& g) {
    const auto all = rows();
    for (std::size_t i = 0; i < all.size(); i++) {
        const Row& r = all[i];
        const int y = static_cast<int>(i) * TREE_ROW, mid = y + 8, x = r.depth * TREE_STEP;
        g.setColor(accentLight());
        for (std::size_t k = 0; k < r.lines.size(); k++) {
            const int at = static_cast<int>(k + 1) * TREE_STEP + 8;
            if (r.lines[k]) g.drawLine(at, y, at, y + TREE_ROW - 1);
        }
        if (r.depth > 0) {
            g.drawLine(x + 8, y, x + 8, r.last ? mid : y + TREE_ROW - 1);
            g.drawLine(x + 8, mid, x + 20, mid);
        }
        if (r.node->hasChildren) {
            static const std::vector<const char*> shut = {"  ####  ", " #1111# ", "#123322#####", "#13##32#####",
                                                          "#13##W2#####", "#123WW2#####", " #2222# ", "  ####  "};
            static const std::vector<const char*> opened = {"  ####  ", " #1111# ", "#123322#", "#13##32#",
                                                            "#13##W2#", "#123WW2#", " #2222# ", "  ####  ",
                                                            "   ##   ", "   ##   ", "   ##   ", "   ##   "};
            g.drawPixels(r.node->expanded ? opened : shut, x + 4, mid - 4, [](char c) {
                return c == '#' ? BLACK : c == '1' ? accent() : c == '2' ? theme().p2 : c == '3' ? accentLight() : WHITE;
            });
        }
        if (iconOf) iconOf(*r.node).at(16).paint(g, x + 20, y);
        const int w = textWidth(USER_FONT, r.node->text);
        if (r.node == selected_) {
            g.setColor(accentLight());
            g.fillRect(x + 38, y, w + 4, TREE_ROW);
            g.setColor(theme().p2);
            g.drawRect(x + 38, y, w + 3, TREE_ROW - 1);
        }
        g.setColor(BLACK);
        g.setFont(USER_FONT);
        g.drawString(r.node->text, x + 40, y + 12);
    }
}

void TreeView::mousePressed(MouseEvent& e) {
    const auto all = rows();
    const std::size_t i = static_cast<std::size_t>(std::max(0, e.y)) / TREE_ROW;
    if (i >= all.size() || e.button != 1) return;
    TreeNode& n = *all[i].node;
    const int x = all[i].depth * TREE_STEP;
    if (n.hasChildren && e.x >= x && e.x < x + 18) {
        expand(n, !n.expanded);
        return;
    }
    selected_ = &n;
    repaint();
    if (e.clicks == 2 && n.hasChildren) expand(n, !n.expanded);
    else if (onSelect) onSelect(n);
}

}  // namespace kit
