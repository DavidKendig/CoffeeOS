// Files and paths, for the applications. Every call takes a plain string path; the ones that
// change something throw std::runtime_error with a message fit to show the user.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace files {

const std::string& home();

std::string normalize(const std::string& path);                             // always absolute
std::string resolve(const std::string& directory, const std::string& path);  // understands ~
std::string parent(const std::string& path);
std::string name(const std::string& path);
std::string extension(const std::string& path);  // lower case, without the dot
std::string join(const std::string& directory, const std::string& child);

bool exists(const std::string& path);
bool isDirectory(const std::string& path);
std::int64_t size(const std::string& path);  // 0 for folders
std::int64_t modified(const std::string& path);
std::vector<std::string> list(const std::string& directory, bool hidden = false);  // folders first

std::string read(const std::string& path);
void write(const std::string& path, std::string_view content);  // replaces the file in one step
void mkdirs(const std::string& path);
void remove(const std::string& path);  // folders go with everything in them
void move(const std::string& from, const std::string& to);
void copy(const std::string& from, const std::string& to);
std::string uniqueName(const std::string& directory, const std::string& preferred);

// The Wastebasket: the freedesktop.org trash folder, so other programs see it too.
std::string wastebasket();
void discard(const std::string& path);

std::string humanSize(std::int64_t bytes);

}  // namespace files
