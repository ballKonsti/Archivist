#include "archivist/glossary.h"
#include "archivist/rag.h"
#include "archivist/slides.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

std::filesystem::path make_temp_dir(const std::string& prefix) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    auto p = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(stamp));
    std::filesystem::create_directories(p);
    return p;
}

TEST(ContextGlossaryTest, RoundTripAndPromptCap) {
    const auto tmp = make_temp_dir("archivist_glossary_test");
    const std::string prev_home = std::getenv("HOME") ? std::getenv("HOME") : "";
    const std::string prev_xdg = std::getenv("XDG_CONFIG_HOME") ? std::getenv("XDG_CONFIG_HOME") : "";
    setenv("HOME", tmp.string().c_str(), 1);
    setenv("XDG_CONFIG_HOME", (tmp / ".config").string().c_str(), 1);

    std::vector<std::string> initial = {"Polymorphismus", "Kapselung", "Vererbung"};
    auto added = archivist::glossary::append_glossary_terms("Software Engineering", initial);
    ASSERT_TRUE(added.has_value());
    EXPECT_EQ(*added, 3U);

    // Duplicate append should add 0
    auto dup = archivist::glossary::append_glossary_terms("Software Engineering", {"Polymorphismus"});
    ASSERT_TRUE(dup.has_value());
    EXPECT_EQ(*dup, 0U);

    const auto loaded = archivist::glossary::load_glossary_terms("Software Engineering");
    EXPECT_EQ(loaded.size(), 3U);

    // Add many long terms to verify hard cap (~224 tokens / <= 650 chars)
    std::vector<std::string> many;
    for (int i = 0; i < 60; ++i) {
        many.push_back("SuperLangerFachbegriffNummer" + std::to_string(i));
    }
    auto added_many = archivist::glossary::append_glossary_terms("Software Engineering", many);
    ASSERT_TRUE(added_many.has_value());

    const std::string prompt = archivist::glossary::build_whisper_initial_prompt(
        "Software Engineering", "Prof. Mueller");
    EXPECT_LE(prompt.size(), 650U);
    EXPECT_NE(prompt.find("Software Engineering"), std::string::npos);

    if (!prev_home.empty()) {
        setenv("HOME", prev_home.c_str(), 1);
    }
    if (!prev_xdg.empty()) {
        setenv("XDG_CONFIG_HOME", prev_xdg.c_str(), 1);
    } else {
        unsetenv("XDG_CONFIG_HOME");
    }
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
}

TEST(ContextRagTest, Top5CosineAndPrunesMissingFiles) {
    const auto tmp = make_temp_dir("archivist_rag_test");
    const auto db_path = tmp / "rag.db";

    auto make_note = [&](const std::string& name) {
        auto p = tmp / (name + ".md");
        std::ofstream out(p);
        out << "# " << name << "\n";
        return p;
    };

    const auto n1 = make_note("Note_Alpha");
    const auto n2 = make_note("Note_Beta");
    const auto n_deleted = make_note("Note_Ghost");

    ASSERT_TRUE(archivist::rag::query_and_upsert_vector(
        db_path, n1, "Alpha", {1.0f, 0.0f, 0.0f, 0.0f}, 0.2f, 5).has_value());
    ASSERT_TRUE(archivist::rag::query_and_upsert_vector(
        db_path, n2, "Beta", {0.7f, 0.7f, 0.0f, 0.0f}, 0.2f, 5).has_value());
    ASSERT_TRUE(archivist::rag::query_and_upsert_vector(
        db_path, n_deleted, "Ghost", {0.99f, 0.01f, 0.0f, 0.0f}, 0.2f, 5).has_value());

    // Delete Note_Ghost before querying for Note_Query
    std::filesystem::remove(n_deleted);
    const auto n_query = make_note("Note_Query");
    auto related = archivist::rag::query_and_upsert_vector(
        db_path, n_query, "Query", {0.95f, 0.05f, 0.0f, 0.0f}, 0.3f, 5);
    ASSERT_TRUE(related.has_value());

    // Should contain Alpha & Beta, ordered by similarity, and NOT Note_Ghost
    ASSERT_EQ(related->size(), 2U);
    EXPECT_EQ((*related)[0], "Note_Alpha");
    EXPECT_EQ((*related)[1], "Note_Beta");

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
}

TEST(ContextSlidesTest, FormatsTimestampedSlideOcrContext) {
    std::vector<archivist::slides::SlideCapture> slides = {
        {
            .path = "/tmp/slide1.png",
            .filename = "slide_01.png",
            .timestamp_sec = 125.0,
            .ocr_text = "Singleton Pattern: private constructor + getInstance()",
        },
    };
    const std::string ctx = archivist::slides::format_slides_context(slides);
    EXPECT_NE(ctx.find("[Slide @ 02:05]"), std::string::npos);
    EXPECT_NE(ctx.find("Singleton Pattern"), std::string::npos);
}

} // namespace
