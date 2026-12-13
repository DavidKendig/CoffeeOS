// What can be started, and what opens which file: the applications built into this program,
// plus everything installed with a .desktop entry (the Craft tools, RustDesk, ...).
#pragma once

#include "kit/graphics.h"

#include <string>
#include <vector>

namespace kit {
class Window;
}

struct Program {
    std::string id;  // "paint", or the .desktop file's name without its extension
    std::string name;
    std::string description;
    std::string category;  // the Launch menu's submenu; empty keeps it out of the menu
    std::vector<std::string> extensions;
    std::function<kit::Icon()> icon;
    bool houseIcon = false;  // drawn by CoffeeOS: its windows show it instead of their own
    std::vector<std::string> command;  // empty for built-in applications
    std::string wmClass;

    bool builtIn() const { return command.empty(); }
};

// Read again when something is installed or removed.
const std::vector<Program>& programs();
const Program* findProgram(const std::string& id);

// Starts a program detached from this one. False when there is no such program.
bool launch(const std::string& id, const std::string& argument = "");
// Opens a file or folder with whatever handles it. Returns what to say about it.
std::string openPath(kit::Window* owner, const std::string& path);

// Opens a text file in nano, in a Terminal of its own.
void editText(const std::string& path);

// LibreOffice and VLC are not part of CoffeeOS, but are offered when they are installed.
bool hasCommand(const std::string& name);
void spawn(const std::vector<std::string>& command, const std::string& directory = "");

// Asks the desktop to do something: "lock", "shutdown" (asks first), "restart", "minimise" or "tile".
void askDesktop(const std::string& what);
