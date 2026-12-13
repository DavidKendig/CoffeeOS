// Readers for the uncompressed sampled formats: WAV, AU/SND and AIFF/AIFC, all delivered as
// interleaved signed 16-bit. Files are streamed from disk a block at a time.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace media::pcm {

struct Info {
    std::string container;  // "WAVE", "AU", "AIFF" or "AIFF-C"
    int channels = 0;
    int rate = 0;
    int bits = 0;  // of the stored samples, for display
    std::uint64_t frames = 0;
};

namespace detail {

enum class Coding { U8, S8, S16, S24, S32, F32, F64, ULaw, ALaw };

struct Layout {
    Info info;
    Coding coding = Coding::S16;
    bool bigEndian = false;
    int sampleBytes = 2;
    std::uint64_t dataOffset = 0;
};

}  // namespace detail

class Reader {
public:
    // Throws std::runtime_error if the file is missing, damaged or in an unsupported encoding.
    static std::unique_ptr<Reader> open(const std::filesystem::path& file);

    const Info& info() const { return layout_.info; }
    // Fills up to `frames` frames; returns how many it got, 0 at the end. A file cut short
    // mid-read simply ends early.
    std::size_t read(std::int16_t* out, std::size_t frames);
    void seekFrame(std::uint64_t frame);

private:
    Reader() = default;

    std::ifstream in_;
    detail::Layout layout_;
    std::uint64_t position_ = 0;
    std::vector<std::uint8_t> raw_;
};

}  // namespace media::pcm
