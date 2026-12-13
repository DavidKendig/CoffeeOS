#include "core/settings.h"

#include "core/files.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <csignal>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

constexpr int ITERATIONS = 210000;
using Bytes = std::vector<unsigned char>;
using Key = std::array<unsigned char, 32>;

std::string base64(const unsigned char* data, int n) {
    Bytes out(static_cast<std::size_t>(n + 2) / 3 * 4 + 1);
    const int length = EVP_EncodeBlock(out.data(), data, n);
    return {reinterpret_cast<char*>(out.data()), static_cast<std::size_t>(length)};
}

Bytes unbase64(const std::string& text) {
    Bytes out(text.size() + 3);
    int n = EVP_DecodeBlock(out.data(), reinterpret_cast<const unsigned char*>(text.data()), static_cast<int>(text.size()));
    for (std::size_t i = text.size(); n > 0 && i-- > 0 && text[i] == '=';) n--;
    out.resize(static_cast<std::size_t>(std::max(0, n)));
    return out;
}

bool derive(const std::string& passphrase, const Bytes& salt, Key& key) {
    return PKCS5_PBKDF2_HMAC(passphrase.data(), static_cast<int>(passphrase.size()), salt.data(),
                             static_cast<int>(salt.size()), ITERATIONS, EVP_sha256(), static_cast<int>(key.size()),
                             key.data()) == 1;
}

}  // namespace

std::string accountName() {
    const passwd* p = getpwuid(getuid());
    return p ? p->pw_name : "java";
}

std::string fullName() {
    const passwd* p = getpwuid(getuid());
    const std::string name = p && p->pw_gecos ? p->pw_gecos : "";
    const std::string first = name.substr(0, name.find(','));  // room numbers and telephones follow
    return first.empty() ? accountName() : first;
}

std::string Settings::defaultFile() {
    const char* config = std::getenv("XDG_CONFIG_HOME");
    return (config && *config == '/' ? std::string(config) : files::home() + "/.config") + "/coffeeos/settings";
}

Settings::Settings(std::string file) : file_(std::move(file)) { load(); }

void Settings::load() {
    std::map<std::string, std::string> all;
    try {
        std::istringstream in(files::read(file_));
        for (std::string line; std::getline(in, line);) {
            const std::size_t eq = line.find('=');
            if (eq != std::string::npos && line[0] != '#') all[line.substr(0, eq)] = line.substr(eq + 1);
        }
    } catch (const std::runtime_error&) {
        // No settings yet: the defaults stand.
    }
    auto take = [&](const char* key, std::string fallback) {
        auto node = all.extract(key);
        return node.empty() ? fallback : node.mapped();
    };
    auto flag = [&](const char* key, bool fallback) { return take(key, fallback ? "true" : "false") == "true"; };
    theme = take("theme", "STEEL");
    wallpaper = take("wallpaper", "CHROME");
    showLogo = flag("desktop.logo", true);
    clock24h = flag("clock.24h", false);
    showSeconds = flag("clock.seconds", true);
    outlineDrag = flag("windows.outlineDrag", true);
    showSplash = flag("boot.splash", true);
    userName = take("user.name", fullName());
    lockSalt = take("lock.salt", "");
    lockHash = take("lock.hash", "");
    other_ = std::move(all);
}

void Settings::save() const {
    std::ostringstream out;
    out << "# CoffeeOS desktop settings\n" << std::boolalpha;
    out << "theme=" << theme << "\nwallpaper=" << wallpaper << "\ndesktop.logo=" << showLogo << "\nclock.24h=" << clock24h
        << "\nclock.seconds=" << showSeconds << "\nwindows.outlineDrag=" << outlineDrag << "\nboot.splash=" << showSplash
        << "\n";
    if (userName != fullName()) out << "user.name=" << userName << "\n";
    if (hasPassphrase()) out << "lock.salt=" << lockSalt << "\nlock.hash=" << lockHash << "\n";
    for (const auto& [key, value] : other_) out << key << "=" << value << "\n";
    files::mkdirs(files::parent(file_));
    files::write(file_, out.str());
    (void)chmod(file_.c_str(), 0600);
}

void Settings::setPassphrase(const std::string& passphrase) {
    Bytes salt(16);
    Key key;
    if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1 || !derive(passphrase, salt, key))
        throw std::runtime_error("The passphrase could not be stored.");
    lockSalt = base64(salt.data(), static_cast<int>(salt.size()));
    lockHash = base64(key.data(), static_cast<int>(key.size()));
    OPENSSL_cleanse(key.data(), key.size());
}

void Settings::clearPassphrase() {
    lockSalt.clear();
    lockHash.clear();
}

bool Settings::matchesPassphrase(const std::string& guess) const {
    if (!hasPassphrase()) return false;
    const Bytes salt = unbase64(lockSalt), expected = unbase64(lockHash);
    Key key;
    const bool same = expected.size() == key.size() && derive(guess, salt, key) &&
                      CRYPTO_memcmp(key.data(), expected.data(), key.size()) == 0;
    OPENSSL_cleanse(key.data(), key.size());
    return same;
}

bool matchesAccountPassword(const std::string& guess) {
    const char* helper = nullptr;
    for (const char* path : {"/usr/bin/unix_chkpwd", "/usr/sbin/unix_chkpwd", "/sbin/unix_chkpwd"})
        if (!helper && access(path, X_OK) == 0) helper = path;
    int pipes[2];
    if (!helper || pipe2(pipes, O_CLOEXEC) != 0) return false;
    const std::string user = accountName();
    const pid_t child = fork();
    if (child == 0) {
        dup2(pipes[0], 0);
        execl(helper, "unix_chkpwd", user.c_str(), "nonull", static_cast<char*>(nullptr));
        _exit(127);
    }
    close(pipes[0]);
    const auto handler = std::signal(SIGPIPE, SIG_IGN);
    // The helper reads the password up to a NUL.
    const auto n = static_cast<ssize_t>(guess.size() + 1);
    const bool sent = child > 0 && write(pipes[1], guess.c_str(), guess.size() + 1) == n;
    std::signal(SIGPIPE, handler);
    close(pipes[1]);
    int status = 1;
    if (child > 0) waitpid(child, &status, 0);
    return sent && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
