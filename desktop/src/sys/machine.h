// What the desktop knows about the machine: live readings from /proc, and an inventory of
// the hardware from /sys.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sys {

struct Memory {
    std::int64_t total = 0, used = 0, swapTotal = 0, swapUsed = 0;
    double load() const { return total > 0 ? static_cast<double>(used) / static_cast<double>(total) : 0; }
};
Memory memory();

// Processor load since the previous call on the same object: the whole machine, then each core.
class CpuMeter {
public:
    void sample();
    double load() const { return load_; }
    const std::vector<double>& cores() const { return cores_; }

private:
    struct Ticks {
        std::uint64_t total = 0, idle = 0;
    };
    std::vector<Ticks> before_;
    double load_ = 0;
    std::vector<double> cores_;
};

struct Process {
    int pid = 0;
    std::string name, user, state;
    std::int64_t memory = 0;
    double cpu = 0;  // share of one core since the last look
};
class ProcessList {
public:
    std::vector<Process> sample();  // busiest first

private:
    std::vector<std::pair<int, std::uint64_t>> before_;
    double when_ = 0;
};

struct Gpu {
    std::string name, driver;
    std::int64_t memory = 0;
};
struct Disk {
    std::string name, model, kind;
    std::int64_t bytes = 0;
};
struct Address {
    std::string interface, address;
};
struct Hardware {
    std::string cpu = "Unknown processor";
    int cores = 0, threads = 0, mhz = 0;
    std::string board, system, os;
    std::vector<Gpu> gpus;
    std::vector<Disk> disks;
};
Hardware hardware();

std::vector<Address> addresses();  // without the loopback
std::string listeningPorts();       // "22, 80, 8080", or "none"
std::string kernel();              // "Linux 6.18.67_1 x86_64"
std::string hostName();
std::string uptime();
bool live();  // running from the CD, nothing is kept

// The first line a command prints, or "" when it fails.
std::string firstLine(const std::string& command);

}  // namespace sys
