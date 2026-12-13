// Checks for the media engine: kinds and labels, the PCM readers (a tone in every supported
// encoding), the MIDI parser and synthesiser, the chime, and the player's transport. The
// player tests run without a sound device (COFFEEOS_NO_AUDIO), against the clock.
#include <unistd.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <numbers>
#include <thread>

#include "check.h"
#include "../src/media/media.h"
#include "../src/media/midi.h"
#include "../src/media/pcm.h"

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using Clock = std::chrono::steady_clock;

namespace {

// ---- small helpers -------------------------------------------------------------------------

fs::path workDir() {
    static const fs::path dir =
        fs::temp_directory_path() / ("coffeeos-media-test-" + std::to_string(::getpid()));
    fs::create_directories(dir);
    return dir;
}

fs::path write(const std::string& name, const Bytes& bytes) {
    const fs::path path = workDir() / name;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return path;
}

void put16(Bytes& b, unsigned v, bool big) {
    if (big) { b.push_back(static_cast<std::uint8_t>(v >> 8)); b.push_back(static_cast<std::uint8_t>(v)); }
    else { b.push_back(static_cast<std::uint8_t>(v)); b.push_back(static_cast<std::uint8_t>(v >> 8)); }
}
void put32(Bytes& b, std::uint32_t v, bool big) {
    if (big) { put16(b, v >> 16, true); put16(b, v & 0xFFFF, true); }
    else { put16(b, v & 0xFFFF, false); put16(b, v >> 16, false); }
}
void putTag(Bytes& b, const char* tag) { b.insert(b.end(), tag, tag + 4); }

template <class F>
void throwsRuntime(const std::string& label, F f) {
    try {
        f();
        check::fail(label + ": did not throw");
    } catch (const std::runtime_error&) {
        check::eq(label + " throws runtime_error", true, true);
    } catch (...) {
        check::fail(label + ": threw something other than runtime_error");
    }
}

bool waitFor(const std::function<bool()>& done, int millis) {
    const auto limit = Clock::now() + std::chrono::milliseconds(millis);
    while (Clock::now() < limit) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// ---- encoders for the test tone ------------------------------------------------------------

enum class Enc { U8, S8, S16, S24, S32, F32, F64, ULaw, ALaw };

std::uint8_t toULaw(int pcm) {
    const int bias = 0x84, clip = 32635;
    const int sign = (pcm >> 8) & 0x80;
    if (sign) pcm = -pcm;
    pcm = std::min(pcm, clip) + bias;
    int exponent = 7;
    for (int mask = 0x4000; (pcm & mask) == 0 && exponent > 0; mask >>= 1) --exponent;
    const int mantissa = (pcm >> (exponent + 3)) & 0x0F;
    return static_cast<std::uint8_t>(~(sign | (exponent << 4) | mantissa));
}

std::uint8_t toALaw(int pcm) {
    static const int ends[8] = {0x1F, 0x3F, 0x7F, 0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF};
    pcm >>= 3;
    int mask = 0xD5;
    if (pcm < 0) { mask = 0x55; pcm = -pcm - 1; }
    int segment = 0;
    while (segment < 8 && pcm > ends[segment]) ++segment;
    if (segment >= 8) return static_cast<std::uint8_t>(0x7F ^ mask);
    int value = segment << 4;
    value |= segment < 2 ? (pcm >> 1) & 0x0F : (pcm >> segment) & 0x0F;
    return static_cast<std::uint8_t>(value ^ mask);
}

int sampleBytes(Enc e) {
    switch (e) {
        case Enc::U8: case Enc::S8: case Enc::ULaw: case Enc::ALaw: return 1;
        case Enc::S16: return 2;
        case Enc::S24: return 3;
        case Enc::S32: case Enc::F32: return 4;
        case Enc::F64: return 8;
    }
    return 0;
}

void putSample(Bytes& b, Enc e, bool big, double x) {
    auto integer = [&](std::int64_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            const int shift = 8 * (big ? bytes - 1 - i : i);
            b.push_back(static_cast<std::uint8_t>((v >> shift) & 0xFF));
        }
    };
    switch (e) {
        case Enc::U8: b.push_back(static_cast<std::uint8_t>(std::lround(x * 127) + 128)); break;
        case Enc::S8: integer(std::lround(x * 127), 1); break;
        case Enc::S16: integer(std::lround(x * 32767), 2); break;
        case Enc::S24: integer(std::lround(x * 8388607), 3); break;
        case Enc::S32: integer(std::llround(x * 2147483647.0), 4); break;
        case Enc::F32: integer(std::bit_cast<std::uint32_t>(static_cast<float>(x)), 4); break;
        case Enc::F64: integer(static_cast<std::int64_t>(std::bit_cast<std::uint64_t>(x)), 8); break;
        case Enc::ULaw: b.push_back(toULaw(static_cast<int>(std::lround(x * 32767)))); break;
        case Enc::ALaw: b.push_back(toALaw(static_cast<int>(std::lround(x * 32767)))); break;
    }
}

// A 440 Hz tone: half scale on the left, quarter scale on the right when stereo.
double tone(int channel, int frame, int rate) {
    return (channel == 0 ? 0.5 : 0.25) * std::sin(2 * std::numbers::pi * 440.0 * frame / rate);
}

Bytes samples(Enc e, bool big, int channels, int rate, int frames) {
    Bytes data;
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < channels; ++c) putSample(data, e, big, tone(c, i, rate));
    }
    return data;
}

// ---- file writers --------------------------------------------------------------------------

struct WavOptions {
    bool extensible = false;
    std::uint32_t dataSize = 0;  // 0: the true size
    bool trailer = false;        // a LIST chunk after the data
};

Bytes wavFile(unsigned tag, Enc e, int channels, int rate, int frames, WavOptions o = {}) {
    const Bytes data = samples(e, false, channels, rate, frames);
    const int bytes = sampleBytes(e);
    Bytes fmt;
    put16(fmt, o.extensible ? 0xFFFE : tag, false);
    put16(fmt, static_cast<unsigned>(channels), false);
    put32(fmt, static_cast<std::uint32_t>(rate), false);
    put32(fmt, static_cast<std::uint32_t>(rate * channels * bytes), false);
    put16(fmt, static_cast<unsigned>(channels * bytes), false);
    put16(fmt, static_cast<unsigned>(bytes * 8), false);
    if (o.extensible) {
        put16(fmt, 22, false);
        put16(fmt, static_cast<unsigned>(bytes * 8), false);
        put32(fmt, 3, false);
        put16(fmt, tag, false);  // the GUID begins with the format tag
        const std::uint8_t rest[14] = {0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71};
        fmt.insert(fmt.end(), rest, rest + 14);
    }
    Bytes out;
    putTag(out, "RIFF");
    put32(out, 0, false);  // real writers patch this; the reader must not depend on it
    putTag(out, "WAVE");
    putTag(out, "fmt ");
    put32(out, static_cast<std::uint32_t>(fmt.size()), false);
    out.insert(out.end(), fmt.begin(), fmt.end());
    putTag(out, "data");
    put32(out, o.dataSize ? o.dataSize : static_cast<std::uint32_t>(data.size()), false);
    out.insert(out.end(), data.begin(), data.end());
    if (o.trailer) {
        putTag(out, "LIST");
        put32(out, 4, false);
        putTag(out, "INFO");
    }
    return out;
}

Bytes auFile(unsigned encoding, Enc e, int channels, int rate, int frames) {
    Bytes out;
    putTag(out, ".snd");
    put32(out, 24, true);
    const Bytes data = samples(e, true, channels, rate, frames);
    put32(out, static_cast<std::uint32_t>(data.size()), true);
    put32(out, encoding, true);
    put32(out, static_cast<std::uint32_t>(rate), true);
    put32(out, static_cast<std::uint32_t>(channels), true);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

// The 80-bit extended float AIFF stores its rate in, for whole-number rates.
void putExtended(Bytes& b, int rate) {
    int top = 0;
    while ((1u << (top + 1)) <= static_cast<unsigned>(rate)) ++top;
    put16(b, static_cast<unsigned>(16383 + top), true);
    const std::uint64_t mantissa = static_cast<std::uint64_t>(rate) << (63 - top);
    put32(b, static_cast<std::uint32_t>(mantissa >> 32), true);
    put32(b, static_cast<std::uint32_t>(mantissa), true);
}

// `compression` empty means plain AIFF; otherwise AIFF-C with that four-character code.
Bytes aiffFile(const std::string& compression, Enc e, int channels, int rate, int frames) {
    const bool little = compression == "sowt";
    const Bytes data = samples(e, !little, channels, rate, frames);
    Bytes comm;
    put16(comm, static_cast<unsigned>(channels), true);
    put32(comm, static_cast<std::uint32_t>(frames), true);
    put16(comm, static_cast<unsigned>(sampleBytes(e) * 8), true);
    putExtended(comm, rate);
    if (!compression.empty()) {
        comm.insert(comm.end(), compression.begin(), compression.end());
        put16(comm, 0, true);  // an empty Pascal string, padded to even length
    }
    Bytes out;
    putTag(out, "FORM");
    put32(out, 0, true);
    putTag(out, compression.empty() ? "AIFF" : "AIFC");
    if (!compression.empty()) {
        putTag(out, "FVER");
        put32(out, 4, true);
        put32(out, 0xA2805140u, true);
    }
    putTag(out, "COMM");
    put32(out, static_cast<std::uint32_t>(comm.size()), true);
    out.insert(out.end(), comm.begin(), comm.end());
    putTag(out, "SSND");
    put32(out, static_cast<std::uint32_t>(data.size() + 8), true);
    put32(out, 0, true);
    put32(out, 0, true);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

// ---- a MIDI file builder -------------------------------------------------------------------

struct Step {
    std::uint32_t tick;
    Bytes message;  // a whole event, status byte first
};

void variable(Bytes& out, std::uint32_t v) {
    std::array<std::uint8_t, 5> tmp{};
    int n = 0;
    tmp[static_cast<std::size_t>(n++)] = v & 0x7F;
    while ((v >>= 7) != 0) tmp[static_cast<std::size_t>(n++)] = static_cast<std::uint8_t>((v & 0x7F) | 0x80);
    while (n > 0) out.push_back(tmp[static_cast<std::size_t>(--n)]);
}

Bytes track(std::vector<Step> steps, bool endMarker = true) {
    std::stable_sort(steps.begin(), steps.end(),
                     [](const Step& a, const Step& b) { return a.tick < b.tick; });
    Bytes body;
    std::uint32_t now = 0;
    for (const Step& s : steps) {
        variable(body, s.tick - now);
        now = s.tick;
        body.insert(body.end(), s.message.begin(), s.message.end());
    }
    if (endMarker) {
        variable(body, 0);
        body.insert(body.end(), {0xFF, 0x2F, 0x00});
    }
    Bytes out;
    putTag(out, "MTrk");
    put32(out, static_cast<std::uint32_t>(body.size()), true);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

Bytes midiFile(unsigned format, unsigned division, const std::vector<Bytes>& tracks) {
    Bytes out;
    putTag(out, "MThd");
    put32(out, 6, true);
    put16(out, format, true);
    put16(out, static_cast<unsigned>(tracks.size()), true);
    put16(out, division, true);
    for (const Bytes& t : tracks) out.insert(out.end(), t.begin(), t.end());
    return out;
}

Step on(std::uint32_t tick, int ch, int key, int vel) {
    return {tick, {static_cast<std::uint8_t>(0x90 | ch), static_cast<std::uint8_t>(key),
                   static_cast<std::uint8_t>(vel)}};
}
Step off(std::uint32_t tick, int ch, int key) {
    return {tick, {static_cast<std::uint8_t>(0x80 | ch), static_cast<std::uint8_t>(key), 0}};
}
Step cc(std::uint32_t tick, int ch, int number, int value) {
    return {tick, {static_cast<std::uint8_t>(0xB0 | ch), static_cast<std::uint8_t>(number),
                   static_cast<std::uint8_t>(value)}};
}
Step program(std::uint32_t tick, int ch, int p) {
    return {tick, {static_cast<std::uint8_t>(0xC0 | ch), static_cast<std::uint8_t>(p)}};
}
Step tempo(std::uint32_t tick, std::uint32_t micros) {
    return {tick, {0xFF, 0x51, 0x03, static_cast<std::uint8_t>(micros >> 16),
                   static_cast<std::uint8_t>(micros >> 8), static_cast<std::uint8_t>(micros)}};
}

// ---- measuring -----------------------------------------------------------------------------

struct Measure {
    std::uint64_t frames = 0;
    std::vector<double> rms;
};

Measure readAll(const fs::path& file, std::size_t block = 1000) {
    auto reader = media::pcm::Reader::open(file);
    const int channels = reader->info().channels;
    Measure m;
    m.rms.assign(static_cast<std::size_t>(channels), 0.0);
    std::vector<std::int16_t> buffer(block * static_cast<std::size_t>(channels));
    for (;;) {
        const std::size_t n = reader->read(buffer.data(), block);
        if (n == 0) break;
        for (std::size_t i = 0; i < n; ++i) {
            for (int c = 0; c < channels; ++c) {
                const double s = buffer[i * static_cast<std::size_t>(channels) + static_cast<std::size_t>(c)];
                m.rms[static_cast<std::size_t>(c)] += s * s;
            }
        }
        m.frames += n;
    }
    for (double& r : m.rms) r = std::sqrt(r / static_cast<double>(std::max<std::uint64_t>(1, m.frames)));
    return m;
}

constexpr int kRate = 22050;

void decodes(const std::string& label, const std::string& name, const Bytes& bytes, int channels,
             int frames = kRate) {
    const fs::path path = write(name, bytes);
    try {
        const Measure m = readAll(path);
        check::eq(label + " frames", frames, m.frames);
        bool close = m.rms.size() == static_cast<std::size_t>(channels);
        for (std::size_t c = 0; close && c < m.rms.size(); ++c) {
            const double expected = (c == 0 ? 0.5 : 0.25) / std::sqrt(2.0) * 32767.0;
            close = std::abs(m.rms[c] - expected) < expected * 0.04;
        }
        check::eq(label + " rms within 4%", true, close);
    } catch (const std::exception& e) {
        check::fail(label + ": " + e.what());
    }
}

// ---- the checks ----------------------------------------------------------------------------

void kinds() {
    using media::Kind;
    check::eq("wav is sampled", true, media::kindOf("/home/java/Music/a.wav") == Kind::Sampled);
    check::eq("aiff is sampled", true, media::kindOf("/x/a.AIFF") == Kind::Sampled);
    check::eq("mid is midi", true, media::kindOf("/x/chime.mid") == Kind::Midi);
    check::eq("mp3 needs vlc", true, media::kindOf("/x/track.mp3") == Kind::Handover);
    check::eq("mkv needs vlc", true, media::kindOf("/x/film.mkv") == Kind::Handover);
    check::eq("odt is not media", true, media::kindOf("/x/letter.odt") == Kind::Other);
    check::eq("no extension is not media", true, media::kindOf("/x/README") == Kind::Other);
    check::eq("a dot in a directory is not an extension", true,
              media::kindOf("/x.wav/README") == Kind::Other);
    check::eq("backslash paths work", true, media::kindOf("C:\\Music\\a.WAV") == Kind::Sampled);
    check::eq("wav is playable", true, media::isPlayable("/x/a.wav"));
    check::eq("mp3 is not playable", false, media::isPlayable("/x/a.mp3"));
    check::eq("mp3 is still media", true, media::isMedia("/x/a.mp3"));
    check::eq("midi label", "MIDI", media::label("/x/a.kar"));
    check::eq("mp3 label", "MP3", media::label("/x/a.mp3"));
    check::eq("no extension label", "unknown", media::label("/x/README"));
    const auto& all = media::allExtensions();
    check::eq("extensions include wav, rmi and mkv", true,
              std::count_if(all.begin(), all.end(),
                            [](const std::string& e) {
                                return e == "wav" || e == "rmi" || e == "mkv";
                            }) == 3);
    throwsRuntime("an mp3 cannot be opened", [] { media::openPlayer("/x/a.mp3"); });
    throwsRuntime("a missing wav cannot be opened", [] { media::openPlayer(workDir() / "nothing.wav"); });
}

void levels() {
    media::Levels levels(3);
    check::eq("levels channels", 3, levels.channels());
    check::eq("a levels meter has at least one bar", 1, media::Levels(0).channels());
    levels.hit(0, 0.8f);
    levels.hit(0, 0.3f);
    levels.hit(7, 1.0f);  // out of range: ignored
    levels.hold(1, 0.5f);
    auto first = levels.read(0.25f);
    check::eq("peak reads as hit", 0.8f, first[0]);
    auto second = levels.read(0.25f);
    check::eq("peak decays", true, std::abs(second[0] - 0.55f) < 1e-5f);
    check::eq("a held bar stays up", 0.5f, levels.read(0.25f)[1] );
    levels.silence();
    auto quiet = levels.read(0.1f);
    check::eq("silence clears the bars", 0.0f, quiet[0] + quiet[1] + quiet[2]);
}

void formats() {
    struct Case {
        std::string name;
        Bytes bytes;
        int channels;
    };
    std::vector<Case> cases;
    auto addWav = [&](const std::string& name, unsigned tag, Enc e, int ch, WavOptions o = {}) {
        cases.push_back({name, wavFile(tag, e, ch, kRate, kRate, o), ch});
    };
    addWav("wav-pcm8.wav", 1, Enc::U8, 2);
    addWav("wav-pcm16.wav", 1, Enc::S16, 2);
    addWav("wav-pcm16-mono.wav", 1, Enc::S16, 1);
    addWav("wav-pcm24.wav", 1, Enc::S24, 2);
    addWav("wav-pcm32.wav", 1, Enc::S32, 2);
    addWav("wav-float32.wav", 3, Enc::F32, 2);
    addWav("wav-float64.wav", 3, Enc::F64, 2);
    addWav("wav-alaw.wav", 6, Enc::ALaw, 2);
    addWav("wav-mulaw.wav", 7, Enc::ULaw, 2);
    addWav("wav-ext16.wav", 1, Enc::S16, 2, {.extensible = true});
    addWav("wav-ext-float.wav", 3, Enc::F32, 2, {.extensible = true});
    addWav("wav-trailer.wav", 1, Enc::S16, 2, {.trailer = true});

    cases.push_back({"au-mulaw.au", auFile(1, Enc::ULaw, 2, kRate, kRate), 2});
    cases.push_back({"au-alaw.au", auFile(27, Enc::ALaw, 2, kRate, kRate), 2});
    cases.push_back({"au-pcm8.au", auFile(2, Enc::S8, 2, kRate, kRate), 2});
    cases.push_back({"au-pcm16.au", auFile(3, Enc::S16, 2, kRate, kRate), 2});
    cases.push_back({"au-pcm24.snd", auFile(4, Enc::S24, 2, kRate, kRate), 2});
    cases.push_back({"au-pcm32.au", auFile(5, Enc::S32, 2, kRate, kRate), 2});
    cases.push_back({"au-float32.au", auFile(6, Enc::F32, 2, kRate, kRate), 2});
    cases.push_back({"au-float64.au", auFile(7, Enc::F64, 2, kRate, kRate), 2});

    cases.push_back({"aiff-pcm16.aiff", aiffFile("", Enc::S16, 2, kRate, kRate), 2});
    cases.push_back({"aiff-pcm8.aif", aiffFile("", Enc::S8, 2, kRate, kRate), 2});
    cases.push_back({"aiff-pcm24.aiff", aiffFile("", Enc::S24, 2, kRate, kRate), 2});
    cases.push_back({"aiff-pcm32.aiff", aiffFile("", Enc::S32, 2, kRate, kRate), 2});
    cases.push_back({"aifc-none.aifc", aiffFile("NONE", Enc::S16, 2, kRate, kRate), 2});
    cases.push_back({"aifc-twos.aifc", aiffFile("twos", Enc::S16, 2, kRate, kRate), 2});
    cases.push_back({"aifc-sowt.aifc", aiffFile("sowt", Enc::S16, 2, kRate, kRate), 2});
    cases.push_back({"aifc-fl32.aifc", aiffFile("fl32", Enc::F32, 2, kRate, kRate), 2});
    cases.push_back({"aifc-fl64.aifc", aiffFile("fl64", Enc::F64, 2, kRate, kRate), 2});
    cases.push_back({"aifc-ulaw.aifc", aiffFile("ulaw", Enc::ULaw, 2, kRate, kRate), 2});
    cases.push_back({"aifc-alaw.aifc", aiffFile("alaw", Enc::ALaw, 2, kRate, kRate), 2});

    for (const Case& c : cases) decodes(c.name, c.name, c.bytes, c.channels);

    // Recordings that claim more audio than the file holds.
    {
        WavOptions big;
        big.dataSize = 0x7FFFFFF0u;
        decodes("wav data chunk longer than the file", "long.wav",
                wavFile(1, Enc::S16, 2, kRate, kRate, big), 2);
        big.dataSize = 0xFFFFFFFFu;
        decodes("wav data size left unset", "unset.wav", wavFile(1, Enc::S16, 2, kRate, kRate, big), 2);
        Bytes au = auFile(3, Enc::S16, 2, kRate, kRate);
        au[8] = au[9] = au[10] = au[11] = 0xFF;
        decodes("au with unknown size", "unknown.au", au, 2);
        Bytes cut = wavFile(1, Enc::S16, 2, kRate, kRate);
        cut.resize(cut.size() - 2 * 4 * 1000 - 3);  // dies mid-frame
        decodes("wav cut mid-recording", "cut.wav", cut, 2, kRate - 2001);
    }

    // Streaming: a small block size and a seek land on the same samples as a straight read.
    {
        const fs::path path = write("seeking.wav", wavFile(1, Enc::S16, 2, kRate, kRate));
        auto a = media::pcm::Reader::open(path);
        std::vector<std::int16_t> whole(2 * kRate), part(2 * 100);
        check::eq("whole read", kRate, a->read(whole.data(), kRate));
        auto b = media::pcm::Reader::open(path);
        b->seekFrame(12345);
        check::eq("part read", 100, b->read(part.data(), 100));
        check::eq("seek lands on the right frame", true,
                  std::equal(part.begin(), part.end(), whole.begin() + 2 * 12345));
        b->seekFrame(kRate + 5000);
        check::eq("seeking past the end reads nothing", 0, b->read(part.data(), 100));
        check::eq("the reader says what it read", "WAVE", a->info().container);
    }
}

void describing() {
    const fs::path wav = write("describe.wav", wavFile(1, Enc::S16, 2, 44100, 4410));
    check::eq("wav describes itself", "WAVE  16-bit  44100 Hz  stereo", media::openPlayer(wav)->describe());
    const fs::path au = write("describe.au", auFile(1, Enc::ULaw, 1, 8000, 800));
    check::eq("au describes itself", "AU  8-bit  8000 Hz  mono", media::openPlayer(au)->describe());
    const fs::path aiff = write("describe.aiff", aiffFile("", Enc::S24, 2, 48000, 480));
    check::eq("aiff describes itself", "AIFF  24-bit  48000 Hz  stereo", media::openPlayer(aiff)->describe());
    const fs::path chime = write("describe.mid", media::chime());
    check::eq("midi describes itself", "MIDI  2 tracks  96 ticks per beat",
              media::openPlayer(chime)->describe());
    const fs::path smpte =
        write("smpte.mid", midiFile(0, 0xE728, {track({on(0, 0, 60, 90), off(1500, 0, 60)})}));
    check::eq("smpte midi describes itself", "MIDI  1 track  40 ticks per frame",
              media::openPlayer(smpte)->describe());
}

void damaged() {
    const Bytes wav = wavFile(1, Enc::S16, 2, kRate, 2000);
    const Bytes au = auFile(3, Enc::S16, 2, kRate, 2000);
    const Bytes aiff = aiffFile("", Enc::S16, 2, kRate, 2000);
    const Bytes chime = media::chime();

    auto opens = [](const std::string& name, const Bytes& bytes) {
        const fs::path path = write(name, bytes);
        return [path] { media::openPlayer(path); };
    };
    auto patched = [](Bytes b, std::size_t at, std::initializer_list<std::uint8_t> values) {
        std::copy(values.begin(), values.end(), b.begin() + static_cast<std::ptrdiff_t>(at));
        return b;
    };

    throwsRuntime("empty wav", opens("empty.wav", {}));
    throwsRuntime("three-byte wav", opens("tiny.wav", {'R', 'I', 'F'}));
    throwsRuntime("random bytes named wav", [&] {
        Bytes noise(4096);
        std::uint32_t x = 2463534242u;
        for (auto& b : noise) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; b = static_cast<std::uint8_t>(x); }
        media::openPlayer(write("noise.wav", noise));
    });
    check::eq("the header decides, not the extension", "AU  16-bit  22050 Hz  stereo",
              media::openPlayer(write("wrong.wav", au))->describe());
    throwsRuntime("wav cut inside the format chunk",
                  opens("cut-fmt.wav", Bytes(wav.begin(), wav.begin() + 30)));
    throwsRuntime("wav cut before any audio", opens("cut-data.wav", Bytes(wav.begin(), wav.begin() + 44)));
    throwsRuntime("wav with no data chunk", opens("nodata.wav", Bytes(wav.begin(), wav.begin() + 36)));
    throwsRuntime("wav with zero channels", opens("ch0.wav", patched(wav, 22, {0, 0})));
    throwsRuntime("wav with 65535 channels", opens("ch64k.wav", patched(wav, 22, {0xFF, 0xFF})));
    throwsRuntime("wav with a zero rate", opens("rate0.wav", patched(wav, 24, {0, 0, 0, 0})));
    throwsRuntime("wav with an absurd rate",
                  opens("ratebig.wav", patched(wav, 24, {0xFF, 0xFF, 0xFF, 0x7F})));
    throwsRuntime("wav with zero block align", opens("align0.wav", patched(wav, 32, {0, 0})));
    throwsRuntime("wav in an unsupported encoding", opens("mp3.wav", patched(wav, 20, {0x55, 0})));
    throwsRuntime("au cut inside the header", opens("cut.au", Bytes(au.begin(), au.begin() + 20)));
    throwsRuntime("au with its data offset past the end",
                  opens("offset.au", patched(au, 4, {0x7F, 0, 0, 0})));
    throwsRuntime("au with an unknown encoding", opens("enc.au", patched(au, 12, {0, 0, 0, 99})));
    throwsRuntime("au with zero channels", opens("ch0.au", patched(au, 20, {0, 0, 0, 0})));
    throwsRuntime("au with a huge channel count", opens("chbig.au", patched(au, 20, {0x7F, 0, 0, 0})));
    throwsRuntime("aiff cut inside the format chunk",
                  opens("cut.aiff", Bytes(aiff.begin(), aiff.begin() + 30)));
    throwsRuntime("aiff with no sound data", opens("nossnd.aiff", Bytes(aiff.begin(), aiff.begin() + 38)));
    throwsRuntime("aiff with an impossible rate", opens("exp.aiff", patched(aiff, 28, {0x7F, 0xFF})));
    throwsRuntime("aifc with unknown compression",
                  opens("odd.aifc",
                       patched(aiffFile("fl32", Enc::F32, 2, kRate, 100), 38, {'m', 'p', '3', ' '})));

    throwsRuntime("empty midi", opens("empty.mid", {}));
    throwsRuntime("midi with the wrong magic", opens("magic.mid", patched(chime, 0, {'X'})));
    throwsRuntime("midi cut inside the header", opens("cut.mid", Bytes(chime.begin(), chime.begin() + 10)));
    throwsRuntime("midi header only", opens("head.mid", Bytes(chime.begin(), chime.begin() + 14)));
    throwsRuntime("midi format 2", opens("fmt2.mid", patched(chime, 9, {2})));
    throwsRuntime("midi with a zero division", opens("div0.mid", patched(chime, 12, {0, 0})));
    throwsRuntime("midi data byte with no running status",
                  opens("running.mid", midiFile(0, 96, {track({{0, {0x3C, 0x40}}})})));
    throwsRuntime("midi system message inside a track",
                  opens("sys.mid", midiFile(0, 96, {track({{0, {0xF1, 0x00}}})})));

    // Cutting a file anywhere, or flipping bytes in it, must give an error or a playable file,
    // and never crash. (The address and undefined-behaviour builds are what make this bite.)
    auto survives = [](const std::string& label, const std::string& ext, const Bytes& good,
                       std::size_t mustFailBelow) {
        bool stray = false, early = false;
        const fs::path path = workDir() / ("sweep." + ext);
        auto attempt = [&](const Bytes& b, bool mustFail) {
            {
                std::ofstream out(path, std::ios::binary);
                out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
            }
            try {
                auto player = media::openPlayer(path);
                if (mustFail) early = true;
                player->seek(player->duration() / 2);
                player->describe();
            } catch (const std::runtime_error&) {
            } catch (...) {
                stray = true;
            }
        };
        for (std::size_t n = 0; n < std::min<std::size_t>(good.size(), 200); ++n) {
            attempt(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(n)), n < mustFailBelow);
        }
        std::uint32_t x = 88172645u;
        for (int i = 0; i < 300; ++i) {
            Bytes b = good;
            for (int k = 0; k < 3; ++k) {
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                b[x % std::min<std::size_t>(b.size(), 120)] = static_cast<std::uint8_t>(x >> 8);
            }
            attempt(b, false);
        }
        check::eq(label + ": only runtime_error escapes", false, stray);
        check::eq(label + ": a file cut inside its header is refused", false, early);
    };
    survives("wav sweep", "wav", wav, 48);
    survives("au sweep", "au", au, 28);
    survives("aiff sweep", "aiff", aiff, 50);
    survives("midi sweep", "mid", chime, 14);
}

void midiParsing() {
    const Bytes bytes = media::chime();
    const auto sequence = media::midi::Sequence::parse(bytes);
    check::eq("chime has two tracks", 2, sequence.tracks());
    check::eq("chime describes itself", "MIDI  2 tracks  96 ticks per beat", sequence.describe());
    check::eq("chime lasts a few seconds", true,
              sequence.duration() > 1'000'000 && sequence.duration() < 20'000'000);
    check::eq("chime is four seconds at 120 bpm", 4'000'000, sequence.duration());
    check::eq("chime has 9 + 2 notes, on and off, and 2 programs", 24, sequence.events().size());
    check::eq("chime events are in time order", true,
              std::is_sorted(sequence.events().begin(), sequence.events().end(),
                             [](const media::midi::Event& a, const media::midi::Event& b) {
                                 return a.micros < b.micros;
                             }));

    // A tempo change halves the speed from the second beat on: tick 192 is 0.5 s + 1.0 s.
    {
        const auto s = media::midi::Sequence::parse(midiFile(1, 96, {
            track({tempo(0, 500000), tempo(96, 1000000)}),
            track({on(0, 0, 60, 90), off(192, 0, 60)})}));
        check::eq("tempo map applies across tracks", 1'500'000, s.events().back().micros);
        check::eq("duration follows the tempo map", 1'500'000, s.duration());
        media::midi::Renderer r(std::make_shared<const media::midi::Sequence>(s), 44100);
        r.seek(1'200'000);
        check::eq("renderer position after a seek", 1'200'000, r.position());
    }
    // SMPTE division: 25 fps with 40 ticks per frame is 1000 ticks a second.
    {
        const auto s = media::midi::Sequence::parse(
            midiFile(0, 0xE728, {track({on(0, 0, 60, 90), off(1500, 0, 60)})}));
        check::eq("smpte time", 1'500'000, s.events().back().micros);
    }
    // Running status, sysex, meta text and aftertouch in one track.
    {
        Bytes body = {0x00, 0xC0, 0x05,                    // program change
                      0x00, 0xF0, 0x03, 0x7D, 0x01, 0xF7,  // sysex
                      0x00, 0xFF, 0x01, 0x02, 'h', 'i',    // text
                      0x00, 0x90, 0x3C, 0x40,              // note on
                      0x10, 0x3E, 0x40,                    // running status: another note on
                      0x00, 0xA0, 0x3C, 0x20,              // polyphonic aftertouch: skipped
                      0x10, 0x80, 0x3C, 0x00,              // note off
                      0x00, 0xFF, 0x2F, 0x00};
        Bytes file;
        putTag(file, "MThd");
        put32(file, 6, true);
        put16(file, 0, true);
        put16(file, 1, true);
        put16(file, 96, true);
        putTag(file, "MTrk"); put32(file, static_cast<std::uint32_t>(body.size()), true);
        file.insert(file.end(), body.begin(), body.end());
        const auto s = media::midi::Sequence::parse(file);
        check::eq("running status and sysex parse", 4, s.events().size());
        check::eq("the running-status note is a note-on", 0x90, static_cast<int>(s.events()[2].status));
        check::eq("and has its own key", 0x3E, static_cast<int>(s.events()[2].a));
    }
    // A track that is cut off keeps what it had.
    {
        Bytes cut = bytes;
        cut.resize(cut.size() - 20);
        const auto s = media::midi::Sequence::parse(cut);
        check::eq("a cut track still parses", true, s.events().size() > 10 && s.events().size() < 24);
    }
    // RIFF-wrapped .rmi.
    {
        Bytes rmi;
        putTag(rmi, "RIFF");
        put32(rmi, static_cast<std::uint32_t>(bytes.size() + 12), false);
        putTag(rmi, "RMID");
        putTag(rmi, "data");
        put32(rmi, static_cast<std::uint32_t>(bytes.size()), false);
        rmi.insert(rmi.end(), bytes.begin(), bytes.end());
        check::eq("rmi unwraps to the same music", 2, media::midi::Sequence::parse(rmi).tracks());
        check::eq("and plays from disk", "MIDI  2 tracks  96 ticks per beat",
                  media::openPlayer(write("song.rmi", rmi))->describe());
    }
    check::eq("the kar extension is midi", true, media::kindOf("x.kar") == media::Kind::Midi);
}

double peakOf(const std::vector<std::int16_t>& pcm, std::size_t from = 0, std::size_t to = std::size_t(-1)) {
    double peak = 0;
    for (std::size_t i = from; i < std::min(to, pcm.size()); ++i) {
        peak = std::max(peak, std::abs(static_cast<double>(pcm[i])));
    }
    return peak;
}

double rmsOf(const std::vector<std::int16_t>& pcm) {
    double sum = 0;
    for (std::int16_t s : pcm) sum += static_cast<double>(s) * s;
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(1, pcm.size())));
}

void synthesis() {
    using namespace media::midi;
    const auto chime = Sequence::parse(media::chime());
    const std::vector<std::int16_t> audio = renderOffline(chime);
    check::eq("the chime renders at least its length", true, audio.size() >= 2 * 44100 * 4);
    check::eq("the chime is not silent", true, rmsOf(audio) > 300);
    check::eq("the chime does not clip", true, peakOf(audio) < 32700);
    check::eq("the chime is audible at its peak", true, peakOf(audio) > 3000);
    check::eq("the tail fades to silence", true, peakOf(audio, audio.size() - 200) < 50);

    // Idle after an all-sound-off, and a held pedal keeps a note until it is lifted.
    {
        Synth synth(44100);
        std::vector<float> buffer(2 * 4096);
        synth.send({0, 0x90, 60, 100});
        synth.render(buffer.data(), 4096);
        check::eq("a note makes the synth busy", false, synth.idle());
        synth.send({0, 0xB0, 120, 0});
        synth.render(buffer.data(), 4096);
        check::eq("all sound off silences it", true, synth.idle());

        synth.send({0, 0xC0, 19, 0});  // church organ: sustains until released
        synth.send({0, 0xB0, 64, 127});
        synth.send({0, 0x90, 60, 100});
        synth.send({0, 0x80, 60, 0});
        for (int i = 0; i < 10; ++i) synth.render(buffer.data(), 4096);
        check::eq("the pedal holds a released note", false, synth.idle());
        synth.send({0, 0xB0, 64, 0});
        for (int i = 0; i < 10; ++i) synth.render(buffer.data(), 4096);
        check::eq("lifting the pedal lets it go", true, synth.idle());

        synth.send({0, 0x90, 60, 100});
        synth.send({0, 0xB0, 123, 0});
        for (int i = 0; i < 10; ++i) synth.render(buffer.data(), 4096);
        check::eq("all notes off releases the channel", true, synth.idle());

        synth.send({0, 0x99, 36, 110});  // a kick drum
        synth.render(buffer.data(), 4096);
        float peak = 0;
        for (float s : buffer) peak = std::max(peak, std::abs(s));
        check::eq("a drum makes sound", true, peak > 0.05f);
        for (int i = 0; i < 40; ++i) synth.render(buffer.data(), 4096);
        check::eq("and ends by itself", true, synth.idle());
    }

    // Pitch bend, volume and pan change the sound.
    {
        auto render = [](std::vector<Event> setup) {
            Synth synth(44100);
            for (const Event& e : setup) synth.send(e);
            synth.send({0, 0x90, 69, 100});
            std::vector<float> out(2 * 8192);
            synth.render(out.data(), 8192);
            return out;
        };
        const auto plain = render({});
        const auto bent = render({{0, 0xE0, 127, 127}});
        const auto quiet = render({{0, 0xB0, 7, 30}});
        const auto left = render({{0, 0xB0, 10, 0}});
        auto energy = [](const std::vector<float>& v, int ch) {
            double sum = 0;
            for (std::size_t i = static_cast<std::size_t>(ch); i < v.size(); i += 2) {
                sum += static_cast<double>(v[i]) * v[i];
            }
            return sum;
        };
        check::eq("pitch bend changes the waveform", true, plain != bent);
        check::eq("volume lowers the level", true, energy(quiet, 0) < energy(plain, 0) * 0.2);
        check::eq("pan hard left leaves the right silent", true,
                  energy(left, 1) < 1e-9 && energy(left, 0) > 0.01);
    }

    // Polyphony far beyond the voice count stays bounded and soft-limited.
    {
        std::vector<Step> steps;
        for (int i = 0; i < 120; ++i) steps.push_back(on(0, i % 9, 36 + i % 48, 127));
        for (int i = 0; i < 120; ++i) steps.push_back(off(96, i % 9, 36 + i % 48));
        const auto s = Sequence::parse(midiFile(0, 96, {track(steps)}));
        const auto loud = renderOffline(s);
        check::eq("a hundred notes at once do not clip", true, peakOf(loud) <= 32000);
        check::eq("and are loud", true, peakOf(loud) > 20000);
    }

    // Seeking replays programs, volumes and pans silently, so a note after the target sounds
    // as it would have in a straight play.
    {
        const auto s = std::make_shared<const Sequence>(Sequence::parse(midiFile(0, 96, {track({
            program(0, 0, 19), cc(0, 0, 7, 60), cc(0, 0, 10, 20),
            on(192, 0, 60, 100), off(288, 0, 60)})})));
        const auto full = renderOffline(*s);
        Renderer r(s, 44100);
        r.seek(1'000'000);
        std::vector<std::int16_t> part(2 * 22050);
        check::eq("rendering after a seek", 22050, r.render(part.data(), 22050));
        bool same = true;
        double left = 0, right = 0;
        for (std::size_t i = 0; i < part.size(); ++i) {
            same = same && std::abs(part[i] - full[2 * 44100 + i]) <= 2;
            (i % 2 == 0 ? left : right) += std::abs(static_cast<double>(part[i]));
        }
        check::eq("a seek sounds like playing through", true, same);
        check::eq("the replayed pan puts the note on the left", true, left > right * 2);
        check::eq("and it is not silent", true, left > 1000);

        Renderer plain(s, 44100);
        plain.seek(0);
        check::eq("seek to the start", 0, plain.position());
        plain.seek(99'000'000);
        check::eq("seeking past the end clamps", s->duration(), plain.position());
    }

    // Offline rendering of a long, dense piece: cost in multiples of real time.
    {
        std::vector<Step> steps;
        std::uint32_t x = 12345;
        auto next = [&] { x = x * 1664525u + 1013904223u; return x >> 8; };
        for (int ch = 0; ch < 16; ++ch) {
            if (ch != 9) steps.push_back(program(0, ch, static_cast<int>(next() % 120)));
            steps.push_back(cc(0, ch, 10, static_cast<int>(next() % 128)));
        }
        for (std::uint32_t tick = 0; tick < 96 * 2 * 60; tick += 24) {  // sixty seconds
            for (int n = 0; n < 4; ++n) {
                const int ch = static_cast<int>(next() % 16);
                const int key = (ch == 9 ? 35 : 36) + static_cast<int>(next() % (ch == 9 ? 30 : 48));
                steps.push_back(on(tick, ch, key, 40 + static_cast<int>(next() % 88)));
                steps.push_back(off(tick + 12 + next() % 200, ch, key));
            }
        }
        const auto dense = Sequence::parse(midiFile(1, 96, {track(steps)}));
        const auto begin = Clock::now();
        const auto pcm = renderOffline(dense);
        const double seconds = std::chrono::duration<double>(Clock::now() - begin).count();
        const double audioSeconds = static_cast<double>(pcm.size()) / 2 / 44100;
        std::cout << "info rendered " << audioSeconds << " s of dense MIDI in " << seconds << " s: "
                  << audioSeconds / seconds << " x real time\n";
        check::eq("dense piece renders", true, audioSeconds >= 60);
        check::eq("and never exceeds the limiter", true, peakOf(pcm) <= 32000);
        check::eq("and is loud", true, rmsOf(pcm) > 500);
    }
}

fs::path toneFile(const std::string& name, int seconds, int rate = 8000) {
    return write(name, wavFile(1, Enc::S16, 1, rate, rate * seconds));
}

void transport() {
    // Ported from the Java checks: a one-second 8 kHz tone.
    {
        const fs::path wav = toneFile("tone.wav", 1);
        auto player = media::openPlayer(wav);
        check::eq("tone is one second", 1'000'000, player->duration());
        check::eq("engine reports the format", true, player->describe().find("WAVE") != std::string::npos);
        check::eq("meter has one channel", 1, player->levels().channels());
        check::eq("starts at the beginning", 0, player->position());
        player->seek(500'000);
        check::eq("seek moves the position", 500'000, player->position());
        check::eq("not playing until asked", false, player->isPlaying());
        player->seek(5'000'000);
        check::eq("seek clamps to the end", 1'000'000, player->position());
        player->seek(-5);
        check::eq("seek clamps to the start", 0, player->position());
        check::eq("nothing has finished", false, player->takeFinished());
    }

    // Playing a short file to its end reports it once.
    {
        auto player = media::openPlayer(toneFile("short.wav", 1, 8000));
        player->seek(700'000);
        player->play();
        check::eq("playing", true, player->isPlaying());
        check::eq("the end arrives", true, waitFor([&] { return player->takeFinished(); }, 3000));
        sleepMs(200);
        check::eq("and only once", false, player->takeFinished());
        check::eq("then it is stopped", false, player->isPlaying());
        check::eq("at the end", 1'000'000, player->position());
        player->play();  // at the end, play begins again
        check::eq("play at the end starts over", true, player->isPlaying() && player->position() < 500'000);
        player->stop();
        check::eq("stop rewinds", 0, player->position());
        check::eq("stop is not an ending", false, player->takeFinished());
    }

    // Position follows the clock, holds on pause, and survives seeks while playing.
    {
        auto player = media::openPlayer(toneFile("long.wav", 10));
        check::eq("duration of ten seconds", 10'000'000, player->duration());
        player->play();
        sleepMs(400);
        const auto p = player->position();
        check::eq("position advances while playing", true, p > 150'000 && p < 1'500'000);
        const auto before = Clock::now();
        player->pause();
        check::eq("pause is prompt", true, Clock::now() - before < std::chrono::milliseconds(500));
        check::eq("pause stops it", false, player->isPlaying());
        const auto held = player->position();
        sleepMs(150);
        check::eq("position holds while paused", held, player->position());
        check::eq("and kept what had played", true, held >= p);
        player->play();
        sleepMs(150);
        check::eq("play resumes from there", true,
                  player->position() > held && player->position() < held + 1'200'000);
        player->seek(6'000'000);
        check::eq("seeking while playing keeps playing", true, player->isPlaying());
        sleepMs(150);
        const auto after = player->position();
        check::eq("and continues from the target", true, after >= 6'000'000 && after < 7'200'000);
        player->setVolume(0.25f);
        player->setVolume(7.0f);
        player->stop();
        check::eq("stopped", false, player->isPlaying());
        check::eq("and rewound", 0, player->position());
        auto levels = player->levels().read(0.0f);
        check::eq("meters are quiet when stopped", 0.0f, levels[0]);
    }

    // The meter follows the samples on their way out.
    {
        auto player = media::openPlayer(toneFile("meter.wav", 3));
        player->play();
        sleepMs(300);
        const float level = player->levels().read(0.0f)[0];
        player->stop();
        check::eq("the meter sees the tone", true, level > 0.3f && level <= 0.5f);
    }

    // Destroying a player that is playing returns promptly and does not hang.
    {
        const auto begin = Clock::now();
        {
            auto player = media::openPlayer(toneFile("destroy.wav", 10));
            player->play();
            sleepMs(50);
        }
        check::eq("destruction while playing is prompt", true,
                  Clock::now() - begin < std::chrono::milliseconds(1500));
    }

    // MIDI through the same player.
    {
        const fs::path file = write("chime.mid", media::chime());
        auto player = media::openPlayer(file);
        check::eq("midi duration", 4'000'000, player->duration());
        check::eq("sixteen meter bars", 16, player->levels().channels());
        player->play();
        sleepMs(300);
        const auto bars = player->levels().read(0.0f);
        check::eq("the melody channel lights its bar", true, bars[0] > 0.5f);
        check::eq("so does the drone", true, bars[1] > 0.2f);
        check::eq("and no other", 0.0f, bars[2] + bars[9]);
        check::eq("midi position advances", true,
                  player->position() > 100'000 && player->position() < 1'500'000);
        player->seek(3'600'000);
        check::eq("midi seek while playing", true, player->position() >= 3'600'000);
        check::eq("midi reaches its end", true, waitFor([&] { return player->takeFinished(); }, 3000));
        sleepMs(150);
        check::eq("once", false, player->takeFinished());
        check::eq("midi ends at its duration", 4'000'000, player->position());
        auto after = player->levels().read(0.0f);
        check::eq("the bars fall at the end", 0.0f, after[0] + after[1]);
    }
}

}  // namespace

int main() {
    setenv("COFFEEOS_NO_AUDIO", "1", 1);
    try {
        kinds();
        levels();
        formats();
        describing();
        damaged();
        midiParsing();
        synthesis();
        transport();
    } catch (const std::exception& e) {
        check::fail(std::string("unexpected exception: ") + e.what());
    }
    std::error_code ec;
    fs::remove_all(workDir(), ec);
    return check::report();
}
