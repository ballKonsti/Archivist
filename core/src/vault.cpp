#include "archivist/vault.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

namespace archivist::vault {

namespace {

std::string slugify(const std::string& text, std::size_t max_len) {
    std::string out;
    bool prev_us = false;
    for (unsigned char ch : text) {
        if (std::isalnum(ch)) {
            out.push_back(static_cast<char>(ch));
            prev_us = false;
        } else if ((std::isspace(ch) || ch == '-' || ch == '_') && !prev_us && !out.empty()) {
            out.push_back('_');
            prev_us = true;
        }
        if (out.size() >= max_len) {
            break;
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    return out.empty() ? "Lesson" : out;
}

std::string format_duration_hms(double seconds) {
    const auto total = static_cast<std::uint64_t>(std::max(0.0, seconds));
    const auto mins = (total / 60) % 60;
    const auto secs = total % 60;
    const auto hours = total / 3600;
    if (hours > 0) {
        return std::to_string(hours) + "h " + std::to_string(mins) + "m " + std::to_string(secs) + "s";
    }
    return std::to_string(mins) + "m " + std::to_string(secs) + "s";
}

void collect_recursive(
    const std::filesystem::path& dir,
    const std::string& ext,
    const std::string& kind,
    std::vector<VaultEntry>& out) {
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        return;
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        if (entry.path().extension() == ext) {
            const auto ftime = entry.last_write_time(ec);
            const auto secs = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::seconds>(ftime.time_since_epoch()).count());
            out.push_back(VaultEntry{
                .name = entry.path().filename().string(),
                .path = entry.path().string(),
                .kind = kind,
                .modified = secs,
            });
        }
    }
}

} // namespace

tl::expected<void, std::string> ensure_vault_initialized(const Config& cfg) {
    std::error_code ec;
    std::filesystem::create_directories(cfg.lessons_dir(), ec);
    if (ec) {
        return tl::unexpected("Failed to create lessons dir: " + ec.message());
    }
    if (cfg.keep_audio) {
        std::filesystem::create_directories(cfg.audio_dir(), ec);
        if (ec) {
            return tl::unexpected("Failed to create audio dir: " + ec.message());
        }
    }
    return {};
}

std::string render_structured_markdown(
    const notes::StructuredNote& note,
    const std::string& audio_filename) {
    std::ostringstream out;

    if (!note.summary.empty()) {
        out << "> [!summary] Überblick\n";
        std::istringstream ss(note.summary);
        for (std::string line; std::getline(ss, line);) {
            out << "> " << line << "\n";
        }
        out << "\n";
    }

    for (const auto& sec : note.sections) {
        if (sec.bullets.empty()) {
            continue;
        }
        out << "## " << sec.heading << "\n";
        for (const auto& b : sec.bullets) {
            out << "- " << b.text;
            if (b.ts && !b.ts->empty()) {
                if (!audio_filename.empty()) {
                    if (auto secs = notes::parse_ts_to_seconds(*b.ts)) {
                        out << " [[" << audio_filename << "#t=" << static_cast<long>(*secs) << "|" << *b.ts << "]]";
                    } else {
                        out << " `[" << *b.ts << "]`";
                    }
                } else {
                    out << " `[" << *b.ts << "]`";
                }
            }
            if (b.unclear) {
                out << " ❓";
            }
            out << "\n";
        }
        out << "\n";
    }

    out << "## Hausaufgaben & Termine\n";
    if (note.homework.empty()) {
        out << "- Keine erwähnt\n";
    } else {
        for (const auto& hw : note.homework) {
            out << "- [ ] " << hw.text;
            if (hw.due && !hw.due->empty()) {
                out << " *(Fällig: " << *hw.due << ")*";
            }
            out << "\n";
        }
    }
    out << "\n";

    if (!note.review.empty()) {
        out << "## Wiederholungsfragen\n";
        for (const auto& r : note.review) {
            out << "- **" << r.q << "** — " << r.a << "\n";
        }
        out << "\n";
    }

    return out.str();
}

tl::expected<std::filesystem::path, std::string> write_obsidian_note(
    const Config& cfg,
    const notes::LessonAnalysis& analysis,
    const transcribe::TranscriptionResult& transcription,
    const std::string& subject,
    const std::string& teacher,
    const std::filesystem::path& audio_path,
    const std::vector<notes::QuickNote>& quick_notes,
    const std::vector<std::string>& related_notes,
    const std::filesystem::path& explicit_output_path) {
    if (auto init = ensure_vault_initialized(cfg); !init) {
        return tl::unexpected(init.error());
    }

    const std::time_t now = std::time(nullptr);
    std::tm local_tm{};
#ifdef _WIN32
    localtime_s(&local_tm, &now);
#else
    localtime_r(&now, &local_tm);
#endif
    char date_buf[16];
    char time_buf[16];
    std::strftime(date_buf, sizeof(date_buf), "%Y-%m-%d", &local_tm);
    std::strftime(time_buf, sizeof(time_buf), "%H:%M", &local_tm);

    std::filesystem::path note_path = explicit_output_path;
    if (note_path.empty()) {
        const auto target_dir = cfg.lessons_dir() / slugify(subject, 30);
        std::error_code ec;
        std::filesystem::create_directories(target_dir, ec);
        if (ec) {
            return tl::unexpected("Failed to create subject dir: " + ec.message());
        }
        const std::string base = std::string(date_buf) + "_" + slugify(analysis.title, 45);
        note_path = target_dir / (base + ".md");
        int counter = 2;
        while (std::filesystem::exists(note_path)) {
            note_path = target_dir / (base + "_" + std::to_string(counter++) + ".md");
        }
    } else if (note_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(note_path.parent_path(), ec);
    }

    std::string audio_filename;
    if (!audio_path.empty() && std::filesystem::exists(audio_path)) {
        audio_filename = audio_path.filename().string();
    }

    std::ostringstream md;
    md << "---\n"
       << "date: " << date_buf << "\n"
       << "time: \"" << time_buf << "\"\n"
       << "subject: \"" << subject << "\"\n";
    if (!teacher.empty()) {
        md << "teacher: \"" << teacher << "\"\n";
    }
    md << "language: " << transcription.language << "\n"
       << "duration: \"" << format_duration_hms(transcription.duration_sec) << "\"\n";
    if (!audio_filename.empty()) {
        md << "audio: \"[[" << audio_filename << "]]\"\n";
    }
    md << "---\n\n";

    md << "# " << analysis.title << "\n\n";
    md << "> [!info] " << subject << " • " << date_buf << " " << time_buf << " • "
       << format_duration_hms(transcription.duration_sec);
    if (!teacher.empty()) {
        md << " • " << teacher;
    }
    md << "\n\n";

    md << render_structured_markdown(analysis.structured, audio_filename);

    if (!quick_notes.empty()) {
        md << "## My Quick Notes (During Class)\n";
        for (const auto& qn : quick_notes) {
            md << "- **[" << transcribe::format_ts(qn.timestamp_sec) << "]** " << qn.text << "\n";
        }
        md << "\n";
    }

    if (!related_notes.empty()) {
        md << "## Verwandte Themen\n";
        for (const auto& rel : related_notes) {
            md << "- [[" << rel << "]]\n";
        }
        md << "\n";
    }

    if (!audio_filename.empty()) {
        md << "## Audio Recording\n![[" << audio_filename << "]]\n\n";
    }

    md << "## Full Transcript\n> [!abstract]- Click to expand full transcript\n";
    const std::string ts_tx = transcribe::format_timestamped_transcript(transcription.segments);
    if (ts_tx.empty()) {
        md << "> (Empty transcript)\n";
    } else {
        std::istringstream iss(ts_tx);
        for (std::string line; std::getline(iss, line);) {
            md << "> " << line << "\n";
        }
    }

    std::ofstream ofs(note_path);
    if (!ofs) {
        return tl::unexpected("Failed to write note: " + note_path.string());
    }
    ofs << md.str();
    if (!ofs) {
        return tl::unexpected("Failed while flushing note: " + note_path.string());
    }
    return note_path;
}

std::vector<VaultEntry> list_vault_entries(const Config& cfg) {
    (void)ensure_vault_initialized(cfg);
    std::vector<VaultEntry> notes;
    std::vector<VaultEntry> audios;
    collect_recursive(cfg.lessons_dir(), ".md", "note", notes);
    collect_recursive(cfg.audio_dir(), ".wav", "audio", audios);

    auto by_mod_desc = [](const VaultEntry& a, const VaultEntry& b) {
        return a.modified > b.modified;
    };
    std::sort(notes.begin(), notes.end(), by_mod_desc);
    std::sort(audios.begin(), audios.end(), by_mod_desc);
    notes.insert(notes.end(), audios.begin(), audios.end());
    return notes;
}

tl::expected<std::string, std::string> read_note_file(const std::filesystem::path& path) {
    std::ifstream ifs(path);
    if (!ifs) {
        return tl::unexpected("Failed to read note: " + path.string());
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

} // namespace archivist::vault
