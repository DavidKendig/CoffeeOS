// Private to the media engine: how media.cpp reaches the two Player implementations in
// player.cpp without exposing the class itself.
#pragma once

#include <filesystem>
#include <memory>

#include "media.h"

namespace media::detail {

// Both throw std::runtime_error with a message fit to show the user.
std::unique_ptr<Player> openSampled(const std::filesystem::path& file);
std::unique_ptr<Player> openMidi(const std::filesystem::path& file);

}  // namespace media::detail
