// The one Player implementation, fed by either a PCM file or the MIDI synthesiser. A private
// thread per run pulls audio from the source and writes it to the sound card. Without a
// usable card the same loop runs against the clock, so the display and the end-of-track
// event behave exactly as they would with sound.
#include <alsa/asoundlib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "engine.h"
#include "midi.h"
#include "pcm.h"

namespace media {
namespace {

using Clock = std::chrono::steady_clock;

// ---- sources: where the samples come from -------------------------------------------------

class Source {
public:
    virtual ~Source() = default;
    virtual int channels() const = 0;  // width of the frames read() returns
    virtual int rate() const = 0;
    virtual std::int64_t duration() const = 0;  // microseconds
    virtual void seek(std::int64_t micros) = 0;
    // Interleaved 16-bit, channels() wide. Returns 0 at the end.
    virtual std::size_t read(std::int16_t* out, std::size_t frames) = 0;
    // Real hardware gets the synthesiser's release tails; the clock has no use for them.
    virtual void setTail(bool) {}
    virtual std::string describe() const = 0;
};

class SampledSource final : public Source {
public:
    SampledSource(std::unique_ptr<pcm::Reader> reader, Levels& levels)
        : reader_(std::move(reader)), levels_(levels) {}

    int channels() const override { return reader_->info().channels; }
    int rate() const override { return reader_->info().rate; }
    std::int64_t duration() const override {
        const pcm::Info& info = reader_->info();
        return static_cast<std::int64_t>(info.frames * 1'000'000ull / static_cast<std::uint64_t>(info.rate));
    }

    void seek(std::int64_t micros) override {
        const auto frame = static_cast<std::uint64_t>(micros) * static_cast<std::uint64_t>(rate());
        reader_->seekFrame(frame / 1'000'000ull);
    }

    // The meter reads the same samples that go to the card.
    std::size_t read(std::int16_t* out, std::size_t frames) override {
        const std::size_t got = reader_->read(out, frames);
        const std::size_t channels = static_cast<std::size_t>(this->channels());
        for (std::size_t c = 0; c < channels; ++c) {
            int peak = 0;
            for (std::size_t i = c; i < got * channels; i += channels) {
                peak = std::max(peak, std::abs(static_cast<int>(out[i])));
            }
            levels_.hit(static_cast<int>(c), static_cast<float>(peak) / 32768.0f);
        }
        return got;
    }

    std::string describe() const override {
        const pcm::Info& info = reader_->info();
        const std::string layout = info.channels == 1   ? "mono"
                                   : info.channels == 2 ? "stereo"
                                                        : std::to_string(info.channels) + " channels";
        return info.container + "  " + std::to_string(info.bits) + "-bit  " + std::to_string(info.rate) +
               " Hz  " + layout;
    }

private:
    std::unique_ptr<pcm::Reader> reader_;
    Levels& levels_;
};

constexpr int kMidiChannels = 16;
constexpr int kMidiRate = 44100;

class MidiSource final : public Source {
public:
    MidiSource(std::shared_ptr<const midi::Sequence> sequence, Levels& levels)
        : sequence_(std::move(sequence)), renderer_(sequence_, kMidiRate), levels_(levels) {
        renderer_.observe([this](const midi::Event& e) { watch(e); });
    }

    int channels() const override { return 2; }
    int rate() const override { return kMidiRate; }
    std::int64_t duration() const override { return sequence_->duration(); }

    void seek(std::int64_t micros) override {
        renderer_.seek(micros);
        held_.fill(0);
        loudest_.fill(0.0f);
        levels_.silence();
    }

    std::size_t read(std::int16_t* out, std::size_t frames) override { return renderer_.render(out, frames); }
    void setTail(bool on) override { renderer_.setTail(on ? 2.0 : 0.0); }
    std::string describe() const override { return sequence_->describe(); }

private:
    // The bar jumps to a new note's velocity and stays up until the channel's last note lifts,
    // so the meter shows notes ringing rather than the instants they began.
    void watch(const midi::Event& e) {
        const std::size_t ch = e.status & 0x0F;
        switch (e.status & 0xF0) {
            case 0x90:
                if (e.b > 0) {
                    ++held_[ch];
                    loudest_[ch] = std::max(loudest_[ch], static_cast<float>(e.b) / 127.0f);
                    levels_.hit(static_cast<int>(ch), static_cast<float>(e.b) / 127.0f);
                    levels_.hold(static_cast<int>(ch), loudest_[ch]);
                } else {
                    lift(ch);
                }
                break;
            case 0x80: lift(ch); break;
            case 0xB0:  // all sound off, all notes off
                if (e.a == 120 || e.a == 123) {
                    held_[ch] = 0;
                    loudest_[ch] = 0;
                    levels_.hold(static_cast<int>(ch), 0);
                }
                break;
            default: break;
        }
    }

    void lift(std::size_t ch) {
        if (held_[ch] > 0) --held_[ch];
        if (held_[ch] == 0) {
            loudest_[ch] = 0;
            levels_.hold(static_cast<int>(ch), 0);
        }
    }

    std::shared_ptr<const midi::Sequence> sequence_;
    midi::Renderer renderer_;
    Levels& levels_;
    std::array<int, kMidiChannels> held_{};
    std::array<float, kMidiChannels> loudest_{};
};

// ---- sinks: where the samples go ----------------------------------------------------------

// Lets stop() interrupt a sink that is waiting.
struct Wake {
    std::mutex mutex;
    std::condition_variable cv;
    std::atomic<bool> stop{false};
};

class Sink {
public:
    virtual ~Sink() = default;
    // False when the sink has become unusable and the caller should fall back to the clock.
    virtual bool write(const std::int16_t* data, std::size_t frames) = 0;
    virtual std::int64_t delay() = 0;  // frames written but not yet heard
    virtual void drain() = 0;          // waits for what is written to be heard
    virtual void abort() = 0;          // discards what is written
    virtual bool real() const = 0;
};

class AlsaSink final : public Sink {
public:
    static std::unique_ptr<AlsaSink> open(int channels, int rate, const Wake& wake) {
        snd_pcm_t* pcm = nullptr;
        if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0) return nullptr;
        // Resampling on, about 100 ms of buffer: small enough that pause and seek feel immediate.
        const int status = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                                              static_cast<unsigned>(channels), static_cast<unsigned>(rate), 1,
                                              100'000);
        if (status < 0) {
            snd_pcm_close(pcm);
            return nullptr;
        }
        return std::unique_ptr<AlsaSink>(new AlsaSink(pcm, channels, wake));
    }

    ~AlsaSink() override { snd_pcm_close(pcm_); }

    bool write(const std::int16_t* data, std::size_t frames) override {
        int failures = 0;
        while (frames > 0 && !wake_.stop) {
            snd_pcm_sframes_t n = snd_pcm_writei(pcm_, data, frames);
            if (n < 0) {
                // An underrun (EPIPE) or a suspend; recover re-prepares the device.
                if (++failures > 5 || snd_pcm_recover(pcm_, static_cast<int>(n), 1) < 0) return false;
                continue;
            }
            failures = 0;
            data += static_cast<std::size_t>(n) * static_cast<std::size_t>(channels_);
            frames -= static_cast<std::size_t>(n);
        }
        return true;
    }

    std::int64_t delay() override {
        snd_pcm_sframes_t frames = 0;
        if (snd_pcm_delay(pcm_, &frames) < 0 || frames < 0) return 0;
        return frames;
    }
    void drain() override { snd_pcm_drain(pcm_); }
    void abort() override { snd_pcm_drop(pcm_); }
    bool real() const override { return true; }

private:
    AlsaSink(snd_pcm_t* pcm, int channels, const Wake& wake) : pcm_(pcm), channels_(channels), wake_(wake) {}

    snd_pcm_t* pcm_;
    int channels_;
    const Wake& wake_;
};

// A sound card made of the clock: accepts audio at the rate it would be played, with the same
// 100 ms of slack a real device has.
class SilentSink final : public Sink {
public:
    SilentSink(int rate, Wake& wake) : rate_(rate), wake_(wake), start_(Clock::now()) {}

    bool write(const std::int16_t*, std::size_t frames) override {
        written_ += static_cast<std::int64_t>(frames);
        const std::int64_t slack = rate_ / 10;
        waitUntilDelayAtMost(slack);
        return true;
    }
    std::int64_t delay() override { return std::max<std::int64_t>(0, written_ - elapsed()); }
    void drain() override { waitUntilDelayAtMost(0); }
    void abort() override {}
    bool real() const override { return false; }

private:
    std::int64_t elapsed() const {
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start_).count();
        return us * rate_ / 1'000'000;
    }

    void waitUntilDelayAtMost(std::int64_t frames) {
        std::unique_lock<std::mutex> lock(wake_.mutex);
        while (!wake_.stop) {
            const std::int64_t excess = written_ - elapsed() - frames;
            if (excess <= 0) return;
            wake_.cv.wait_for(lock, std::chrono::microseconds(excess * 1'000'000 / rate_ + 200),
                              [this] { return wake_.stop.load(); });
        }
    }

    int rate_;
    Wake& wake_;
    Clock::time_point start_;
    std::int64_t written_ = 0;
};

// ---- the player ---------------------------------------------------------------------------

bool audioDisabled() {
    // Lets tests and machines without a card skip the device probe altogether.
    const char* value = std::getenv("COFFEEOS_NO_AUDIO");
    return value != nullptr && *value != '\0' && *value != '0';
}

class PlayerImpl final : public Player {
public:
    PlayerImpl(std::unique_ptr<Levels> levels, std::unique_ptr<Source> source)
        : levels_(std::move(levels)),
          source_(std::move(source)),
          duration_(source_->duration()),
          description_(source_->describe()) {}

    ~PlayerImpl() override { stopThread(); }

    void play() override {
        std::lock_guard<std::mutex> guard(control_);
        if (playing_) return;
        stopThread();  // reaps a run that ended by itself
        if (duration_ > 0 && base_ >= duration_) base_ = 0;
        startThread();
    }

    void pause() override {
        std::lock_guard<std::mutex> guard(control_);
        const bool was = playing_;
        const std::int64_t at = position();
        stopThread();
        if (was) base_ = at;
        playing_ = false;
        levels_->silence();
    }

    void stop() override {
        std::lock_guard<std::mutex> guard(control_);
        stopThread();
        playing_ = false;
        finished_ = false;
        base_ = 0;
        levels_->silence();
    }

    void seek(std::int64_t micros) override {
        std::lock_guard<std::mutex> guard(control_);
        const bool was = playing_;
        stopThread();
        base_ = std::clamp<std::int64_t>(micros, 0, duration_);
        levels_->silence();
        if (was) startThread();
    }

    bool isPlaying() const override { return playing_; }

    std::int64_t position() const override {
        if (!playing_) return base_;
        std::int64_t heard, written;
        Clock::time_point stamp;
        {
            std::lock_guard<std::mutex> guard(progress_);
            heard = heard_;
            written = written_;
            stamp = stamp_;
        }
        // The thread reports once per chunk; between reports the card keeps playing.
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - stamp).count();
        const std::int64_t frames = std::min(heard + us * rate_ / 1'000'000, written);
        return std::clamp<std::int64_t>(base_ + frames * 1'000'000 / rate_, 0, duration_);
    }

    std::int64_t duration() const override { return duration_; }

    void setVolume(float fraction) override { volume_ = std::clamp(fraction, 0.0f, 1.0f); }
    std::string describe() const override { return description_; }
    Levels& levels() override { return *levels_; }
    bool takeFinished() override { return finished_.exchange(false); }

private:
    // ---- thread control; callers hold control_ ----

    void startThread() {
        {
            std::lock_guard<std::mutex> guard(progress_);
            heard_ = written_ = 0;
            stamp_ = Clock::now();
        }
        rate_ = source_->rate();
        wake_.stop = false;
        finished_ = false;
        playing_ = true;
        const std::int64_t from = base_;
        thread_ = std::thread([this, from] { run(from); });
    }

    // Ends the current run, if any, and waits until the thread has let go of the source.
    void stopThread() {
        {
            std::lock_guard<std::mutex> guard(wake_.mutex);
            wake_.stop = true;
        }
        wake_.cv.notify_all();
        if (thread_.joinable()) thread_.join();
    }

    // ---- the audio thread ----

    void run(std::int64_t from) {
        bool reachedEnd = false;
        try {
            reachedEnd = pump(from);
        } catch (...) {
            reachedEnd = !wake_.stop;  // a failing source ends the track rather than the program
        }
        if (reachedEnd) {
            base_ = duration_;
            playing_ = false;
            levels_->silence();
            finished_ = true;
        }
    }

    // True if the source ran out, false if stop() interrupted.
    bool pump(std::int64_t from) {
        source_->seek(from);
        const int sourceChannels = source_->channels();
        // More than two channels play as their first two; the meter still shows them all.
        const int outChannels = sourceChannels == 1 ? 1 : 2;
        const int stride = sourceChannels;
        const int rate = source_->rate();

        std::unique_ptr<Sink> sink;
        if (!audioDisabled()) sink = AlsaSink::open(outChannels, rate, wake_);
        if (!sink) sink = std::make_unique<SilentSink>(rate, wake_);
        source_->setTail(sink->real());

        const std::size_t chunk = static_cast<std::size_t>(std::max(256, rate / 50));
        std::vector<std::int16_t> in(chunk * static_cast<std::size_t>(stride));
        std::vector<std::int16_t> out(chunk * static_cast<std::size_t>(outChannels));
        float gain = volume_;
        std::int64_t written = 0;
        bool ended = false;

        while (!wake_.stop) {
            const std::size_t n = source_->read(in.data(), chunk);
            if (n == 0) {
                ended = true;
                break;
            }
            // Volume is a linear amplitude, ramped across the chunk so a slider drag is smooth.
            const float target = volume_;
            const float step = (target - gain) / static_cast<float>(n);
            const std::size_t inWidth = static_cast<std::size_t>(stride);
            const std::size_t outWidth = static_cast<std::size_t>(outChannels);
            for (std::size_t f = 0; f < n; ++f) {
                gain += step;
                for (std::size_t c = 0; c < outWidth; ++c) {
                    const std::size_t from = f * inWidth + c;
                    const std::size_t to = f * outWidth + c;
                    const long scaled = std::lrint(static_cast<float>(in[from]) * gain);
                    out[to] = static_cast<std::int16_t>(std::clamp(scaled, -32768L, 32767L));
                }
            }
            gain = target;

            if (!sink->write(out.data(), n)) {
                // The card went away mid-track: carry on against the clock.
                sink = std::make_unique<SilentSink>(rate, wake_);
                source_->setTail(false);
                sink->write(out.data(), n);
            }
            written += static_cast<std::int64_t>(n);
            std::lock_guard<std::mutex> guard(progress_);
            heard_ = std::max<std::int64_t>(0, written - sink->delay());
            written_ = written;
            stamp_ = Clock::now();
        }

        if (wake_.stop) {
            sink->abort();
            return false;
        }
        if (ended) sink->drain();
        return !wake_.stop;
    }

    std::unique_ptr<Levels> levels_;
    std::unique_ptr<Source> source_;
    const std::int64_t duration_;
    const std::string description_;  // cached: the audio thread owns the source while playing

    std::mutex control_;  // serialises the window's calls
    Wake wake_;
    std::thread thread_;

    // Written by the audio thread when the track ends; otherwise only with the thread stopped.
    std::atomic<std::int64_t> base_{0};  // where this run began, microseconds
    std::atomic<bool> playing_{false};
    std::atomic<bool> finished_{false};
    std::atomic<float> volume_{1.0f};
    std::int64_t rate_ = 44100;

    // How far the card has got, reported by the audio thread once per chunk.
    mutable std::mutex progress_;
    std::int64_t heard_ = 0, written_ = 0;
    Clock::time_point stamp_ = Clock::now();
};

}  // namespace

namespace detail {

std::unique_ptr<Player> openSampled(const std::filesystem::path& file) {
    auto reader = pcm::Reader::open(file);
    auto levels = std::make_unique<Levels>(reader->info().channels);
    auto source = std::make_unique<SampledSource>(std::move(reader), *levels);
    return std::make_unique<PlayerImpl>(std::move(levels), std::move(source));
}

std::unique_ptr<Player> openMidi(const std::filesystem::path& file) {
    auto sequence = std::make_shared<const midi::Sequence>(midi::Sequence::load(file));
    auto levels = std::make_unique<Levels>(kMidiChannels);
    auto source = std::make_unique<MidiSource>(std::move(sequence), *levels);
    return std::make_unique<PlayerImpl>(std::move(levels), std::move(source));
}

}  // namespace detail
}  // namespace media
