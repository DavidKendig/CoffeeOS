#include <algorithm>
#include <array>
#include <cstdlib>
#include <iterator>

#include "media.h"

namespace media {
namespace {

constexpr int kResolution = 96;  // ticks per quarter note
constexpr int kVibraphone = 11;  // General MIDI program numbers, counting from 0
constexpr int kPad = 89;

struct Step {
    std::uint32_t tick;
    std::uint8_t status, data1, data2;
};

void put16(std::vector<std::uint8_t>& out, unsigned v) {
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}

void put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    put16(out, v >> 16);
    put16(out, v & 0xFFFF);
}

// Delta times are variable-length: seven bits per byte, high bit set on all but the last.
void putVariable(std::vector<std::uint8_t>& out, std::uint32_t v) {
    std::array<std::uint8_t, 5> bytes{};
    int n = 0;
    bytes[static_cast<std::size_t>(n++)] = v & 0x7F;
    while ((v >>= 7) != 0) {
        bytes[static_cast<std::size_t>(n++)] = static_cast<std::uint8_t>((v & 0x7F) | 0x80);
    }
    while (n > 0) out.push_back(bytes[static_cast<std::size_t>(--n)]);
}

void program(std::vector<Step>& track, int channel, int patch) {
    track.push_back({0, static_cast<std::uint8_t>(0xC0 | channel), static_cast<std::uint8_t>(patch), 0});
}

void note(std::vector<Step>& track, int channel, int pitch, int velocity, std::uint32_t start,
          std::uint32_t length) {
    track.push_back({start, static_cast<std::uint8_t>(0x90 | channel), static_cast<std::uint8_t>(pitch),
                     static_cast<std::uint8_t>(velocity)});
    track.push_back({start + length, static_cast<std::uint8_t>(0x80 | channel),
                     static_cast<std::uint8_t>(pitch), 0});
}

// Writes one MTrk chunk: the steps in time order, then End of Track at the last of them.
void writeTrack(std::vector<std::uint8_t>& out, std::vector<Step> track) {
    std::stable_sort(track.begin(), track.end(),
                     [](const Step& a, const Step& b) { return a.tick < b.tick; });

    std::vector<std::uint8_t> body;
    std::uint32_t now = 0;
    for (const Step& step : track) {
        putVariable(body, step.tick - now);
        now = step.tick;
        body.push_back(step.status);
        body.push_back(step.data1);
        if ((step.status & 0xF0) != 0xC0) body.push_back(step.data2);  // program change has one data byte
    }
    putVariable(body, 0);
    body.insert(body.end(), {0xFF, 0x2F, 0x00});

    out.insert(out.end(), {'M', 'T', 'r', 'k'});
    put32(out, static_cast<std::uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
}

}  // namespace

// What the chime plays is a C major arpeggio over a held fifth: a scale figure, not a tune.
std::vector<std::uint8_t> chime() {
    std::vector<Step> melody, drone;

    // Up the arpeggio and back down, an eighth note apart.
    program(melody, 0, kVibraphone);
    const int pitches[] = {60, 64, 67, 72, 79, 72, 67, 64, 60};
    const std::uint32_t eighth = kResolution / 2;
    for (std::uint32_t i = 0; i < std::size(pitches); ++i) {
        const bool last = i == std::size(pitches) - 1;
        const std::uint32_t length = last ? kResolution * 3 : eighth * 2;
        const int velocity = 92 - std::abs(static_cast<int>(i) - 4) * 4;
        note(melody, 0, pitches[i], velocity, i * eighth, length);
    }

    // A low C and G held under the whole figure.
    program(drone, 1, kPad);
    note(drone, 1, 36, 54, 0, kResolution * 8);
    note(drone, 1, 43, 46, 0, kResolution * 8);

    std::vector<std::uint8_t> out = {'M', 'T', 'h', 'd'};
    put32(out, 6);
    put16(out, 1);  // format 1: simultaneous tracks
    put16(out, 2);
    put16(out, kResolution);
    writeTrack(out, melody);
    writeTrack(out, drone);
    return out;
}

}  // namespace media
