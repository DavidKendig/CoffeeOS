#include "sys/machine.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace sys {

namespace {

std::string slurp(const std::string& path) {
    std::ifstream in(path);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
    return text;
}

std::vector<std::string> entries(const std::string& folder) {
    std::vector<std::string> out;
    if (DIR* d = opendir(folder.c_str())) {
        while (const dirent* e = readdir(d))
            if (e->d_name[0] != '.') out.push_back(e->d_name);
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::int64_t number(const std::string& text) {
    std::int64_t n = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') break;
        n = n * 10 + (c - '0');
    }
    return n;
}

std::string osRelease(const std::string& key) {
    std::istringstream in(slurp("/etc/os-release"));
    for (std::string line; std::getline(in, line);) {
        if (!line.starts_with(key + "=")) continue;
        std::string value = line.substr(key.size() + 1);
        if (value.size() > 1 && value.front() == '"') value = value.substr(1, value.size() - 2);
        return value;
    }
    return {};
}

// Looks a PCI device up in the pciids list: "vendor device" in hexadecimal.
std::string pciName(const std::string& vendor, const std::string& device) {
    std::ifstream in("/usr/share/hwdata/pci.ids");
    if (!in) in.open("/usr/share/misc/pci.ids");
    std::string maker;
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        if (line[0] != '\t') {
            if (!maker.empty()) break;  // past this vendor's devices
            if (line.starts_with(vendor)) maker = line.substr(6);
        } else if (!maker.empty() && line[1] != '\t' && line.compare(1, 4, device) == 0) {
            return maker + " " + line.substr(7);
        }
    }
    return maker;
}

}  // namespace

Memory memory() {
    std::ifstream in("/proc/meminfo");
    std::map<std::string, std::int64_t> kb;
    std::string key, unit;
    std::int64_t value;
    while (in >> key >> value) {
        kb[key] = value;
        std::getline(in, unit);
    }
    Memory m;
    m.total = kb["MemTotal:"] * 1024;
    m.used = (kb["MemTotal:"] - kb["MemAvailable:"]) * 1024;
    m.swapTotal = kb["SwapTotal:"] * 1024;
    m.swapUsed = (kb["SwapTotal:"] - kb["SwapFree:"]) * 1024;
    return m;
}

void CpuMeter::sample() {
    std::ifstream in("/proc/stat");
    std::vector<Ticks> now;
    for (std::string line; std::getline(in, line) && line.starts_with("cpu");) {
        std::istringstream fields(line.substr(line.find(' ')));
        Ticks t;
        std::uint64_t value;
        for (int i = 0; i < 8 && fields >> value; i++) {
            t.total += value;
            if (i == 3 || i == 4) t.idle += value;  // idle, and waiting for a disk
        }
        now.push_back(t);
    }
    cores_.clear();
    for (std::size_t i = 0; i < now.size() && now.size() == before_.size(); i++) {
        const double total = static_cast<double>(now[i].total - before_[i].total);
        const double idle = static_cast<double>(now[i].idle - before_[i].idle);
        const double load = total > 0 ? std::clamp(1 - idle / total, 0.0, 1.0) : 0;
        if (i == 0) load_ = load;
        else cores_.push_back(load);
    }
    before_ = std::move(now);
}

std::vector<Process> ProcessList::sample() {
    static const double tick = static_cast<double>(sysconf(_SC_CLK_TCK));
    static const std::int64_t page = sysconf(_SC_PAGESIZE);
    static std::map<uid_t, std::string> users;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const double elapsed = now - when_;
    std::vector<std::pair<int, std::uint64_t>> ticks;
    std::vector<Process> out;
    for (const std::string& entry : entries("/proc")) {
        const int pid = static_cast<int>(number(entry));
        if (pid <= 0) continue;
        const std::string stat = slurp("/proc/" + entry + "/stat");
        const std::size_t open = stat.find('('), close = stat.rfind(')');
        if (open == std::string::npos || close == std::string::npos) continue;
        Process p;
        p.pid = pid;
        p.name = stat.substr(open + 1, close - open - 1);
        std::istringstream in(stat.substr(close + 2));
        std::string f[22];
        for (std::string& s : f) in >> s;
        const int parent = static_cast<int>(number(f[1]));
        if (parent == 2 || pid == 2) continue;  // the kernel's own threads
        const std::uint64_t used = static_cast<std::uint64_t>(number(f[11]) + number(f[12]));
        p.memory = number(f[21]) * page;
        p.state = f[0] == "R" ? "running" : f[0] == "S" || f[0] == "I" ? "sleeping" : f[0] == "D" ? "waiting"
                  : f[0] == "T" || f[0] == "t" ? "stopped" : f[0] == "Z" ? "ended" : f[0];
        struct stat s;
        if (::stat(("/proc/" + entry).c_str(), &s) == 0) {
            auto [at, fresh] = users.try_emplace(s.st_uid);
            if (fresh) {
                const passwd* u = getpwuid(s.st_uid);
                at->second = u ? u->pw_name : std::to_string(s.st_uid);
            }
            p.user = at->second;
        }
        ticks.emplace_back(pid, used);
        const auto old = std::find_if(before_.begin(), before_.end(), [pid](const auto& b) { return b.first == pid; });
        if (old != before_.end() && used >= old->second && elapsed > 0)
            p.cpu = static_cast<double>(used - old->second) / tick / elapsed;
        out.push_back(std::move(p));
    }
    before_ = std::move(ticks);
    when_ = now;
    std::stable_sort(out.begin(), out.end(), [](const Process& a, const Process& b) {
        const int x = static_cast<int>(a.cpu * 100 + 0.5), y = static_cast<int>(b.cpu * 100 + 0.5);
        return x != y ? x > y : a.memory > b.memory;
    });
    return out;
}

Hardware hardware() {
    Hardware hw;
    std::istringstream in(slurp("/proc/cpuinfo"));
    for (std::string line; std::getline(in, line);) {
        const std::size_t colon = line.find(": ");
        if (colon == std::string::npos) continue;
        const std::string value = line.substr(colon + 2);
        if (line.starts_with("model name")) {
            hw.cpu = value;
            hw.threads++;
        } else if (line.starts_with("cpu cores")) {
            hw.cores = std::max(hw.cores, static_cast<int>(number(value)));
        } else if (line.starts_with("cpu MHz")) {
            hw.mhz = std::max(hw.mhz, static_cast<int>(number(value)));
        }
    }
    if (hw.threads == 0) hw.threads = static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN));
    if (hw.cores == 0) hw.cores = hw.threads;
    const std::string dmi = "/sys/devices/virtual/dmi/id/";
    hw.board = slurp(dmi + "board_name");
    hw.system = slurp(dmi + "product_name");
    hw.os = osRelease("PRETTY_NAME");

    for (const std::string& card : entries("/sys/class/drm")) {
        if (!card.starts_with("card") || card.find('-') != std::string::npos) continue;
        const std::string device = "/sys/class/drm/" + card + "/device/";
        const std::string vendor = slurp(device + "vendor"), id = slurp(device + "device");
        Gpu gpu;
        if (vendor.size() == 6 && id.size() == 6) gpu.name = pciName(vendor.substr(2), id.substr(2));
        if (gpu.name.empty()) gpu.name = card;
        char target[512];
        const ssize_t n = readlink((device + "driver").c_str(), target, sizeof target);
        if (n > 0) gpu.driver = std::string(target, static_cast<std::size_t>(n)).substr(std::string(target, static_cast<std::size_t>(n)).rfind('/') + 1);
        gpu.memory = number(slurp(device + "mem_info_vram_total"));
        hw.gpus.push_back(std::move(gpu));
    }
    for (const std::string& name : entries("/sys/block")) {
        if (name.starts_with("loop") || name.starts_with("ram") || name.starts_with("zram")) continue;
        const std::string block = "/sys/block/" + name;
        Disk d;
        d.name = name;
        d.bytes = number(slurp(block + "/size")) * 512;
        d.model = slurp(block + "/device/model");
        if (d.model.empty()) d.model = name;
        d.kind = name.starts_with("sr") ? "Optical" : slurp(block + "/queue/rotational") == "1" ? "Hard disk" : "SSD";
        if (d.bytes > 0) hw.disks.push_back(std::move(d));
    }
    return hw;
}

std::vector<Address> addresses() {
    std::vector<Address> out;
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) != 0) return out;
    for (const ifaddrs* a = all; a; a = a->ifa_next) {
        if (!a->ifa_addr || (a->ifa_flags & IFF_LOOPBACK)) continue;
        char text[INET6_ADDRSTRLEN];
        const int family = a->ifa_addr->sa_family;
        const void* raw = family == AF_INET    ? static_cast<const void*>(&reinterpret_cast<sockaddr_in*>(a->ifa_addr)->sin_addr)
                          : family == AF_INET6 ? static_cast<const void*>(&reinterpret_cast<sockaddr_in6*>(a->ifa_addr)->sin6_addr)
                                               : nullptr;
        if (raw && inet_ntop(family, raw, text, sizeof text) && std::string(text).compare(0, 4, "fe80") != 0)
            out.push_back({a->ifa_name, text});
    }
    freeifaddrs(all);
    return out;
}

std::string listeningPorts() {
    std::set<int> ports;
    for (const char* table : {"/proc/net/tcp", "/proc/net/tcp6"}) {
        std::ifstream in(table);
        std::string line;
        std::getline(in, line);
        while (std::getline(in, line)) {
            std::istringstream f(line);
            std::string slot, local, remote, state;
            f >> slot >> local >> remote >> state;
            if (state == "0A") ports.insert(std::stoi(local.substr(local.rfind(':') + 1), nullptr, 16));
        }
    }
    std::string out;
    for (const int p : ports) out += (out.empty() ? "" : ", ") + std::to_string(p);
    return out.empty() ? "none" : out;
}

std::string kernel() {
    utsname u;
    if (uname(&u) != 0) return "unknown";
    return std::string(u.sysname) + " " + u.release + " " + u.machine;
}

std::string hostName() {
    char name[256] = {};
    gethostname(name, sizeof name - 1);
    return name;
}

std::string uptime() {
    const std::int64_t s = number(slurp("/proc/uptime"));
    const std::int64_t days = s / 86400, hours = s / 3600 % 24, minutes = s / 60 % 60;
    std::string out = days ? std::to_string(days) + (days == 1 ? " day, " : " days, ") : "";
    return out + std::to_string(hours) + " h " + std::to_string(minutes) + " min";
}

bool live() { return access("/run/coffeeos/live", F_OK) == 0; }

std::string firstLine(const std::string& command) {
    FILE* pipe = popen((command + " 2>&1").c_str(), "r");
    if (!pipe) return {};
    char text[512];
    std::string line = fgets(text, sizeof text, pipe) ? text : "";
    while (fgets(text, sizeof text, pipe)) {}
    const int status = pclose(pipe);
    while (!line.empty() && (line.back() == '\n' || line.back() == ' ')) line.pop_back();
    return status == 0 ? line : std::string();
}

}  // namespace sys
