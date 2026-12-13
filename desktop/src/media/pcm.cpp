#include "pcm.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace media::pcm {
namespace {

using detail::Coding;
using detail::Layout;

constexpr int kMaxChannels = 32;
constexpr std::uint32_t kMinRate = 1000;
constexpr std::uint32_t kMaxRate = 768000;
constexpr std::size_t kBlockFrames = 4096;
constexpr std::uint32_t kUnknownSize = 0xFFFFFFFFu;
// A real file has a handful of chunks; a hostile one could chain millions of empty ones.
constexpr int kMaxChunks = 1024;

[[noreturn]] void bad(const std::string& reason) { throw std::runtime_error(reason); }

std::uint32_t le16(const std::uint8_t* p) { return static_cast<std::uint32_t>(p[0] | (p[1] << 8)); }
std::uint32_t be16(const std::uint8_t* p) { return static_cast<std::uint32_t>((p[0] << 8) | p[1]); }
std::uint32_t le32(const std::uint8_t* p) { return le16(p) | (le16(p + 2) << 16); }
std::uint32_t be32(const std::uint8_t* p) { return (be16(p) << 16) | be16(p + 2); }

bool tag(const std::uint8_t* p, const char* four) { return std::memcmp(p, four, 4) == 0; }

// The file as the header parsers see it: bounds-checked reads at absolute offsets.
struct Input {
    std::ifstream& in;
    std::uint64_t size;

    bool read(std::uint64_t at, void* dst, std::size_t n) {
        if (at > size || n > size - at) return false;
        in.clear();
        in.seekg(static_cast<std::streamoff>(at));
        in.read(static_cast<char*>(dst), static_cast<std::streamsize>(n));
        return in && static_cast<std::size_t>(in.gcount()) == n;
    }
};

void checkShape(int channels, std::uint32_t rate) {
    if (channels < 1 || channels > kMaxChannels) bad("unsupported channel count");
    if (rate < kMinRate || rate > kMaxRate) bad("unsupported sample rate");
}

// Recordings often claim more data than the file holds (the writer died, or streamed to a
// pipe and never went back to patch the size), so a too-big or unknown size means "to the end".
std::uint64_t clampData(std::uint64_t offset, std::uint64_t claimed, std::uint64_t fileSize) {
    const std::uint64_t available = offset >= fileSize ? 0 : fileSize - offset;
    return std::min(claimed, available);
}

void finish(Layout& l, std::uint64_t dataBytes, int bits) {
    const std::uint64_t frameBytes = static_cast<std::uint64_t>(l.sampleBytes) * l.info.channels;
    const std::uint64_t frames = dataBytes / frameBytes;
    if (frames == 0) bad("the file contains no audio");
    l.info.frames = l.info.frames == 0 ? frames : std::min(l.info.frames, frames);
    l.info.bits = bits;
}

Coding linear(int bytes) {
    switch (bytes) {
        case 1: return Coding::S8;
        case 2: return Coding::S16;
        case 3: return Coding::S24;
        case 4: return Coding::S32;
        default: bad("unsupported sample size");
    }
}

// ---- WAV --------------------------------------------------------------------------------

Layout parseWav(Input& f) {
    std::uint8_t head[12];
    if (!f.read(0, head, sizeof head) || !tag(head + 8, "WAVE")) bad("not a WAVE file");

    Layout l;
    l.info.container = "WAVE";
    bool haveFormat = false;
    std::uint64_t pos = 12;
    for (int n = 0; n < kMaxChunks; ++n) {
        std::uint8_t ch[8];
        if (!f.read(pos, ch, sizeof ch)) break;
        const std::uint32_t size = le32(ch + 4);
        const std::uint64_t body = pos + 8;

        if (tag(ch, "fmt ")) {
            if (size < 16 || size > 4096) bad("damaged format chunk");
            std::array<std::uint8_t, 64> fmt{};
            if (!f.read(body, fmt.data(), std::min<std::size_t>(size, fmt.size()))) {
                bad("the file is truncated");
            }
            std::uint32_t format = le16(fmt.data());
            const int channels = static_cast<int>(le16(fmt.data() + 2));
            const std::uint32_t rate = le32(fmt.data() + 4);
            const std::uint32_t align = le16(fmt.data() + 12);
            if (format == 0xFFFE) {  // WAVE_FORMAT_EXTENSIBLE: the real format is in the GUID
                if (size < 40) bad("damaged format chunk");
                format = le16(fmt.data() + 24);
            }
            checkShape(channels, rate);
            if (align == 0 || align % static_cast<std::uint32_t>(channels) != 0) {
                bad("damaged format chunk");
            }
            l.info.channels = channels;
            l.info.rate = static_cast<int>(rate);
            l.sampleBytes = static_cast<int>(align) / channels;
            l.bigEndian = false;
            switch (format) {
                case 1: l.coding = l.sampleBytes == 1 ? Coding::U8 : linear(l.sampleBytes); break;
                case 3:
                    if (l.sampleBytes != 4 && l.sampleBytes != 8) bad("unsupported sample size");
                    l.coding = l.sampleBytes == 4 ? Coding::F32 : Coding::F64;
                    break;
                case 6: l.coding = Coding::ALaw; break;
                case 7: l.coding = Coding::ULaw; break;
                default: bad("unsupported WAVE encoding");
            }
            if ((format == 6 || format == 7) && l.sampleBytes != 1) bad("unsupported sample size");
            haveFormat = true;
        } else if (tag(ch, "data")) {
            if (!haveFormat) bad("the data chunk comes before the format chunk");
            l.dataOffset = body;
            const std::uint64_t bytes =
                clampData(body, size == kUnknownSize ? f.size : size, f.size);
            finish(l, bytes, l.sampleBytes * 8);
            return l;
        }
        const std::uint64_t next = body + size + (size & 1u);
        if (next > f.size) break;
        pos = next;
    }
    bad(haveFormat ? "the file contains no audio" : "the file is truncated");
}

// ---- AU ---------------------------------------------------------------------------------

Layout parseAu(Input& f) {
    std::uint8_t h[24];
    if (!f.read(0, h, sizeof h) || !tag(h, ".snd")) bad("not an AU file");
    const std::uint32_t offset = be32(h + 4), size = be32(h + 8), encoding = be32(h + 12);
    const std::uint32_t rate = be32(h + 16), channels = be32(h + 20);
    if (channels > static_cast<std::uint32_t>(kMaxChannels)) bad("unsupported channel count");
    checkShape(static_cast<int>(channels), rate);
    if (offset < 24 || offset > f.size) bad("damaged header");

    Layout l;
    l.info.container = "AU";
    l.info.channels = static_cast<int>(channels);
    l.info.rate = static_cast<int>(rate);
    l.bigEndian = true;
    l.dataOffset = offset;
    switch (encoding) {
        case 1: l.coding = Coding::ULaw; l.sampleBytes = 1; break;
        case 27: l.coding = Coding::ALaw; l.sampleBytes = 1; break;
        case 2: case 3: case 4: case 5:
            l.sampleBytes = static_cast<int>(encoding) - 1;
            l.coding = linear(l.sampleBytes);
            break;
        case 6: l.coding = Coding::F32; l.sampleBytes = 4; break;
        case 7: l.coding = Coding::F64; l.sampleBytes = 8; break;
        default: bad("unsupported AU encoding");
    }
    finish(l, clampData(offset, size == kUnknownSize ? f.size : size, f.size), l.sampleBytes * 8);
    return l;
}

// ---- AIFF / AIFC ------------------------------------------------------------------------

// The 80-bit IEEE extended number AIFF stores its sample rate in.
double extended(const std::uint8_t* p) {
    const int exponent = static_cast<int>(be16(p) & 0x7FFF);
    std::uint64_t mantissa = 0;
    for (int i = 0; i < 8; ++i) mantissa = (mantissa << 8) | p[2 + i];
    if (exponent == 0x7FFF || (be16(p) & 0x8000) != 0) bad("damaged sample rate");
    return std::ldexp(static_cast<double>(mantissa), exponent - 16383 - 63);
}

Layout parseAiff(Input& f) {
    std::uint8_t head[12];
    if (!f.read(0, head, sizeof head) || !tag(head, "FORM")) bad("not an AIFF file");
    const bool compressed = tag(head + 8, "AIFC");
    if (!compressed && !tag(head + 8, "AIFF")) bad("not an AIFF file");

    Layout l;
    l.info.container = compressed ? "AIFF-C" : "AIFF";
    l.bigEndian = true;
    bool haveComm = false, haveData = false;
    std::uint64_t dataBytes = 0, commFrames = 0;
    std::uint64_t pos = 12;
    for (int n = 0; n < kMaxChunks && !(haveComm && haveData); ++n) {
        std::uint8_t ch[8];
        if (!f.read(pos, ch, sizeof ch)) break;
        const std::uint32_t size = be32(ch + 4);
        const std::uint64_t body = pos + 8;

        if (tag(ch, "COMM")) {
            if (size < (compressed ? 22u : 18u)) bad("damaged format chunk");
            std::array<std::uint8_t, 22> c{};
            if (!f.read(body, c.data(), compressed ? 22 : 18)) bad("the file is truncated");
            const int channels = static_cast<int>(be16(c.data()));
            commFrames = be32(c.data() + 2);
            const int bits = static_cast<int>(be16(c.data() + 6));
            const double rate = extended(c.data() + 8);
            if (!(rate >= kMinRate && rate <= kMaxRate)) bad("unsupported sample rate");
            checkShape(channels, static_cast<std::uint32_t>(rate));
            l.info.channels = channels;
            l.info.rate = static_cast<int>(std::lround(rate));
            l.sampleBytes = (bits + 7) / 8;
            const std::string kind = compressed ? std::string(reinterpret_cast<char*>(&c[18]), 4)
                                                : "NONE";
            if (kind == "NONE" || kind == "twos") {
                if (bits < 1 || bits > 32) bad("unsupported sample size");
                l.coding = linear(l.sampleBytes);
            } else if (kind == "sowt") {
                if (bits < 1 || bits > 32) bad("unsupported sample size");
                l.coding = linear(l.sampleBytes);
                l.bigEndian = false;
            } else if (kind == "fl32" || kind == "FL32") {
                l.coding = Coding::F32; l.sampleBytes = 4;
            } else if (kind == "fl64" || kind == "FL64") {
                l.coding = Coding::F64; l.sampleBytes = 8;
            } else if (kind == "ulaw" || kind == "ULAW") {
                l.coding = Coding::ULaw; l.sampleBytes = 1;
            } else if (kind == "alaw" || kind == "ALAW") {
                l.coding = Coding::ALaw; l.sampleBytes = 1;
            } else {
                bad("unsupported AIFF-C compression");
            }
            haveComm = true;
        } else if (tag(ch, "SSND")) {
            std::uint8_t s[8];
            if (size < 8 || !f.read(body, s, sizeof s)) bad("damaged sound data chunk");
            const std::uint32_t skip = be32(s);
            if (skip > size - 8) bad("damaged sound data chunk");
            l.dataOffset = body + 8 + skip;
            dataBytes = clampData(l.dataOffset, size - 8 - skip, f.size);
            haveData = true;
        }
        const std::uint64_t next = body + size + (size & 1u);
        if (next > f.size) break;
        pos = next;
    }
    if (!haveComm) bad("the file is truncated");
    if (!haveData) bad("the file contains no audio");
    l.info.frames = commFrames;  // finish() keeps the smaller of this and what the data holds
    finish(l, dataBytes, l.sampleBytes * 8);
    return l;
}

// ---- sample conversion --------------------------------------------------------------------

const std::array<std::int16_t, 256>& ulawTable() {
    static const auto table = [] {
        std::array<std::int16_t, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const int u = ~i & 0xFF;
            int v = (((u & 0x0F) << 3) + 0x84) << ((u & 0x70) >> 4);
            t[static_cast<std::size_t>(i)] = static_cast<std::int16_t>((u & 0x80) ? 0x84 - v : v - 0x84);
        }
        return t;
    }();
    return table;
}

const std::array<std::int16_t, 256>& alawTable() {
    static const auto table = [] {
        std::array<std::int16_t, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const int a = i ^ 0x55;
            int v = (a & 0x0F) << 4;
            const int segment = (a & 0x70) >> 4;
            v += segment == 0 ? 8 : 0x108;
            if (segment > 1) v <<= segment - 1;
            t[static_cast<std::size_t>(i)] = static_cast<std::int16_t>((a & 0x80) ? v : -v);
        }
        return t;
    }();
    return table;
}

std::int16_t fromFloat(double x) {
    if (!(x == x)) return 0;
    return static_cast<std::int16_t>(std::lround(std::clamp(x, -1.0, 1.0) * 32767.0));
}

void convert(const Layout& l, const std::uint8_t* s, std::size_t count, std::int16_t* out) {
    const bool big = l.bigEndian;
    switch (l.coding) {
        case Coding::U8:
            for (std::size_t i = 0; i < count; ++i) out[i] = static_cast<std::int16_t>((s[i] - 128) * 256);
            break;
        case Coding::S8:
            for (std::size_t i = 0; i < count; ++i) {
                out[i] = static_cast<std::int16_t>(static_cast<std::int8_t>(s[i]) * 256);
            }
            break;
        case Coding::S16:
            for (std::size_t i = 0; i < count; ++i) {
                const std::uint8_t* p = s + 2 * i;
                out[i] = static_cast<std::int16_t>(big ? be16(p) : le16(p));
            }
            break;
        case Coding::S24:  // keep the top 16 bits
            for (std::size_t i = 0; i < count; ++i) {
                const std::uint8_t* p = s + 3 * i;
                out[i] = static_cast<std::int16_t>(big ? be16(p) : le16(p + 1));
            }
            break;
        case Coding::S32:
            for (std::size_t i = 0; i < count; ++i) {
                const std::uint8_t* p = s + 4 * i;
                out[i] = static_cast<std::int16_t>(big ? be16(p) : le16(p + 2));
            }
            break;
        case Coding::F32:
            for (std::size_t i = 0; i < count; ++i) {
                const std::uint8_t* p = s + 4 * i;
                out[i] = fromFloat(std::bit_cast<float>(big ? be32(p) : le32(p)));
            }
            break;
        case Coding::F64:
            for (std::size_t i = 0; i < count; ++i) {
                const std::uint8_t* p = s + 8 * i;
                const std::uint64_t v = big ? (static_cast<std::uint64_t>(be32(p)) << 32) | be32(p + 4)
                                            : (static_cast<std::uint64_t>(le32(p + 4)) << 32) | le32(p);
                out[i] = fromFloat(std::bit_cast<double>(v));
            }
            break;
        case Coding::ULaw: {
            const auto& t = ulawTable();
            for (std::size_t i = 0; i < count; ++i) out[i] = t[s[i]];
            break;
        }
        case Coding::ALaw: {
            const auto& t = alawTable();
            for (std::size_t i = 0; i < count; ++i) out[i] = t[s[i]];
            break;
        }
    }
}

}  // namespace

std::unique_ptr<Reader> Reader::open(const std::filesystem::path& file) {
    std::unique_ptr<Reader> reader(new Reader);
    const std::string name = file.filename().string();
    reader->in_.open(file, std::ios::binary);
    if (!reader->in_) throw std::runtime_error("Cannot open " + name);

    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) throw std::runtime_error("Cannot read " + name);

    try {
        Input input{reader->in_, size};
        std::uint8_t magic[4];
        if (!input.read(0, magic, sizeof magic)) bad("the file is too short to be audio");
        if (tag(magic, "RIFF")) reader->layout_ = parseWav(input);
        else if (tag(magic, ".snd")) reader->layout_ = parseAu(input);
        else if (tag(magic, "FORM")) reader->layout_ = parseAiff(input);
        else bad("not a WAV, AU or AIFF file");
    } catch (const std::runtime_error& e) {
        throw std::runtime_error(name + ": " + e.what());
    }
    reader->seekFrame(0);
    return reader;
}

void Reader::seekFrame(std::uint64_t frame) {
    position_ = std::min(frame, layout_.info.frames);
    const std::uint64_t frameBytes =
        static_cast<std::uint64_t>(layout_.sampleBytes) * static_cast<std::uint64_t>(layout_.info.channels);
    in_.clear();
    in_.seekg(static_cast<std::streamoff>(layout_.dataOffset + position_ * frameBytes));
}

std::size_t Reader::read(std::int16_t* out, std::size_t frames) {
    const std::size_t channels = static_cast<std::size_t>(layout_.info.channels);
    const std::size_t frameBytes = static_cast<std::size_t>(layout_.sampleBytes) * channels;
    std::size_t done = 0;
    while (done < frames && position_ < layout_.info.frames) {
        const std::size_t want = static_cast<std::size_t>(
            std::min<std::uint64_t>({frames - done, kBlockFrames, layout_.info.frames - position_}));
        raw_.resize(want * frameBytes);
        in_.read(reinterpret_cast<char*>(raw_.data()), static_cast<std::streamsize>(raw_.size()));
        const std::size_t got = static_cast<std::size_t>(in_.gcount()) / frameBytes;
        convert(layout_, raw_.data(), got * channels, out + done * channels);
        done += got;
        position_ += got;
        if (got < want) {  // the file ended before its header said it would
            layout_.info.frames = position_;
            break;
        }
    }
    return done;
}

}  // namespace media::pcm
