#pragma once

#include "archivist/config.h"
#include "archivist/notes.h"
#include "archivist/transcribe.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <tl/expected.hpp>
#include <vector>

namespace archivist::vault {

struct VaultEntry {
    std::string name;
    std::string path;
    std::string kind; // "note" | "audio"
    std::uint64_t modified = 0;
};

[[nodiscard]] tl::expected<void, std::string> ensure_vault_initialized(const Config& cfg);

[[nodiscard]] std::string render_structured_markdown(
    const notes::StructuredNote& note,
    const std::string& audio_filename = "");

[[nodiscard]] tl::expected<std::filesystem::path, std::string> write_obsidian_note(
    const Config& cfg,
    const notes::LessonAnalysis& analysis,
    const transcribe::TranscriptionResult& transcription,
    const std::string& subject,
    const std::string& teacher,
    const std::filesystem::path& audio_path,
    const std::vector<notes::QuickNote>& quick_notes,
    const std::vector<std::string>& related_notes = {},
    const std::filesystem::path& explicit_output_path = {});

[[nodiscard]] std::vector<VaultEntry> list_vault_entries(const Config& cfg);
[[nodiscard]] tl::expected<std::string, std::string> read_note_file(const std::filesystem::path& path);

} // namespace archivist::vault
