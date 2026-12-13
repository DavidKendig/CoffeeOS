// MIDI for CoffeeOS: a Standard MIDI File parser, and a small software synthesiser to play
// it. The synthesiser is built from sine oscillators with two-operator FM and a handful of
// timbres per General MIDI family. It is meant to be pleasant and cheap, not realistic.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace media::midi {

// A channel voice event at an absolute time. Tempo changes are not events: the parser has
// already folded them into `micros`, so nothing downstream needs a tempo map.
struct Event {
    std::int64_t micros = 0;
    std::uint8_t status = 0;  // command and channel, 0x80..0xEF
    std::uint8_t a = 0, b = 0;
};

class Sequence {
public:
    // Formats 0 and 1, plain or RIFF-wrapped (.rmi). Throws std::runtime_error.
    static Sequence parse(const std::vector<std::uint8_t>& bytes);
    static Sequence load(const std::filesystem::path& file);

    const std::vector<Event>& events() const { return events_; }
    std::int64_t duration() const { return duration_; }  // microseconds
    int tracks() const { return tracks_; }
    std::string describe() const;  // "MIDI  2 tracks  96 ticks per beat"

private:
    std::vector<Event> events_;
    std::int64_t duration_ = 0;
    int tracks_ = 0;
    int resolution_ = 0;
    bool smpte_ = false;
};

// Sixteen channels, about 48 voices. Not thread safe: one thread drives it.
class Synth {
public:
    explicit Synth(int sampleRate);
    ~Synth();
    Synth(const Synth&) = delete;
    Synth& operator=(const Synth&) = delete;

    void reset();                 // every channel to its defaults, every voice cut
    void send(const Event& event);
    void releaseAll();            // lets sounding notes die away
    bool idle() const;            // no voice is sounding
    // Interleaved stereo, soft-limited to the range -1..1.
    void render(float* stereo, std::size_t frames);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Plays a sequence at the speed the caller pulls it: renders audio and delivers each event
// to the synthesiser at its sample.
class Renderer {
public:
    using Observer = std::function<void(const Event&)>;

    Renderer(std::shared_ptr<const Sequence> sequence, int sampleRate);

    // Called for every event as it is played, but not for those a seek replays.
    void observe(Observer observer) { observer_ = std::move(observer); }
    // How long to keep rendering after the last event so releases can ring out (default 2 s).
    void setTail(double seconds);
    // Replays the skipped events silently, so channels have the programs, volumes and
    // pedals they would have had.
    void seek(std::int64_t micros);
    // Interleaved stereo 16-bit. Returns the frames produced; 0 once finished.
    std::size_t render(std::int16_t* stereo, std::size_t frames);
    std::int64_t position() const;  // microseconds, never past the sequence's end
    bool finished() const;

private:
    std::int64_t sampleOf(std::int64_t micros) const { return micros * rate_ / 1'000'000; }

    std::shared_ptr<const Sequence> sequence_;
    Synth synth_;
    Observer observer_;
    std::int64_t rate_;
    std::int64_t endFrame_;
    std::int64_t tailFrames_;
    std::int64_t position_ = 0;
    std::size_t next_ = 0;
    bool ended_ = false;
};

// The whole sequence, tail included, as interleaved stereo 16-bit.
std::vector<std::int16_t> renderOffline(const Sequence& sequence, int sampleRate = 44100);

}  // namespace media::midi
