// Views of many things at once: lists (in rows or as icons), tables and trees.
#pragma once

#include "kit/widgets.h"

namespace kit {

struct ListItem {
    std::string text;
    Icon icon = {};
    std::string tip = {};
};

class ListView : public Component, public Scrollable {
public:
    explicit ListView(bool asIcons = false);
    void setItems(std::vector<ListItem> items);
    int count() const { return static_cast<int>(items_.size()); }
    int selected() const { return selected_; }
    void select(int index, bool tell = true);

    std::function<void(int)> onSelect;
    std::function<void(int)> onOpen;         // double click or Enter
    std::function<void(int, Point)> onMenu;  // right click, with the screen position

    Size preferredSize() const override;
    bool tracksWidth() const override { return true; }
    int rowHeight() const override { return icons_ ? cell_.h / 3 : cell_.h; }
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void keyPressed(KeyEvent&) override;
    std::string tooltipAt(Point p) const override;

private:
    int perRow() const { return icons_ ? std::max(1, width() / cell_.w) : 1; }
    Rect cellOf(int index) const;
    int indexAt(Point p) const;
    bool icons_;
    Size cell_;
    std::vector<ListItem> items_;
    int selected_ = -1;
};

struct Column {
    std::string title;
    int width;
    Align align = Align::Left;
};

class TableView : public Component, public Scrollable {
public:
    TableView(std::vector<Column> columns, int rowHeight, Font font, bool grid);
    // Puts the table in a scroll pane under its header row.
    ScrollPane* inScrollPane();
    void setRows(std::vector<std::vector<std::string>> rows, std::vector<Icon> icons = {});
    int selected() const { return selected_; }
    void select(int row, bool tell = true);

    std::function<void(int)> onSelect;
    std::function<void(int)> onOpen;
    std::function<void(int, Point)> onMenu;

    Size preferredSize() const override;
    bool tracksWidth() const override { return true; }
    int rowHeight() const override { return rowHeight_; }
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;
    void keyPressed(KeyEvent&) override;

private:
    friend class TableHeader;
    int columnWidth(int c) const;  // the last column takes what is left
    std::vector<Column> columns_;
    int rowHeight_;
    Font font_;
    bool grid_;
    std::vector<std::vector<std::string>> rows_;
    std::vector<Icon> icons_;
    int selected_ = -1;
};

// Draws one raised header cell.
void paintHeaderCell(Graphics& g, const Rect& r, const std::string& text, bool lit = false);

struct TreeNode {
    std::string text;
    std::string value;
    bool hasChildren = false;
    bool expanded = false;
    std::vector<std::unique_ptr<TreeNode>> children;
};

class TreeView : public Component, public Scrollable {
public:
    explicit TreeView(std::unique_ptr<TreeNode> root);
    TreeNode& root() { return *root_; }
    void expand(TreeNode& node, bool open);

    std::function<void(TreeNode&)> load;  // fills a node's children before it opens
    std::function<void(TreeNode&)> onSelect;
    std::function<Icon(const TreeNode&)> iconOf;

    Size preferredSize() const override;
    void paint(Graphics& g) override;
    void mousePressed(MouseEvent&) override;

private:
    struct Row {
        TreeNode* node;
        int depth;
        bool last;
        std::vector<bool> lines;  // which ancestors still have siblings below
    };
    std::vector<Row> rows() const;
    std::unique_ptr<TreeNode> root_;
    TreeNode* selected_ = nullptr;
};

}  // namespace kit
