// The look: Metal's Steel palette and its three sisters, and the bevels, bumps and pixel
// art every widget and window frame is built from.
#pragma once

#include "kit/graphics.h"

namespace kit {

// The six colours of a Metal theme: three for what is active, three for everything else.
struct Flavor {
    const char* id;
    const char* label;
    Color p1, p2, p3;  // primary: dark, mid, light
    Color s1, s2, s3;  // secondary: dark shadow, shadow, control
};

const std::vector<Flavor>& flavors();
const Flavor& flavorById(const std::string& id);  // Steel when unknown

const Flavor& theme();
void setTheme(const Flavor& flavor);

inline Color control() { return theme().s3; }
inline Color shadow() { return theme().s2; }
inline Color darkShadow() { return theme().s1; }
inline Color light() { return WHITE; }
inline Color accent() { return theme().p1; }
inline Color accentLight() { return theme().p3; }

inline const Font CONTROL_FONT{"Dialog", BOLD, 12};
inline const Font USER_FONT{"Dialog", PLAIN, 12};
inline const Font SMALL_FONT{"Dialog", PLAIN, 11};
inline const Font MONO_FONT{"Monospaced", PLAIN, 12};

// One-pixel raised or sunken bevel.
void bevel(Graphics& g, int x, int y, int w, int h, bool raised);
// The two-pixel bevel of status cells and panels.
void deepBevel(Graphics& g, const Rect& r, bool raised);
// The button and field outline: a dark line with a light one tucked behind it.
void flushBorder(Graphics& g, const Rect& r);
void disabledBorder(Graphics& g, const Rect& r);
// Metal's dots, on title bars and scroll thumbs (a 4x4 pattern) ...
void bumps(Graphics& g, const Rect& r, Color light, Color dark);
// ... and the sparser ones in a window's resize corner.
void gripBumps(Graphics& g, int x, int y, int w, int h);
void etchedLine(Graphics& g, int x, int y, int length, bool vertical);

// Colours of a window frame and its title bar.
struct FrameColors {
    Color border, borderLight, borderDark;
    Color title, titleLight, titleDark, text;
};
enum class FrameKind { Normal, Error, Question, Warning };
FrameColors frameColors(bool active, FrameKind kind = FrameKind::Normal);

}  // namespace kit
