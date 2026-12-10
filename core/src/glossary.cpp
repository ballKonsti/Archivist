#include "archivist/glossary.h"

#include <cctype>
#include <fstream>
#include <unordered_set>

namespace archivist::glossary {

namespace {

constexpr std::size_t kMaxPromptChars = 650; // ~224 tokens hard cap

std::string subject_slug(const std::string& subject) {
    std::string out;
    for (unsigned char ch : subject) {
        if (std::isalnum(ch)) {
            out.push_back(static_cast<char>(std::tolower(ch)));
        } else if ((std::isspace(ch) || ch == '-' || ch == '_') && !out.empty() && out.back() != '_') {
            out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    return out.empty() ? "general" : out;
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

std::string to_lower_copy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

} // namespace

std::filesystem::path glossary_file_path(const std::string& subject) {
    return Config::glossary_dir() / (subject_slug(subject) + ".txt");
}

std::vector<std::string> load_glossary_terms(const std::string& subject) {
    std::ifstream ifs(glossary_file_path(subject));
    if (!ifs) {
        return {};
    }
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    std::vector<std::string> terms;
    std::size_t start = 0;
    while (start < raw.size()) {
        const auto pos = raw.find_first_of(",\n", start);
        const auto end = (pos == std::string::npos) ? raw.size() : pos;
        const std::string t = trim_copy(std::string_view(raw.data() + start, end - start));
        if (!t.empty()) {
            terms.push_back(t);
        }
        if (pos == std::string::npos) {
            break;
        }
        start = pos + 1;
    }
    return terms;
}

tl::expected<std::size_t, std::string> append_glossary_terms(
    const std::string& subject,
    const std::vector<std::string>& new_terms) {
    const auto dir = Config::glossary_dir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return tl::unexpected("Failed to create glossary dir: " + ec.message());
    }

    auto existing = load_glossary_terms(subject);
    std::unordered_set<std::string> seen;
    for (const auto& t : existing) {
        seen.insert(to_lower_copy(t));
    }

    std::size_t added = 0;
    for (const auto& raw : new_terms) {
        const std::string clean = trim_copy(raw);
        if (!clean.empty() && seen.insert(to_lower_copy(clean)).second) {
            existing.push_back(clean);
            ++added;
        }
    }

    const auto path = glossary_file_path(subject);
    if (added > 0 || !std::filesystem::exists(path)) {
        std::ofstream ofs(path);
        if (!ofs) {
            return tl::unexpected("Failed to write glossary file: " + path.string());
        }
        for (std::size_t i = 0; i < existing.size(); ++i) {
            if (i > 0) {
                ofs << ", ";
            }
            ofs << existing[i];
        }
        ofs << '\n';
    }
    return added;
}

std::string build_whisper_initial_prompt(const std::string& subject, const std::string& teacher) {
    std::string base = teacher.empty()
        ? ("Subject: " + subject + ".")
        : ("Subject: " + subject + ". Teacher: " + teacher + ".");

    const auto terms = load_glossary_terms(subject);
    if (terms.empty()) {
        return base;
    }

    base += " Terms: ";
    bool first = true;
    for (const auto& t : terms) {
        const std::string sep = first ? "" : ", ";
        if (base.size() + sep.size() + t.size() > kMaxPromptChars) {
            break;
        }
        base += sep;
        base += t;
        first = false;
    }
    return base;
}

} // namespace archivist::glossary
