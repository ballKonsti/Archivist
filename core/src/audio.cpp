#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

#include "archivist/audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <soxr.h>
#include <spdlog/spdlog.h>

namespace archivist::audio {

namespace {

std::size_t next_pow2(std::size_t v) {
    if (v < 2) {
        return 2;
    }
    --v;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    v |= v >> 32;
    return v + 1;
}

} // namespace

SpscRingBuffer::SpscRingBuffer(std::size_t capacity_pow2) {
    const std::size_t cap = next_pow2(capacity_pow2);
    buf_.resize(cap, 0.0f);
    mask_ = cap - 1;
}

std::size_t SpscRingBuffer::push(const float* data, std::size_t count) noexcept {
    const std::size_t head = head_.load(std::memory_order_relaxed);
    const std::size_t tail = tail_.load(std::memory_order_acquire);
    const std::size_t free_slots = (buf_.size() - 1) - (head - tail);
    const std::size_t to_write = std::min(count, free_slots);

    for (std::size_t i = 0; i < to_write; ++i) {
        buf_[(head + i) & mask_] = data[i];
    }
    head_.store(head + to_write, std::memory_order_release);

    if (to_write < count) {
        dropped_.fetch_add(count - to_write, std::memory_order_relaxed);
    }
    return to_write;
}

std::size_t SpscRingBuffer::pop(float* out, std::size_t max_count) noexcept {
    const std::size_t tail = tail_.load(std::memory_order_relaxed);
    const std::size_t head = head_.load(std::memory_order_acquire);
    const std::size_t avail = head - tail;
    const std::size_t to_read = std::min(max_count, avail);

    for (std::size_t i = 0; i < to_read; ++i) {
        out[i] = buf_[(tail + i) & mask_];
    }
    tail_.store(tail + to_read, std::memory_order_release);
    return to_read;
}

std::size_t SpscRingBuffer::available() const noexcept {
    const std::size_t head = head_.load(std::memory_order_acquire);
    const std::size_t tail = tail_.load(std::memory_order_acquire);
    return head - tail;
}

tl::expected<std::vector<AudioDeviceInfo>, std::string> list_capture_devices() {
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) {
        return tl::unexpected("Failed to initialize miniaudio context");
    }

    ma_device_info* pCapture = nullptr;
    ma_uint32 captureCount = 0;
    const ma_result res = ma_context_get_devices(&ctx, nullptr, nullptr, &pCapture, &captureCount);
    if (res != MA_SUCCESS) {
        ma_context_uninit(&ctx);
        return tl::unexpected("Failed to enumerate audio capture devices");
    }

    std::vector<AudioDeviceInfo> out;
    out.reserve(captureCount);
    for (ma_uint32 i = 0; i < captureCount; ++i) {
        out.push_back(AudioDeviceInfo{
            .name = pCapture[i].name,
            .index = i,
            .is_default = pCapture[i].isDefault == MA_TRUE,
            .is_loopback = false,
        });
    }
    ma_context_uninit(&ctx);
    return out;
}

bool is_loopback_available() {
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) {
        return false;
    }
    const bool supported = ma_is_loopback_supported(ctx.backend) == MA_TRUE;
    ma_context_uninit(&ctx);
    return supported;
}

struct AudioRecorder::Impl {
    static constexpr std::uint32_t kCaptureRate = 48000;

    ma_context ctx{};
    bool ctx_init = false;
    ma_device capture_dev{};
    bool capture_init = false;
    ma_device loopback_dev{};
    bool loopback_init = false;

    SpscRingBuffer ring{1u << 18};
    SpscRingBuffer loopback_ring{1u << 18};
    bool has_loopback = false;

    std::atomic<bool> paused{false};
    std::atomic<std::uint64_t> total_frames{0};
    std::atomic<double> rms_level{0.0};
    std::atomic<float> peak_level{0.0f};
    std::atomic<bool> clipped{false};

    std::filesystem::path output_wav;
    drwav wav{};
    bool wav_open = false;
    std::jthread writer_thread;
    std::string writer_error;

    static void on_capture_data(ma_device* pDev, void* /*pOut*/, const void* pIn, ma_uint32 frames) {
        auto* self = static_cast<Impl*>(pDev->pUserData);
        if (!self || !pIn || self->paused.load(std::memory_order_relaxed)) {
            return;
        }
        self->ring.push(static_cast<const float*>(pIn), frames);
    }

    static void on_loopback_data(ma_device* pDev, void* /*pOut*/, const void* pIn, ma_uint32 frames) {
        auto* self = static_cast<Impl*>(pDev->pUserData);
        if (!self || !pIn || self->paused.load(std::memory_order_relaxed)) {
            return;
        }
        self->loopback_ring.push(static_cast<const float*>(pIn), frames);
    }

    void drain_chunk(std::vector<float>& scratch, std::vector<float>& lb_scratch, std::vector<std::int16_t>& pcm_out) {
        const std::size_t n = ring.pop(scratch.data(), scratch.size());
        if (n == 0) {
            return;
        }

        if (has_loopback) {
            const std::size_t m = loopback_ring.pop(lb_scratch.data(), n);
            for (std::size_t i = 0; i < m; ++i) {
                scratch[i] = std::clamp(scratch[i] + lb_scratch[i] * 0.8f, -1.0f, 1.0f);
            }
        }

        double sum_sq = 0.0;
        float max_abs = 0.0f;
        bool clip_hit = false;
        pcm_out.resize(n);

        for (std::size_t i = 0; i < n; ++i) {
            const float s = scratch[i];
            const float a = std::fabs(s);
            if (a >= 0.995f) {
                clip_hit = true;
            }
            if (a > max_abs) {
                max_abs = a;
            }
            sum_sq += static_cast<double>(s) * static_cast<double>(s);
            const float clamped = std::clamp(s, -1.0f, 1.0f);
            pcm_out[i] = static_cast<std::int16_t>(clamped * 32767.0f);
        }

        if (wav_open) {
            drwav_write_pcm_frames(&wav, n, pcm_out.data());
        }

        const double rms = std::sqrt(sum_sq / static_cast<double>(n));
        const double db = 20.0 * std::log10(std::max(rms, 1e-5));
        const double norm = std::clamp((db + 55.0) * (100.0 / 50.0), 0.0, 100.0);

        rms_level.store(norm, std::memory_order_relaxed);
        peak_level.store(max_abs, std::memory_order_relaxed);
        if (clip_hit) {
            clipped.store(true, std::memory_order_relaxed);
        } else {
            clipped.store(false, std::memory_order_relaxed);
        }
        total_frames.fetch_add(n, std::memory_order_relaxed);
    }

    ~Impl() {
        if (writer_thread.joinable()) {
            writer_thread.request_stop();
            writer_thread.join();
        }
        if (capture_init) {
            ma_device_uninit(&capture_dev);
        }
        if (loopback_init) {
            ma_device_uninit(&loopback_dev);
        }
        if (ctx_init) {
            ma_context_uninit(&ctx);
        }
        if (wav_open) {
            drwav_uninit(&wav);
        }
    }
};

AudioRecorder::AudioRecorder() = default;
AudioRecorder::~AudioRecorder() = default;

tl::expected<void, std::string> AudioRecorder::start(
    const std::filesystem::path& output_wav,
    const std::string& input_device_name,
    bool enable_loopback) {
    if (impl_) {
        return tl::unexpected("Recorder is already active");
    }

    auto impl = std::make_unique<Impl>();
    impl->output_wav = output_wav;

    std::error_code ec;
    if (output_wav.has_parent_path()) {
        std::filesystem::create_directories(output_wav.parent_path(), ec);
        if (ec) {
            return tl::unexpected("Failed to create audio directory: " + ec.message());
        }
    }

    drwav_data_format fmt{};
    fmt.container = drwav_container_riff;
    fmt.format = DR_WAVE_FORMAT_PCM;
    fmt.channels = 1;
    fmt.sampleRate = Impl::kCaptureRate;
    fmt.bitsPerSample = 16;

    if (!drwav_init_file_write(&impl->wav, output_wav.c_str(), &fmt, nullptr)) {
        return tl::unexpected("Failed to open WAV for writing: " + output_wav.string());
    }
    impl->wav_open = true;

    if (ma_context_init(nullptr, 0, nullptr, &impl->ctx) != MA_SUCCESS) {
        return tl::unexpected("Failed to initialize miniaudio context");
    }
    impl->ctx_init = true;

    ma_device_id selected_id{};
    bool has_selected_id = false;
    if (!input_device_name.empty()) {
        ma_device_info* pCap = nullptr;
        ma_uint32 capCount = 0;
        if (ma_context_get_devices(&impl->ctx, nullptr, nullptr, &pCap, &capCount) == MA_SUCCESS) {
            for (ma_uint32 i = 0; i < capCount; ++i) {
                if (input_device_name == pCap[i].name) {
                    selected_id = pCap[i].id;
                    has_selected_id = true;
                    break;
                }
            }
        }
    }

    ma_device_config cap_cfg = ma_device_config_init(ma_device_type_capture);
    cap_cfg.capture.format = ma_format_f32;
    cap_cfg.capture.channels = 1;
    cap_cfg.capture.pDeviceID = has_selected_id ? &selected_id : nullptr;
    cap_cfg.sampleRate = Impl::kCaptureRate;
    cap_cfg.dataCallback = Impl::on_capture_data;
    cap_cfg.pUserData = impl.get();

    if (ma_device_init(&impl->ctx, &cap_cfg, &impl->capture_dev) != MA_SUCCESS) {
        return tl::unexpected("Failed to open audio capture device at 48 kHz mono f32");
    }
    impl->capture_init = true;

    if (enable_loopback && ma_is_loopback_supported(impl->ctx.backend) == MA_TRUE) {
        ma_device_config lb_cfg = ma_device_config_init(ma_device_type_loopback);
        lb_cfg.capture.format = ma_format_f32;
        lb_cfg.capture.channels = 1;
        lb_cfg.sampleRate = Impl::kCaptureRate;
        lb_cfg.dataCallback = Impl::on_loopback_data;
        lb_cfg.pUserData = impl.get();
        if (ma_device_init(&impl->ctx, &lb_cfg, &impl->loopback_dev) == MA_SUCCESS) {
            impl->loopback_init = true;
            impl->has_loopback = true;
            ma_device_start(&impl->loopback_dev);
        } else {
            spdlog::warn("Loopback requested but failed to open; continuing with mic only");
        }
    }

    impl->writer_thread = std::jthread([raw = impl.get()](std::stop_token st) {
        std::vector<float> scratch(4096);
        std::vector<float> lb_scratch(4096);
        std::vector<std::int16_t> pcm(4096);
        while (!st.stop_requested()) {
            if (raw->ring.available() > 0) {
                raw->drain_chunk(scratch, lb_scratch, pcm);
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        while (raw->ring.available() > 0) {
            raw->drain_chunk(scratch, lb_scratch, pcm);
        }
    });

    if (ma_device_start(&impl->capture_dev) != MA_SUCCESS) {
        return tl::unexpected("Failed to start miniaudio capture");
    }

    impl_ = std::move(impl);
    return {};
}

void AudioRecorder::set_paused(bool paused) noexcept {
    if (impl_) {
        impl_->paused.store(paused, std::memory_order_relaxed);
    }
}

bool AudioRecorder::is_paused() const noexcept {
    return impl_ && impl_->paused.load(std::memory_order_relaxed);
}

RecordingMetrics AudioRecorder::metrics() const noexcept {
    if (!impl_) {
        return {};
    }
    const std::uint64_t frames = impl_->total_frames.load(std::memory_order_relaxed);
    return RecordingMetrics{
        .elapsed_sec = static_cast<double>(frames) / static_cast<double>(Impl::kCaptureRate),
        .total_frames = frames,
        .dropped_samples = impl_->ring.dropped(),
        .rms_level = impl_->rms_level.load(std::memory_order_relaxed),
        .peak = impl_->peak_level.load(std::memory_order_relaxed),
        .clipped = impl_->clipped.load(std::memory_order_relaxed),
        .paused = impl_->paused.load(std::memory_order_relaxed),
    };
}

tl::expected<RecordingMetrics, std::string> AudioRecorder::stop() {
    if (!impl_) {
        return tl::unexpected("Recorder is not running");
    }

    if (impl_->capture_init) {
        ma_device_stop(&impl_->capture_dev);
    }
    if (impl_->loopback_init) {
        ma_device_stop(&impl_->loopback_dev);
    }
    if (impl_->writer_thread.joinable()) {
        impl_->writer_thread.request_stop();
        impl_->writer_thread.join();
    }
    if (impl_->wav_open) {
        drwav_uninit(&impl_->wav);
        impl_->wav_open = false;
    }

    const RecordingMetrics final_metrics = metrics();
    impl_.reset();
    if (final_metrics.total_frames == 0) {
        return tl::unexpected("No audio frames were captured");
    }
    return final_metrics;
}

struct AudioPlayer::Impl {
    std::vector<float> samples;
    std::atomic<std::size_t> cursor{0};
    std::atomic<bool> playing{false};
    ma_device dev{};
    bool dev_init = false;

    static void on_playback_data(ma_device* pDev, void* pOut, const void* /*pIn*/, ma_uint32 frames) {
        auto* self = static_cast<Impl*>(pDev->pUserData);
        auto* out = static_cast<float*>(pOut);
        if (!self || !self->playing.load(std::memory_order_relaxed)) {
            std::memset(out, 0, frames * sizeof(float));
            return;
        }
        const std::size_t pos = self->cursor.load(std::memory_order_relaxed);
        const std::size_t remain = (pos < self->samples.size()) ? (self->samples.size() - pos) : 0;
        const std::size_t n = std::min<std::size_t>(frames, remain);
        if (n > 0) {
            std::memcpy(out, self->samples.data() + pos, n * sizeof(float));
            self->cursor.store(pos + n, std::memory_order_relaxed);
        }
        if (n < frames) {
            std::memset(out + n, 0, (frames - n) * sizeof(float));
            self->playing.store(false, std::memory_order_relaxed);
        }
    }

    ~Impl() {
        if (dev_init) {
            ma_device_uninit(&dev);
        }
    }
};

AudioPlayer::AudioPlayer() = default;
AudioPlayer::~AudioPlayer() = default;

tl::expected<void, std::string> AudioPlayer::play_range(
    const std::filesystem::path& wav_path,
    double start_sec,
    double end_sec) {
    stop();

    drwav wav{};
    if (!drwav_init_file(&wav, wav_path.c_str(), nullptr)) {
        return tl::unexpected("Failed to open WAV for playback: " + wav_path.string());
    }

    const std::uint64_t sr = wav.sampleRate;
    const std::uint32_t ch = wav.channels;
    const std::uint64_t start_frame = static_cast<std::uint64_t>(std::max(0.0, start_sec) * sr);
    const std::uint64_t end_frame = (end_sec > start_sec)
        ? std::min<std::uint64_t>(wav.totalPCMFrameCount, static_cast<std::uint64_t>(end_sec * sr))
        : wav.totalPCMFrameCount;

    if (start_frame >= end_frame) {
        drwav_uninit(&wav);
        return tl::unexpected("Invalid playback range");
    }

    drwav_seek_to_pcm_frame(&wav, start_frame);
    const std::uint64_t frames_to_read = end_frame - start_frame;
    std::vector<float> interleaved(frames_to_read * ch);
    const std::uint64_t read_frames = drwav_read_pcm_frames_f32(&wav, frames_to_read, interleaved.data());
    drwav_uninit(&wav);

    auto impl = std::make_unique<Impl>();
    impl->samples.resize(read_frames);
    for (std::uint64_t i = 0; i < read_frames; ++i) {
        double sum = 0.0;
        for (std::uint32_t c = 0; c < ch; ++c) {
            sum += interleaved[i * ch + c];
        }
        impl->samples[i] = static_cast<float>(sum / static_cast<double>(ch));
    }

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 1;
    cfg.sampleRate = static_cast<ma_uint32>(sr);
    cfg.dataCallback = Impl::on_playback_data;
    cfg.pUserData = impl.get();

    if (ma_device_init(nullptr, &cfg, &impl->dev) != MA_SUCCESS) {
        return tl::unexpected("Failed to initialize miniaudio playback device");
    }
    impl->dev_init = true;
    impl->playing.store(true, std::memory_order_relaxed);

    if (ma_device_start(&impl->dev) != MA_SUCCESS) {
        return tl::unexpected("Failed to start audio playback");
    }

    impl_ = std::move(impl);
    return {};
}

void AudioPlayer::stop() {
    impl_.reset();
}

bool AudioPlayer::is_playing() const noexcept {
    return impl_ && impl_->playing.load(std::memory_order_relaxed);
}

tl::expected<std::vector<float>, std::string> resample_mono_f32(
    const float* input,
    std::size_t frame_count,
    double src_rate,
    double dst_rate) {
    if (frame_count == 0) {
        return std::vector<float>{};
    }
    if (std::fabs(src_rate - dst_rate) < 1e-6) {
        return std::vector<float>(input, input + frame_count);
    }

    const std::size_t out_cap =
        static_cast<std::size_t>(std::ceil(static_cast<double>(frame_count) * (dst_rate / src_rate))) + 64;
    std::vector<float> out(out_cap);
    std::size_t idone = 0;
    std::size_t odone = 0;

    const soxr_io_spec_t io_spec = soxr_io_spec(SOXR_FLOAT32_I, SOXR_FLOAT32_I);
    const soxr_quality_spec_t q_spec = soxr_quality_spec(SOXR_HQ, 0);
    const soxr_error_t err = soxr_oneshot(
        src_rate,
        dst_rate,
        1,
        input,
        frame_count,
        &idone,
        out.data(),
        out_cap,
        &odone,
        &io_spec,
        &q_spec,
        nullptr);

    if (err) {
        return tl::unexpected(std::string("soxr resampling failed: ") + err);
    }
    out.resize(odone);
    return out;
}

tl::expected<LoadedAudio, std::string> load_wav_mono_f32(
    const std::filesystem::path& wav_path,
    std::uint32_t target_sample_rate) {
    drwav wav{};
    if (!drwav_init_file(&wav, wav_path.c_str(), nullptr)) {
        return tl::unexpected("Failed to open WAV file: " + wav_path.string());
    }

    const std::uint64_t frames = wav.totalPCMFrameCount;
    const std::uint32_t ch = wav.channels;
    const std::uint32_t src_rate = wav.sampleRate;

    std::vector<float> raw(frames * ch);
    const std::uint64_t read_frames = drwav_read_pcm_frames_f32(&wav, frames, raw.data());
    drwav_uninit(&wav);

    std::vector<float> mono(read_frames);
    for (std::uint64_t i = 0; i < read_frames; ++i) {
        double sum = 0.0;
        for (std::uint32_t c = 0; c < ch; ++c) {
            sum += raw[i * ch + c];
        }
        mono[i] = static_cast<float>(sum / static_cast<double>(ch));
    }

    const double duration_sec = static_cast<double>(read_frames) / static_cast<double>(src_rate);
    auto resampled = resample_mono_f32(
        mono.data(),
        mono.size(),
        static_cast<double>(src_rate),
        static_cast<double>(target_sample_rate));
    if (!resampled) {
        return tl::unexpected(resampled.error());
    }

    return LoadedAudio{
        .sample_rate = target_sample_rate,
        .duration_sec = duration_sec,
        .samples = std::move(*resampled),
    };
}

tl::expected<void, std::string> write_wav_mono_f32(
    const std::filesystem::path& wav_path,
    const float* samples,
    std::size_t frame_count,
    std::uint32_t sample_rate) {
    drwav_data_format fmt{};
    fmt.container = drwav_container_riff;
    fmt.format = DR_WAVE_FORMAT_PCM;
    fmt.channels = 1;
    fmt.sampleRate = sample_rate;
    fmt.bitsPerSample = 16;

    drwav wav{};
    if (!drwav_init_file_write(&wav, wav_path.c_str(), &fmt, nullptr)) {
        return tl::unexpected("Failed to open WAV for write: " + wav_path.string());
    }

    std::vector<std::int16_t> pcm(frame_count);
    for (std::size_t i = 0; i < frame_count; ++i) {
        const float clamped = std::clamp(samples[i], -1.0f, 1.0f);
        pcm[i] = static_cast<std::int16_t>(clamped * 32767.0f);
    }
    drwav_write_pcm_frames(&wav, frame_count, pcm.data());
    drwav_uninit(&wav);
    return {};
}

} // namespace archivist::audio
