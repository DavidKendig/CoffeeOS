// System Monitor: processor and memory history, hardware, processes and the system's details.
#include "apps/apps.h"
#include "core/version.h"
#include "shell/programs.h"
#include "sys/machine.h"

#include <sys/statvfs.h>

#include <array>
#include <cerrno>
#include <csignal>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace kit;

namespace {

template <class... A>
std::string format(const char* pattern, A... args) {
    char text[512];
    std::snprintf(text, sizeof text, pattern, args...);
    return text;
}

class LoadGraph : public Component {
public:
    explicit LoadGraph(Color trace) : trace_(trace) {
        setPreferredSize({400, 120});
        border = compound(loweredBevel(), emptyBorder(1, 1, 1, 1));
    }
    void push(double fraction) {
        samples_[at_] = std::clamp(fraction, 0.0, 1.0);
        at_ = (at_ + 1) % samples_.size();
        repaint();
    }
    void paint(Graphics& g) override {
        const int w = width(), h = height(), n = static_cast<int>(samples_.size());
        g.setColor(0x081408);
        g.fillRect(0, 0, w, h);
        g.setColor(0x183818);
        for (int x = 0; x < w; x += 20) g.drawLine(x, 0, x, h);
        for (int y = 0; y < h; y += 15) g.drawLine(0, y, w, y);
        g.setColor(trace_);
        cairo_set_line_width(g.cr(), 1.2);
        for (int i = 0; i < n; i++) {
            const double v = samples_[(at_ + static_cast<std::size_t>(i)) % samples_.size()];
            cairo_line_to(g.cr(), static_cast<double>(i) * w / (n - 1), h - 3 - v * (h - 6));
        }
        cairo_stroke(g.cr());
    }

private:
    std::array<double, 240> samples_{};
    std::size_t at_ = 0;
    Color trace_;
};

class Bar : public Component {
public:
    Bar() { setPreferredSize({200, 18}); }
    void set(double value, const std::string& caption = "") {
        value_ = std::clamp(value, 0.0, 1.0);
        caption_ = caption;
        repaint();
    }
    void paint(Graphics& g) override {
        const int x = caption_.empty() ? 0 : 72, w = width() - x, h = height();
        if (x) {
            g.setFont(SMALL_FONT);
            g.setColor(darkShadow());
            g.drawString(caption_, 0, h / 2 + 4);
        }
        g.setColor(BLACK);
        g.fillRect(x, 1, w, h - 2);
        g.setColor(value_ > 0.85 ? 0xE05040 : value_ > 0.65 ? 0xE0C040 : 0x50D050);
        g.fillRect(x + 1, 2, static_cast<int>(std::lround((w - 2) * value_)), h - 4);
        bevel(g, x, 1, w, h - 2, false);
    }

private:
    double value_ = 0;
    std::string caption_;
};

Component* titled(const std::string& title, std::unique_ptr<Layout> layout) {
    auto* c = new Component();
    c->border = titledBorder(title);
    c->setLayout(std::move(layout));
    return c;
}

// The column of boxes is as wide as the pane, and scrolls when it is taller.
class Page : public Component, public Scrollable {
public:
    bool tracksWidth() const override { return true; }
};

class MonitorApp : public AppWindow {
public:
    MonitorApp() : AppWindow("System Monitor", icons::monitor(16), {620, 520}), hw_(sys::hardware()), timer_(1000, [this] { sample(); }) {
        tabs_ = setBody(new TabbedPane());
        tabs_->addTab("Performance", icons::monitor(16), performance());
        hardware_ = new TableView({{"Component", 190}, {"Detail", 300}}, 18, SMALL_FONT, true);
        tabs_->addTab("Hardware", icons::computer(16), hardware_->inScrollPane());
        tabs_->addTab("Memory", icons::disk(16), memory());
        tabs_->addTab("Processes", icons::settings(16), processes());
        system_ = new TableView({{"Property", 150}, {"Value", 300}}, 18, SMALL_FONT, true);
        tabs_->addTab("System", icons::network(16), system_->inScrollPane());
        fillHardware();
        cpu_.sample();
        sample();
        timer_.start();
    }

private:
    Label* mono(Component* in) {
        auto* l = in->add(new Label("", MONO_FONT));
        l->setPreferredSize({300, 18});
        return l;
    }

    Component* performance() {
        auto* page = new Page();
        page->setLayout(columnLayout(6));
        page->border = emptyBorder(8, 8, 8, 8);
        auto* cpu = page->add(titled("Processor", columnLayout(2)));
        cpuGraph_ = cpu->add(new LoadGraph(0x40D040));
        cpuText_ = mono(cpu);
        cpuName_ = mono(cpu);
        cores_ = page->add(titled("Cores", gridLayout(0, 2, 6, 2)));
        auto* ram = page->add(titled("Memory", columnLayout(2)));
        ramBar_ = ram->add(new Bar());
        ramText_ = mono(ram);
        swapText_ = mono(ram);
        auto* graphics = page->add(titled("Graphics", columnLayout()));
        for (const sys::Gpu& gpu : hw_.gpus) mono(graphics)->setText("  " + gpuText(gpu));
        if (hw_.gpus.empty()) mono(graphics)->setText("  No adapter reported.");
        auto* pane = new ScrollPane(page, false);
        return pane;
    }

    Component* memory() {
        auto* page = new Component();
        page->setLayout(borderLayout(6, 6));
        page->border = emptyBorder(8, 8, 8, 8);
        auto* box = page->add(titled("Memory usage history", borderLayout()));
        ramGraph_ = box->add(new LoadGraph(0x50B0E0));
        auto* totals = page->add(titled("Totals", columnLayout(2)), SOUTH);
        usedText_ = mono(totals);
        processText_ = mono(totals);
        diskText_ = mono(totals);
        return page;
    }

    Component* processes() {
        auto* page = new Component();
        page->setLayout(borderLayout());
        table_ = new TableView({{"Name", 190}, {"PID", 56, Align::Right}, {"User", 90}, {"CPU", 60, Align::Right}, {"Memory", 80, Align::Right}, {"State", 80}},
                               18, SMALL_FONT, true);
        page->add(table_->inScrollPane());
        auto* buttons = page->add(new Component(), SOUTH);
        buttons->setLayout(flowLayout(Flow::Right, 6, 5));
        buttons->add(new Button("End Process", [this] { endProcess(); }));
        return page;
    }

    static std::string gpuText(const sys::Gpu& gpu) {
        std::string t = gpu.name;
        if (gpu.memory > 0) t += "  --  " + files::humanSize(gpu.memory) + " VRAM";
        if (!gpu.driver.empty()) t += "  (driver " + gpu.driver + ")";
        return t;
    }

    void sample() {
        cpu_.sample();
        const sys::Memory m = sys::memory();
        list_ = processList_.sample();
        cpuGraph_->push(cpu_.load());
        ramGraph_->push(m.load());
        cpuText_->setText(format("  System   %3.0f%%     Up %s", cpu_.load() * 100, sys::uptime().c_str()));
        cpuName_->setText(format("  %s  (%d cores, %d threads)", hw_.cpu.c_str(), hw_.cores, hw_.threads));
        const auto& loads = cpu_.cores();
        if (bars_.size() != loads.size()) {
            cores_->removeAll();
            bars_.clear();
            for (std::size_t i = 0; i < loads.size(); i++) bars_.push_back(cores_->add(new Bar()));
        }
        for (std::size_t i = 0; i < loads.size(); i++) bars_[i]->set(loads[i], format("Core %-2zu %3.0f%%", i, loads[i] * 100));
        ramBar_->set(m.load());
        const std::string used = files::humanSize(m.used), total = files::humanSize(m.total);
        ramText_->setText("  Memory   " + used + " used of " + total + " installed  (" + files::humanSize(m.total - m.used) + " free)");
        swapText_->setText(m.swapTotal > 0 ? "  Swap     " + files::humanSize(m.swapUsed) + " used of " + files::humanSize(m.swapTotal)
                                           : "  Swap     none configured");
        usedText_->setText("  Memory     " + used + " used of " + total);
        processText_->setText(format("  Processes  %zu running, %d processors", list_.size(), hw_.threads));
        struct statvfs disk {};
        if (statvfs("/", &disk) == 0) {
            const auto block = static_cast<std::int64_t>(disk.f_frsize);
            const std::int64_t all = block * static_cast<std::int64_t>(disk.f_blocks), left = block * static_cast<std::int64_t>(disk.f_bavail);
            diskText_->setText("  Disk       " + files::humanSize(all - left) + " used of " + files::humanSize(all) + (sys::live() ? "  (live session, in memory)" : ""));
        }
        fillProcesses();
        if (ticks_++ % 5 == 0) fillSystem();
        status("Sampling " + std::to_string(loads.size()) + " cores and " + std::to_string(list_.size()) + " processes.");
    }

    void fillProcesses() {
        const int chosen = table_->selected() >= 0 && table_->selected() < static_cast<int>(shownPids_.size()) ? shownPids_[static_cast<std::size_t>(table_->selected())] : -1;
        std::vector<std::vector<std::string>> rows;
        shownPids_.clear();
        int select = -1;
        for (const sys::Process& p : list_) {
            if (p.pid == chosen) select = static_cast<int>(rows.size());
            shownPids_.push_back(p.pid);
            rows.push_back({p.name, std::to_string(p.pid), p.user, format("%.0f%%", p.cpu * 100), files::humanSize(p.memory), p.state});
        }
        table_->setRows(std::move(rows));
        if (select != table_->selected()) table_->select(select);
    }

    void endProcess() {
        const int row = table_->selected();
        if (row < 0 || row >= static_cast<int>(shownPids_.size())) {
            status("Choose a process first.");
            return;
        }
        const int pid = shownPids_[static_cast<std::size_t>(row)];
        std::string name;
        for (const sys::Process& p : list_)
            if (p.pid == pid) name = p.name;
        if (ask(this, "End Process", "End " + name + " (process " + std::to_string(pid) + ")?\nUnsaved work in it is lost.", {"End Process", "Cancel"}, Tone::Warning, 1) != 0) return;
        if (kill(pid, SIGTERM) != 0) error("Could not end " + name + ":\n" + std::strerror(errno));
        else status("Asked " + name + " to end.");
    }

    void fillHardware() {
        std::vector<std::vector<std::string>> rows = {
            {"Processor", hw_.cpu},
            {"Cores", std::to_string(hw_.cores) + " physical, " + std::to_string(hw_.threads) + " logical"},
        };
        if (hw_.mhz > 0) rows.push_back({"Clock", std::to_string(hw_.mhz) + " MHz"});
        rows.push_back({"Memory installed", files::humanSize(sys::memory().total)});
        for (const sys::Gpu& gpu : hw_.gpus) rows.push_back({"Graphics", gpuText(gpu)});
        for (const sys::Disk& d : hw_.disks) rows.push_back({"Disk", d.model + "  --  " + files::humanSize(d.bytes) + "  " + d.kind + "  (" + d.name + ")"});
        if (!hw_.board.empty()) rows.push_back({"Motherboard", hw_.board});
        if (!hw_.system.empty()) rows.push_back({"System", hw_.system});
        hardware_->setRows(std::move(rows));
    }

    // Tool versions don't change while the window is open, and Java takes a moment to answer.
    void fillSystem() {
        if (tools_.empty())
            tools_ = {{"C++", sys::firstLine("g++ --version")}, {"Rust", sys::firstLine("rustc --version")}, {"Python", sys::firstLine("python3 --version")}, {"Java", sys::firstLine("java -version")}};
        std::vector<std::vector<std::string>> rows = {
            {"Operating system", hw_.os}, {"Desktop", version::FULL}, {"Kernel", sys::kernel()}, {"Host name", sys::hostName()}, {"Up", sys::uptime()}, {"User", accountName()},
        };
        for (const sys::Address& a : sys::addresses()) rows.push_back({"Address (" + a.interface + ")", a.address});
        rows.push_back({"Listening TCP ports", sys::listeningPorts()});
        for (const auto& [name, text] : tools_) rows.push_back({name, text.empty() ? "not installed" : text});
        rows.push_back({"Applications", std::to_string(programs().size())});
        system_->setRows(std::move(rows));
    }

    sys::Hardware hw_;
    sys::CpuMeter cpu_;
    sys::ProcessList processList_;
    std::vector<sys::Process> list_;
    std::vector<int> shownPids_;
    std::vector<std::pair<std::string, std::string>> tools_;
    TabbedPane* tabs_;
    TableView *hardware_, *system_, *table_;
    LoadGraph *cpuGraph_, *ramGraph_;
    Label *cpuText_, *cpuName_, *ramText_, *swapText_, *usedText_, *processText_, *diskText_;
    Bar* ramBar_;
    Component* cores_;
    std::vector<Bar*> bars_;
    int ticks_ = 0;
    Timer timer_;
};

}  // namespace

std::unique_ptr<AppWindow> makeMonitor() { return std::make_unique<MonitorApp>(); }
