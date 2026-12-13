// Paint: a bitmap, six tools and sixteen colours. Saves PNG.
#include "apps/apps.h"

#include <cstdint>
#include <cstring>
#include <deque>

using namespace kit;

namespace {

enum class Tool { Pencil, Line, Rectangle, Ellipse, Fill, Eraser };

constexpr std::uint32_t PALETTE[] = {0x000000, 0x404040, 0x808080, 0xFFFFFF, 0x8C1A11, 0xC0392B, 0xE87E2A, 0xF2C44C,
                                     0x1E5B2A, 0x3E8E41, 0x7DC45E, 0x143A6B, 0x2E5C94, 0x6E9ED4, 0x5B2C6F, 0xA56E3A};

using Surface = std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)>;
Surface blank(int w, int h) {
    Surface s(cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h), cairo_surface_destroy);
    cairo_t* cr = cairo_create(s.get());
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    cairo_destroy(cr);
    return s;
}

class Canvas : public Component {
public:
    std::function<void(const std::string&)> say;
    std::function<void()> changed;
    Tool tool = Tool::Pencil;
    Color color = BLACK;
    int stroke = 2;

    Canvas() { cursor = Cursor::Cross; }
    int imageWidth() const { return cairo_image_surface_get_width(image_.get()); }
    int imageHeight() const { return cairo_image_surface_get_height(image_.get()); }
    cairo_surface_t* image() const { return image_.get(); }
    Size preferredSize() const override { return {imageWidth(), imageHeight()}; }

    void load(cairo_surface_t* from) {
        // Pictures keep their size; small ones get a canvas to grow on.
        image_ = blank(std::max(560, cairo_image_surface_get_width(from)), std::max(380, cairo_image_surface_get_height(from)));
        cairo_t* cr = cairo_create(image_.get());
        cairo_set_source_surface(cr, from, 0, 0);
        cairo_paint(cr);
        cairo_destroy(cr);
        undo_.clear();
        revalidate();
    }
    void clear() {
        snapshot();
        image_ = blank(560, 380);
        revalidate();
    }
    bool undo() {
        if (undo_.empty()) return false;
        image_ = std::move(undo_.back());
        undo_.pop_back();
        revalidate();
        return true;
    }

    void paint(Graphics& g) override {
        g.drawImage(image_.get(), 0, 0);
        if (drawing_ && (tool == Tool::Line || tool == Tool::Rectangle || tool == Tool::Ellipse)) {
            const double dash[] = {4, 4};
            cairo_set_dash(g.cr(), dash, 2, 0);
            shape(g.cr(), start_, current_);
        }
    }
    void mousePressed(MouseEvent& e) override {
        if (e.button != 1) return;
        snapshot();
        drawing_ = true;
        start_ = current_ = {e.x, e.y};
        if (tool == Tool::Fill && Rect{0, 0, imageWidth(), imageHeight()}.contains(start_)) fill(start_);
        else if (tool == Tool::Pencil || tool == Tool::Eraser) draw(start_, start_);
        repaint();
    }
    void mouseDragged(MouseEvent& e) override {
        if (!drawing_) return;
        const Point now{e.x, e.y};
        if (tool == Tool::Pencil || tool == Tool::Eraser) draw(current_, now);
        current_ = now;
        mouseMoved(e);
        repaint();
    }
    void mouseReleased(MouseEvent& e) override {
        if (!drawing_) return;
        drawing_ = false;
        if (tool == Tool::Line || tool == Tool::Rectangle || tool == Tool::Ellipse) draw(start_, {e.x, e.y});
        repaint();
    }
    void mouseMoved(MouseEvent& e) override { say("(" + std::to_string(e.x) + ", " + std::to_string(e.y) + ")"); }

private:
    void snapshot() {
        Surface copy = blank(imageWidth(), imageHeight());
        cairo_t* cr = cairo_create(copy.get());
        cairo_set_source_surface(cr, image_.get(), 0, 0);
        cairo_paint(cr);
        cairo_destroy(cr);
        undo_.push_back(std::move(copy));
        if (undo_.size() > 12) undo_.pop_front();
        changed();
    }

    void draw(Point a, Point b) {
        cairo_t* cr = cairo_create(image_.get());
        shape(cr, a, b);
        cairo_destroy(cr);
    }
    void shape(cairo_t* cr, Point a, Point b) const {
        const Color c = tool == Tool::Eraser ? WHITE : color;
        cairo_set_source_rgb(cr, c.r / 255.0, c.g / 255.0, c.b / 255.0);
        cairo_set_line_width(cr, tool == Tool::Eraser ? stroke * 3 : stroke);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        const double x = std::min(a.x, b.x) + 0.5, y = std::min(a.y, b.y) + 0.5, w = std::abs(b.x - a.x), h = std::abs(b.y - a.y);
        if (tool == Tool::Rectangle) {
            cairo_rectangle(cr, x, y, w, h);
        } else if (tool == Tool::Ellipse) {
            if (w < 1 || h < 1) return;
            cairo_save(cr);
            cairo_translate(cr, x + w / 2, y + h / 2);
            cairo_scale(cr, w / 2, h / 2);
            cairo_arc(cr, 0, 0, 1, 0, 6.283185307);
            cairo_restore(cr);
        } else {
            cairo_move_to(cr, a.x + 0.5, a.y + 0.5);
            cairo_line_to(cr, b.x + 0.5, b.y + 0.5);
        }
        cairo_stroke(cr);
    }

    // Fills the area of one colour around p, a row at a time.
    void fill(Point p) {
        cairo_surface_flush(image_.get());
        const int w = imageWidth(), h = imageHeight(), stride = cairo_image_surface_get_stride(image_.get()) / 4;
        auto* pixels = reinterpret_cast<std::uint32_t*>(cairo_image_surface_get_data(image_.get()));
        auto at = [&](int x, int y) -> std::uint32_t& { return pixels[y * stride + x]; };
        const std::uint32_t from = at(p.x, p.y) & 0xFFFFFF, to = color.rgb();
        if (from == to) return;
        std::vector<Point> open{p};
        while (!open.empty()) {
            const Point q = open.back();
            open.pop_back();
            if ((at(q.x, q.y) & 0xFFFFFF) != from) continue;
            int left = q.x, right = q.x;
            while (left > 0 && (at(left - 1, q.y) & 0xFFFFFF) == from) left--;
            while (right + 1 < w && (at(right + 1, q.y) & 0xFFFFFF) == from) right++;
            for (int x = left; x <= right; x++) at(x, q.y) = to;
            for (const int y : {q.y - 1, q.y + 1}) {
                if (y < 0 || y >= h) continue;
                for (int x = left; x <= right; x++)
                    if ((at(x, y) & 0xFFFFFF) == from && (x == left || (at(x - 1, y) & 0xFFFFFF) != from)) open.push_back({x, y});
            }
        }
        cairo_surface_mark_dirty(image_.get());
    }

    Surface image_ = blank(560, 380);
    std::deque<Surface> undo_;
    bool drawing_ = false;
    Point start_, current_;
};

class Swatch : public Component {
public:
    Swatch(Color c, Size size, Border edge, std::function<void()> chosen = nullptr) : color(c), chosen_(std::move(chosen)) {
        setPreferredSize(size);
        border = std::move(edge);
        tooltip = chosen_ ? c.hex() : "";
    }
    void paint(Graphics& g) override {
        g.setColor(color);
        g.fillRect(inner());
    }
    void mousePressed(MouseEvent&) override {
        if (chosen_) chosen_();
    }
    Color color;

private:
    std::function<void()> chosen_;
};

class PaintApp : public AppWindow {
public:
    explicit PaintApp(const std::string& file) : AppWindow("Paint", icons::paint(16), {660, 520}) {
        auto* page = setBody(new Component());
        page->setLayout(borderLayout(4, 4));
        canvas_ = new Canvas();
        canvas_->say = [this](const std::string& t) { status(t); };
        canvas_->changed = [this] { setDirty(true); };

        auto* west = page->add(new Component(), WEST);
        west->setLayout(columnLayout());
        auto* tools = west->add(new Component());
        tools->setLayout(gridLayout(0, 2, 2, 2));
        tools->border = compound(titledBorder("Tools"), emptyBorder(2, 2, 2, 2));
        const struct { Tool tool; const char* name; Icon icon; } all[] = {
            {Tool::Pencil, "Pencil", icons::pencil(20)}, {Tool::Line, "Line", icons::lineTool(20)}, {Tool::Rectangle, "Rectangle", icons::rectangleTool(20)},
            {Tool::Ellipse, "Ellipse", icons::ellipseTool(20)}, {Tool::Fill, "Fill", icons::fillTool(20)}, {Tool::Eraser, "Eraser", icons::eraser(20)},
        };
        for (const auto& t : all) {
            auto* b = tools->add(new Button(t.icon, t.name, nullptr));
            b->setPreferredSize({34, 30});
            b->action = [this, b, tool = t.tool, name = std::string(t.name)] {
                tools_.select(b);
                canvas_->tool = tool;
                status(name + " selected.");
            };
            tools_.add(b);
            if (t.tool == Tool::Pencil) b->selected = true;
        }
        auto* pane = page->add(new ScrollPane(canvas_));
        pane->behind = darker(control(), 0.2);

        auto* strip = page->add(new Component(), SOUTH);
        strip->setLayout(flowLayout(Flow::Left, 2, 2));
        strip->border = emptyBorder(2, 4, 4, 4);
        current_ = strip->add(new Swatch(BLACK, {30, 24}, loweredBevel()));
        strip->add(new Strut(6, 1));
        for (const std::uint32_t c : PALETTE) strip->add(new Swatch(c, {20, 20}, raisedBevel(), [this, c] { choose(c); }));
        auto* more = strip->add(new Button("More...", [this] {
            if (const auto c = chooseColor(this, "Colour", canvas_->color)) choose(*c);
        }));
        more->font = SMALL_FONT;
        more->margin = {1, 4, 1, 4};

        auto* bar = new ToolBar();
        bar->add(toolButton(icons::newDoc(20), "New", [this] { newPicture(); }));
        bar->add(toolButton(icons::folderOpen(20), "Open...", [this] { open(); }));
        bar->add(toolButton(icons::disk(20), "Save", [this] { saveDocument(); }));
        bar->gap();
        bar->add(toolButton(icons::arrow(20, 0), "Undo", [this] { undo(); }));
        bar->gap();
        bar->add(new Label(" Width "));
        bar->add(new Spinner(2, 1, 24, [this](int v) { canvas_->stroke = v; }));
        addToolBar(bar);

        setDocumentPath("");
        status("560 x 380 pixels");
        if (!file.empty()) load(file);
    }

protected:
    std::string closeQuestion() const override { return "Save changes to the picture?"; }

    bool saveDocument() override {
        std::string path = documentPath();
        if (path.empty() || files::extension(path) != "png") {
            const auto chosen = saveFile(this, "Save Picture", path.empty() ? files::home() + "/Pictures" : files::parent(path), "picture.png", {"png"});
            if (!chosen) return false;
            path = *chosen;
        }
        std::string data;
        const cairo_status_t result = cairo_surface_write_to_png_stream(
            canvas_->image(),
            [](void* out, const unsigned char* bytes, unsigned n) {
                static_cast<std::string*>(out)->append(reinterpret_cast<const char*>(bytes), n);
                return CAIRO_STATUS_SUCCESS;
            },
            &data);
        try {
            if (result != CAIRO_STATUS_SUCCESS) throw std::runtime_error(cairo_status_to_string(result));
            files::write(path, data);
        } catch (const std::runtime_error& e) {
            error(std::string("Could not save the picture:\n") + e.what());
            return false;
        }
        setDocumentPath(path);
        setDirty(false);
        status("Saved " + path);
        return true;
    }

    void unhandledKey(KeyEvent& e) override {
        if (matches("Ctrl+Z", e)) undo();
        else if (matches("Ctrl+S", e)) saveDocument();
        else if (matches("Ctrl+O", e)) open();
        else if (matches("Ctrl+N", e)) newPicture();
        else AppWindow::unhandledKey(e);
    }

private:
    void choose(Color c) {
        canvas_->color = c;
        current_->color = c;
        current_->repaint();
    }
    void undo() { status(canvas_->undo() ? "Undone." : "Nothing to undo."); }
    void newPicture() {
        if (!confirmClose()) return;
        canvas_->clear();
        setDocumentPath("");
        setDirty(false);
        status("New picture.");
    }
    void open() {
        if (!confirmClose()) return;
        if (const auto path = openFile(this, "Open Picture", files::home() + "/Pictures", {"png", "jpg", "jpeg", "gif"})) load(*path);
    }
    void load(const std::string& path) {
        const Surface picture(loadImage(path), cairo_surface_destroy);
        if (!picture) {
            error("That is not an image CoffeeOS can read.");
            return;
        }
        canvas_->load(picture.get());
        setDocumentPath(path);
        setDirty(false);
        status("Opened " + path + "  (" + std::to_string(cairo_image_surface_get_width(picture.get())) + " x " +
               std::to_string(cairo_image_surface_get_height(picture.get())) + ")");
    }

    Canvas* canvas_;
    ButtonGroup tools_;
    Swatch* current_;
};

}  // namespace

std::unique_ptr<AppWindow> makePaint(const std::string& file) { return std::make_unique<PaintApp>(file); }
