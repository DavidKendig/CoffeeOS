// File Manager: a folder tree, icon and details views, and the Wastebasket.
#include "apps/apps.h"
#include "shell/programs.h"

#include <ctime>

using namespace kit;

namespace {

std::string stamp(std::int64_t when) {
    char text[32];
    const std::time_t t = static_cast<std::time_t>(when);
    std::strftime(text, sizeof text, "%d/%m/%Y %H:%M", std::localtime(&t));
    return text;
}

Icon iconFor(const std::string& path) {
    if (files::isDirectory(path)) return icons::folder(32);
    const std::string ext = files::extension(path);
    auto in = [&](std::initializer_list<const char*> list) {
        return std::any_of(list.begin(), list.end(), [&](const char* e) { return ext == e; });
    };
    if (in({"rtf", "odt", "docx", "doc"})) return icons::textDocument(32);
    if (in({"csv", "tsv", "ods", "xlsx", "xls"})) return icons::spreadsheet(32);
    if (in({"png", "jpg", "jpeg", "gif"})) return icons::image(32);
    if (in({"wav", "au", "aiff", "aif", "mid", "midi", "mp3", "flac", "ogg"})) return icons::media(32);
    return icons::document(32);
}

std::string kindOf(const std::string& path) {
    if (files::isDirectory(path)) return "Folder";
    std::string ext = files::extension(path);
    for (char& c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return ext.empty() ? "File" : ext + " file";
}

class FileManagerApp : public AppWindow {
public:
    explicit FileManagerApp(const std::string& start) : AppWindow("File Manager", icons::folderOpen(16), {720, 480}) {
        auto rootNode = std::make_unique<TreeNode>();
        rootNode->text = rootNode->value = "/";
        rootNode->hasChildren = true;
        tree_ = new TreeView(std::move(rootNode));
        tree_->load = [this](TreeNode& n) { fill(n); };
        tree_->onSelect = [this](TreeNode& n) {
            if (n.value != folder_) navigate(n.value);
        };
        tree_->iconOf = [](const TreeNode& n) { return n.expanded ? icons::folderOpen(16) : icons::folder(16); };
        tree_->expand(tree_->root(), true);

        icons_ = new ListView(true);
        table_ = new TableView({{"Name", 220}, {"Size", 80, Align::Right}, {"Type", 90}, {"Modified", 120}}, 20, USER_FONT, false);
        for (auto* select : {&icons_->onSelect, &table_->onSelect}) *select = [this](int) { describe(); };
        for (auto* open : {&icons_->onOpen, &table_->onOpen}) *open = [this](int) { openSelected(); };
        for (auto* popup : {&icons_->onMenu, &table_->onMenu}) *popup = [this](int i, Point at) { popupMenu(contextMenu(i >= 0), at); };
        auto* views = new Component();
        views->setLayout(borderLayout());
        iconPane_ = views->add(new ScrollPane(icons_));
        tablePane_ = views->add(table_->inScrollPane());
        tablePane_->setVisible(false);
        setBody(new SplitPane(new ScrollPane(tree_), views, 190));

        auto* bar = new ToolBar();
        bar->add(toolButton(icons::arrow(20, 0), "Back", [this] { step(back_, forward_); }));
        bar->add(toolButton(icons::arrow(20, 2), "Forward", [this] { step(forward_, back_); }));
        bar->add(toolButton(icons::arrow(20, 1), "Up One Level", [this] { navigate(files::parent(folder_)); }));
        bar->gap();
        bar->add(toolButton(icons::folderOpen(20), "Home", [this] { navigate(files::home()); }));
        bar->add(toolButton(icons::refresh(20), "Refresh", [this] { reload(); }));
        bar->gap();
        bar->add(toolButton(icons::folder(20), "New Folder", [this] { newFolder(); }));
        bar->add(toolButton(icons::trash(20), "Delete", [this] { deleteSelected(); }));
        bar->gap();
        bar->add(toolButton(icons::terminal(20), "Terminal Here", [this] { launch("terminal", folder_); }));
        addToolBar(bar);

        class Location : public Component {  // spans the window, unlike a toolbar
        public:
            Size preferredSize() const override { return {window() ? window()->bounds().w : 400, 28}; }
        };
        auto* location = new Location();
        location->setLayout(borderLayout(6, 0));
        location->border = emptyBorder(3, 5, 4, 5);
        location->add(new Label("Location:", Font{"Dialog", BOLD, 11}), WEST);
        location_ = location->add(new TextField());
        location_->setFont(MONO_FONT);
        location_->onEnter = [this] { go(location_->text()); };
        addToolBar(location);

        addStatusCell(selection_ = statusCell("", 150));
        buildMenus();
        setFocus(icons_);
        navigate(start.empty() ? files::home() : start);
    }

private:
    void buildMenus() {
        menus().addMenu("File", [this] {
            const bool any = !selected().empty();
            Menu m = {item("Open", [this] { openSelected(); }, "", any), item("New Folder", [this] { newFolder(); }, "Ctrl+Shift+N"),
                      item("New Text Document", [this] { newDocument(); }), separator(),
                      item("Rename...", [this] { rename(); }, "F2", any), item("Duplicate", [this] { duplicate(); }, "Ctrl+D", any),
                      item("Delete", [this] { deleteSelected(); }, "Delete", any)};
            if (inTrash()) m.push_back(item("Empty Wastebasket", [this] { emptyTrash(); }, "", !entries_.empty()));
            m.insert(m.end(), {separator(), item("Properties...", [this] { properties(); }), separator(), item("Close", [this] { closed = true; }, "Ctrl+W")});
            return m;
        });
        menus().addMenu("View", [this] {
            MenuItem details = item("Details", [this] {
                details_ = !details_;
                iconPane_->setVisible(!details_);
                tablePane_->setVisible(details_);
                setFocus(details_ ? static_cast<Component*>(table_) : icons_);
            });
            details.checked = details_;
            MenuItem hidden = item("Hidden Files", [this] {
                hidden_ = !hidden_;
                reload();
            }, "Ctrl+H");
            hidden.checked = hidden_;
            return Menu{details, hidden, item("Refresh", [this] { reload(); }, "F5")};
        });
        menus().addMenu("Go", [this] {
            auto to = [this](const std::string& path) { return [this, path] { navigate(path); }; };
            return Menu{item("Home", to(files::home())), item("Documents", to(files::home() + "/Documents")), item("Pictures", to(files::home() + "/Pictures")),
                        item("Wastebasket", [this] { files::mkdirs(files::wastebasket()); navigate(files::wastebasket()); }), item("Root Folder", to("/"))};
        });
    }

    Menu contextMenu(bool any) {
        if (!any) return {item("New Folder", [this] { newFolder(); }), item("New Text Document", [this] { newDocument(); }), separator(), item("Properties...", [this] { properties(); })};
        Menu m = {item("Open", [this] { openSelected(); })};
        const std::string path = selected();
        if (!files::isDirectory(path)) {
            auto with = [&](const std::string& command, const std::string& name) {
                if (hasCommand(command)) m.push_back(item("Open With " + name, [this, command, name, path] {
                    spawn({command, path});
                    status("Handed " + files::name(path) + " to " + name + ".");
                }));
            };
            m.push_back(item("Edit as Text", [path] { editText(path); }));
            const std::string ext = files::extension(path);
            if (ext == "docx" || ext == "odt" || ext == "doc" || ext == "rtf" || ext == "txt") with("wordcraft", "WordCraft");
            if (ext == "xlsx" || ext == "ods" || ext == "csv" || ext == "xls") with("gridcraft", "GridCraft");
            with("libreoffice", "LibreOffice");
            with("vlc", "VLC");
        }
        m.insert(m.end(), {separator(), item("Rename...", [this] { rename(); }), item("Duplicate", [this] { duplicate(); }), item("Delete", [this] { deleteSelected(); }), separator(),
                           item("Properties...", [this] { properties(); })});
        return m;
    }

    // Runs something that changes files, shows what went wrong if it fails, then reloads.
    template <class F>
    void change(F&& action) {
        try {
            action();
        } catch (const std::runtime_error& e) {
            error(e.what());
        }
        reload();
    }

    bool inTrash() const { return (folder_ + "/").starts_with(files::wastebasket() + "/"); }

    void navigate(const std::string& to) {
        const std::string next = files::isDirectory(to) ? files::normalize(to) : files::parent(to);
        if (!folder_.empty() && next != folder_) {
            back_.push_back(folder_);
            forward_.clear();
        }
        folder_ = next;
        reload();
    }
    void step(std::vector<std::string>& from, std::vector<std::string>& to) {
        if (from.empty()) return;
        to.push_back(folder_);
        folder_ = from.back();
        from.pop_back();
        reload();
    }
    void go(const std::string& typed) {
        const std::string path = files::resolve(folder_, typed);
        if (files::isDirectory(path)) {
            navigate(path);
        } else if (files::exists(path)) {
            status(openPath(this, path));
        } else {
            error("No such folder: " + path);
            location_->setText(folder_);
        }
    }

    void reload() {
        const std::string keep = selected();
        entries_ = files::list(folder_, hidden_);
        std::vector<ListItem> items;
        std::vector<std::vector<std::string>> rows;
        std::vector<Icon> small;
        std::int64_t bytes = 0;
        int folders = 0, select = -1;
        for (const std::string& path : entries_) {
            const bool folder = files::isDirectory(path);
            const std::int64_t size = files::size(path);
            folders += folder;
            bytes += size;
            if (path == keep) select = static_cast<int>(items.size());
            const Icon icon = iconFor(path);
            items.push_back({files::name(path), icon, files::name(path)});
            small.push_back(icon);
            rows.push_back({files::name(path), folder ? "" : files::humanSize(size), kindOf(path), stamp(files::modified(path))});
        }
        icons_->setItems(std::move(items));
        table_->setRows(std::move(rows), std::move(small));
        icons_->select(select, false);
        table_->select(select, false);
        location_->setText(folder_);
        setTitle((folder_ == files::wastebasket() ? "Wastebasket" : files::name(folder_)) + " - File Manager");
        status(std::to_string(entries_.size()) + " object(s), " + std::to_string(folders) + " folder(s), " + files::humanSize(bytes));
        describe();
    }

    std::string selected() const {
        const int i = details_ ? table_->selected() : icons_->selected();
        return i >= 0 && i < static_cast<int>(entries_.size()) ? entries_[static_cast<std::size_t>(i)] : "";
    }
    void describe() {
        const std::string path = selected();
        selection_->setText(path.empty() ? "" : files::isDirectory(path) ? "Folder: " + files::name(path) : files::name(path) + "  (" + files::humanSize(files::size(path)) + ")");
    }

    void fill(TreeNode& node) {
        node.children.clear();
        for (const std::string& path : files::list(node.value)) {
            if (!files::isDirectory(path)) break;  // folders come first
            auto child = std::make_unique<TreeNode>();
            child->text = files::name(path);
            child->value = path;
            const auto inside = files::list(path);
            child->hasChildren = !inside.empty() && files::isDirectory(inside.front());
            node.children.push_back(std::move(child));
        }
    }

    void openSelected() {
        const std::string path = selected();
        if (path.empty()) return;
        if (files::isDirectory(path)) navigate(path);
        else status(openPath(this, path));
    }
    void newFolder() {
        const auto name = askText(this, "New Folder", "Folder name:");
        if (name && !name->empty()) change([&] { files::mkdirs(files::join(folder_, *name)); });
    }
    void newDocument() {
        const auto name = askText(this, "New Text Document", "Document name:");
        if (!name || name->empty()) return;
        const std::string path = files::join(folder_, name->find('.') == std::string::npos ? *name + ".txt" : *name);
        change([&] {
            if (files::exists(path)) throw std::runtime_error(files::name(path) + " already exists.");
            files::write(path, "");
            openPath(this, path);
        });
    }
    void rename() {
        const std::string path = selected();
        if (path.empty()) return;
        const auto name = askText(this, "Rename", "New name:", files::name(path));
        if (name && !name->empty()) change([&] { files::move(path, files::join(files::parent(path), *name)); });
    }
    void duplicate() {
        const std::string path = selected();
        if (!path.empty()) change([&] { files::copy(path, files::uniqueName(files::parent(path), "copy of " + files::name(path))); });
    }
    void deleteSelected() {
        const std::string path = selected();
        if (path.empty()) return;
        const bool gone = inTrash();
        const std::string question = gone ? "Delete " + files::name(path) + " for good?" : "Move " + files::name(path) + " to the Wastebasket?";
        if (ask(this, "Delete", question + (files::isDirectory(path) ? "\nThe folder and its contents go too." : ""), {"Yes", "No"}, Tone::Warning) != 0) return;
        change([&] { gone ? files::remove(path) : files::discard(path); });
    }
    void emptyTrash() {
        if (ask(this, "Empty Wastebasket", "Delete everything in the Wastebasket for good?", {"Yes", "No"}, Tone::Warning, 1) != 0) return;
        change([&] {
            files::remove(files::wastebasket());
            files::remove(files::parent(files::wastebasket()) + "/info");
            files::mkdirs(files::wastebasket());
            folder_ = files::wastebasket();
        });
    }
    void properties() {
        const std::string path = selected().empty() ? folder_ : selected();
        tell(this, "Properties",
             "Name:  " + files::name(path) + "\nLocation:  " + files::parent(path) + "\nType:  " + kindOf(path) + "\nSize:  " + files::humanSize(files::size(path)) +
                 "\nModified:  " + stamp(files::modified(path)),
             Tone::Info, iconFor(path));
    }

    TreeView* tree_;
    ListView* icons_;
    TableView* table_;
    ScrollPane *iconPane_, *tablePane_;
    TextField* location_;
    Label* selection_;
    std::string folder_;
    std::vector<std::string> entries_, back_, forward_;
    bool details_ = false, hidden_ = false;
};

}  // namespace

std::unique_ptr<AppWindow> makeFileManager(const std::string& folder) { return std::make_unique<FileManagerApp>(folder); }
