#include "archivist/config.h"

#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace archivist {

namespace {

std::filesystem::path home_dir() {
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home);
    }
#ifdef _WIN32
    if (const char* profile = std::getenv("USERPROFILE"); profile && *profile) {
        return std::filesystem::path(profile);
    }
#endif
    return std::filesystem::temp_directory_path();
}

std::filesystem::path xdg_config_home() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg);
    }
    return home_dir() / ".config";
}

std::filesystem::path xdg_data_home() {
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return std::filesystem::path(xdg);
    }
    return home_dir() / ".local" / "share";
}

template <typename T>
void read_opt(const nlohmann::json& j, const char* key, T& dst) {
    if (auto it = j.find(key); it != j.end() && !it->is_null()) {
        dst = it->get<T>();
    }
}

} // namespace

Config Config::defaults() {
    Config cfg;
    cfg.vault_path = (home_dir() / "Obsidian" / "School").string();
    return cfg;
}

std::filesystem::path Config::vault_dir() const {
    return std::filesystem::path(vault_path);
}

std::filesystem::path Config::lessons_dir() const {
    return vault_dir() / lessons_subdir;
}

std::filesystem::path Config::audio_dir() const {
    return vault_dir() / audio_subdir;
}

std::filesystem::path Config::sources_dir() const {
    return vault_dir() / sources_subdir;
}

std::filesystem::path Config::models_dir() {
    return xdg_data_home() / "school-notes" / "models";
}

std::filesystem::path Config::glossary_dir() {
    return xdg_config_home() / "school-notes" / "glossary";
}

std::filesystem::path Config::config_file_path() {
    return xdg_config_home() / "school-notes" / "config.json";
}

tl::expected<Config, std::string> load_config(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) {
        Config cfg = Config::defaults();
        if (auto saved = save_config(cfg, path); !saved) {
            spdlog::warn("Could not write default config to {}: {}", path.string(), saved.error());
        }
        return cfg;
    }

    std::ifstream ifs(path);
    if (!ifs) {
        return tl::unexpected("Failed to open config file: " + path.string());
    }

    nlohmann::json j;
    try {
        ifs >> j;
    } catch (const std::exception& e) {
        return tl::unexpected(std::string("Invalid config JSON: ") + e.what());
    }

    Config cfg = Config::defaults();
    bool migrated = false;

    auto check_and_read = [&](const char* key, auto& dst) {
        if (j.contains(key) && !j[key].is_null()) {
            read_opt(j, key, dst);
        } else {
            migrated = true;
        }
    };

    check_and_read("vault_path", cfg.vault_path);
    check_and_read("lessons_subdir", cfg.lessons_subdir);
    check_and_read("audio_subdir", cfg.audio_subdir);
    check_and_read("sources_subdir", cfg.sources_subdir);
    check_and_read("whisper_model", cfg.whisper_model);
    check_and_read("cpu_threads", cfg.cpu_threads);
    check_and_read("ollama_url", cfg.ollama_url);
    check_and_read("ollama_model", cfg.ollama_model);
    check_and_read("ollama_num_ctx", cfg.ollama_num_ctx);
    check_and_read("embed_model", cfg.embed_model);
    check_and_read("language", cfg.language);
    check_and_read("keep_audio", cfg.keep_audio);
    check_and_read("denoise_audio", cfg.denoise_audio);
    check_and_read("input_device", cfg.input_device);
    check_and_read("loopback_device", cfg.loopback_device);

    if (migrated) {
        spdlog::info("Migrating config with new default keys at {}", path.string());
        if (auto saved = save_config(cfg, path); !saved) {
            spdlog::warn("Config migration write failed: {}", saved.error());
        }
    }

    return cfg;
}

tl::expected<void, std::string> save_config(const Config& cfg, const std::filesystem::path& path) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return tl::unexpected("Failed to create config directory: " + ec.message());
        }
    }

    nlohmann::json j = {
        {"vault_path", cfg.vault_path},
        {"lessons_subdir", cfg.lessons_subdir},
        {"audio_subdir", cfg.audio_subdir},
        {"sources_subdir", cfg.sources_subdir},
        {"whisper_model", cfg.whisper_model},
        {"cpu_threads", cfg.cpu_threads},
        {"ollama_url", cfg.ollama_url},
        {"ollama_model", cfg.ollama_model},
        {"ollama_num_ctx", cfg.ollama_num_ctx},
        {"embed_model", cfg.embed_model},
        {"language", cfg.language},
        {"keep_audio", cfg.keep_audio},
        {"denoise_audio", cfg.denoise_audio},
        {"input_device", cfg.input_device},
        {"loopback_device", cfg.loopback_device},
    };

    std::ofstream ofs(path);
    if (!ofs) {
        return tl::unexpected("Failed to write config file: " + path.string());
    }
    ofs << j.dump(2) << '\n';
    if (!ofs) {
        return tl::unexpected("Failed while flushing config file: " + path.string());
    }
    return {};
}

} // namespace archivist
