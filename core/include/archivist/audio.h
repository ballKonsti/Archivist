#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <tl/expected.hpp>
#include <vector>

namespace archivist::audio {

struct AudioDeviceInfo {
    std::string name;
    std::uint32_t index = 0;
    bool is_default = false;
    bool is_loopback = false;
};

struct RecordingMetrics {
    double elapsed_sec = 0.0;
    std::uint64_t total_frames = 0;
    std::uint64_t dropped_samples = 0;
    double rms_level = 0.0; // 0..100 normalized
    float peak = 0.0f;
    bool clipped = false;
    bool paused = false;
};

/// Lock-free Single-Producer Single-Consumer ring buffer (power-of-2 capacity).
class SpscRingBuffer {
public:
    explicit SpscRingBuffer(std::size_t capacity_pow2 = 1u << 18); // 262,144 floats (~5.4s @ 48kHz)

    std::size_t push(const float* data, std::size_t count) noexcept;
    std::size_t pop(float* out, std::size_t max_count) noexcept;
    [[nodiscard]] std::size_t available() const noexcept;
    [[nodiscard]] std::uint64_t dropped() const noexcept {
        return dropped_.load(std::memory_order_relaxed);
    }

private:
    std::vector<float> buf_;
    std::size_t mask_ = 0;
    alignas(64) std::atomic<std::size_t> head_{0};
    alignas(64) std::atomic<std::size_t> tail_{0};
    std::atomic<std::uint64_t> dropped_{0};
};

[[nodiscard]] tl::expected<std::vector<AudioDeviceInfo>, std::string> list_capture_devices();
[[nodiscard]] bool is_loopback_available();

class AudioRecorder {
public:
    AudioRecorder() = default;
    ~AudioRecorder();

    AudioRecorder(const AudioRecorder&) = delete;
    AudioRecorder& operator=(const AudioRecorder&) = delete;

    [[nodiscard]] tl::expected<void, std::string> start(
        const std::filesystem::path& output_wav,
        const std::string& input_device_name = "",
        bool enable_loopback = false);

    void set_paused(bool paused) noexcept;
    [[nodiscard]] bool is_paused() const noexcept;
    [[nodiscard]] RecordingMetrics metrics() const noexcept;

    [[nodiscard]] tl::expected<RecordingMetrics, std::string> stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class AudioPlayer {
public:
    AudioPlayer() = default;
    ~AudioPlayer();

    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    [[nodiscard]] tl::expected<void, std::string> play_range(
        const std::filesystem::path& wav_path,
        double start_sec,
        double end_sec);

    void stop();
    [[nodiscard]] bool is_playing() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] tl::expected<std::vector<float>, std::string> resample_mono_f32(
    const float* input,
    std::size_t frame_count,
    double src_rate,
    double dst_rate);

struct LoadedAudio {
    std::uint32_t sample_rate = 16000;
    double duration_sec = 0.0;
    std::vector<float> samples;
};

[[nodiscard]] tl::expected<LoadedAudio, std::string> load_wav_mono_f32(
    const std::filesystem::path& wav_path,
    std::uint32_t target_sample_rate = 16000);

[[nodiscard]] tl::expected<void, std::string> write_wav_mono_f32(
    const std::filesystem::path& wav_path,
    const float* samples,
    std::size_t frame_count,
    std::uint32_t sample_rate);

} // namespace archivist::audio
