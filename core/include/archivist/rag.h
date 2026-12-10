#pragma once

#include "archivist/config.h"

#include <filesystem>
#include <string>
#include <tl/expected.hpp>
#include <vector>

namespace archivist::rag {

[[nodiscard]] tl::expected<std::vector<float>, std::string> embed_text(
    const std::string& ollama_url,
    const std::string& embed_model,
    const std::string& input);

[[nodiscard]] std::vector<std::string> find_related_and_index(
    const Config& cfg,
    const std::filesystem::path& note_path,
    const std::string& title,
    const std::string& summary_text);

/// Exposed for unit testing sqlite-vec index + non-existent file filtering.
[[nodiscard]] tl::expected<std::vector<std::string>, std::string> query_and_upsert_vector(
    const std::filesystem::path& db_path,
    const std::filesystem::path& note_path,
    const std::string& title,
    const std::vector<float>& vec,
    float min_cosine = 0.35f,
    int top_k = 5);

} // namespace archivist::rag
