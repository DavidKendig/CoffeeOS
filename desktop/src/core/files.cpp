#include "core/files.h"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace files {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}

// Runs a filesystem operation, turning its exception into one line for the user.
template <class F>
void attempt(const std::string& what, F&& action) {
    try {
        action();
    } catch (const fs::filesystem_error& e) {
        throw std::runtime_error(what + ":\n" + e.code().message());
    }
}

}  // namespace

const std::string& home() {
    static const std::string path = [] {
        if (const char* h = std::getenv("HOME"); h && *h == '/') return normalize(h);
        const passwd* p = getpwuid(getuid());
        return p ? normalize(p->pw_dir) : std::string("/");
    }();
    return path;
}

std::string normalize(const std::string& path) {
    const std::string p = fs::path("/" + path).lexically_normal().string();
    std::string out = p.starts_with("//") ? p.substr(1) : p;
    while (out.size() > 1 && out.back() == '/') out.pop_back();
    return out;
}

std::string resolve(const std::string& directory, const std::string& path) {
    if (path.empty()) return normalize(directory);
    if (path == "~") return home();
    if (path.starts_with("~/")) return normalize(home() + path.substr(1));
    return path.front() == '/' ? normalize(path) : normalize(directory + "/" + path);
}

std::string parent(const std::string& path) {
    const std::string p = normalize(path);
    const std::size_t slash = p.rfind('/');
    return slash == 0 ? "/" : p.substr(0, slash);
}

std::string name(const std::string& path) {
    const std::string p = normalize(path);
    return p == "/" ? p : p.substr(p.rfind('/') + 1);
}

std::string extension(const std::string& path) {
    const std::string n = name(path);
    const std::size_t dot = n.rfind('.');
    return dot == std::string::npos ? "" : lower(n.substr(dot + 1));
}

std::string join(const std::string& directory, const std::string& child) { return normalize(directory + "/" + child); }

bool exists(const std::string& path) {
    struct stat s;
    return lstat(path.c_str(), &s) == 0;
}

bool isDirectory(const std::string& path) {
    struct stat s;
    return stat(path.c_str(), &s) == 0 && S_ISDIR(s.st_mode);
}

std::int64_t size(const std::string& path) {
    struct stat s;
    return stat(path.c_str(), &s) == 0 && !S_ISDIR(s.st_mode) ? s.st_size : 0;
}

std::int64_t modified(const std::string& path) {
    struct stat s;
    return stat(path.c_str(), &s) == 0 ? s.st_mtime : 0;
}

std::vector<std::string> list(const std::string& directory, bool hidden) {
    struct Entry {
        std::string path, key;
        bool folder;
    };
    std::vector<Entry> found;
    std::error_code error;
    for (fs::directory_iterator at(directory, fs::directory_options::skip_permission_denied, error), end;
         !error && at != end; at.increment(error)) {
        const std::string n = at->path().filename().string();
        if (!hidden && n.starts_with('.')) continue;
        found.push_back({join(directory, n), lower(n), isDirectory(at->path().string())});
    }
    std::sort(found.begin(), found.end(), [](const Entry& a, const Entry& b) {
        return a.folder != b.folder ? a.folder : a.key != b.key ? a.key < b.key : a.path < b.path;
    });
    std::vector<std::string> out;
    for (Entry& e : found) out.push_back(std::move(e.path));
    return out;
}

std::string read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Could not read " + name(path) + ".");
    return {std::istreambuf_iterator<char>(in), {}};
}

void write(const std::string& path, std::string_view content) {
    // A symbolic link keeps pointing where it did: the file behind it is what gets replaced.
    std::error_code error;
    const fs::path real = fs::is_symlink(path, error) ? fs::weakly_canonical(path, error) : fs::path(path);
    const std::string temporary = real.string() + ".part" + std::to_string(getpid());
    const int file = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    bool good = file >= 0;
    for (std::size_t done = 0; good && done < content.size();) {
        const ssize_t n = ::write(file, content.data() + done, content.size() - done);
        if (n < 0 && errno == EINTR) continue;
        good = n > 0;
        done += static_cast<std::size_t>(std::max<ssize_t>(n, 0));
    }
    struct stat s;
    if (good && stat(real.c_str(), &s) == 0) (void)fchmod(file, s.st_mode & 07777);
    // On the disk before it takes the old file's place, so a power cut can't leave it empty.
    good = good && fsync(file) == 0;
    if (file >= 0) ::close(file);
    if (good && std::rename(temporary.c_str(), real.c_str()) == 0) return;
    ::unlink(temporary.c_str());
    throw std::runtime_error("Could not write " + name(path) + ".");
}

void mkdirs(const std::string& path) {
    attempt("Could not create " + name(path), [&] { fs::create_directories(path); });
}

void remove(const std::string& path) {
    attempt("Could not delete " + name(path), [&] { fs::remove_all(path); });
}

void move(const std::string& from, const std::string& to) {
    if (from == to) return;
    if (exists(to)) throw std::runtime_error(name(to) + " already exists.");
    std::error_code error;
    fs::rename(from, to, error);
    if (!error) return;
    if (error != std::errc::cross_device_link)
        throw std::runtime_error("Could not move " + name(from) + ":\n" + error.message());
    copy(from, to);
    remove(from);
}

void copy(const std::string& from, const std::string& to) {
    if ((to + "/").starts_with(from + "/")) throw std::runtime_error("A folder cannot be copied into itself.");
    attempt("Could not copy " + name(from),
            [&] { fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::copy_symlinks); });
}

std::string uniqueName(const std::string& directory, const std::string& preferred) {
    std::string candidate = join(directory, preferred);
    const std::size_t dot = preferred.rfind('.');
    const bool split = dot != std::string::npos && dot > 0;
    const std::string base = split ? preferred.substr(0, dot) : preferred, ext = split ? preferred.substr(dot) : "";
    for (int i = 2; exists(candidate); i++) candidate = join(directory, base + " (" + std::to_string(i) + ")" + ext);
    return candidate;
}

std::string wastebasket() {
    const char* data = std::getenv("XDG_DATA_HOME");
    return (data && *data == '/' ? std::string(data) : home() + "/.local/share") + "/Trash/files";
}

void discard(const std::string& path) {
    const std::string files = wastebasket(), info = parent(files) + "/info";
    mkdirs(files);
    mkdirs(info);
    const std::string target = uniqueName(files, name(path));
    move(path, target);
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", std::localtime(&now));
    std::string encoded;
    for (const char c : path) {
        const auto u = static_cast<unsigned char>(c);
        char hex[4];
        std::snprintf(hex, sizeof hex, "%%%02X", u);
        if (u > 0x20 && u < 0x7F && c != '%') encoded += c;
        else encoded += hex;
    }
    write(info + "/" + name(target) + ".trashinfo", "[Trash Info]\nPath=" + encoded + "\nDeletionDate=" + when + "\n");
}

std::string humanSize(std::int64_t bytes) {
    if (bytes < 1024) return std::to_string(bytes) + " bytes";
    const char* units[] = {"KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes) / 1024;
    int unit = 0;
    while (value >= 1024 && unit < 3) {
        value /= 1024;
        unit++;
    }
    char text[32];
    std::snprintf(text, sizeof text, unit == 3 ? "%.2f %s" : "%.1f %s", value, units[unit]);
    return text;
}

}  // namespace files
