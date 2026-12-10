#pragma once

#include "archivist/config.h"

#include <filesystem>
#include <string>
#include <tl/expected.hpp>
#include <vector>

namespace archivist::glossary {

[[nodiscard]] std::filesystem::path glossary_file_path(const std::string& subject);
[[nodiscard]] std::vector<std::string> load_glossary_terms(const std::string& subject);
[[nodiscard]] tl::expected<std::size_t, std::string> append_glossary_terms(
    const std::string& subject,
    const std::vector<std::string>& new_terms);

/// Builds Whisper initial_prompt capped under ~224 tokens (~650 chars).
[[nodiscard]] std::string build_whisper_initial_prompt(
    const std::string& subject,
    const std::string& teacher);

} // namespace archivist::glossary
