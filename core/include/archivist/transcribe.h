#pragma once

#include "archivist/config.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <tl/expected.hpp>
#include <vector>

namespace archivist::transcribe {

struct TranscriptSegment {
    double start = 0.0;
    double end = 0.0;
    std::string text;
    float no_speech_prob = 0.0f;
    float confidence = 1.0f;
};

struct TranscriptionResult {
    std::string language;
    double duration_sec = 0.0;
    std::vector<TranscriptSegment> segments;
    std::string full_text;
};

using ProgressCallback = std::function<void(int pct, const std::string& stage)>;

[[nodiscard]] std::string format_ts(double seconds);
[[nodiscard]] std::string format_timestamped_transcript(const std::vector<TranscriptSegment>& segments);

[[nodiscard]] std::filesystem::path transcript_cache_path(const std::filesystem::path& audio_path);
[[nodiscard]] std::optional<TranscriptionResult> load_cached_transcript(const std::filesystem::path& audio_path);
[[nodiscard]] tl::expected<void, std::string> save_cached_transcript(
    const std::filesystem::path& audio_path,
    const TranscriptionResult& result);

[[nodiscard]] tl::expected<std::filesystem::path, std::string> ensure_ggml_model(
    const std::string& model_name,
    const ProgressCallback& on_progress = nullptr);

[[nodiscard]] tl::expected<std::filesystem::path, std::string> ensure_silero_vad_model(
    const ProgressCallback& on_progress = nullptr);

[[nodiscard]] bool is_silence_hallucination(const std::string& text);
[[nodiscard]] bool is_repetitive_segment(const std::string& text, const std::string& prev_text);

[[nodiscard]] tl::expected<TranscriptionResult, std::string> transcribe_audio(
    const Config& cfg,
    const std::filesystem::path& audio_path,
    const std::string& initial_prompt,
    bool force_retranscribe = false,
    const ProgressCallback& on_progress = nullptr);

} // namespace archivist::transcribe
