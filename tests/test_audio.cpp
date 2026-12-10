#include "archivist/audio.h"

#include <cmath>
#include <filesystem>
#include <gtest/gtest.h>
#include <numeric>
#include <thread>
#include <vector>

TEST(AudioTest, SpscRingBufferThreadedStress) {
    constexpr std::size_t kTotalSamples = 48000 * 5; // 5s of 48kHz audio
    archivist::audio::SpscRingBuffer ring(1u << 14);

    std::vector<float> received;
    received.reserve(kTotalSamples);

    std::thread producer([&] {
        std::vector<float> block(256);
        std::size_t sent = 0;
        while (sent < kTotalSamples) {
            const std::size_t n = std::min<std::size_t>(block.size(), kTotalSamples - sent);
            for (std::size_t i = 0; i < n; ++i) {
                block[i] = static_cast<float>(sent + i);
            }
            while ((1u << 14) - 1 - ring.available() < n) {
                std::this_thread::yield();
            }
            const std::size_t pushed = ring.push(block.data(), n);
            sent += pushed;
        }
    });

    std::thread consumer([&] {
        std::vector<float> out(512);
        while (received.size() < kTotalSamples) {
            const std::size_t got = ring.pop(out.data(), out.size());
            if (got > 0) {
                received.insert(received.end(), out.begin(), out.begin() + got);
            } else {
                std::this_thread::yield();
            }
        }
    });

    producer.join();
    consumer.join();

    ASSERT_EQ(received.size(), kTotalSamples);
    EXPECT_EQ(ring.dropped(), 0u);
    for (std::size_t i = 0; i < kTotalSamples; ++i) {
        ASSERT_FLOAT_EQ(received[i], static_cast<float>(i));
    }
}

TEST(AudioTest, WavWriteReadAndSoxr48kTo16kRoundtrip) {
    const auto wav_path = std::filesystem::temp_directory_path() / "archivist_cpp_48k_test.wav";
    std::filesystem::remove(wav_path);

    constexpr std::size_t kFrames48k = 48000; // 1.0 s
    std::vector<float> sine(kFrames48k);
    for (std::size_t i = 0; i < kFrames48k; ++i) {
        sine[i] = 0.5f * std::sin(2.0 * M_PI * 440.0 * static_cast<double>(i) / 48000.0);
    }

    auto wr = archivist::audio::write_wav_mono_f32(wav_path, sine.data(), sine.size(), 48000);
    ASSERT_TRUE(wr.has_value()) << wr.error();

    auto loaded = archivist::audio::load_wav_mono_f32(wav_path, 16000);
    ASSERT_TRUE(loaded.has_value()) << loaded.error();
    EXPECT_EQ(loaded->sample_rate, 16000u);
    EXPECT_NEAR(loaded->duration_sec, 1.0, 0.01);
    EXPECT_NEAR(static_cast<double>(loaded->samples.size()), 16000.0, 64.0);

    std::filesystem::remove(wav_path);
}
