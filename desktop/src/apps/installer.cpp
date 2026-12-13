// Install CoffeeOS: asks where, who and how, then runs the installer script and shows its progress.
#include "apps/apps.h"
#include "shell/programs.h"

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <sstream>

using namespace kit;

namespace {

constexpr const char* SCRIPT = "/usr/libexec/coffeeos/install";
constexpr const char* ZONES = "/usr/share/zoneinfo/";
constexpr const char* LOWER = "abcdefghijklmnopqrstuvwxyz0123456789_-";

struct Disk {
    std::string path, size, model;
};

std::vector<Disk> findDisks() {
    std::vector<Disk> out;
    FILE* pipe = popen((std::string("sudo -n ") + SCRIPT + " --list 2>/dev/null").c_str(), "r");
    if (!pipe) return out;
    char text[1024];
    while (fgets(text, sizeof text, pipe)) {
        std::istringstream in(text);
        Disk d;
        if (std::getline(in, d.path, '\t') && std::getline(in, d.size, '\t') && std::getline(in, d.model)) out.push_back(d);
    }
    pclose(pipe);
    return out;
}

class InstallerApp : public AppWindow {
public:
    InstallerApp() : AppWindow("Install CoffeeOS", icons::install(16), {540, 470}), disks_(findDisks()) {
        setResizable(false);
        auto* page = setBody(new Component());
        page->setLayout(borderLayout(0, 8));
        page->border = emptyBorder(12, 14, 8, 14);
        auto* top = page->add(new Component(), NORTH);
        top->setLayout(borderLayout(12, 0));
        top->add(new Label(icons::logo(64)), WEST);
        top->add(new Label("This puts CoffeeOS on a disk in this computer.\nThe whole disk is erased first.\n\n"
                           "An installed CoffeeOS keeps your files, and the\nupdates it fetches when it starts."));

        form_ = page->add(new Component());
        form_->setLayout(columnLayout(6));
        form_->border = titledBorder("Setup");
        std::vector<std::string> names;
        for (const Disk& d : disks_) names.push_back(d.model + "  (" + d.size + ", " + d.path + ")");
        if (names.empty()) names.push_back("No disk of 8 GB or more was found");
        disk_ = row("Disk:", new ComboBox(names, nullptr));
        user_ = row("User name:", new TextField("Java", 18));
        user_->tooltip = "You sign in to a text console or SSH with this name in lower case";
        password_ = row("Password:", new TextField("", 18));
        repeat_ = row("Repeat it:", new TextField("", 18));
        password_->password = repeat_->password = true;
        host_ = row("Computer name:", new TextField("coffeeos", 18));
        zone_ = row("Time zone:", new TextField("UTC", 18));
        zone_->tooltip = "Region/City, such as America/New_York or Europe/London";
        login_ = form_->add(new CheckBox("Ask for the password at start-up"));
        login_->selected = true;

        auto* south = page->add(new Component(), SOUTH);
        south->setLayout(borderLayout(8, 0));
        auto* state = south->add(new Component());
        state->setLayout(columnLayout(3));
        step_ = state->add(new Label("", SMALL_FONT));
        step_->setPreferredSize({300, 14});
        bar_ = state->add(new ProgressBar());
        bar_->setVisible(false);
        go_ = south->add(new Button("Install", [this] { begin(); }), EAST);
        go_->setEnabled(!disks_.empty());
        status(disks_.empty() ? "Attach a disk, then open this again." : "Nothing is changed until you press Install.");
        setFocus(password_);
    }

    ~InstallerApp() override {
        if (output_ < 0) return;
        App::get().removeSource(output_);
        close(output_);
    }

protected:
    void closeRequested() override {
        if (child_ > 0) tell(this, "Install CoffeeOS", "The installation is running. Please let it finish.", Tone::Warning);
        else closed = true;
    }

private:
    template <class T>
    T* row(const std::string& label, T* field) {
        auto* line = form_->add(new Component());
        line->setLayout(borderLayout(8, 0));
        line->add(new Label(label), WEST)->setPreferredSize({110, 22});
        return line->add(field);
    }

    // Linux account names are lower case; the desktop shows the name as it was typed.
    std::string account() const {
        std::string name = user_->text();
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return name;
    }

    // What is wrong with the form, or "" when it can be used.
    std::string problem() const {
        const std::string name = account();
        if (name.empty() || name.size() > 31 || name.find_first_not_of(LOWER) != std::string::npos || name[0] < 'a' || name[0] > 'z')
            return "A user name has letters, digits, - and _,\nand begins with a letter.";
        if (name == "root") return "Choose a user name other than root.";
        if (password_->text().empty()) return "Choose a password.";
        if (password_->text() != repeat_->text()) return "The two passwords do not match.";
        const std::string& host = host_->text();
        if (host.empty() || host.size() > 63 || host.find_first_not_of(LOWER) != std::string::npos || host.find('_') != std::string::npos || host[0] == '-')
            return "A computer name has lower-case letters, digits and -.";
        const std::string zone = ZONES + zone_->text();
        if (zone_->text().empty() || zone_->text().find("..") != std::string::npos || !files::exists(zone) || files::isDirectory(zone))
            return "There is no time zone called \"" + zone_->text() + "\".\nTry one like America/New_York.";
        return "";
    }

    void begin() {
        if (const std::string p = problem(); !p.empty()) return error(p);
        const Disk& d = disks_[static_cast<std::size_t>(std::max(0, disk_->selected()))];
        const std::string question = "Erase " + d.model + " (" + d.size + ", " + d.path +
                                     ") and install CoffeeOS on it?\n\nEverything on that disk will be lost. This cannot be undone.";
        if (ask(this, "Install CoffeeOS", question, {"Erase and Install", "Cancel"}, Tone::Warning, 1) != 0) return;

        std::vector<std::string> command = {"sudo", "-n", SCRIPT, "--disk", d.path, "--user", account(), "--name", user_->text(),
                                            "--hostname", host_->text(), "--timezone", zone_->text(), "--yes"};
        if (login_->selected) command.push_back("--login");
        if (!run(command)) return error("The installer could not be started.");
        form_->setVisible(false);
        go_->setEnabled(false);
        bar_->setVisible(true);
        status("Installing. This takes a few minutes.");
    }

    bool run(const std::vector<std::string>& command) {
        int in[2], out[2];
        if (pipe2(in, O_CLOEXEC) != 0) return false;
        if (pipe2(out, O_CLOEXEC) != 0) {
            close(in[0]);
            close(in[1]);
            return false;
        }
        std::vector<char*> argv;
        for (const std::string& a : command) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        child_ = fork();
        if (child_ == 0) {
            dup2(in[0], 0);
            dup2(out[1], 1);
            dup2(out[1], 2);
            execvp(argv[0], argv.data());
            _exit(127);
        }
        close(in[0]);
        close(out[1]);
        // The password travels through the pipe, never on a command line others could read.
        const std::string line = password_->text() + "\n";
        const bool sent = child_ > 0 && write(in[1], line.data(), line.size()) == static_cast<ssize_t>(line.size());
        close(in[1]);
        output_ = out[0];
        App::get().addSource({output_, [this] { receive(); }, nullptr});
        return sent;
    }

    // The script prints "@ PERCENT MESSAGE" for each step; anything else explains a failure.
    void receive() {
        char data[4096];
        const ssize_t n = read(output_, data, sizeof data);
        if (n <= 0) return finished();
        buffer_.append(data, static_cast<std::size_t>(n));
        for (std::size_t nl; (nl = buffer_.find('\n')) != std::string::npos; buffer_.erase(0, nl + 1)) {
            const std::string line = buffer_.substr(0, nl);
            const std::size_t space = line.find(' ', 2);
            if (line.starts_with("@ ") && space != std::string::npos) {
                bar_->setValue(std::atoi(line.c_str() + 2));
                step_->setText(line.substr(space + 1));
            } else if (!line.empty()) {
                last_ = line;
            }
        }
    }

    void finished() {
        App::get().removeSource(output_);
        close(output_);
        output_ = -1;
        int result = 1;
        waitpid(child_, &result, 0);
        child_ = -1;
        if (result == 0) {
            status("CoffeeOS is installed.");
            const int choice = ask(this, "Install CoffeeOS", "CoffeeOS is installed.\n\nRemove the CD or USB stick, then restart to use it.",
                                   {"Restart", "Later"}, Tone::Info);
            if (choice == 0) askDesktop("restart");
            closed = true;
            return;
        }
        error("The installation did not finish.\n\n" + last_);
        form_->setVisible(true);
        bar_->setVisible(false);
        step_->setText("");
        go_->setEnabled(true);
        status("CoffeeOS was not installed.");
    }

    std::vector<Disk> disks_;
    Component* form_;
    ComboBox* disk_;
    TextField *user_, *password_, *repeat_, *host_, *zone_;
    CheckBox* login_;
    Label* step_;
    ProgressBar* bar_;
    Button* go_;
    pid_t child_ = -1;
    int output_ = -1;
    std::string buffer_, last_;
};

}  // namespace

std::unique_ptr<AppWindow> makeInstaller() { return std::make_unique<InstallerApp>(); }
