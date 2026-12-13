#include "kit/dialogs.h"

#include "core/files.h"
#include "kit/icons.h"

#include "kit/x11.h"

#include <algorithm>
#include <cmath>

namespace kit {

namespace {

class Dialog : public Window {
public:
    Dialog(Window* owner, const std::string& title, FrameKind kind) : Window(Kind::Dialog) {
        setTitle(title);
        setOwner(owner);
        setFrameKind(kind);
        root().setLayout(borderLayout(0, 8));
        root().border = emptyBorder(10, 10, 10, 10);
    }

    // Adds the button row, then shows the dialog until finish() or the close button.
    int run(const std::vector<std::string>& labels, int defaultButton, const std::function<bool(int)>& accept = {},
            Component* first = nullptr) {
        auto* row = root().add(new Component(), SOUTH);
        row->setLayout(flowLayout(Flow::Center, 6, 0));
        int widest = 0;
        for (const std::string& l : labels) widest = std::max(widest, textWidth(CONTROL_FONT, l));
        for (int i = 0; i < static_cast<int>(labels.size()); i++) {
            auto* b = row->add(new Button(labels[static_cast<std::size_t>(i)], [this, i, accept] {
                if (!accept || accept(i)) finish(i);
            }));
            b->margin = {2, 10, 2, 10};
            b->setPreferredSize({std::max(52, widest + 26), 25});
            b->isDefault = i == defaultButton;
            if (b->isDefault) default_ = b;
        }
        setFocus(first ? first : default_);
        pack();
        setResizable(false);
        show();
        App::get().runUntil([this] { return closed; });
        hide();
        return result_;
    }

    void finish(int result) {
        result_ = result;
        closed = true;
    }

protected:
    void unhandledKey(KeyEvent& e) override {
        if (e.sym == XK_Escape) finish(-1);
        else if ((e.sym == XK_Return || e.sym == XK_KP_Enter) && default_) default_->click();
    }

private:
    Button* default_ = nullptr;
    int result_ = -1;
};

Icon toneIcon(Tone tone) {
    auto mark = [](Graphics& g, const char* text, Color c) {
        g.setColor(c);
        g.setFont({"Dialog", BOLD, 22});
        g.drawString(text, 16 - textWidth(g.font(), text) / 2, 24);
    };
    switch (tone) {
    case Tone::Warning:
        return {32, [mark](Graphics& g) {
                    cairo_t* cr = g.cr();
                    cairo_move_to(cr, 16, 2);
                    cairo_line_to(cr, 31, 30);
                    cairo_line_to(cr, 1, 30);
                    cairo_close_path(cr);
                    g.setColor(0xE4C33C);
                    cairo_fill_preserve(cr);
                    g.setColor(0x8A6D10);
                    cairo_set_line_width(cr, 1.2);
                    cairo_stroke(cr);
                    g.setColor(0x5C4808);
                    g.setFont({"Dialog", BOLD, 18});
                    g.drawString("!", 13, 27);
                }};
    case Tone::Error:
        return {32, [mark](Graphics& g) {
                    cairo_t* cr = g.cr();
                    for (auto [x, y] : {std::pair{10, 2}, {22, 2}, {30, 10}, {30, 22}, {22, 30}, {10, 30}, {2, 22}, {2, 10}})
                        cairo_line_to(cr, x, y);
                    cairo_close_path(cr);
                    g.setColor(0xB03030);
                    cairo_fill_preserve(cr);
                    g.setColor(0x601010);
                    cairo_set_line_width(cr, 1.2);
                    cairo_stroke(cr);
                    g.setColor(WHITE);
                    g.fillRect(8, 13, 16, 6);
                }};
    case Tone::Question:
        return {32, [mark](Graphics& g) {
                    g.setColor(0x669966);
                    g.fillRect(2, 2, 28, 28);
                    bevel(g, 2, 2, 28, 28, true);
                    mark(g, "?", WHITE);
                }};
    case Tone::Info:
        return {32, [mark](Graphics& g) {
                    g.setColor(accent());
                    g.fillRect(2, 2, 28, 28);
                    bevel(g, 2, 2, 28, 28, true);
                    mark(g, "i", WHITE);
                }};
    case Tone::Plain: break;
    }
    return {};
}

FrameKind frameOf(Tone tone) {
    return tone == Tone::Error      ? FrameKind::Error
           : tone == Tone::Question ? FrameKind::Question
           : tone == Tone::Warning  ? FrameKind::Warning
                                    : FrameKind::Normal;
}

// Breaks long lines, so a message never makes a dialog wider than the screen.
std::string wrapped(const std::string& text) {
    constexpr int LIMIT = 560;
    std::string out, line, word;
    auto endWord = [&] {
        const std::string joined = line.empty() ? word : line + " " + word;
        if (!line.empty() && textWidth(CONTROL_FONT, joined) > LIMIT) {
            out += line + "\n";
            line = word;
        } else {
            line = joined;
        }
        word.clear();
    };
    bool keep = false;  // a line that begins with spaces is laid out already
    for (std::size_t i = 0; i <= text.size(); i++) {
        const char c = i < text.size() ? text[i] : '\n';
        if (line.empty() && word.empty() && c == ' ') keep = true;
        if (c == '\n') {
            endWord();
            out += line + (i < text.size() ? "\n" : "");
            line.clear();
            keep = false;
        } else if (c == ' ' && !keep) {
            endWord();
        } else {
            word += c;
        }
    }
    return out;
}

}  // namespace

int ask(Window* owner, const std::string& title, const std::string& text, const std::vector<std::string>& buttons,
        Tone tone, int defaultButton, const Icon& icon) {
    Dialog d(owner, title, frameOf(tone));
    auto* body = d.root().add(new Component());
    body->setLayout(borderLayout(12, 0));
    if (const Icon shown = icon ? icon : toneIcon(tone)) {
        auto* holder = body->add(new Component(), WEST);
        holder->setLayout(columnLayout());
        holder->add(new Label(shown.at(32)));
    }
    auto* words = body->add(new Label(wrapped(text)));
    words->lineGap = 3;
    return d.run(buttons, defaultButton);
}

void tell(Window* owner, const std::string& title, const std::string& text, Tone tone, const Icon& icon) {
    ask(owner, title, text, {"OK"}, tone, 0, icon);
}

std::optional<std::string> askText(Window* owner, const std::string& title, const std::string& prompt,
                                   const std::string& initial) {
    auto* form = new Component();
    form->setLayout(borderLayout(0, 4));
    form->add(new Label(prompt), NORTH);
    auto* field = form->add(new TextField(initial, 24));
    field->selectAll();
    std::optional<std::string> answer;
    askForm(owner, title, form, field, [&] {
        answer = field->text();
        return true;
    });
    return answer;
}

bool askForm(Window* owner, const std::string& title, Component* form, Component* first, std::function<bool()> accept) {
    Dialog d(owner, title, FrameKind::Normal);
    d.root().add(form);
    return d.run({"OK", "Cancel"}, 0, [&](int button) { return button != 0 || accept(); }, first) == 0;
}

// ---- colours -------------------------------------------------------------------------------------

namespace {

class Swatches : public Component {
public:
    explicit Swatches(std::function<void(Color)> chosen) : chosen_(std::move(chosen)) { setPreferredSize({COLUMNS * CELL + 1, 8 * CELL + 1}); }
    void paint(Graphics& g) override {
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < COLUMNS; c++) {
                g.setColor(at(r, c));
                g.fillRect(c * CELL, r * CELL, CELL, CELL);
                g.setColor(shadow());
                g.drawRect(c * CELL, r * CELL, CELL, CELL);
            }
    }
    void mousePressed(MouseEvent& e) override {
        const int r = e.y / CELL, c = e.x / CELL;
        if (r >= 0 && r < 8 && c >= 0 && c < COLUMNS) chosen_(at(r, c));
    }

private:
    static constexpr int CELL = 16, COLUMNS = 19;
    // Greys down the left, then a rainbow from pale at the top to dark at the bottom.
    static Color at(int r, int c) {
        if (c == 0) return mix(WHITE, BLACK, r / 7.0);
        const double h = (c - 1) / 18.0 * 6;
        auto part = [h](double offset) {
            const double k = std::fmod(h + offset, 6.0);
            return static_cast<int>(255 * std::clamp(std::abs(k - 3) - 1, 0.0, 1.0));
        };
        const Color pure(part(0), part(4), part(2));
        return r < 3 ? mix(pure, WHITE, 0.75 - r * 0.25) : mix(pure, BLACK, (r - 3) * 0.18);
    }
    std::function<void(Color)> chosen_;
};

class Sample : public Component {
public:
    Sample() {
        setPreferredSize({60, 40});
        border = loweredBevel();
    }
    void paint(Graphics& g) override {
        g.setColor(color);
        g.fillRect(inner());
    }
    Color color;
};

}  // namespace

std::optional<Color> chooseColor(Window* owner, const std::string& title, Color initial) {
    auto* form = new Component();
    form->setLayout(columnLayout(8));
    Color color = initial;
    auto* sample = new Sample();
    auto* code = new TextField(initial.hex(), 8);
    Slider* sliders[3];
    const std::function<void(Color, bool)> show = [&](Color c, bool text) {
        color = c;
        sample->color = c;
        sample->repaint();
        sliders[0]->setValue(c.r);
        sliders[1]->setValue(c.g);
        sliders[2]->setValue(c.b);
        if (text) code->setText(c.hex());
    };
    form->add(new Swatches([&](Color c) { show(c, true); }));
    auto* row = form->add(new Component());
    row->setLayout(borderLayout(8, 0));
    auto* bars = row->add(new Component());
    bars->setLayout(columnLayout(0));
    const char* names[] = {"Red", "Green", "Blue"};
    for (int i = 0; i < 3; i++) {
        auto* line = bars->add(new Component());
        line->setLayout(borderLayout(4, 0));
        auto* label = line->add(new Label(names[i]), WEST);
        label->setPreferredSize({40, 22});
        sliders[i] = line->add(new Slider(255, 0, [&, i](int v, bool) {
            show({i == 0 ? v : color.r, i == 1 ? v : color.g, i == 2 ? v : color.b}, true);
        }));
    }
    auto* side = row->add(new Component(), EAST);
    side->setLayout(columnLayout(4));
    side->add(sample);
    side->add(code);
    code->onChange = [&] {
        const std::string& t = code->text();
        if (t.size() == 7 && t[0] == '#' && t.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos)
            show(Color(static_cast<std::uint32_t>(std::stoul(t.substr(1), nullptr, 16))), false);
    };
    show(initial, true);
    if (!askForm(owner, title, form, nullptr, [] { return true; })) return {};
    return color;
}

// ---- files -----------------------------------------------------------------------------------------

namespace {

class FileForm : public Component {
public:
    enum class Mode { Open, Save, Folder };

    FileForm(Mode mode, const std::string& directory, const std::string& name, std::vector<std::string> extensions)
        : mode_(mode), extensions_(std::move(extensions)) {
        setLayout(borderLayout(6, 6));
        setPreferredSize({450, 330});
        auto* top = add(new Component(), NORTH);
        top->setLayout(borderLayout(6, 0));
        top->add(new Label("Look in:"), WEST);
        location_ = top->add(new Label("", Font{"Dialog", BOLD, 11}));
        location_->border = compound(loweredBevel(), emptyBorder(2, 5, 2, 5));
        auto* buttons = top->add(new Component(), EAST);
        buttons->setLayout(gridLayout(1, 0, 3, 0));
        auto small = [&](const char* text, const Icon& icon, std::function<void()> action) {
            auto* b = buttons->add(new Button(text, std::move(action)));
            b->icon = icon;
            b->margin = {0, 4, 0, 6};
        };
        small("Up", icons::arrow(16, 1), [this] { go(files::parent(directory_)); });
        small("Home", icons::folderOpen(16), [this] { go(files::home()); });

        list_ = new ListView();
        add(new ScrollPane(list_));
        list_->onSelect = [this](int i) {
            if (i >= 0 && !files::isDirectory(at(i))) field->setText(files::name(at(i)));
        };
        list_->onOpen = [this](int i) {
            if (files::isDirectory(at(i))) {
                const std::string into = at(i);
                go(into);
            } else if (onAccept) {
                onAccept();
            }
        };
        auto* bottom = add(new Component(), SOUTH);
        bottom->setLayout(borderLayout(6, 0));
        bottom->add(new Label(mode == Mode::Folder ? "Folder:" : "File name:"), WEST);
        field = bottom->add(new TextField(name, 22));
        go(directory);
    }

    void go(const std::string& directory) {
        directory_ = files::isDirectory(directory) ? files::normalize(directory) : files::parent(directory);
        location_->setText(directory_);
        paths_.clear();
        std::vector<ListItem> items;
        for (const std::string& path : files::list(directory_)) {
            const bool folder = files::isDirectory(path);
            if (!folder && (mode_ == Mode::Folder || !accepts(path))) continue;
            paths_.push_back(path);
            items.push_back({files::name(path), folder ? icons::folder(16) : icons::document(16)});
        }
        list_->setItems(std::move(items));
        if (mode_ == Mode::Folder) field->setText(directory_);
    }

    // The path the name field (or, when that is empty, the selection) stands for.
    std::string chosen() const {
        if (!field->text().empty()) return files::resolve(directory_, field->text());
        return list_->selected() >= 0 ? at(list_->selected()) : std::string();
    }

    TextField* field;
    std::function<void()> onAccept;

private:
    const std::string& at(int i) const { return paths_[static_cast<std::size_t>(i)]; }
    bool accepts(const std::string& path) const {
        return extensions_.empty() ||
               std::find(extensions_.begin(), extensions_.end(), files::extension(path)) != extensions_.end();
    }
    Mode mode_;
    std::vector<std::string> extensions_;
    std::string directory_;
    std::vector<std::string> paths_;
    Label* location_;
    ListView* list_;
};

std::optional<std::string> chooseFile(Window* owner, const std::string& title, FileForm::Mode mode,
                                      const std::string& directory, const std::string& name,
                                      const std::vector<std::string>& extensions) {
    Dialog d(owner, title, FrameKind::Normal);
    auto* form = d.root().add(new FileForm(mode, directory, name, extensions));
    std::string path;
    const auto accept = [&](int button) {
        if (button != 0) return true;
        path = form->chosen();
        if (path.empty()) return false;
        if (mode != FileForm::Mode::Folder && files::isDirectory(path)) {
            form->go(path);
            form->field->setText("");
            return false;
        }
        if (mode == FileForm::Mode::Save) {
            if (!extensions.empty() && files::extension(path).empty()) path += "." + extensions.front();
            return !files::exists(path) || ask(&d, title, files::name(path) + " already exists.\nReplace it?", {"Yes", "No"},
                                               Tone::Warning, 1) == 0;
        }
        if (files::exists(path)) return true;
        tell(&d, title, files::name(path) + " does not exist.", Tone::Warning);
        return false;
    };
    form->onAccept = [&] {
        if (accept(0)) d.finish(0);
    };
    if (d.run({"OK", "Cancel"}, 0, accept, form->field) != 0) return {};
    return path;
}

}  // namespace

std::optional<std::string> openFile(Window* owner, const std::string& title, const std::string& directory,
                                    const std::vector<std::string>& extensions) {
    return chooseFile(owner, title, FileForm::Mode::Open, directory, "", extensions);
}
std::optional<std::string> saveFile(Window* owner, const std::string& title, const std::string& directory,
                                    const std::string& name, const std::vector<std::string>& extensions) {
    return chooseFile(owner, title, FileForm::Mode::Save, directory, name, extensions);
}
std::optional<std::string> chooseFolder(Window* owner, const std::string& title, const std::string& directory) {
    return chooseFile(owner, title, FileForm::Mode::Folder, directory, "", {});
}

}  // namespace kit
