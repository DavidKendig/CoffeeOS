// Mines: three sizes, LED counters and a face that has opinions.
#include "apps/apps.h"

#include <cstdio>
#include <random>

using namespace kit;

namespace {

constexpr int CELL = 20;

class Led : public Label {
public:
    Led() : Label("000", Font{"Monospaced", BOLD, 18}, Align::Center) {
        setColor(0xFF3030);
        background = BLACK;
        border = loweredBevel();
        setPreferredSize({52, 30});
    }
    void setValue(int v) {
        char text[8];
        std::snprintf(text, sizeof text, "%03d", std::clamp(v, 0, 999));
        setText(text);
    }
};

class Board : public Component {
public:
    std::function<void(int row, int column, bool flag)> onPress;
    std::function<void(Graphics&, int row, int column, int x, int y)> paintCell;
    int rows = 9, columns = 9;
    Size preferredSize() const override { return {columns * CELL, rows * CELL}; }
    void paint(Graphics& g) override {
        for (int r = 0; r < rows; r++)
            for (int c = 0; c < columns; c++) paintCell(g, r, c, c * CELL, r * CELL);
    }
    void mousePressed(MouseEvent& e) override {
        const int r = e.y / CELL, c = e.x / CELL;
        if (e.button != 2 && r >= 0 && c >= 0 && r < rows && c < columns) onPress(r, c, e.button == 3);
    }
};

class MinesApp : public AppWindow {
public:
    MinesApp()
        : AppWindow("Mines", icons::mine(16), {204, 320}), clock_(1000, [this] { elapsed_->setValue(++seconds_); }) {
        auto* page = setBody(new Component());
        page->setLayout(borderLayout());
        auto* top = page->add(new Component(), NORTH);
        top->setLayout(borderLayout());
        top->border = compound(emptyBorder(6, 6, 4, 6), compound(loweredBevel(), emptyBorder(4, 6, 4, 6)));
        left_ = top->add(new Led(), WEST);
        face_ = top->add(new Button(":-)", [this] { newGame(board_->columns, board_->rows, mines_); }));
        face_->font = {"Monospaced", BOLD, 14};
        face_->focusable = false;
        elapsed_ = top->add(new Led(), EAST);
        auto* field = page->add(new Component());
        field->setLayout(borderLayout());
        field->border = compound(emptyBorder(0, 6, 6, 6), loweredBevel());
        board_ = field->add(new Board());
        board_->onPress = [this](int r, int c, bool flag) { pressed(r, c, flag); };
        board_->paintCell = [this](Graphics& g, int r, int c, int x, int y) { paintCell(g, at(r, c), neighbours(r, c), x, y); };

        menus().addMenu("Game", [this] {
            return menu({item("New", [this] { newGame(board_->columns, board_->rows, mines_); }, "Ctrl+N"), separator(),
                         item("Beginner  (9 x 9, 10 mines)", [this] { newGame(9, 9, 10); }),
                         item("Intermediate  (16 x 16, 40 mines)", [this] { newGame(16, 16, 40); }),
                         item("Expert  (30 x 16, 99 mines)", [this] { newGame(30, 16, 99); }), separator(),
                         item("Exit", [this] { closed = true; })});
        });
        menus().addMenu("Help", [this] {
            return menu({item("How to Play", [this] {
                tell(this, "Mines",
                     "Left click uncovers a square.\nRight click plants a flag.\n"
                     "A number tells you how many mines touch that square.\n\n"
                     "Uncover every square that is not a mine to win.");
            })});
        });
        newGame(9, 9, 10);
    }

private:
    struct Cell {
        bool mine = false, open = false, flag = false;
    };
    Cell& at(int r, int c) { return cells_[static_cast<std::size_t>(r * board_->columns + c)]; }

    void newGame(int columns, int rows, int mines) {
        board_->columns = columns;
        board_->rows = rows;
        mines_ = mines;
        cells_.assign(static_cast<std::size_t>(columns * rows), {});
        playing_ = first_ = true;
        seconds_ = 0;
        clock_.stop();
        elapsed_->setValue(0);
        left_->setValue(mines);
        face_->text = ":-)";
        status("Left click to uncover, right click to flag.");
        setResizable(true);
        pack();
        setResizable(false);
        repaint();
    }

    template <class F>
    void around(int row, int column, F&& f) {
        for (int r = std::max(0, row - 1); r <= std::min(board_->rows - 1, row + 1); r++)
            for (int c = std::max(0, column - 1); c <= std::min(board_->columns - 1, column + 1); c++) f(r, c);
    }
    int neighbours(int row, int column) {
        int n = 0;
        around(row, column, [&](int r, int c) { n += at(r, c).mine; });
        return n;
    }

    void pressed(int row, int column, bool flag) {
        Cell& cell = at(row, column);
        if (!playing_ || cell.open) return;
        if (flag) {
            cell.flag = !cell.flag;
            left_->setValue(mines_ - static_cast<int>(std::count_if(cells_.begin(), cells_.end(), [](const Cell& c) { return c.flag; })));
        } else if (!cell.flag) {
            if (first_) layMines(row, column);
            uncover(row, column);
            if (playing_ && std::all_of(cells_.begin(), cells_.end(), [](const Cell& c) { return c.open || c.mine; }))
                finish("8-)", "Cleared in " + std::to_string(seconds_) + " seconds.");
        }
        board_->repaint();
    }

    // The first square, and those around it, are always safe.
    void layMines(int safeRow, int safeColumn) {
        static std::mt19937 random(std::random_device{}());
        for (int placed = 0; placed < mines_;) {
            const int r = static_cast<int>(random() % static_cast<unsigned>(board_->rows));
            const int c = static_cast<int>(random() % static_cast<unsigned>(board_->columns));
            if (at(r, c).mine || (std::abs(r - safeRow) <= 1 && std::abs(c - safeColumn) <= 1)) continue;
            at(r, c).mine = true;
            placed++;
        }
        first_ = false;
        clock_.start();
    }

    void uncover(int row, int column) {
        Cell& cell = at(row, column);
        if (cell.open || cell.flag) return;
        cell.open = true;
        if (cell.mine) {
            finish("X-(", "Bad luck. Click the face for a new game.");
            for (Cell& c : cells_) c.open |= c.mine;
        } else if (neighbours(row, column) == 0) {
            around(row, column, [&](int r, int c) { uncover(r, c); });
        }
    }

    void finish(const std::string& face, const std::string& message) {
        playing_ = false;
        clock_.stop();
        face_->text = face;
        face_->repaint();
        status(message);
    }

    static void paintCell(Graphics& g, const Cell& cell, int n, int x, int y) {
        static constexpr Color NUMBERS[] = {0x000000, 0x0000C0, 0x007800, 0xC00000, 0x000078, 0x780000, 0x007878, 0x000000, 0x787878};
        g.setColor(control());
        g.fillRect(x, y, CELL, CELL);
        if (!cell.open) {
            bevel(g, x, y, CELL, CELL, true);
            if (!cell.flag) return;
            g.setColor(0xC02020);
            for (int i = 0; i < 4; i++) g.fillRect(x + 6, y + 4 + i, 2 * i + 1, 8 - 2 * i);
            g.setColor(BLACK);
            g.drawLine(x + 6, y + 4, x + 6, y + 15);
            g.drawLine(x + 3, y + 15, x + 12, y + 15);
            return;
        }
        g.setColor(shadow());
        g.drawRect(x, y, CELL, CELL);
        if (cell.mine) {
            g.setColor(0xB02020);
            g.fillRect(x + 1, y + 1, CELL - 1, CELL - 1);
            icons::mine(CELL - 6).paint(g, x + 3, y + 3);
        } else if (n > 0) {
            g.setFont({"Dialog", BOLD, 13});
            g.setColor(NUMBERS[n]);
            g.drawString(std::to_string(n), x + 6, y + CELL - 5);
        }
    }

    Board* board_;
    Led *left_, *elapsed_;
    Button* face_;
    Timer clock_;
    std::vector<Cell> cells_;
    int mines_ = 10, seconds_ = 0;
    bool playing_ = true, first_ = true;
};

}  // namespace

std::unique_ptr<AppWindow> makeMines() { return std::make_unique<MinesApp>(); }
