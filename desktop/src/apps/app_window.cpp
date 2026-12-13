#include "apps/app_window.h"

#include "shell/programs.h"

#include "kit/x11.h"

using namespace kit;

Settings& settings() {
    static Settings s;
    return s;
}

AppWindow::AppWindow(std::string appName, const Icon& icon, Size size) : Window(Kind::Normal), appName_(std::move(appName)) {
    setIcon(icon);
    setTitle(appName_);
    // The sizes are those of the whole frame: 4 pixels of border and a 23-pixel title bar.
    setSize(size.w - 8, size.h - 31);
    setMinimumSize({180, 90});

    Component& r = root();
    auto* top = r.add(new Component(), NORTH);
    top->setLayout(columnLayout());
    menuBar_ = top->add(new MenuBar());
    menuBar_->setVisible(false);
    toolbars_ = top->add(new Component());
    toolbars_->setLayout(columnLayout(0, false));
    body_ = r.add(new Component());
    body_->setLayout(borderLayout());

    auto* south = r.add(new Component(), SOUTH);
    south->setLayout(borderLayout(3, 0));
    south->border = {{2, 2, 2, 16}, [](Graphics& g, const Rect& b) { gripBumps(g, b.right() - 14, b.bottom() - 12, 12, 10); }};
    status_ = south->add(statusCell("", 120));
    cells_ = south->add(new Component(), EAST);
    cells_->setLayout(rowLayout(3));
}

void AppWindow::addToolBar(Component* bar) { toolbars_->add(bar); }
void AppWindow::addStatusCell(Component* cell) { cells_->add(cell); }
void AppWindow::status(const std::string& message) { status_->setText(message); }

void AppWindow::setDocumentPath(const std::string& path) {
    path_ = path;
    updateTitle();
}

void AppWindow::setDirty(bool dirty) {
    if (dirty == dirty_) return;
    dirty_ = dirty;
    updateTitle();
}

void AppWindow::updateTitle() {
    setTitle((dirty_ ? "*" : "") + (path_.empty() ? "Untitled" : files::name(path_)) + " - " + appName_);
}

void AppWindow::error(const std::string& message) {
    // A file can fail to open while the application is still starting. Its window comes first, so
    // the dialog has somewhere to belong.
    show();
    tell(this, appName_, message, Tone::Error);
}

std::string AppWindow::closeQuestion() const {
    return "Save changes to " + (path_.empty() ? "the new document" : files::name(path_)) + "?";
}

bool AppWindow::confirmClose() {
    if (!dirty_) return true;
    const int answer = ask(this, appName_, closeQuestion(), {"Yes", "No", "Cancel"}, Tone::Warning);
    return answer == 1 || (answer == 0 && saveDocument());
}

void AppWindow::closeRequested() {
    if (confirmClose()) closed = true;
}

void AppWindow::unhandledKey(KeyEvent& e) {
    if (menuBar_->runAccelerator(e)) return;
    if (e.sym == XK_F1) launch("about");
}
