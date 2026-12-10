#include "archivist/notes.h"
#include "archivist/vault.h"

#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>
#include <thread>

TEST(NotesTest, ChunkerBudgetOverlapAndCoverage) {
    const std::string sentence =
        "Dies ist ein deutscher Test-Satz über Software Engineering und reguläre Ausdrücke. ";
    std::string input;
    input.reserve(sentence.size() * 420);
    for (int i = 0; i < 420; ++i) {
        input += sentence;
    }

    const auto chunks = archivist::notes::chunk_text(
        input, archivist::notes::kDefaultChunkTokens, archivist::notes::kDefaultOverlapTokens);
    ASSERT_GE(chunks.size(), 2u);
    for (const auto& c : chunks) {
        EXPECT_LE(archivist::notes::estimate_tokens(c), archivist::notes::kDefaultChunkTokens);
    }

    for (std::size_t i = 0; i + 1 < chunks.size(); ++i) {
        const std::string& a = chunks[i];
        const std::string& b = chunks[i + 1];
        const std::string tail = a.size() > 120 ? a.substr(a.size() - 120) : a;
        EXPECT_NE(b.find(tail), std::string::npos);
    }

    EXPECT_EQ(chunks.front().rfind("Dies ist ein deutscher", 0), 0u);
    EXPECT_NE(chunks.back().find("Ausdrücke."), std::string::npos);
}

TEST(NotesTest, SchemaValidationRejectsMalformedAndParsesValid) {
    auto bad = archivist::notes::validate_and_parse_structured_note(R"({"title": ""})");
    EXPECT_FALSE(bad.has_value());

    auto bad_type = archivist::notes::validate_and_parse_structured_note(
        R"({"title": 123, "summary": "x", "sections": [], "homework": [], "review": [], "questions": []})");
    EXPECT_FALSE(bad_type.has_value());

    auto good = archivist::notes::validate_and_parse_structured_note(R"json({
        "title": "Regex & Parsing",
        "summary": "Wir haben Log-Dateien geparst.",
        "sections": [{"heading": "Grundlagen", "bullets": [{"text": "re.fullmatch()", "ts": "02:15", "unclear": true}]}],
        "homework": [{"text": "Blatt 3 abgeben", "due": "Freitag"}],
        "review": [{"q": "Was macht fullmatch?", "a": "Prüft den gesamten String"}],
        "questions": [{"question": "Was war bei 02:15 gemeint?", "ts": "02:15"}]
    })json");
    ASSERT_TRUE(good.has_value()) << good.error();
    EXPECT_EQ(good->title, "Regex & Parsing");
    EXPECT_EQ(good->sections.size(), 1u);
    EXPECT_TRUE(good->sections[0].bullets[0].unclear);

    const std::string md = archivist::vault::render_structured_markdown(*good, "lec.wav");
    EXPECT_NE(md.find("> [!summary] Überblick"), std::string::npos);
    EXPECT_NE(md.find("[[lec.wav#t=135|02:15]] ❓"), std::string::npos);
    EXPECT_NE(md.find("Blatt 3 abgeben"), std::string::npos);
}

TEST(NotesTest, MockOllama30kFactAtChar0SurvivesMapReduce) {
    httplib::Server svr;
    svr.Get("/api/tags", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(R"({"models":[{"name":"qwen3:8b"}]})", "application/json");
    });
    svr.Post("/api/generate", [](const httplib::Request& req, httplib::Response& res) {
        auto j = nlohmann::json::parse(req.body);
        const std::string prompt = j.value("prompt", "");
        const bool has_format = j.contains("format");

        std::string out_text;
        if (!has_format) {
            if (prompt.find("SCHLÜSSELFAKT_ALPHA") != std::string::npos) {
                out_text = "[00:00] SCHLÜSSELFAKT_ALPHA: Euler-Lagrange-Gleichung";
            } else {
                out_text = "[05:00] Weiterer Inhalt";
            }
        } else {
            const bool has_alpha = prompt.find("SCHLÜSSELFAKT_ALPHA") != std::string::npos;
            nlohmann::json structured = {
                {"title", "Euler-Lagrange"},
                {"summary", "Vorlesung über Variationsrechnung."},
                {"sections", {{
                    {"heading", "Kernthemen"},
                    {"bullets", {{
                        {"text", has_alpha ? "SCHLÜSSELFAKT_ALPHA: Euler-Lagrange-Gleichung" : "Fehlend"},
                        {"ts", "00:00"},
                        {"unclear", false}
                    }}}
                }}},
                {"homework", nlohmann::json::array()},
                {"review", nlohmann::json::array()},
                {"questions", nlohmann::json::array()}
            };
            out_text = structured.dump();
        }
        res.set_content(nlohmann::json({{"response", out_text}}).dump(), "application/json");
    });

    const int port = svr.bind_to_any_port("127.0.0.1");
    std::thread srv_thread([&] { svr.listen_after_bind(); });

    std::vector<archivist::transcribe::TranscriptSegment> segs;
    segs.push_back({0.0, 4.0, "SCHLÜSSELFAKT_ALPHA: Euler-Lagrange-Gleichung.", 0.02f, 0.98f});
    for (int i = 1; i < 480; ++i) {
        segs.push_back({
            i * 2.0,
            i * 2.0 + 1.8,
            "Wir besprechen heute verschiedene Methoden zur Analyse von Systemen.",
            0.05f,
            0.95f,
        });
    }

    auto cfg = archivist::Config::defaults();
    cfg.ollama_url = "http://127.0.0.1:" + std::to_string(port);

    auto analysis = archivist::notes::analyze_segments(cfg, segs, "Physik", "de", {}, "");
    svr.stop();
    srv_thread.join();

    ASSERT_TRUE(analysis.has_value()) << analysis.error();
    bool found = false;
    for (const auto& sec : analysis->structured.sections) {
        for (const auto& b : sec.bullets) {
            if (b.text.find("SCHLÜSSELFAKT_ALPHA") != std::string::npos) {
                found = true;
            }
        }
    }
    EXPECT_TRUE(found);
}
