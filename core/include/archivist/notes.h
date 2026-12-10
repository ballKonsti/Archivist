#pragma once

#include "archivist/config.h"
#include "archivist/transcribe.h"

#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <tl/expected.hpp>
#include <utility>
#include <vector>

namespace archivist::notes {

inline constexpr std::size_t kDefaultChunkTokens = 6000;
inline constexpr std::size_t kDefaultOverlapTokens = 500;

inline constexpr const char* kGroundedSystemPrompt =
    "Du bist ein präziser Mitschriften-Assistent. Regeln:\n"
    "- Nutze NUR Informationen aus dem Transkript. Erfinde nichts.\n"
    "- Fachbegriffe im Original lassen (englische Terme nicht übersetzen).\n"
    "- Unklare Stellen mit unclear=true + Zeitstempel markieren, nicht raten.\n"
    "- Jeder Bullet behält seinen Zeitstempel aus dem Transkript.\n"
    "- Die Quick-Notes des Studenten markieren wichtige Momente: diese Stellen ausführlich behandeln, den Rest komprimiert.\n"
    "- Hausaufgaben, Termine, Prüfungen immer extrahieren, wenn erwähnt.";

struct QuickNote {
    double timestamp_sec = 0.0;
    std::string text;
};

struct NoteBullet {
    std::string text;
    std::optional<std::string> ts;
    bool unclear = false;
};

struct NoteSection {
    std::string heading;
    std::vector<NoteBullet> bullets;
};

struct HomeworkItem {
    std::string text;
    std::optional<std::string> due;
};

struct ReviewItem {
    std::string q;
    std::string a;
};

struct QuestionItem {
    std::string question;
    std::optional<std::string> ts;
};

struct StructuredNote {
    std::string title;
    std::string summary;
    std::vector<NoteSection> sections;
    std::vector<HomeworkItem> homework;
    std::vector<ReviewItem> review;
    std::vector<QuestionItem> questions;
};

struct LessonAnalysis {
    std::string title;
    StructuredNote structured;
    std::vector<QuestionItem> questions;
    std::string working_text;
};

using StatusCallback = std::function<void(const std::string& msg)>;

[[nodiscard]] std::size_t estimate_tokens(const std::string& text);
[[nodiscard]] std::vector<std::string> chunk_text(
    const std::string& text,
    std::size_t max_tokens = kDefaultChunkTokens,
    std::size_t overlap_tokens = kDefaultOverlapTokens);

[[nodiscard]] nlohmann::json structured_note_schema();
[[nodiscard]] tl::expected<StructuredNote, std::string> validate_and_parse_structured_note(
    const std::string& raw_json);

[[nodiscard]] std::optional<double> parse_ts_to_seconds(const std::string& ts);
[[nodiscard]] std::string format_segments_for_llm(
    const std::vector<transcribe::TranscriptSegment>& segments);

[[nodiscard]] tl::expected<LessonAnalysis, std::string> analyze_segments(
    const Config& cfg,
    const std::vector<transcribe::TranscriptSegment>& segments,
    const std::string& subject,
    const std::string& detected_language,
    const std::vector<QuickNote>& quick_notes,
    const std::string& extra_context,
    const StatusCallback& on_status = nullptr);

[[nodiscard]] tl::expected<LessonAnalysis, std::string> refine_with_clarifications(
    const Config& cfg,
    const std::string& working_text,
    const std::string& subject,
    const std::string& detected_language,
    const std::vector<QuickNote>& quick_notes,
    const std::string& extra_context,
    const std::vector<std::pair<std::string, std::string>>& clarifications,
    const StatusCallback& on_status = nullptr);

[[nodiscard]] std::vector<std::string> extract_candidate_glossary_terms(
    const Config& cfg,
    const std::string& subject,
    const std::string& summary_text,
    const std::vector<std::string>& existing_terms);

} // namespace archivist::notes
