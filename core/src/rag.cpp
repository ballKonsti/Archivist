#include "archivist/rag.h"

#define SQLITE_CORE 1
#define SQLITE_VEC_STATIC 1
#include "sqlite-vec.h"

#include <algorithm>
#include <cstring>
#include <httplib.h>
#include <memory>
#include <nlohmann/json.hpp>
#include <sqlite3.h>

namespace archivist::rag {

namespace {

struct SqliteDeleter {
    void operator()(sqlite3* db) const noexcept {
        if (db) {
            sqlite3_close(db);
        }
    }
};
using SqlitePtr = std::unique_ptr<sqlite3, SqliteDeleter>;

struct ParsedHostPort {
    std::string host = "127.0.0.1";
    int port = 11434;
};

ParsedHostPort parse_url(const std::string& url) {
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

tl::expected<SqlitePtr, std::string> open_rag_db(const std::filesystem::path& db_path) {
    std::error_code ec;
    if (db_path.has_parent_path()) {
        std::filesystem::create_directories(db_path.parent_path(), ec);
    }

    sqlite3* raw_db = nullptr;
    if (sqlite3_open(db_path.c_str(), &raw_db) != SQLITE_OK) {
        std::string msg = raw_db ? sqlite3_errmsg(raw_db) : "sqlite3_open failed";
        if (raw_db) {
            sqlite3_close(raw_db);
        }
        return tl::unexpected(msg);
    }
    SqlitePtr db(raw_db);

    char* err = nullptr;
    if (sqlite3_vec_init(db.get(), &err, nullptr) != SQLITE_OK) {
        std::string msg = err ? err : "sqlite3_vec_init failed";
        if (err) {
            sqlite3_free(err);
        }
        return tl::unexpected(msg);
    }

    const char* ddl =
        "CREATE TABLE IF NOT EXISTS notes ("
        "  path TEXT PRIMARY KEY,"
        "  title TEXT NOT NULL,"
        "  note_name TEXT NOT NULL,"
        "  embedding BLOB NOT NULL"
        ");";
    if (sqlite3_exec(db.get(), ddl, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string msg = err ? err : "DDL failed";
        if (err) {
            sqlite3_free(err);
        }
        return tl::unexpected(msg);
    }
    return db;
}

} // namespace

tl::expected<std::vector<float>, std::string> embed_text(
    const std::string& ollama_url,
    const std::string& embed_model,
    const std::string& input) {
    const auto hp = parse_url(ollama_url);
    httplib::Client cli(hp.host, hp.port);
    cli.set_connection_timeout(3, 0);
    cli.set_read_timeout(20, 0);

    nlohmann::json req = {{"model", embed_model}, {"input", input}};
    auto res = cli.Post("/api/embed", req.dump(), "application/json");
    if (!res || res->status < 200 || res->status >= 300) {
        return tl::unexpected("Ollama /api/embed failed");
    }

    try {
        auto j = nlohmann::json::parse(res->body);
        if (j.contains("embeddings") && j["embeddings"].is_array() && !j["embeddings"].empty()) {
            return j["embeddings"][0].get<std::vector<float>>();
        }
        return tl::unexpected("Empty embedding vector");
    } catch (const std::exception& e) {
        return tl::unexpected(std::string("Embed parse error: ") + e.what());
    }
}

tl::expected<std::vector<std::string>, std::string> query_and_upsert_vector(
    const std::filesystem::path& db_path,
    const std::filesystem::path& note_path,
    const std::string& title,
    const std::vector<float>& vec,
    float min_cosine,
    int top_k) {
    if (vec.empty()) {
        return std::vector<std::string>{};
    }

    auto db_res = open_rag_db(db_path);
    if (!db_res) {
        return tl::unexpected(db_res.error());
    }
    sqlite3* db = db_res->get();

    const std::string self_path = note_path.string();
    const std::string query_sql =
        "SELECT path, note_name, (1.0 - vec_distance_cosine(embedding, ?1)) AS sim "
        "FROM notes WHERE path != ?2 ORDER BY sim DESC;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, query_sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        return tl::unexpected(sqlite3_errmsg(db));
    }

    const int blob_bytes = static_cast<int>(vec.size() * sizeof(float));
    sqlite3_bind_blob(stmt, 1, vec.data(), blob_bytes, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, self_path.c_str(), -1, SQLITE_TRANSIENT);

    std::vector<std::string> related;
    std::vector<std::string> stale_paths;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const char* p_c = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        const char* name_c = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        const double sim = sqlite3_column_double(stmt, 2);
        if (!p_c || !name_c) {
            continue;
        }
        if (!std::filesystem::exists(p_c)) {
            stale_paths.emplace_back(p_c);
            continue;
        }
        if (sim >= static_cast<double>(min_cosine) && static_cast<int>(related.size()) < top_k) {
            related.emplace_back(name_c);
        }
    }
    sqlite3_finalize(stmt);

    for (const auto& stale : stale_paths) {
        sqlite3_stmt* del = nullptr;
        if (sqlite3_prepare_v2(db, "DELETE FROM notes WHERE path = ?1;", -1, &del, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(del, 1, stale.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_step(del);
            sqlite3_finalize(del);
        }
    }

    const std::string note_name = note_path.stem().string().empty() ? title : note_path.stem().string();
    const char* upsert_sql =
        "INSERT INTO notes(path, title, note_name, embedding) VALUES(?1, ?2, ?3, ?4) "
        "ON CONFLICT(path) DO UPDATE SET title=excluded.title, note_name=excluded.note_name, embedding=excluded.embedding;";

    sqlite3_stmt* up = nullptr;
    if (sqlite3_prepare_v2(db, upsert_sql, -1, &up, nullptr) != SQLITE_OK) {
        return tl::unexpected(sqlite3_errmsg(db));
    }
    sqlite3_bind_text(up, 1, self_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(up, 2, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(up, 3, note_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_blob(up, 4, vec.data(), blob_bytes, SQLITE_TRANSIENT);
    sqlite3_step(up);
    sqlite3_finalize(up);

    return related;
}

std::vector<std::string> find_related_and_index(
    const Config& cfg,
    const std::filesystem::path& note_path,
    const std::string& title,
    const std::string& summary_text) {
    auto vec = embed_text(cfg.ollama_url, cfg.embed_model, title + "\n" + summary_text);
    if (!vec) {
        return {};
    }
    const auto db_path = cfg.vault_dir() / ".archivist" / "rag.db";
    auto res = query_and_upsert_vector(db_path, note_path, title, *vec);
    return res ? *res : std::vector<std::string>{};
}

} // namespace archivist::rag
