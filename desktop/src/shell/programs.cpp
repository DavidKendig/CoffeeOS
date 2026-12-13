#include "shell/programs.h"

#include "core/files.h"
#include "kit/app.h"
#include "kit/dialogs.h"
#include "kit/icons.h"
#include "media/media.h"

#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

namespace {

using namespace kit;

Program builtIn(std::string id, std::string name, std::string category, std::string description, Icon (*icon)(int),
                std::vector<std::string> extensions = {}) {
    Program p;
    p.id = std::move(id);
    p.name = std::move(name);
    p.category = std::move(category);
    p.description = std::move(description);
    p.icon = [icon] { return icon(32); };
    p.extensions = std::move(extensions);
    return p;
}

std::vector<Program> builtIns() {
    return {
        builtIn("filemanager", "File Manager", "Accessories", "Browse files and folders", icons::folderOpen),
        builtIn("terminal", "Terminal", "Accessories", "A command line", icons::terminal),
        builtIn("calculator", "Calculator", "Accessories", "Arithmetic, memory keys and all", icons::calculator),
        builtIn("paint", "Paint", "Accessories", "Bitmap editor, saves PNG", icons::paint, {"png", "jpg", "jpeg", "gif"}),
        builtIn("mediaplayer", "Media Player", "Accessories", "Plays WAV, AU, AIFF and MIDI; hands the rest to VLC",
                icons::media, media::allExtensions()),
        builtIn("mines", "Mines", "Games", "Find the mines without standing on one", icons::mine),
        builtIn("settings", "Control Panel", "System", "Appearance, desktop, clock and update settings", icons::settings),
        builtIn("monitor", "System Monitor", "System", "Processor, memory, processes and hardware", icons::monitor),
        builtIn("about", "About CoffeeOS", "", "Version and credits", icons::info),
        builtIn("installer", "Install CoffeeOS", "", "Put CoffeeOS on this computer's disk", icons::install),
    };
}

// Installed programs that get an icon in the style of the rest of the desktop.
const std::pair<const char*, Icon (*)(int)> HOUSE_ICONS[] = {
    {"wordcraft", icons::textDocument}, {"gridcraft", icons::spreadsheet}, {"deckcraft", icons::presentation}, {"pdfcraft", icons::pdf},
    {"brave-browser", icons::lion},     {"claude", icons::spark},          {"codex", icons::knot},
};

std::vector<std::string> entryFolders() {
    return {files::home() + "/.local/share/applications", "/usr/local/share/applications", "/usr/share/applications"};
}

std::string iconPath(const std::string& name) {
    if (name.empty()) return {};
    if (name[0] == '/') return name;
    for (const char* base : {"/usr/share/icons/hicolor/", "/usr/local/share/icons/hicolor/"})
        for (const char* size : {"64x64", "48x48", "128x128", "256x256", "512x512", "32x32", "scalable"})
            for (const char* ext : {".png", ".svg"}) {
                const std::string path = std::string(base) + size + "/apps/" + name + ext;
                if (access(path.c_str(), R_OK) == 0) return path;
            }
    for (const char* ext : {".png", ".svg", ""}) {
        const std::string path = "/usr/share/pixmaps/" + name + ext;
        if (access(path.c_str(), R_OK) == 0) return path;
    }
    return {};
}

// Splits an Exec line the way the Desktop Entry specification says: quotes, then backslashes.
std::vector<std::string> splitCommand(const std::string& line) {
    std::vector<std::string> out;
    std::string word;
    bool quoted = false, any = false;
    for (std::size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (c == '\\' && quoted && i + 1 < line.size()) {
            word += line[++i];
        } else if (c == ' ' && !quoted) {
            if (any || !word.empty()) out.push_back(word);
            word.clear();
            any = false;
        } else {
            word += c;
        }
    }
    if (any || !word.empty()) out.push_back(word);
    return out;
}

std::string categoryOf(const std::string& list) {
    const std::pair<const char*, const char*> map[] = {
        {"Game", "Games"},        {"Office", "Office"},       {"Network", "Internet"}, {"Development", "Development"},
        {"Settings", "System"},   {"System", "System"},
    };
    std::istringstream in(list);
    for (std::string c; std::getline(in, c, ';');)
        for (const auto& [from, to] : map)
            if (c == from) return to;
    return "Accessories";
}

bool readEntry(const std::string& path, Program& p) {
    std::istringstream in;
    try {
        in.str(files::read(path));
    } catch (const std::runtime_error&) {
        return false;
    }
    std::map<std::string, std::string> keys;
    bool mine = false;
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with('[')) mine = line == "[Desktop Entry]";
        const std::size_t eq = line.find('=');
        if (mine && eq != std::string::npos && line[0] != '#') keys.try_emplace(line.substr(0, eq), line.substr(eq + 1));
    }
    if (keys["Type"] != "Application" || keys["NoDisplay"] == "true" || keys["Hidden"] == "true") return false;
    if (!keys["OnlyShowIn"].empty()) return false;
    p.command = splitCommand(keys["Exec"]);
    if (p.command.empty() || !hasCommand(p.command.front())) return false;
    if (!keys["TryExec"].empty() && !hasCommand(keys["TryExec"])) return false;
    if (keys["Terminal"] == "true") {
        const std::string self = files::exists("/usr/bin/coffeeos") ? "/usr/bin/coffeeos" : "/proc/self/exe";
        p.command.insert(p.command.begin(), {self, "terminal", "--as", p.id, "-e"});
    }
    p.name = keys["Name"];
    p.description = keys["Comment"].empty() ? keys["GenericName"] : keys["Comment"];
    p.category = categoryOf(keys["Categories"]);
    p.wmClass = keys["StartupWMClass"];
    std::istringstream extensions(keys["X-CoffeeOS-Extensions"]);
    for (std::string e; std::getline(extensions, e, ';');)
        if (!e.empty()) p.extensions.push_back(e);
    p.icon = [name = keys["Icon"]] {
        const std::string file = iconPath(name);
        const Icon icon = file.empty() ? Icon{} : iconFromFile(file, 32);
        return icon ? icon : icons::document(32);
    };
    for (const auto& [id, art] : HOUSE_ICONS) {
        if (p.id != id) continue;
        p.icon = [art] { return art(32); };
        p.houseIcon = true;
    }
    return !p.name.empty();
}

}  // namespace

const std::vector<Program>& programs() {
    static std::vector<Program> all;
    static std::vector<long> stamps;
    std::vector<long> now;
    for (const std::string& folder : entryFolders()) now.push_back(files::modified(folder));
    if (!all.empty() && now == stamps) return all;
    stamps = now;
    all = builtIns();
    std::set<std::string> seen;
    for (const std::string& folder : entryFolders()) {
        for (const std::string& path : files::list(folder)) {
            if (files::extension(path) != "desktop") continue;
            Program p;
            p.id = files::name(path);
            p.id.resize(p.id.size() - 8);
            // An entry in the home folder hides the system's entry of the same name.
            if (!seen.insert(p.id).second || p.id.starts_with("coffeeos-") || !readEntry(path, p)) continue;
            all.push_back(std::move(p));
        }
    }
    // CoffeeOS's own come first, in the order above; the rest by name.
    std::sort(all.begin() + static_cast<std::ptrdiff_t>(builtIns().size()), all.end(),
              [](const Program& a, const Program& b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; });
    return all;
}

const Program* findProgram(const std::string& id) {
    for (const Program& p : programs())
        if (p.id == id) return &p;
    return nullptr;
}

bool hasCommand(const std::string& name) {
    if (name.find('/') != std::string::npos) return access(name.c_str(), X_OK) == 0;
    const char* path = std::getenv("PATH");
    std::istringstream in(path ? path : "/usr/bin:/usr/local/bin");
    for (std::string dir; std::getline(in, dir, ':');)
        if (access((dir + "/" + name).c_str(), X_OK) == 0) return true;
    return false;
}

void spawn(const std::vector<std::string>& command, const std::string& directory) {
    std::vector<char*> argv;
    for (const std::string& a : command) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    // Forked twice, so the program belongs to init and leaves no zombie here.
    const pid_t child = fork();
    if (child == 0) {
        setsid();
        if (fork() != 0) _exit(0);
        if (directory.empty() || chdir(directory.c_str()) != 0) (void)!chdir(files::home().c_str());
        execvp(argv[0], argv.data());
        _exit(127);
    }
    if (child > 0) waitpid(child, nullptr, 0);
}

namespace {

// This program's file. After an update the running one is gone; the new one is at the same path.
std::string ownPath() {
    char self[4096];
    const ssize_t n = readlink("/proc/self/exe", self, sizeof self);
    if (n <= 0) return "/proc/self/exe";
    std::string path(self, static_cast<std::size_t>(n));
    if (path.ends_with(" (deleted)")) path.resize(path.size() - 10);
    return path;
}

}  // namespace

void editText(const std::string& path) { spawn({ownPath(), "terminal", "-e", "nano", path}); }

bool launch(const std::string& id, const std::string& argument) {
    const Program* p = findProgram(id);
    if (!p) return false;
    std::vector<std::string> command;
    if (p->builtIn()) {
        command = {ownPath(), id};
        if (!argument.empty()) command.push_back(argument);
    } else {
        bool placed = false;
        for (const std::string& a : p->command) {
            if (a == "%f" || a == "%F" || a == "%u" || a == "%U") {
                if (!argument.empty()) command.push_back(argument);
                placed = true;
            } else if (a == "%c") {
                command.push_back(p->name);
            } else if (a.size() != 2 || a[0] != '%') {
                command.push_back(a);
            }
        }
        if (!placed && !argument.empty()) command.push_back(argument);
    }
    spawn(command);
    return true;
}

std::string openPath(Window* owner, const std::string& path) {
    if (files::isDirectory(path)) {
        launch("filemanager", path);
        return "Opened " + files::name(path) + ".";
    }
    const std::string ext = files::extension(path);
    if (media::kindOf(path) == media::Kind::Handover && hasCommand("vlc")) {
        spawn({"vlc", path});
        return "Opened " + files::name(path) + " in VLC.";
    }
    for (const Program& p : programs()) {
        if (std::find(p.extensions.begin(), p.extensions.end(), ext) == p.extensions.end()) continue;
        launch(p.id, path);
        return "Opened " + files::name(path) + " in " + p.name + ".";
    }
    if (ext == "desktop") {
        std::string id = files::name(path);
        id.resize(id.size() - 8);
        if (launch(id)) return "Started " + id + ".";
    }
    // Anything else opens as text, unless it plainly isn't.
    std::string head;
    try {
        head = files::read(path).substr(0, 4096);
    } catch (const std::runtime_error& e) {
        tell(owner, "CoffeeOS", e.what(), Tone::Error);
        return e.what();
    }
    if (head.find('\0') != std::string::npos) {
        std::string kind = ext.empty() ? "binary" : ext;
        for (char& c : kind) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (ext.empty()) kind = "binary";
        tell(owner, "CoffeeOS", files::name(path) + " is a " + kind + " file.\n\nNo installed application opens it.");
        return "Nothing opens " + files::name(path) + ".";
    }
    editText(path);
    return "Opened " + files::name(path) + " in nano.";
}

void askDesktop(const std::string& what) {
    App& app = App::get();
    XEvent e{};
    e.xclient.type = ClientMessage;
    e.xclient.window = app.root();
    e.xclient.message_type = app.atom("_COFFEEOS_COMMAND");
    e.xclient.format = 8;
    what.copy(e.xclient.data.b, sizeof e.xclient.data.b - 1);
    XSendEvent(app.display(), app.root(), False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
    XFlush(app.display());
}
