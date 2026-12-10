#include "archivist/audio.h"
#include "archivist/transcribe.h"

#include <filesystem>
#include <gtest/gtest.h>
#include <vector>
#include <whisper.h>

TEST(TranscribeTest, TranscriptCacheRoundtripAndSkip) {
    const auto wav_path = std::filesystem::temp_directory_path() / "archivist_cpp_cache_test.wav";
    const auto cache_path = archivist::transcribe::transcript_cache_path(wav_path);
    std::filesystem::remove(wav_path);
    std::filesystem::remove(cache_path);

    archivist::transcribe::TranscriptionResult orig;
    orig.language = "de";
    orig.duration_sec = 42.0;
    orig.segments.push_back({0.0, 3.0, "Das ist ein Test.", 0.04f, 0.96f});
    orig.full_text = "Das ist ein Test.";

    auto saved = archivist::transcribe::save_cached_transcript(wav_path, orig);
    ASSERT_TRUE(saved.has_value()) << saved.error();

    // Even without a valid WAV or whisper model on disk, non-forced transcribe_audio hits the cache!
    const auto cfg = archivist::Config::defaults();
    auto loaded = archivist::transcribe::transcribe_audio(cfg, wav_path, "", false);
    ASSERT_TRUE(loaded.has_value()) << loaded.error();
    EXPECT_EQ(loaded->language, "de");
    EXPECT_EQ(loaded->segments.size(), 1u);
    EXPECT_NEAR(loaded->segments[0].confidence, 0.96f, 1e-4f);

    std::filesystem::remove(cache_path);
}

TEST(TranscribeTest, SilenceHallucinationAndRepetitionFilters) {
    EXPECT_TRUE(archivist::transcribe::is_silence_hallucination(
        "Untertitelung aufgrund der Audioqualität nicht möglich"));
    EXPECT_TRUE(archivist::transcribe::is_silence_hallucination("Thank you."));
    EXPECT_TRUE(archivist::transcribe::is_silence_hallucination("[BLANK_AUDIO]"));
    EXPECT_FALSE(archivist::transcribe::is_silence_hallucination("Heute geht es um Pointer."));

    EXPECT_TRUE(archivist::transcribe::is_repetitive_segment("ja genau", "ja genau"));
    EXPECT_TRUE(archivist::transcribe::is_repetitive_segment("das ist gut das ist gut", ""));
    EXPECT_FALSE(archivist::transcribe::is_repetitive_segment("das ist heute neu", ""));
}

TEST(TranscribeTest, SixtySecondsSilenceVadYieldsZeroSegments) {
    const auto silence_wav = std::filesystem::temp_directory_path() / "archivist_cpp_silence_60s.wav";
    std::filesystem::remove(silence_wav);

    std::vector<float> zeros(16000 * 60, 0.0f);
    auto wr = archivist::audio::write_wav_mono_f32(silence_wav, zeros.data(), zeros.size(), 16000);
    ASSERT_TRUE(wr.has_value()) << wr.error();

    const auto vad_file = archivist::Config::models_dir() / "ggml-silero-v5.1.2.bin";
    if (std::filesystem::exists(vad_file)) {
        whisper_vad_context* vctx =
            whisper_vad_init_from_file_with_params(vad_file.c_str(), whisper_vad_default_context_params());
        ASSERT_NE(vctx, nullptr);
        whisper_vad_segments* segs = whisper_vad_segments_from_samples(
            vctx, whisper_vad_default_params(), zeros.data(), static_cast<int>(zeros.size()));
        ASSERT_NE(segs, nullptr);
        EXPECT_EQ(whisper_vad_segments_n_segments(segs), 0);
        whisper_vad_free_segments(segs);
        whisper_vad_free(vctx);
    }

    std::filesystem::remove(silence_wav);
}
