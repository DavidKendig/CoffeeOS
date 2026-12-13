// Xlib, with its handle types renamed: it claims Window, Font and Cursor in the global
// namespace, and those are the toolkit's own names. Include this, never <X11/...> directly.
#pragma once

#define Window XWindow
#define Font XFontHandle
#define Cursor XCursorHandle
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/extensions/Xrandr.h>
#include <X11/keysym.h>
#undef Window
#undef Font
#undef Cursor
