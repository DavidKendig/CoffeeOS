#include "media.h"

#include <algorithm>
#include <cctype>
#include <stdexcept>

#include "engine.h"

namespace media {
namespace {

// What CoffeeOS decodes itself: uncompressed or lightly companded PCM, and MIDI.
const std::vector<std::string> kSampled = {"wav", "wave", "au", "snd", "aif", "aiff", "aifc"};
const std::vector<std::string> kMidi = {"mid", "midi", "rmi", "kar"};

// Everything that needs a real codec (H.264, AAC, Vorbis and relatives) is VLC's job, as are
// the playlists and disc images that point at such files.
const std::vector<std::string> kHandover = {
    "mp4", "m4v", "mkv", "avi", "mov", "webm", "flv", "wmv", "mpg", "mpeg", "mpe", "m2v", "ts",
    "m2ts", "mts", "vob", "ogv", "3gp", "3g2", "asf", "divx", "rm", "rmvb", "f4v",
    "mp3", "m4a", "aac", "flac", "ogg", "oga", "opus", "wma", "ape", "mka", "ac3", "dts", "amr",
    "wv", "mpc", "spx", "tta",
    "m3u", "m3u8", "pls", "xspf", "cue", "iso"};

std::string extensionOf(std::string_view path) {
    const auto dot = path.rfind('.');
    const auto slash = path.find_last_of("/\\");
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) {
        return {};
    }
    std::string ext(path.substr(dot + 1));
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool contains(const std::vector<std::string>& list, const std::string& ext) {
    return std::find(list.begin(), list.end(), ext) != list.end();
}

}  // namespace

Kind kindOf(std::string_view path) {
    const std::string ext = extensionOf(path);
    if (contains(kSampled, ext)) return Kind::Sampled;
    if (contains(kMidi, ext)) return Kind::Midi;
    if (contains(kHandover, ext)) return Kind::Handover;
    return Kind::Other;
}

bool isMedia(std::string_view path) { return kindOf(path) != Kind::Other; }

bool isPlayable(std::string_view path) {
    const Kind kind = kindOf(path);
    return kind == Kind::Sampled || kind == Kind::Midi;
}

const std::vector<std::string>& allExtensions() {
    static const std::vector<std::string> all = [] {
        std::vector<std::string> list;
        for (const auto* part : {&kSampled, &kMidi, &kHandover}) {
            list.insert(list.end(), part->begin(), part->end());
        }
        return list;
    }();
    return all;
}

std::string label(std::string_view path) {
    std::string ext = extensionOf(path);
    if (ext.empty()) return "unknown";
    if (contains(kMidi, ext)) return "MIDI";
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return ext;
}

// ---- Levels -----------------------------------------------------------------------------

Levels::Levels(int channels)
    : peaks_(static_cast<std::size_t>(std::max(1, channels)), 0.0f), floors_(peaks_.size(), 0.0f) {}

void Levels::hit(int channel, float value) {
    if (channel < 0 || channel >= channels()) return;
    std::lock_guard<std::mutex> guard(lock_);
    auto& peak = peaks_[static_cast<std::size_t>(channel)];
    peak = std::max(peak, std::min(1.0f, value));
}

// Sampled audio never needs this, since every buffer carries a fresh peak. MIDI does: a note-on
// is one instant on the wire however long the note rings, so the engine holds a channel up
// while it has notes down.
void Levels::hold(int channel, float value) {
    if (channel < 0 || channel >= channels()) return;
    std::lock_guard<std::mutex> guard(lock_);
    floors_[static_cast<std::size_t>(channel)] = std::clamp(value, 0.0f, 1.0f);
}

std::vector<float> Levels::read(float decay) {
    std::lock_guard<std::mutex> guard(lock_);
    std::vector<float> copy = peaks_;
    for (std::size_t i = 0; i < peaks_.size(); ++i) {
        peaks_[i] = std::max(floors_[i], peaks_[i] - decay);
    }
    return copy;
}

void Levels::silence() {
    std::lock_guard<std::mutex> guard(lock_);
    std::fill(peaks_.begin(), peaks_.end(), 0.0f);
    std::fill(floors_.begin(), floors_.end(), 0.0f);
}

// ---- opening ----------------------------------------------------------------------------

std::unique_ptr<Player> openPlayer(const std::filesystem::path& file) {
    const std::string name = file.string();
    switch (kindOf(name)) {
        case Kind::Sampled: return detail::openSampled(file);
        case Kind::Midi: return detail::openMidi(file);
        case Kind::Handover:
            throw std::runtime_error(label(name) + " files need VLC; CoffeeOS cannot play them itself");
        case Kind::Other: break;
    }
    throw std::runtime_error(file.filename().string() + " is not a media file");
}

}  // namespace media
