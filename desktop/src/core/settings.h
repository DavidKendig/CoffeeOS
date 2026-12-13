// Desktop preferences, kept in ~/.config/coffeeos/settings as key=value lines. Every CoffeeOS
// process reads the same file; App::announceSettings tells the others to read it again.
#pragma once

#include <map>
#include <string>

class Settings {
public:
    explicit Settings(std::string file = defaultFile());
    static std::string defaultFile();

    void load();
    void save() const;  // throws std::runtime_error

    std::string theme, wallpaper;  // wallpaper: an id from wallpapers()
    bool showLogo = true, clock24h = false, showSeconds = true, outlineDrag = true, showSplash = true;
    std::string userName;  // the account's full name until changed

    // ---- the lock screen. A passphrase is kept as a salt and a PBKDF2 derivation, never as text.
    bool hasPassphrase() const { return !lockHash.empty() && !lockSalt.empty(); }
    void setPassphrase(const std::string& passphrase);
    void clearPassphrase();
    bool matchesPassphrase(const std::string& guess) const;

    std::string lockSalt, lockHash;

private:
    std::string file_;
    std::map<std::string, std::string> other_;  // keys this version doesn't know, written back
};

std::string accountName();  // as used to sign in: "java"
std::string fullName();     // as shown to people: "Java"; the account's name when it has no other
// The account's own password, checked by the system (Linux-PAM's unix_chkpwd helper).
bool matchesAccountPassword(const std::string& guess);
