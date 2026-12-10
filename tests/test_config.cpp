#include "archivist/config.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

TEST(ConfigTest, DefaultsUseHomeEnvAndExpectedModels) {
    const auto cfg = archivist::Config::defaults();
    EXPECT_FALSE(cfg.vault_path.empty());
    EXPECT_EQ(cfg.whisper_model, "large-v3-turbo-q5_0");
    EXPECT_EQ(cfg.ollama_model, "qwen3:8b");
    EXPECT_EQ(cfg.ollama_num_ctx, 16384u);
    EXPECT_EQ(cfg.language, "de");
}

TEST(ConfigTest, MigratesLegacyConfigWithoutDroppingValues) {
    const auto tmp = std::filesystem::temp_directory_path() / "archivist_cpp_test_cfg.json";
    std::filesystem::remove(tmp);

    {
        std::ofstream ofs(tmp);
        ofs << R"({
  "vault_path": "/tmp/custom_vault",
  "whisper_model": "small",
  "ollama_model": "qwen2.5:1.5b"
})";
    }

    const auto loaded = archivist::load_config(tmp);
    ASSERT_TRUE(loaded.has_value()) << loaded.error();
    EXPECT_EQ(loaded->vault_path, "/tmp/custom_vault");
    EXPECT_EQ(loaded->whisper_model, "small");
    EXPECT_EQ(loaded->ollama_model, "qwen2.5:1.5b");
    EXPECT_EQ(loaded->ollama_num_ctx, 16384u);
    EXPECT_EQ(loaded->language, "de");

    // Verify migrated keys were persisted
    std::ifstream ifs(tmp);
    nlohmann::json j;
    ifs >> j;
    EXPECT_TRUE(j.contains("ollama_num_ctx"));
    EXPECT_TRUE(j.contains("embed_model"));

    std::filesystem::remove(tmp);
}
