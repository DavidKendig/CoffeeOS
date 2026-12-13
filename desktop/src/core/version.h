// The product name and version, in one place. COFFEEOS_VERSION comes from the VERSION file
// at the top of the repository (see CMakeLists.txt); everything that shows a version reads
// it from here: the splash, the backdrop, the Launch menu stripe, the About box and the
// generator stamp in office documents.
#pragma once

#ifndef COFFEEOS_VERSION
#define COFFEEOS_VERSION "0.0.0"
#endif

namespace version {
inline constexpr const char* NAME = "CoffeeOS";
inline constexpr const char* NUMBER = COFFEEOS_VERSION;
inline constexpr const char* FULL = "CoffeeOS " COFFEEOS_VERSION;
inline constexpr const char* RELEASE = "Release " COFFEEOS_VERSION;
inline constexpr const char* GENERATOR = "CoffeeOS/" COFFEEOS_VERSION;
}  // namespace version
