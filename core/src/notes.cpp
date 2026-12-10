#include "archivist/notes.h"

#include <algorithm>
#include <cctype>
#include <httplib.h>
#include <spdlog/spdlog.h>
#include <sstream>

namespace archivist::notes {

namespace {

struct ParsedHostPort {
    std::string host = "127.0.0.1";
    int port = 11434;
};

ParsedHostPort parse_ollama_url(const std::string& url) {
    ParsedHostPort hp;
    std::string s = url;
    if (auto pos = s.find("://"); pos != std::string::npos) {
        s = s.substr(pos + 3);
    }
    if (auto slash = s.find('/'); slash != std::string::npos) {
        s = s.substr(0, slash);
    }
    if (auto colon = s.rfind(':'); colon != std::string::npos) {
        hp.host = s.substr(0, colon);
        try {
            hp.port = std::stoi(s.substr(colon + 1));
        } catch (...) {
            hp.port = 11434;
        }
    } else if (!s.empty()) {
        hp.host = s;
    }
    return hp;
}

std::string trim_copy(std::string_view sv) {
    std::size_t a = 0;
    std::size_t b = sv.size();
    while (a < b && std::isspace(static_cast<unsigned char>(sv[a]))) {
        ++a;
    }
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) {
        --b;
    }
    return std::string(sv.substr(a, b - a));
}

bool is_utf8_cont(unsigned char c) {
    return (c & 0xC0u) == 0x80u;
}

std::size_t floor_utf8(const std::string& s, std::size_t idx) {
    idx = std::min(idx, s.size());
    while (idx > 0 && is_utf8_cont(static_cast<unsigned char>(s[idx]))) {
        --idx;
    }
    return idx;
}

std::size_t ceil_utf8(const std::string& s, std::size_t idx) {
    idx = std::min(idx, s.size());
    while (idx < s.size() && is_utf8_cont(static_cast<unsigned char>(s[idx]))) {
        ++idx;
    }
    return idx;
}

std::size_t utf8_char_count(std::string_view sv) {
    std::size_t count = 0;
    for (unsigned char c : sv) {
        if (!is_utf8_cont(c)) {
            ++count;
        }
    }
    return count;
}

tl::expected<void, std::string> ensure_ollama_ready(
    const Config& cfg,
    const StatusCallback& on_status) {
    const auto hp = parse_ollama_url(cfg.ollama_url);
    httplib::Client cli(hp.host, hp.port);
    cli.set_connection_timeout(3, 0);
    cli.set_read_timeout(30, 0);

    auto tags_res = cli.Get("/api/tags");
    if (!tags_res || tags_res->status < 200 || tags_res->status >= 300) {
        return tl::unexpected("Ollama is not reachable at " + cfg.ollama_url);
    }

    try {
        auto j = nlohmann::json::parse(tags_res->body);
        bool found = false;
        if (j.contains("models") && j["models"].is_array()) {
            for (const auto& m : j["models"]) {
                const std::string name = m.value("name", "");
                if (name == cfg.ollama_model || name.rfind(cfg.ollama_model + ":", 0) == 0) {
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            if (on_status) {
                on_status("Pulling Ollama model " + cfg.ollama_model + "...");
            }
            nlohmann::json pull_req = {{"name", cfg.ollama_model}, {"stream", false}};
            httplib::Client pull_cli(hp.host, hp.port);
            pull_cli.set_read_timeout(600, 0);
            auto pull_res = pull_cli.Post("/api/pull", pull_req.dump(), "application/json");
            if (!pull_res || pull_res->status < 200 || pull_res->status >= 300) {
                return tl::unexpected("Failed to pull Ollama model: " + cfg.ollama_model);
            }
        }
    } catch (const std::exception& e) {
        return tl::unexpected(std::string("Failed to parse Ollama /api/tags: ") + e.what());
    }
    return {};
}

tl::expected<std::string, std::string> ollama_generate(
    const Config& cfg,
    const std::string& system_prompt,
    const std::string& user_prompt,
    const std::optional<nlohmann::json>& format_schema) {
    const auto hp = parse_ollama_url(cfg.ollama_url);
    httplib::Client cli(hp.host, hp.port);
    cli.set_connection_timeout(5, 0);
    cli.set_read_timeout(300, 0);

    nlohmann::json req = {
        {"model", cfg.ollama_model},
        {"system", system_prompt},
        {"prompt", user_prompt},
        {"stream", false},
        {"options", {
            {"num_ctx", std::max<std::uint32_t>(4096, cfg.ollama_num_ctx)},
            {"temperature", 0.15},
        }},
    };
    if (format_schema) {
        req["format"] = *format_schema;
    }

    auto res = cli.Post("/api/generate", req.dump(), "application/json");
    if (!res) {
        return tl::unexpected("Ollama /api/generate request failed");
    }
    if (res->status < 200 || res->status >= 300) {
        return tl::unexpected("Ollama returned HTTP " + std::to_string(res->status));
    }

    try {
        auto j = nlohmann::json::parse(res->body);
        return trim_copy(j.value("response", ""));
    } catch (const std::exception& e) {
        return tl::unexpected(std::string("Invalid JSON from Ollama /api/generate: ") + e.what());
    }
}

std::string format_quick_notes_block(const std::vector<QuickNote>& quick_notes) {
    if (quick_notes.empty()) {
        return {};
    }
    std::string out = "\n\nStudent Quick-Notes (WICHTIGE MOMENTE — Transkript-Bereiche rund um diese Zeitstempel ausführlich ausarbeiten):\n";
    for (const auto& qn : quick_notes) {
        out += "- [" + transcribe::format_ts(qn.timestamp_sec) + "] " + qn.text + "\n";
    }
    return out;
}

tl::expected<LessonAnalysis, std::string> reduce_to_structured(
    const Config& cfg,
    const std::string& working_text,
    const std::string& subject,
    const std::string& detected_language,
    const std::vector<QuickNote>& quick_notes,
    const std::string& extra_context,
    const std::vector<std::pair<std::string, std::string>>& clarifications,
    const StatusCallback& on_status) {
    const std::string notes_block = format_quick_notes_block(quick_notes);
    const std::string ctx_block = extra_context.empty()
        ? std::string{}
        : "\n\nReferenz-Quellen & Folien:\n" + extra_context + "\n";

    std::string clarif_block;
    if (!clarifications.empty()) {
        clarif_block = "\n\nKlärungen des Studenten (verbindlich übernehmen, questions-Array leer lassen):\n";
        for (const auto& [q, a] : clarifications) {
            clarif_block += "- Frage: " + q + "\n  Antwort: " + a + "\n";
        }
    }

    const std::string q_rule = clarifications.empty()
        ? "Fülle `questions` (max. 3) NUR für [LOW_CONFIDENCE]- oder unklare Stellen im Transkript, jeweils mit exaktem `ts` (\"mm:ss\")."
        : "Setze `questions` auf [] (alle Unklarheiten wurden geklärt).";

    const std::string prompt =
        "Fach: " + subject + " | Sprache: " + detected_language + notes_block + ctx_block + clarif_block +
        "\nStrukturiere den folgenden Unterrichtsinhalt verlustfrei in das vorgegebene JSON-Schema.\n" +
        q_rule + "\n\nInhalt:\n" + working_text;

    if (on_status) {
        on_status("REDUCE: Generating structured JSON with " + cfg.ollama_model + "...");
    }

    const auto schema = structured_note_schema();
    auto raw = ollama_generate(cfg, kGroundedSystemPrompt, prompt, schema);
    if (!raw) {
        return tl::unexpected(raw.error());
    }

    auto parsed = validate_and_parse_structured_note(*raw);
    if (!parsed) {
        if (on_status) {
            on_status("Schema validation failed; retrying once with repair prompt...");
        }
        const std::string repair_prompt =
            "Deine vorherige JSON-Antwort war ungültig (" + parsed.error() +
            "). Gib ausschließlich valides JSON gemäß Schema zurück.\nVorherige Antwort:\n" + *raw;
        auto retry_raw = ollama_generate(cfg, kGroundedSystemPrompt, repair_prompt, schema);
        if (!retry_raw) {
            return tl::unexpected(retry_raw.error());
        }
        parsed = validate_and_parse_structured_note(*retry_raw);
        if (!parsed) {
            return tl::unexpected(parsed.error());
        }
    }

    LessonAnalysis out;
    out.title = parsed->title;
    out.structured = std::move(*parsed);
    if (clarifications.empty()) {
        for (const auto& q : out.structured.questions) {
            if (!trim_copy(q.question).empty() && out.questions.size() < 3) {
                out.questions.push_back(q);
            }
        }
    }
    out.working_text = working_text;
    return out;
}

} // namespace

std::size_t estimate_tokens(const std::string& text) {
    const std::size_t chars = utf8_char_count(text);
    return (chars + 2) / 3;
}

std::vector<std::string> chunk_text(
    const std::string& text,
    std::size_t max_tokens,
    std::size_t overlap_tokens) {
    const std::size_t max_chars = std::max<std::size_t>(1, max_tokens) * 3;
    if (utf8_char_count(text) <= max_chars) {
        const std::string trimmed = trim_copy(text);
        if (trimmed.empty()) {
            return {};
        }
        return {trimmed};
    }

    const std::size_t overlap_chars = std::min(overlap_tokens * 3, max_chars / 2);
    std::vector<std::string> chunks;
    std::size_t start = 0;

    while (start < text.size()) {
        std::size_t end = start;
        std::size_t chars_seen = 0;
        while (end < text.size() && chars_seen < max_chars) {
            if (!is_utf8_cont(static_cast<unsigned char>(text[end]))) {
                ++chars_seen;
            }
            ++end;
        }
        end = floor_utf8(text, end);

        if (end < text.size()) {
            const std::string_view win(text.data() + start, end - start);
            std::size_t split = std::string_view::npos;
            for (const std::string_view delim : {". ", "? ", "! ", "\n"}) {
                if (const auto pos = win.rfind(delim); pos != std::string_view::npos) {
                    if (split == std::string_view::npos || pos > split) {
                        split = pos + 1;
                    }
                }
            }
            if (split != std::string_view::npos && split > max_chars / 4) {
                end = start + split;
            } else if (const auto sp = win.rfind(' '); sp != std::string_view::npos) {
                end = start + sp + 1;
            }
        }

        const std::string slice = trim_copy(std::string_view(text.data() + start, end - start));
        if (!slice.empty()) {
            chunks.push_back(slice);
        }

        if (end >= text.size()) {
            break;
        }

        const std::size_t raw_next = (end > overlap_chars) ? (end - overlap_chars) : 0;
        std::size_t next_start = ceil_utf8(text, raw_next);
        if (next_start > start && next_start < end) {
            const std::string_view overlap_win(text.data() + next_start, end - next_start);
            if (const auto sp = overlap_win.find(' '); sp != std::string_view::npos && next_start + sp + 1 < end) {
                next_start += sp + 1;
            }
        }
        if (next_start <= start) {
            next_start = end;
        }
        start = next_start;
    }

    return chunks;
}

nlohmann::json structured_note_schema() {
    return {
        {"type", "object"},
        {"required", {"title", "summary", "sections", "homework", "review", "questions"}},
        {"properties", {
            {"title", {{"type", "string"}}},
            {"summary", {{"type", "string"}}},
            {"sections", {
                {"type", "array"},
                {"items", {
                    {"type", "object"},
                    {"required", {"heading", "bullets"}},
                    {"properties", {
                        {"heading", {{"type", "string"}}},
                        {"bullets", {
                            {"type", "array"},
                            {"items", {
                                {"type", "object"},
                                {"required", {"text", "ts", "unclear"}},
                                {"properties", {
                                    {"text", {{"type", "string"}}},
                                    {"ts", {{"type", {"string", "null"}}}},
                                    {"unclear", {{"type", "boolean"}}}
                                }}
                            }}
                        }}
                    }}
                }}
            }},
            {"homework", {
                {"type", "array"},
                {"items", {
                    {"type", "object"},
                    {"required", {"text", "due"}},
                    {"properties", {
                        {"text", {{"type", "string"}}},
                        {"due", {{"type", {"string", "null"}}}}
                    }}
                }}
            }},
            {"review", {
                {"type", "array"},
                {"items", {
                    {"type", "object"},
                    {"required", {"q", "a"}},
                    {"properties", {
                        {"q", {{"type", "string"}}},
                        {"a", {{"type", "string"}}}
                    }}
                }}
            }},
            {"questions", {
                {"type", "array"},
                {"items", {
                    {"type", "object"},
                    {"required", {"question", "ts"}},
                    {"properties", {
                        {"question", {{"type", "string"}}},
                        {"ts", {{"type", {"string", "null"}}}}
                    }}
                }}
            }}
        }}
    };
}

tl::expected<StructuredNote, std::string> validate_and_parse_structured_note(const std::string& raw_json) {
    std::string trimmed = trim_copy(raw_json);
    if (trimmed.rfind("```json", 0) == 0) {
        trimmed = trimmed.substr(7);
    } else if (trimmed.rfind("```", 0) == 0) {
        trimmed = trimmed.substr(3);
    }
    if (trimmed.size() >= 3 && trimmed.compare(trimmed.size() - 3, 3, "```") == 0) {
        trimmed.resize(trimmed.size() - 3);
    }
    trimmed = trim_copy(trimmed);

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(trimmed);
    } catch (const std::exception& e) {
        return tl::unexpected(std::string("JSON parse error: ") + e.what());
    }

    if (!j.is_object()) {
        return tl::unexpected("Root JSON value is not an object");
    }
    for (const char* req_key : {"title", "summary", "sections", "homework", "review", "questions"}) {
        if (!j.contains(req_key)) {
            return tl::unexpected(std::string("Missing required field: ") + req_key);
        }
    }
    if (!j["title"].is_string() || !j["summary"].is_string() ||
        !j["sections"].is_array() || !j["homework"].is_array() ||
        !j["review"].is_array() || !j["questions"].is_array()) {
        return tl::unexpected("Field type mismatch in structured note JSON");
    }

    StructuredNote note;
    note.title = trim_copy(j["title"].get<std::string>());
    note.summary = trim_copy(j["summary"].get<std::string>());
    if (note.title.empty()) {
        return tl::unexpected("Empty title");
    }

    for (const auto& sec_j : j["sections"]) {
        if (!sec_j.is_object() || !sec_j.contains("heading") || !sec_j.contains("bullets") ||
            !sec_j["heading"].is_string() || !sec_j["bullets"].is_array()) {
            return tl::unexpected("Invalid section entry");
        }
        NoteSection sec;
        sec.heading = sec_j["heading"].get<std::string>();
        for (const auto& b_j : sec_j["bullets"]) {
            if (!b_j.is_object() || !b_j.contains("text") || !b_j["text"].is_string()) {
                return tl::unexpected("Invalid bullet entry");
            }
            NoteBullet b;
            b.text = b_j["text"].get<std::string>();
            if (b_j.contains("ts") && b_j["ts"].is_string()) {
                b.ts = b_j["ts"].get<std::string>();
            }
            if (b_j.contains("unclear") && b_j["unclear"].is_boolean()) {
                b.unclear = b_j["unclear"].get<bool>();
            }
            sec.bullets.push_back(std::move(b));
        }
        note.sections.push_back(std::move(sec));
    }

    for (const auto& hw_j : j["homework"]) {
        if (!hw_j.is_object() || !hw_j.contains("text") || !hw_j["text"].is_string()) {
            return tl::unexpected("Invalid homework entry");
        }
        HomeworkItem hw;
        hw.text = hw_j["text"].get<std::string>();
        if (hw_j.contains("due") && hw_j["due"].is_string()) {
            hw.due = hw_j["due"].get<std::string>();
        }
        note.homework.push_back(std::move(hw));
    }

    for (const auto& r_j : j["review"]) {
        if (!r_j.is_object() || !r_j.contains("q") || !r_j.contains("a") ||
            !r_j["q"].is_string() || !r_j["a"].is_string()) {
            return tl::unexpected("Invalid review entry");
        }
        note.review.push_back(ReviewItem{r_j["q"].get<std::string>(), r_j["a"].get<std::string>()});
    }

    for (const auto& q_j : j["questions"]) {
        if (!q_j.is_object() || !q_j.contains("question") || !q_j["question"].is_string()) {
            return tl::unexpected("Invalid question entry");
        }
        QuestionItem qi;
        qi.question = q_j["question"].get<std::string>();
        if (q_j.contains("ts") && q_j["ts"].is_string()) {
            qi.ts = q_j["ts"].get<std::string>();
        }
        note.questions.push_back(std::move(qi));
    }

    return note;
}

std::optional<double> parse_ts_to_seconds(const std::string& ts) {
    std::vector<int> parts;
    std::stringstream ss(trim_copy(ts));
    std::string tok;
    while (std::getline(ss, tok, ':')) {
        try {
            parts.push_back(std::stoi(tok));
        } catch (...) {
            return std::nullopt;
        }
    }
    if (parts.size() == 2) {
        return parts[0] * 60.0 + parts[1];
    }
    if (parts.size() == 3) {
        return parts[0] * 3600.0 + parts[1] * 60.0 + parts[2];
    }
    return std::nullopt;
}

std::string format_segments_for_llm(const std::vector<transcribe::TranscriptSegment>& segments) {
    std::string out;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (i > 0) {
            out.push_back('\n');
        }
        const std::string ts = transcribe::format_ts(segments[i].start);
        if (segments[i].confidence < 0.65f) {
            out += "[" + ts + "] [LOW_CONFIDENCE] " + segments[i].text;
        } else {
            out += "[" + ts + "] " + segments[i].text;
        }
    }
    return out;
}

tl::expected<LessonAnalysis, std::string> analyze_segments(
    const Config& cfg,
    const std::vector<transcribe::TranscriptSegment>& segments,
    const std::string& subject,
    const std::string& detected_language,
    const std::vector<QuickNote>& quick_notes,
    const std::string& extra_context,
    const StatusCallback& on_status) {
    if (auto ready = ensure_ollama_ready(cfg, on_status); !ready) {
        return tl::unexpected(ready.error());
    }

    const std::string timestamped = format_segments_for_llm(segments);
    std::string working_text;

    if (estimate_tokens(timestamped) > kDefaultChunkTokens) {
        const auto chunks = chunk_text(timestamped, kDefaultChunkTokens, kDefaultOverlapTokens);
        const std::size_t total = chunks.size();
        for (std::size_t i = 0; i < total; ++i) {
            if (on_status) {
                on_status("MAP phase " + std::to_string(i + 1) + "/" + std::to_string(total) + "...");
            }
            const std::string map_prompt =
                "Fach: " + subject + " (Teil " + std::to_string(i + 1) + " von " + std::to_string(total) + ").\n"
                "Extrahiere ALLE Fakten, Definitionen, Formeln, Beispiele, Code-Details, Hausaufgaben und Termine WÖRTLICH-NAH mit ihrem exakten [mm:ss]-Zeitstempel.\n"
                "NICHT zusammenfassen! Unklare/[LOW_CONFIDENCE]-Stellen als [UNKLAR @ mm:ss] markieren.\n\n"
                "Transkript-Abschnitt:\n" + chunks[i];
            auto extracted = ollama_generate(cfg, kGroundedSystemPrompt, map_prompt, std::nullopt);
            if (!extracted) {
                return tl::unexpected(extracted.error());
            }
            if (!working_text.empty()) {
                working_text += "\n\n---\n\n";
            }
            working_text += *extracted;
        }
    } else {
        working_text = timestamped;
    }

    return reduce_to_structured(
        cfg,
        working_text,
        subject,
        detected_language,
        quick_notes,
        extra_context,
        {},
        on_status);
}

tl::expected<LessonAnalysis, std::string> refine_with_clarifications(
    const Config& cfg,
    const std::string& working_text,
    const std::string& subject,
    const std::string& detected_language,
    const std::vector<QuickNote>& quick_notes,
    const std::string& extra_context,
    const std::vector<std::pair<std::string, std::string>>& clarifications,
    const StatusCallback& on_status) {
    if (auto ready = ensure_ollama_ready(cfg, on_status); !ready) {
        return tl::unexpected(ready.error());
    }
    return reduce_to_structured(
        cfg,
        working_text,
        subject,
        detected_language,
        quick_notes,
        extra_context,
        clarifications,
        on_status);
}

std::vector<std::string> extract_candidate_glossary_terms(
    const Config& cfg,
    const std::string& subject,
    const std::string& summary_text,
    const std::vector<std::string>& existing_terms) {
    if (summary_text.empty()) {
        return {};
    }

    const nlohmann::json schema = {
        {"type", "object"},
        {"required", {"terms"}},
        {"properties", {
            {"terms", {
                {"type", "array"},
                {"items", {{"type", "string"}}}
            }}
        }}
    };

    std::string existing_str;
    for (std::size_t i = 0; i < existing_terms.size(); ++i) {
        if (i > 0) existing_str += ", ";
        existing_str += existing_terms[i];
    }

    std::string prompt =
        "Fach: " + subject + "\n"
        "Extrahiere bis zu 12 wichtige Fachbegriffe, Eigennamen oder Abkürzungen aus diesem Vorlesungstext, "
        "die für zukünftige Spracherkennung (Whisper) hilfreich sind.\n"
        "Ignoriere bereits bekannte Begriffe: [" + existing_str + "]\n\nText:\n" +
        summary_text.substr(0, std::min<std::size_t>(summary_text.size(), 6000));

    auto raw = ollama_generate(
        cfg,
        "Du extrahierst präzise Fachbegriffe als JSON {\"terms\": [\"...\"]}. Keine allgemeinen Wörter.",
        prompt,
        schema);
    if (!raw) {
        return {};
    }

    try {
        auto parsed = nlohmann::json::parse(*raw);
        if (!parsed.contains("terms") || !parsed["terms"].is_array()) {
            return {};
        }
        std::vector<std::string> out;
        for (const auto& item : parsed["terms"]) {
            if (!item.is_string()) continue;
            std::string t = trim_copy(item.get<std::string>());
            if (t.empty() || t.size() > 64) continue;
            bool dup = false;
            for (const auto& ex : existing_terms) {
                if (ex == t) { dup = true; break; }
            }
            for (const auto& cur : out) {
                if (cur == t) { dup = true; break; }
            }
            if (!dup) out.push_back(std::move(t));
            if (out.size() >= 12) break;
        }
        return out;
    } catch (...) {
        return {};
    }
}

} // namespace archivist::notes
