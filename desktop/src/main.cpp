// coffeeos: the desktop, its applications and a few commands, in one program.
#include "apps/apps.h"
#include "core/version.h"
#include "shell/desktop.h"
#include "shell/programs.h"
#include "shell/session.h"
#include "sys/updates.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <iostream>

namespace {

using Arguments = std::vector<std::string>;

std::string here() {
    char cwd[4096];
    return getcwd(cwd, sizeof cwd) ? cwd : "/";
}

// Follows the Control Panel: every open window changes when Apply is pressed there.
void useSettings(kit::App& app, AppWindow* window = nullptr) {
    kit::setTheme(kit::flavorById(settings().theme));
    app.settingsChanged = [&app, window] {
        settings().load();
        kit::setTheme(kit::flavorById(settings().theme));
        app.restyle();
        if (window) window->settingsChanged();
    };
}

std::unique_ptr<AppWindow> makeApp(const std::string& id, const Arguments& rest) {
    if (id == "terminal") return makeTerminal(rest);
    if (id == "settings") return makeSettings(rest.empty() ? "" : rest.front());
    const std::string file = rest.empty() ? "" : files::resolve(here(), rest.front());
    if (id == "about") return makeAbout();
    if (id == "calculator") return makeCalculator();
    if (id == "filemanager") return makeFileManager(file);
    if (id == "installer") return makeInstaller();
    if (id == "mediaplayer") return makeMediaPlayer(file);
    if (id == "mines") return makeMines();
    if (id == "monitor") return makeMonitor();
    if (id == "paint") return makePaint(file);
    return nullptr;
}

int runApp(const std::string& id, const Arguments& rest) {
    const Program* p = findProgram(id);
    if (!p) {
        std::cerr << "coffeeos: there is no application called " << id << "; try 'coffeeos apps'\n";
        return 2;
    }
    if (!p->builtIn()) return launch(id, rest.empty() ? "" : files::resolve(here(), rest.front())) ? 0 : 1;
    kit::App& app = kit::App::start(("coffeeos-" + id).c_str());
    useSettings(app);
    const auto window = makeApp(id, rest);
    useSettings(app, window.get());
    window->show();
    app.runUntil([&] { return window->closed; });
    return 0;
}

// The Craft tools show file dialogs through `zenity` when nothing better is there. This answers
// the parts of its command line that they use, with CoffeeOS's own dialogs.
struct Zenity {
    std::string title, text, filename;
    std::vector<std::string> extensions;
    bool choosing = false, saving = false, folders = false, question = false;
    kit::Tone tone = kit::Tone::Info;

    explicit Zenity(const Arguments& arguments) {
        for (std::size_t i = 0; i < arguments.size(); i++) {
            const std::string& a = arguments[i];
            const std::size_t eq = a.find('=');
            const std::string name = a.substr(0, eq);
            auto value = [&] { return eq != std::string::npos ? a.substr(eq + 1) : i + 1 < arguments.size() ? arguments[++i] : ""; };
            if (name == "--file-selection") choosing = true;
            else if (name == "--save") saving = true;
            else if (name == "--directory") folders = true;
            else if (name == "--question") question = true;
            else if (name == "--error") tone = kit::Tone::Error;
            else if (name == "--warning") tone = kit::Tone::Warning;
            else if (name == "--title") title = value();
            else if (name == "--text") text = value();
            else if (name == "--filename") filename = value();
            else if (name == "--file-filter") addFilter(value());
        }
    }

    // "Documents | *.pdf *.PDF"
    void addFilter(const std::string& filter) {
        for (std::size_t at = 0; (at = filter.find("*.", at)) != std::string::npos;) {
            const std::size_t end = std::min(filter.find_first_of(" ;", at), filter.size());
            std::string ext = filter.substr(at + 2, end - at - 2);
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext != "*" && std::find(extensions.begin(), extensions.end(), ext) == extensions.end()) extensions.push_back(ext);
            at = end;
        }
    }

    int run() const {
        useSettings(kit::App::start("coffeeos-dialog"));
        if (!choosing) {
            const std::string heading = title.empty() ? "CoffeeOS" : title;
            if (question) return kit::ask(nullptr, heading, text, {"Yes", "No"}, kit::Tone::Question) == 0 ? 0 : 1;
            kit::tell(nullptr, heading, text, tone);
            return 0;
        }
        const std::string start = files::resolve(files::home(), filename);
        const bool folder = files::isDirectory(start);
        const std::string in = folder ? start : files::parent(start), name = folder ? "" : files::name(start);
        auto heading = [&](const char* fallback) { return title.empty() ? fallback : title; };
        const auto path = folders  ? kit::chooseFolder(nullptr, heading("Choose Folder"), in)
                          : saving ? kit::saveFile(nullptr, heading("Save"), in, name, extensions)
                                   : kit::openFile(nullptr, heading("Open"), in, extensions);
        if (!path) return 1;
        std::cout << *path << "\n";
        return 0;
    }
};

int followUpdate() {
    if (!sys::checkForUpdates()) {
        std::cerr << "coffeeos: the update service could not be started\n";
        return 1;
    }
    std::string last;
    for (;;) {
        usleep(300000);
        const sys::UpdateStatus s = sys::updateStatus();
        if (s.message != last) std::cout << (last = s.message) << std::endl;
        if (!s.busy()) return s.state == "failed" || s.state == "offline" ? 1 : 0;
    }
}

// Artwork for the build: "draw logo FILE SIZE" and "draw boot FILE WIDTHxHEIGHT", as PNG.
int draw(const Arguments& rest) {
    if (rest.size() != 3) return 2;
    const bool boot = rest[0] == "boot";
    const int w = std::atoi(rest[2].c_str());
    const int h = boot ? std::atoi(rest[2].c_str() + rest[2].find('x') + 1) : w;
    cairo_surface_t* s = cairo_image_surface_create(boot ? CAIRO_FORMAT_RGB24 : CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(s);
    kit::Graphics g(cr);
    if (boot) {
        // The boot menu is drawn over the top half, so the name and the cup sit below it.
        paintWallpaper(g, w, h, "HORIZON");
        kit::logo::paintAt(g, w - 210, h - 350, 170);
        g.setFont({"Dialog", kit::BOLD, 44});
        g.drawShadowed(version::NAME, 64, h - 190, kit::WHITE, kit::BLACK.alpha(120));
        g.setFont({"Dialog", kit::PLAIN, 16});
        g.drawShadowed(version::RELEASE, 67, h - 164, kit::WHITE.alpha(210), kit::BLACK.alpha(110));
    } else {
        kit::logo::paint(g, 0, 0, w);
    }
    cairo_destroy(cr);
    const bool ok = cairo_surface_write_to_png(s, rest[1].c_str()) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(s);
    return ok ? 0 : 1;
}

int help() {
    std::cout << version::FULL
              << "\n\n"
                 "  coffeeos <application> [file]   start an application (coffeeos apps lists them)\n"
                 "  coffeeos open <file>...         open files with whatever handles them\n"
                 "  coffeeos update                 check GitHub for a new version and install it\n"
                 "  coffeeos lock                   lock the screen\n"
                 "  coffeeos version                print the version\n\n"
                 "  service                         list the services and which are running\n"
                 "  sudo service on sshd            start a service, now and at every start-up\n"
                 "  sudo service off sshd           stop it, and keep it off\n"
                 "  sudo xbps-install -S <name>     install software from Void Linux\n"
                 "  xbps-query -Rs <word>           search for software\n";
    return 0;
}

int run(std::string command, const Arguments& rest) {
    if (command == "session") return runSession(rest);
    if (command == "help" || command == "--help" || command == "-h") return help();
    if (command == "version" || command == "--version") {
        std::cout << version::FULL << "\n";
        return 0;
    }
    if (command == "draw") return draw(rest);
    if (command == "update") return followUpdate();
    if (command == "apps") {
        for (const Program& p : programs())
            std::printf("  %-16s %s\n", p.id.c_str(), (p.description.empty() ? p.name : p.description).c_str());
        return 0;
    }
    if (command == "lock" || command == "open") {
        useSettings(kit::App::start("coffeeos-dialog"));
        if (command == "lock") askDesktop("lock");
        else
            for (const std::string& path : rest) openPath(nullptr, files::resolve(here(), path));
        return 0;
    }
    return runApp(command, rest);
}

}  // namespace

int main(int argc, char** argv) {
    const Arguments arguments(argv + 1, argv + argc);
    try {
        if (files::name(argv[0]) == "zenity") return Zenity(arguments).run();
        if (arguments.empty()) return help();
        return run(arguments.front(), {arguments.begin() + 1, arguments.end()});
    } catch (const std::exception& e) {
        std::cerr << "coffeeos: " << e.what() << "\n";
        return 1;
    }
}
