// The Media Player's playback engine. CoffeeOS decodes uncompressed PCM (.wav, .au, .aiff)
// and plays MIDI through its own small synthesiser; everything else needs real codecs and
// is handed to VLC when the user has installed it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace media {

enum class Kind { Sampled, Midi, Handover, Other };

Kind kindOf(std::string_view path);  // by extension, ignoring case
bool isMedia(std::string_view path);
bool isPlayable(std::string_view path);
const std::vector<std::string>& allExtensions();
std::string label(std::string_view path);  // "MIDI", "WAV", "MP3", ... or "unknown"

// The level meter: one bar per audio channel, or per MIDI channel. Written by the playback
// thread and read by the window, so every member is safe to call from either.
class Levels {
public:
    explicit Levels(int channels);
    int channels() const { return static_cast<int>(peaks_.size()); }
    void hit(int channel, float value);   // raises a bar to at least value (0..1)
    void hold(int channel, float value);  // the bar does not fall below value
    std::vector<float> read(float decay);
    void silence();

private:
    std::mutex lock_;
    std::vector<float> peaks_, floors_;
};

// One open file. Times are in microseconds. Methods are called from one thread (the window's).
class Player {
public:
    virtual ~Player() = default;
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void stop() = 0;
    virtual bool isPlaying() const = 0;
    virtual std::int64_t position() const = 0;
    virtual std::int64_t duration() const = 0;  // -1: unknown
    virtual void seek(std::int64_t micros) = 0;
    virtual void setVolume(float fraction) = 0;
    virtual std::string describe() const = 0;
    virtual Levels& levels() = 0;
    // True once after the track has played to its end (the window polls this).
    virtual bool takeFinished() = 0;
};

// Opens a Sampled or Midi file, stopped at the start. Opening needs no sound device; play()
// without one runs silently against the clock. Throws std::runtime_error with a message fit
// to show the user.
std::unique_ptr<Player> openPlayer(const std::filesystem::path& file);

// The chime every new home folder gets in Music: a format-1 MIDI file, generated.
std::vector<std::uint8_t> chime();

}  // namespace media
