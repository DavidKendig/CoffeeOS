// Files, paths, settings and the lock screen's passphrase.
#include "check.h"
#include "core/files.h"
#include "core/settings.h"
#include "sys/machine.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <stdexcept>

using check::eq;

namespace {

template <class F>
bool throws(F&& f) {
    try {
        f();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void paths() {
    const std::string home = files::home();
    eq("resolve relative", home + "/Documents", files::resolve(home, "Documents"));
    eq("resolve dotdot", files::parent(home), files::resolve(home, ".."));
    eq("resolve tilde", home + "/x", files::resolve("/tmp", "~/x"));
    eq("resolve absolute", "/etc", files::resolve("/tmp", "/etc"));
    eq("resolve nothing", "/tmp", files::resolve("/tmp", ""));
    eq("dotdot stops at the root", "/etc/passwd", files::normalize("/../../../etc/passwd"));
    eq("doubled slashes", "/a/b", files::normalize("//a///b/"));
    eq("parent", "/home", files::parent("/home/java"));
    eq("parent of the root", "/", files::parent("/"));
    eq("name", "java", files::name("/home/java"));
    eq("name of the root", "/", files::name("/"));
    eq("extension", "csv", files::extension("/a/b/c.CSV"));
    eq("no extension", "", files::extension("/a.b/c"));
    eq("human size", "1.0 KB", files::humanSize(1024));
    eq("human size, bytes", "1023 bytes", files::humanSize(1023));
    eq("human size, large", "1.50 TB", files::humanSize(1649267441664));
}

void operations(const std::string& root) {
    files::write(root + "/a.txt", "one");
    eq("read back", "one", files::read(root + "/a.txt"));
    chmod((root + "/a.txt").c_str(), 0640);
    files::write(root + "/a.txt", "two");
    struct stat s;
    stat((root + "/a.txt").c_str(), &s);
    eq("writing keeps permissions", 0640, static_cast<int>(s.st_mode & 0777));
    (void)!symlink((root + "/a.txt").c_str(), (root + "/link").c_str());
    files::write(root + "/link", "three");
    eq("writing through a link changes its target", "three", files::read(root + "/a.txt"));

    files::copy(root + "/a.txt", root + "/b.txt");
    eq("copy", "three", files::read(root + "/b.txt"));
    files::move(root + "/b.txt", root + "/c.txt");
    eq("move source gone", false, files::exists(root + "/b.txt"));
    eq("move target", "three", files::read(root + "/c.txt"));
    eq("move never overwrites", true, throws([&] { files::move(root + "/c.txt", root + "/a.txt"); }));
    files::mkdirs(root + "/deep/nested");
    files::write(root + "/deep/nested/x.txt", "x");
    eq("a folder can't go into itself", true, throws([&] { files::copy(root + "/deep", root + "/deep/nested/again"); }));
    files::copy(root + "/deep", root + "/deeper");
    eq("folder copy", "x", files::read(root + "/deeper/nested/x.txt"));
    files::remove(root + "/deep");
    eq("recursive delete", false, files::exists(root + "/deep"));
    eq("unique name", root + "/a (2).txt", files::uniqueName(root, "a.txt"));
    eq("reading what isn't there", true, throws([&] { files::read(root + "/none"); }));

    files::write(root + "/.hidden", "");
    const auto listed = files::list(root);
    eq("folders come first", root + "/deeper", listed.front());
    eq("hidden files stay hidden", listed.size() + 1, files::list(root, true).size());

    setenv("XDG_DATA_HOME", (root + "/data").c_str(), 1);
    files::discard(root + "/c.txt");
    eq("discarded", false, files::exists(root + "/c.txt"));
    eq("into the wastebasket", "three", files::read(files::wastebasket() + "/c.txt"));
    eq("with its old address", true, files::read(root + "/data/Trash/info/c.txt.trashinfo").find("Path=" + root + "/c.txt") != std::string::npos);
}

void screenLock(const std::string& root) {
    const std::string file = root + "/config/settings";
    Settings a(file);
    eq("no passphrase by default", false, a.hasPassphrase());
    eq("and nothing matches it", false, a.matchesPassphrase(""));
    a.setPassphrase("correct horse");
    eq("right passphrase", true, a.matchesPassphrase("correct horse"));
    eq("wrong passphrase", false, a.matchesPassphrase("correct hors"));
    eq("empty guess", false, a.matchesPassphrase(""));
    a.theme = "OCHRE";
    a.clock24h = true;
    a.save();
    const std::string saved = files::read(file);
    eq("the passphrase itself is not stored", false, saved.find("correct horse") != std::string::npos);
    struct stat s;
    stat(file.c_str(), &s);
    eq("the settings are private", 0600, static_cast<int>(s.st_mode & 0777));

    files::write(file, saved + "future.key=kept\n");
    Settings b(file);
    eq("re-read still opens", true, b.matchesPassphrase("correct horse"));
    eq("theme remembered", "OCHRE", b.theme);
    eq("clock remembered", true, b.clock24h);
    b.save();
    eq("unknown settings survive", true, files::read(file).find("future.key=kept") != std::string::npos);

    const std::string salt = b.lockSalt, hash = b.lockHash;
    b.setPassphrase("correct horse");
    eq("each passphrase gets its own salt", false, salt == b.lockSalt || hash == b.lockHash);
    b.lockHash = "not base64!";
    eq("a mangled file is a failed match", false, b.matchesPassphrase("correct horse"));
    b.clearPassphrase();
    eq("cleared", false, b.hasPassphrase());
    eq("the account's password isn't anything", false, matchesAccountPassword("surely not this one"));
}

void machine() {
    const sys::Memory m = sys::memory();
    eq("memory is read", true, m.total > 0 && m.used > 0 && m.used <= m.total);
    sys::CpuMeter cpu;
    cpu.sample();
    usleep(50000);
    cpu.sample();
    eq("cores are read", true, !cpu.cores().empty() && cpu.load() >= 0 && cpu.load() <= 1);
    sys::ProcessList list;
    bool found = false;
    for (const auto& p : list.sample()) found |= p.pid == getpid();
    eq("this process is listed", true, found);
}

}  // namespace

int main() {
    char name[] = "/tmp/coffeeos-check-XXXXXX";
    const std::string root = mkdtemp(name);
    paths();
    operations(root);
    screenLock(root);
    machine();
    files::remove(root);
    return check::report();
}
