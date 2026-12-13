// Dialogs. Each call shows one and waits for the answer.
#pragma once

#include "kit/views.h"

#include <optional>

namespace kit {

enum class Tone { Plain, Info, Question, Warning, Error };

// Shows text and a row of buttons. Returns the button's index, or -1 when the dialog was closed.
int ask(Window* owner, const std::string& title, const std::string& text, const std::vector<std::string>& buttons,
        Tone tone, int defaultButton = 0, const Icon& icon = {});
void tell(Window* owner, const std::string& title, const std::string& text, Tone tone = Tone::Info, const Icon& icon = {});
std::optional<std::string> askText(Window* owner, const std::string& title, const std::string& prompt,
                                   const std::string& initial = "");
// Shows a form over OK and Cancel. `form` may be read after the call: the caller keeps `accept`'s
// captures, and accept runs (and may refuse, by returning false) when OK is pressed.
bool askForm(Window* owner, const std::string& title, Component* form, Component* first, std::function<bool()> accept);
std::optional<Color> chooseColor(Window* owner, const std::string& title, Color initial);

// The file chooser. Extensions are lower case, without dots; none shows every file.
std::optional<std::string> openFile(Window* owner, const std::string& title, const std::string& directory,
                                    const std::vector<std::string>& extensions = {});
// Adds the first extension to a name without one, and asks before replacing a file.
std::optional<std::string> saveFile(Window* owner, const std::string& title, const std::string& directory,
                                    const std::string& name, const std::vector<std::string>& extensions = {});
std::optional<std::string> chooseFolder(Window* owner, const std::string& title, const std::string& directory);

}  // namespace kit
