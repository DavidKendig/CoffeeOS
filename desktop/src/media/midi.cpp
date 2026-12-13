#include "midi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <numbers>
#include <stdexcept>

namespace media::midi {
namespace {

[[noreturn]] void bad(const char* reason) { throw std::runtime_error(reason); }

// ---- Standard MIDI File parsing -----------------------------------------------------------

constexpr std::size_t kMaxFileBytes = 16u << 20;
constexpr std::size_t kMaxEvents = 4'000'000;
constexpr double kMaxMicros = 24.0 * 3600.0 * 1e6;  // anything longer is a damaged tempo map

std::uint32_t be16(const std::uint8_t* p) { return static_cast<std::uint32_t>((p[0] << 8) | p[1]); }
std::uint32_t be32(const std::uint8_t* p) { return (be16(p) << 16) | be16(p + 2); }
std::uint32_t le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool tag(const std::uint8_t* p, const char* four) { return std::memcmp(p, four, 4) == 0; }

struct RawEvent {
    std::uint64_t tick;
    std::uint8_t status, a, b;
};

struct Tempo {
    std::uint64_t tick;
    double micros;  // per quarter note
};

// A variable-length quantity; false when the track ends inside it or it is over-long.
bool readVlq(const std::uint8_t*& p, const std::uint8_t* end, std::uint32_t& value) {
    value = 0;
    for (int i = 0; i < 4; ++i) {
        if (p >= end) return false;
        const std::uint8_t byte = *p++;
        value = (value << 7) | (byte & 0x7F);
        if (!(byte & 0x80)) return true;
    }
    return false;
}

// A track cut short ends where the data does; only bytes that can never be valid are an
// error. Returns the tick of the track's last event, which is where the track ends.
std::uint64_t parseTrack(const std::uint8_t* p, const std::uint8_t* end, std::vector<RawEvent>& events,
                         std::vector<Tempo>& tempos) {
    std::uint64_t tick = 0, last = 0;
    std::uint8_t running = 0;
    while (p < end) {
        std::uint32_t delta;
        if (!readVlq(p, end, delta) || p >= end) break;
        tick += delta;
        last = tick;

        std::uint8_t status = *p;
        if (status & 0x80) {
            ++p;
            running = status < 0xF0 ? status : 0;
        } else {
            if (running == 0) bad("The MIDI file is damaged");
            status = running;
        }

        if (status == 0xFF) {
            if (p >= end) break;
            const std::uint8_t type = *p++;
            std::uint32_t length;
            if (!readVlq(p, end, length) || length > static_cast<std::size_t>(end - p)) break;
            if (type == 0x51 && length == 3) {
                const double micros = static_cast<double>((p[0] << 16) | (p[1] << 8) | p[2]);
                if (micros > 0) tempos.push_back({tick, micros});
            }
            p += length;
            if (type == 0x2F) break;
        } else if (status == 0xF0 || status == 0xF7) {
            std::uint32_t length;
            if (!readVlq(p, end, length) || length > static_cast<std::size_t>(end - p)) break;
            p += length;
        } else if (status >= 0xF0) {
            bad("The MIDI file is damaged");
        } else {
            const int need = (status >= 0xC0 && status < 0xE0) ? 1 : 2;
            if (end - p < need) break;
            const std::uint8_t a = p[0] & 0x7F, b = need == 2 ? (p[1] & 0x7F) : 0;
            p += need;
            const std::uint8_t command = status & 0xF0;
            // Aftertouch is not something the synthesiser answers.
            if (command == 0xA0 || command == 0xD0) continue;
            if (events.size() >= kMaxEvents) bad("The MIDI file is too large");
            events.push_back({tick, status, a, b});
        }
    }
    return last;
}

}  // namespace

Sequence Sequence::parse(const std::vector<std::uint8_t>& file) {
    const std::uint8_t* base = file.data();
    std::size_t length = file.size();

    if (length >= 12 && tag(base, "RIFF") && tag(base + 8, "RMID")) {
        std::size_t pos = 12;
        bool found = false;
        while (pos + 8 <= length) {
            const std::size_t size = le32(base + pos + 4);
            const std::size_t body = pos + 8;
            if (tag(base + pos, "data")) {
                base += body;
                length = std::min(size, length - body);
                found = true;
                break;
            }
            if (size > length - body) break;
            pos = body + size + (size & 1);
        }
        if (!found) bad("The MIDI file is damaged");
    }
    if (length < 14 || !tag(base, "MThd")) bad("This is not a MIDI file");

    const std::size_t headerLength = be32(base + 4);
    if (headerLength < 6 || headerLength > length - 8) bad("The MIDI file is damaged");
    const unsigned format = be16(base + 8);
    const unsigned declared = be16(base + 10);
    const unsigned division = be16(base + 12);
    if (format > 1) bad("Only MIDI format 0 and 1 files are supported");
    if (division == 0) bad("The MIDI file is damaged");

    Sequence seq;
    double ticksPerSecond = 0;  // SMPTE only
    if (division & 0x8000) {
        const int fps = -static_cast<std::int8_t>(division >> 8);
        const int perFrame = static_cast<int>(division & 0xFF);
        if ((fps != 24 && fps != 25 && fps != 29 && fps != 30) || perFrame == 0) {
            bad("The MIDI file is damaged");
        }
        seq.smpte_ = true;
        seq.resolution_ = perFrame;
        ticksPerSecond = (fps == 29 ? 29.97 : fps) * perFrame;
    } else {
        seq.resolution_ = static_cast<int>(division);
    }

    std::vector<RawEvent> raw;
    std::vector<Tempo> tempos;
    std::uint64_t endTick = 0;
    std::size_t pos = 8 + headerLength;
    while (pos + 8 <= length && seq.tracks_ < static_cast<int>(declared)) {
        const std::size_t size = std::min<std::size_t>(be32(base + pos + 4), length - pos - 8);
        const std::uint8_t* body = base + pos + 8;
        if (tag(base + pos, "MTrk")) {
            endTick = std::max(endTick, parseTrack(body, body + size, raw, tempos));
            ++seq.tracks_;
        }
        pos += 8 + size;
    }
    if (seq.tracks_ == 0) bad("The MIDI file has no tracks");

    // Tracks were appended one after another, so a stable sort keeps each track's own order
    // for events that share a tick.
    std::stable_sort(raw.begin(), raw.end(),
                     [](const RawEvent& x, const RawEvent& y) { return x.tick < y.tick; });
    std::stable_sort(tempos.begin(), tempos.end(),
                     [](const Tempo& x, const Tempo& y) { return x.tick < y.tick; });

    double micros = 0;
    std::uint64_t lastTick = 0;
    double tempo = 500000;  // 120 beats a minute until the file says otherwise
    std::size_t nextTempo = 0;
    auto timeOf = [&](std::uint64_t tick) {
        if (seq.smpte_) return static_cast<double>(tick) * 1e6 / ticksPerSecond;
        while (nextTempo < tempos.size() && tempos[nextTempo].tick <= tick) {
            micros += static_cast<double>(tempos[nextTempo].tick - lastTick) * tempo / seq.resolution_;
            lastTick = tempos[nextTempo].tick;
            tempo = tempos[nextTempo].micros;
            ++nextTempo;
        }
        return micros + static_cast<double>(tick - lastTick) * tempo / seq.resolution_;
    };

    seq.events_.reserve(raw.size());
    for (const RawEvent& e : raw) {
        const double t = timeOf(e.tick);
        if (!(t < kMaxMicros)) bad("The MIDI file is damaged");
        seq.events_.push_back({static_cast<std::int64_t>(t), e.status, e.a, e.b});
    }
    const double total = timeOf(endTick);
    if (!(total < kMaxMicros)) bad("The MIDI file is damaged");
    seq.duration_ = static_cast<std::int64_t>(total);
    return seq;
}

Sequence Sequence::load(const std::filesystem::path& file) {
    const std::string name = file.filename().string();
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open " + name);
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) throw std::runtime_error("Cannot read " + name);
    if (size > kMaxFileBytes) throw std::runtime_error(name + ": the MIDI file is too large");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (static_cast<std::size_t>(in.gcount()) != bytes.size()) {
        throw std::runtime_error("Cannot read " + name);
    }
    try {
        return parse(bytes);
    } catch (const std::runtime_error& e) {
        throw std::runtime_error(name + ": " + e.what());
    }
}

std::string Sequence::describe() const {
    return "MIDI  " + std::to_string(tracks_) + (tracks_ == 1 ? " track  " : " tracks  ") +
           std::to_string(resolution_) + (smpte_ ? " ticks per frame" : " ticks per beat");
}

// ---- the synthesiser ----------------------------------------------------------------------

namespace {

constexpr int kVoices = 48;
constexpr int kChannels = 16;
constexpr int kDrumChannel = 9;
constexpr int kBlock = 64;  // frames between control-rate updates
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr float kSilent = 1e-4f;
constexpr float kVoiceScale = 0.3f;

// A sine by table and interpolation; the oscillators call it several times per sample.
class SineTable {
public:
    SineTable() {
        for (std::size_t i = 0; i < table_.size(); ++i) {
            table_[i] = std::sin(kTwoPi * static_cast<float>(i) / kSize);
        }
    }
    // `cycles` is a phase in turns and may be any finite value.
    float at(float cycles) const {
        cycles -= std::floor(cycles);
        const float p = cycles * kSize;
        const std::size_t i = static_cast<std::size_t>(p);
        const float f = p - static_cast<float>(i);
        return table_[i] + (table_[i + 1] - table_[i]) * f;
    }

private:
    static constexpr int kSize = 4096;
    std::array<float, kSize + 2> table_{};  // two spare entries for rounding at the wrap
};

const SineTable& sine() {
    static const SineTable table;
    return table;
}

// One voice's character: a carrier, a modulator at `ratio` times its frequency whose index
// glides from idx0 to idx1, and an amplitude envelope. Times are in seconds.
struct Timbre {
    float ratio = 1, idx0 = 1, idx1 = 1, idxTime = 0.1f;
    float attack = 0.005f, decay = 0.1f, sustain = 1, release = 0.1f;
    float detune = 0;   // cents; a second carrier is mixed in when nonzero
    float lp = 12;      // low-pass cutoff in multiples of the fundamental
    float vibrato = 0;  // cents
    float tremolo = 0;  // 0..1
    float breath = 0;   // noise mixed in
    float gain = 1;
};

Timbre timbreFor(int program) {
    Timbre t;
    switch (program >> 3) {
        case 0:  // piano
            t = {1, 2.4f, 0.35f, 0.35f, 0.002f, 1.8f, 0, 0.22f, 2.5f, 14};
            if (program == 4 || program == 5) {
                t.idx0 = 1.3f; t.idx1 = 0.3f; t.idxTime = 0.6f; t.decay = 2.5f;
            }
            if (program == 6 || program == 7) { t.idx0 = 3.5f; t.idx1 = 1.5f; t.decay = 0.7f; }
            break;
        case 1: {  // chromatic percussion: celesta .. dulcimer
            struct Mallet { float ratio, idx0, idx1, idxTime, decay, tremolo; };
            static const Mallet mallets[8] = {
                {4, 0.8f, 0.05f, 0.5f, 1.4f, 0},  {5, 0.7f, 0.05f, 0.3f, 1.0f, 0},
                {3, 0.6f, 0.05f, 0.4f, 1.0f, 0},  {4, 0.9f, 0.05f, 0.8f, 2.2f, 0.25f},
                {3.9f, 0.8f, 0, 0.15f, 0.5f, 0},  {3, 1.0f, 0, 0.08f, 0.3f, 0},
                {3.5f, 2.0f, 0.8f, 1.5f, 3.0f, 0}, {2, 1.5f, 0.3f, 0.3f, 1.2f, 0}};
            const Mallet& m = mallets[program & 7];
            t = {m.ratio, m.idx0, m.idx1, m.idxTime, 0.001f, m.decay, 0, 0.3f, 0, 10, 0, m.tremolo};
            break;
        }
        case 2:  // organ
            t = {2, 0.7f, 0.7f, 1, 0.012f, 0.1f, 1, 0.06f, 6, 12};
            if (program >= 20) { t.ratio = 1; t.idx0 = t.idx1 = 1.0f; t.vibrato = 4; }
            break;
        case 3:  // guitar
            t = {1, 2.2f, 0.25f, 0.22f, 0.002f, 0.9f, 0, 0.12f, 0, 9};
            if (program == 24 || program == 25) t.idx0 = 1.6f;
            if (program >= 29) { t.idx0 = 3; t.idx1 = 1.8f; t.decay = 3; t.sustain = 0.5f; }
            break;
        case 4:  // bass
            t = {1, 1.6f, 0.2f, 0.15f, 0.003f, 0.55f, 0.2f, 0.1f, 0, 5};
            if (program >= 38) { t.idx0 = 2.5f; t.idx1 = 1; t.idxTime = 0.2f; t.decay = 1; t.sustain = 0.6f; }
            break;
        case 5:  // strings
            t = {1, 0.6f, 1.1f, 0.3f, 0.08f, 0.1f, 1, 0.25f, 9, 8, 6};
            if (program == 45 || program == 46) {  // pizzicato and harp pluck instead of bow
                t = {1, 1.5f, 0.1f, 0.2f, 0.002f, program == 46 ? 1.8f : 0.35f, 0, 0.15f};
            }
            if (program == 47) t = {1, 1, 0.2f, 0.3f, 0.002f, 0.9f, 0, 0.2f, 0, 3};
            break;
        case 6:  // ensemble
            t = {1, 0.5f, 0.9f, 0.4f, 0.18f, 0.1f, 1, 0.4f, 12, 6, 5};
            if (program >= 52 && program <= 54) { t.idx0 = 0.4f; t.idx1 = 0.5f; t.lp = 4; }
            if (program == 55) t = {1, 2.5f, 1, 0.3f, 0.01f, 0.5f, 0.2f, 0.2f, 3, 10};
            break;
        case 7:  // brass: the index swells in, as a player's lips open
            t = {1, 0.6f, 2.6f, 0.09f, 0.035f, 0.1f, 0.85f, 0.12f, 3, 10, 4};
            break;
        case 8:  // reed: a 1:2 ratio gives the odd harmonics of a clarinet
            t = {2, 1.3f, 1.0f, 0.1f, 0.04f, 0.1f, 0.9f, 0.08f, 0, 8, 4, 0, 0.02f};
            if (program >= 64 && program <= 67) { t.ratio = 1; t.idx0 = t.idx1 = 1.6f; }
            break;
        case 9:  // pipe
            t = {1, 0.25f, 0.4f, 0.1f, 0.06f, 0.1f, 1, 0.1f, 0, 5, 5, 0, 0.05f};
            break;
        case 10:  // lead
            t = {1, 2.0f, 1.5f, 0.2f, 0.01f, 0.1f, 0.8f, 0.1f, 7, 10, 3};
            if (program == 80) { t.ratio = 2; t.idx0 = t.idx1 = 1.2f; }
            if (program == 81) t.idx0 = t.idx1 = 2.4f;
            break;
        case 11:  // pad
            t = {1, 0.5f, 0.9f, 0.8f, 0.35f, 0.2f, 1, 0.7f, 11, 5};
            if (program == 89) { t.idx0 = 0.4f; t.idx1 = 0.6f; t.detune = 9; }
            break;
        case 12:  // synth effects, kept gentle
            t = {2.01f, 1.0f, 0.4f, 1.5f, 0.5f, 0.2f, 1, 1.0f, 14, 5, 0, 0.15f, 0, 0.8f};
            break;
        case 13:  // ethnic: plucked
            t = {1, 2.8f, 0.3f, 0.15f, 0.002f, 0.8f, 0, 0.12f, 0, 9};
            break;
        case 14:  // percussive
            t = {1.4f, 1.5f, 0.1f, 0.2f, 0.001f, 0.5f, 0, 0.15f, 0, 10};
            break;
        default:  // sound effects
            t = {1.5f, 0.5f, 0.5f, 0.5f, 0.2f, 0.2f, 1, 0.5f, 6, 4, 0, 0, 0.2f, 0.6f};
            break;
    }
    return t;
}

struct DrumSpec {
    float f0, f1, drop;      // the tone starts at f0 Hz and settles to f1 over `drop` seconds
    float toneTau, toneAmt;  // decay time constant and level
    float noiseAmt, noiseTau;
    float hp;                // brightness of the noise: larger leaves only the highs
};

DrumSpec drumFor(int key) {
    switch (key) {
        case 35: case 36: return {160, 48, 0.05f, 0.28f, 1.0f, 0.08f, 0.01f, 0.3f};
        case 37: return {800, 700, 0.01f, 0.03f, 0.6f, 0.3f, 0.02f, 0.3f};
        case 38: case 40: return {240, 180, 0.03f, 0.12f, 0.5f, 0.8f, 0.16f, 0.15f};
        case 39: return {0, 0, 1, 0.01f, 0, 1.0f, 0.12f, 0.2f};
        case 41: return {144, 80, 0.06f, 0.3f, 1, 0.05f, 0.02f, 0.3f};
        case 43: return {180, 100, 0.06f, 0.3f, 1, 0.05f, 0.02f, 0.3f};
        case 45: return {216, 120, 0.06f, 0.3f, 1, 0.05f, 0.02f, 0.3f};
        case 47: return {270, 150, 0.06f, 0.3f, 1, 0.05f, 0.02f, 0.3f};
        case 48: return {315, 175, 0.06f, 0.3f, 1, 0.05f, 0.02f, 0.3f};
        case 50: return {360, 200, 0.06f, 0.3f, 1, 0.05f, 0.02f, 0.3f};
        case 42: case 44: return {0, 0, 1, 0.01f, 0, 1.0f, 0.045f, 0.5f};
        case 46: return {0, 0, 1, 0.01f, 0, 1.0f, 0.35f, 0.5f};
        case 49: case 52: case 55: case 57: return {0, 0, 1, 0.01f, 0, 0.9f, 1.2f, 0.4f};
        case 51: case 59: return {3300, 3300, 1, 0.4f, 0.15f, 0.5f, 0.5f, 0.45f};
        case 53: return {2800, 2800, 1, 0.6f, 0.3f, 0.3f, 0.3f, 0.45f};
        case 54: return {0, 0, 1, 0.01f, 0, 0.8f, 0.1f, 0.5f};
        case 56: return {560, 540, 0.02f, 0.25f, 0.6f, 0, 0.01f, 0.3f};
        case 75: return {2500, 2500, 1, 0.05f, 0.7f, 0, 0.01f, 0.3f};
        case 76: return {1100, 1100, 1, 0.06f, 0.7f, 0, 0.01f, 0.3f};
        case 77: return {800, 800, 1, 0.06f, 0.7f, 0, 0.01f, 0.3f};
        default: return {0, 0, 1, 0.01f, 0, 0.5f, 0.05f, 0.3f};
    }
}

struct ChannelState {
    int program = 0;
    int volume = 100, expression = 127, pan = 64;
    bool sustain = false;
    float bend = 0;       // -1..1
    float bendRange = 2;  // semitones
    int rpnMsb = 127, rpnLsb = 127;
};

enum class Stage { Attack, Decay, Release };

struct Voice {
    bool active = false, released = false, held = false, drum = false;
    int channel = 0, key = 0;
    std::uint64_t serial = 0;
    std::int64_t age = 0;  // samples since the note began

    Stage stage = Stage::Attack;
    float env = 0, attackInc = 0, decayCoef = 0, sustain = 0, releaseCoef = 0;
    float amp = 0;
    float gainL = 0, gainR = 0;  // as last applied, so changes ramp instead of stepping

    // Pitched voices.
    Timbre timbre;
    float freq = 0, idx = 0, idxTarget = 0, idxCoef = 0, detuneRatio = 1;
    float phaseC = 0, phaseM = 0, phaseC2 = 0, lfo = 0, lpState = 0, lpCoef = 0;

    // Drums.
    DrumSpec drumSpec{};
    float toneF = 0, toneEnv = 0, toneCoef = 0, noiseEnv = 0, noiseCoef = 0, hpState = 0;
};

// The per-sample multiplier that decays by a factor of e every `seconds`.
float coefFor(float seconds, int rate) {
    return std::exp(-1.0f / (std::max(seconds, 1e-4f) * static_cast<float>(rate)));
}

// A soft clip that is nearly linear for small signals and never exceeds 1.
float softLimit(float x) {
    if (x >= 3) return 1;
    if (x <= -3) return -1;
    return x * (27 + x * x) / (27 + 9 * x * x);
}

}  // namespace

struct Synth::Impl {
    int rate;
    std::array<Voice, kVoices> voices;
    std::array<ChannelState, kChannels> channels;
    std::uint64_t serial = 0;
    std::uint32_t noiseState = 0x12345678u;
    std::array<float, kBlock> mixL{}, mixR{};

    explicit Impl(int sampleRate) : rate(sampleRate) { reset(); }

    ChannelState& channel(int ch) { return channels[static_cast<std::size_t>(ch)]; }

    float noise() {
        noiseState ^= noiseState << 13;
        noiseState ^= noiseState >> 17;
        noiseState ^= noiseState << 5;
        return static_cast<float>(noiseState) * (2.0f / 4294967296.0f) - 1.0f;
    }

    void reset() {
        for (Voice& v : voices) v.active = false;
        for (ChannelState& c : channels) c = ChannelState{};
        noiseState = 0x12345678u;
        serial = 0;
    }

    // Square law for volume and expression, as General MIDI asks.
    static float channelGain(const ChannelState& c) {
        const float v = static_cast<float>(c.volume) / 127, e = static_cast<float>(c.expression) / 127;
        return v * v * e * e;
    }

    // Equal power, scaled so the centre is unity.
    static void pan(const ChannelState& c, float& left, float& right) {
        const float angle = static_cast<float>(c.pan) / 127 * (kTwoPi / 4);
        left = std::sqrt(2.0f) * std::cos(angle);
        right = std::sqrt(2.0f) * std::sin(angle);
    }

    Voice& allocate() {
        Voice* victim = &voices[0];
        float worst = 1e9f;
        for (Voice& v : voices) {
            if (!v.active) return v;
            // The quietest voice, preferring ones already released, costs the least click.
            const float score = v.env * v.amp * (v.released ? 0.1f : 1.0f);
            if (score < worst) {
                worst = score;
                victim = &v;
            }
        }
        return *victim;
    }

    void release(Voice& v, float seconds) {
        v.released = true;
        v.held = false;
        v.stage = Stage::Release;
        v.releaseCoef = coefFor(seconds, rate);
    }

    void releaseNote(Voice& v) { release(v, v.drum ? 0.02f : v.timbre.release); }

    void noteOn(int ch, int key, int velocity) {
        const float vel = static_cast<float>(velocity) / 127;
        const bool drum = ch == kDrumChannel;
        if (drum) {
            if (key < 35 || key > 81) return;
            if (key == 42 || key == 44) {  // a closed hat chokes an open one
                for (Voice& o : voices) {
                    if (o.active && o.drum && o.channel == ch && o.key == 46) release(o, 0.02f);
                }
            }
        }
        Voice& v = allocate();
        v = Voice{};
        v.active = true;
        v.drum = drum;
        v.channel = ch;
        v.key = key;
        v.serial = ++serial;
        v.env = 0;

        if (drum) {
            const DrumSpec d = drumFor(key);
            v.drumSpec = d;
            v.amp = kVoiceScale * 1.6f * std::pow(vel, 1.4f);
            v.toneF = d.f0;
            v.toneEnv = d.toneAmt;
            v.toneCoef = coefFor(d.toneTau, rate);
            v.noiseEnv = d.noiseAmt;
            v.noiseCoef = coefFor(d.noiseTau, rate);
            v.env = 1;
            v.stage = Stage::Decay;
            return;
        }

        const Timbre t = timbreFor(channel(ch).program);
        v.timbre = t;
        v.freq = 440.0f * std::exp2((static_cast<float>(key) - 69.0f) / 12.0f);
        v.amp = kVoiceScale * t.gain * std::pow(vel, 1.4f);
        // Harder notes are brighter. The index is also capped so the modulation sidebands stay
        // below the Nyquist frequency instead of folding back as harshness.
        const float cap = std::max(0.0f, 0.22f * static_cast<float>(rate) / (v.freq * t.ratio) - 1.0f);
        const float bright = 0.55f + 0.65f * vel;
        v.idx = std::min(t.idx0 * bright, cap);
        v.idxTarget = std::min(t.idx1 * bright, cap);
        v.idxCoef = 1.0f - coefFor(t.idxTime, rate);
        v.detuneRatio = std::exp2(t.detune / 1200.0f);
        const float cutoff = std::clamp(t.lp * v.freq, 300.0f, 0.45f * static_cast<float>(rate));
        v.lpCoef = 1.0f - std::exp(-kTwoPi * cutoff / static_cast<float>(rate));

        // Low notes of plucked instruments ring longer.
        const float ring = std::clamp(std::exp2((60.0f - static_cast<float>(key)) / 36.0f), 0.4f, 2.0f);
        v.attackInc = 1.0f / (std::max(t.attack, 0.002f) * static_cast<float>(rate));
        v.decayCoef = coefFor(t.sustain < 1 ? t.decay * ring : t.decay, rate);
        v.sustain = t.sustain;
        v.releaseCoef = coefFor(t.release, rate);
        v.stage = Stage::Attack;
    }

    void noteOff(int ch, int key) {
        Voice* oldest = nullptr;
        for (Voice& v : voices) {
            if (v.active && !v.drum && !v.released && !v.held && v.channel == ch && v.key == key &&
                (!oldest || v.serial < oldest->serial)) {
                oldest = &v;
            }
        }
        if (!oldest) return;
        if (channel(ch).sustain) oldest->held = true;
        else releaseNote(*oldest);
    }

    void releaseHeld(int ch) {
        for (Voice& v : voices) {
            if (v.active && v.channel == ch && v.held) releaseNote(v);
        }
    }

    void releaseChannel(int ch, bool respectPedal) {
        const bool pedal = channel(ch).sustain;
        for (Voice& v : voices) {
            if (!v.active || v.channel != ch || v.released) continue;
            if (respectPedal && pedal && !v.drum) v.held = true;
            else releaseNote(v);
        }
    }

    void soundOff(int ch) {
        for (Voice& v : voices) {
            if (v.active && v.channel == ch) release(v, 0.008f);
        }
    }

    void control(int ch, int number, int value) {
        ChannelState& c = channel(ch);
        switch (number) {
            case 6:
                if (c.rpnMsb == 0 && c.rpnLsb == 0) c.bendRange = static_cast<float>(std::min(value, 24));
                break;
            case 7: c.volume = value; break;
            case 10: c.pan = value; break;
            case 11: c.expression = value; break;
            case 64:
                if (c.sustain && value < 64) releaseHeld(ch);
                c.sustain = value >= 64;
                break;
            case 98: case 99: c.rpnMsb = c.rpnLsb = 127; break;  // NRPNs are not ours
            case 100: c.rpnLsb = value; break;
            case 101: c.rpnMsb = value; break;
            case 120: soundOff(ch); break;
            case 121:  // reset all controllers: volume and pan stay, as in the specification
                c.expression = 127;
                c.bend = 0;
                c.rpnMsb = c.rpnLsb = 127;
                if (c.sustain) releaseHeld(ch);
                c.sustain = false;
                break;
            case 123: case 124: case 125: case 126: case 127: releaseChannel(ch, true); break;
            default: break;
        }
    }

    void send(const Event& e) {
        const int ch = e.status & 0x0F;
        switch (e.status & 0xF0) {
            case 0x80: noteOff(ch, e.a); break;
            case 0x90:
                if (e.b == 0) noteOff(ch, e.a);
                else noteOn(ch, e.a, e.b);
                break;
            case 0xB0: control(ch, e.a, e.b); break;
            case 0xC0: channel(ch).program = e.a; break;
            case 0xE0: channel(ch).bend = static_cast<float>((e.a | (e.b << 7)) - 8192) / 8192.0f; break;
            default: break;
        }
    }

    // Advances the amplitude envelope one sample; false when the voice has died away.
    static bool step(Voice& v) {
        switch (v.stage) {
            case Stage::Attack:
                v.env += v.attackInc;
                if (v.env >= 1) {
                    v.env = 1;
                    v.stage = Stage::Decay;
                }
                return true;
            case Stage::Decay:
                v.env = v.sustain + (v.env - v.sustain) * v.decayCoef;
                return v.sustain > 0 || v.env > kSilent;
            case Stage::Release:
                v.env *= v.releaseCoef;
                return v.env > kSilent;
        }
        return false;
    }

    void renderPitched(Voice& v, int n) {
        const ChannelState& cs = channel(v.channel);
        const Timbre& t = v.timbre;
        const float sr = static_cast<float>(rate);
        const SineTable& table = sine();

        v.lfo += 5.5f * static_cast<float>(n) / sr;
        v.lfo -= std::floor(v.lfo);
        float cents = 0;
        if (t.vibrato > 0) {
            const float fadeIn = std::min(1.0f, static_cast<float>(v.age) / (0.35f * sr));
            cents = t.vibrato * fadeIn * table.at(v.lfo);
        }
        const float freq = v.freq * std::exp2(cs.bend * cs.bendRange / 12.0f + cents / 1200.0f);
        const float incC = freq / sr, incM = incC * t.ratio, incC2 = incC * v.detuneRatio;
        const float tremolo = 1.0f - t.tremolo * 0.5f * (1.0f + table.at(v.lfo));

        float panL, panR;
        pan(cs, panL, panR);
        const float level = channelGain(cs) * v.amp * tremolo;
        const float stepL = (level * panL - v.gainL) / static_cast<float>(n);
        const float stepR = (level * panR - v.gainR) / static_cast<float>(n);
        const bool second = t.detune > 0;
        const float modScale = 1.0f / kTwoPi;

        for (int i = 0; i < n; ++i) {
            if (!step(v)) {
                v.active = false;
                return;
            }
            v.idx += (v.idxTarget - v.idx) * v.idxCoef;
            const float mod = table.at(v.phaseM) * v.idx * modScale;
            float s = table.at(v.phaseC + mod);
            if (second) s = 0.5f * (s + table.at(v.phaseC2 + mod));
            if (t.breath > 0) s += t.breath * noise();
            v.lpState += v.lpCoef * (s - v.lpState);
            const float out = v.lpState * v.env;
            v.gainL += stepL;
            v.gainR += stepR;
            mixL[static_cast<std::size_t>(i)] += out * v.gainL;
            mixR[static_cast<std::size_t>(i)] += out * v.gainR;
            v.phaseC += incC;
            v.phaseM += incM;
            v.phaseC2 += incC2;
            if (v.phaseC >= 1) v.phaseC -= std::floor(v.phaseC);
            if (v.phaseM >= 1) v.phaseM -= std::floor(v.phaseM);
            if (v.phaseC2 >= 1) v.phaseC2 -= std::floor(v.phaseC2);
        }
        v.age += n;
    }

    void renderDrum(Voice& v, int n) {
        const ChannelState& cs = channel(v.channel);
        const SineTable& table = sine();
        const float sr = static_cast<float>(rate);
        const DrumSpec& d = v.drumSpec;
        const float drop = coefFor(d.drop, rate);

        float panL, panR;
        pan(cs, panL, panR);
        const float level = channelGain(cs) * v.amp;
        const float stepL = (level * panL - v.gainL) / static_cast<float>(n);
        const float stepR = (level * panR - v.gainR) / static_cast<float>(n);

        for (int i = 0; i < n; ++i) {
            float fade = 1;
            if (v.released) {
                v.env *= v.releaseCoef;
                fade = v.env;
            }
            if ((v.toneEnv < kSilent && v.noiseEnv < kSilent) || fade < kSilent) {
                v.active = false;
                return;
            }
            v.toneF = d.f1 + (v.toneF - d.f1) * drop;
            v.phaseC += v.toneF / sr;
            v.phaseC -= std::floor(v.phaseC);
            float out = d.f0 > 0 ? table.at(v.phaseC) * v.toneEnv : 0.0f;
            if (d.noiseAmt > 0) {
                const float raw = noise() * v.noiseEnv;
                v.hpState += d.hp * (raw - v.hpState);  // what a low-pass leaves out is the highs
                out += raw - v.hpState;
            }
            v.toneEnv *= v.toneCoef;
            v.noiseEnv *= v.noiseCoef;
            v.gainL += stepL;
            v.gainR += stepR;
            mixL[static_cast<std::size_t>(i)] += out * fade * v.gainL;
            mixR[static_cast<std::size_t>(i)] += out * fade * v.gainR;
        }
    }

    void render(float* out, std::size_t frames) {
        while (frames > 0) {
            const int n = static_cast<int>(std::min<std::size_t>(frames, kBlock));
            std::fill(mixL.begin(), mixL.begin() + n, 0.0f);
            std::fill(mixR.begin(), mixR.begin() + n, 0.0f);
            for (Voice& v : voices) {
                if (!v.active) continue;
                if (v.drum) renderDrum(v, n);
                else renderPitched(v, n);
            }
            for (std::size_t i = 0; i < static_cast<std::size_t>(n); ++i) {
                out[2 * i] = softLimit(mixL[i]);
                out[2 * i + 1] = softLimit(mixR[i]);
            }
            out += 2 * n;
            frames -= static_cast<std::size_t>(n);
        }
    }
};

Synth::Synth(int sampleRate) : impl_(std::make_unique<Impl>(sampleRate)) {}
Synth::~Synth() = default;
void Synth::reset() { impl_->reset(); }
void Synth::send(const Event& event) { impl_->send(event); }
bool Synth::idle() const {
    return std::none_of(impl_->voices.begin(), impl_->voices.end(), [](const Voice& v) { return v.active; });
}
void Synth::releaseAll() {
    for (int ch = 0; ch < kChannels; ++ch) {
        impl_->channel(ch).sustain = false;
        impl_->releaseChannel(ch, false);
    }
}
void Synth::render(float* stereo, std::size_t frames) { impl_->render(stereo, frames); }

// ---- Renderer -----------------------------------------------------------------------------

Renderer::Renderer(std::shared_ptr<const Sequence> sequence, int sampleRate)
    : sequence_(std::move(sequence)),
      synth_(sampleRate),
      rate_(sampleRate),
      endFrame_(sequence_->duration() * sampleRate / 1'000'000),
      tailFrames_(2 * static_cast<std::int64_t>(sampleRate)) {}

void Renderer::setTail(double seconds) {
    tailFrames_ = static_cast<std::int64_t>(seconds * static_cast<double>(rate_));
}

void Renderer::seek(std::int64_t micros) {
    micros = std::clamp<std::int64_t>(micros, 0, sequence_->duration());
    synth_.reset();
    position_ = sampleOf(micros);
    ended_ = false;
    next_ = 0;
    const auto& events = sequence_->events();
    for (; next_ < events.size() && sampleOf(events[next_].micros) < position_; ++next_) {
        const Event& e = events[next_];
        const int command = e.status & 0xF0;
        if (command != 0x80 && command != 0x90) synth_.send(e);
    }
}

bool Renderer::finished() const {
    if (position_ < endFrame_) return false;
    return tailFrames_ <= 0 || position_ >= endFrame_ + tailFrames_ || (ended_ && synth_.idle());
}

std::int64_t Renderer::position() const { return std::min(position_, endFrame_) * 1'000'000 / rate_; }

std::size_t Renderer::render(std::int16_t* stereo, std::size_t frames) {
    constexpr std::size_t kChunk = 256;
    std::array<float, 2 * kChunk> buffer;
    const auto& events = sequence_->events();
    // The last quarter second of the tail fades out so a cut-off release cannot click.
    const std::int64_t fadeFrames = std::max<std::int64_t>(1, std::min(tailFrames_, rate_ / 4));
    std::size_t done = 0;

    while (done < frames && !finished()) {
        while (next_ < events.size() && sampleOf(events[next_].micros) <= position_) {
            synth_.send(events[next_]);
            if (observer_) observer_(events[next_]);
            ++next_;
        }
        if (!ended_ && position_ >= endFrame_) {
            ended_ = true;
            synth_.releaseAll();
        }

        std::int64_t limit = static_cast<std::int64_t>(std::min(frames - done, kChunk));
        if (next_ < events.size()) limit = std::min(limit, sampleOf(events[next_].micros) - position_);
        limit = std::min(limit, (ended_ ? endFrame_ + tailFrames_ : endFrame_) - position_);
        if (limit <= 0) limit = 1;

        synth_.render(buffer.data(), static_cast<std::size_t>(limit));
        for (std::int64_t i = 0; i < limit; ++i) {
            float gain = 32000.0f;
            const std::int64_t left = endFrame_ + tailFrames_ - (position_ + i);
            if (ended_ && left < fadeFrames) {
                gain *= static_cast<float>(left) / static_cast<float>(fadeFrames);
            }
            const std::size_t o = (done + static_cast<std::size_t>(i)) * 2;
            const std::size_t b = static_cast<std::size_t>(i) * 2;
            stereo[o] = static_cast<std::int16_t>(std::lrint(buffer[b] * gain));
            stereo[o + 1] = static_cast<std::int16_t>(std::lrint(buffer[b + 1] * gain));
        }
        position_ += limit;
        done += static_cast<std::size_t>(limit);
    }
    return done;
}

std::vector<std::int16_t> renderOffline(const Sequence& sequence, int sampleRate) {
    Renderer renderer(std::make_shared<const Sequence>(sequence), sampleRate);
    std::vector<std::int16_t> out;
    std::array<std::int16_t, 2 * 4096> block;
    for (;;) {
        const std::size_t n = renderer.render(block.data(), 4096);
        if (n == 0) break;
        out.insert(out.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(2 * n));
    }
    return out;
}

}  // namespace media::midi
