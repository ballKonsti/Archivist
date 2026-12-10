#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <tl/expected.hpp>

namespace archivist {

struct Config {
    std::string vault_path;
    std::string lessons_subdir = "Lessons";
    std::string audio_subdir = "Audio";
    std::string sources_subdir = "Sources";
    std::string whisper_model = "large-v3-turbo-q5_0";
    int cpu_threads = 6;
    std::string ollama_url = "http://127.0.0.1:11434";
    std::string ollama_model = "qwen3:8b";
    std::uint32_t ollama_num_ctx = 16384;
    std::string embed_model = "nomic-embed-text";
    std::string language = "de";
    bool keep_audio = true;
    bool denoise_audio = false;
    std::string input_device;
    std::string loopback_device;

    [[nodiscard]] static Config defaults();

    [[nodiscard]] std::filesystem::path vault_dir() const;
    [[nodiscard]] std::filesystem::path lessons_dir() const;
    [[nodiscard]] std::filesystem::path audio_dir() const;
    [[nodiscard]] std::filesystem::path sources_dir() const;

    [[nodiscard]] static std::filesystem::path models_dir();
    [[nodiscard]] static std::filesystem::path glossary_dir();
    [[nodiscard]] static std::filesystem::path config_file_path();
};

[[nodiscard]] tl::expected<Config, std::string> load_config(
    const std::filesystem::path& path = Config::config_file_path());

[[nodiscard]] tl::expected<void, std::string> save_config(
    const Config& cfg,
    const std::filesystem::path& path = Config::config_file_path());

} // namespace archivist
