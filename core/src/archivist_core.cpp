#include "archivist/archivist_core.h"
#include "archivist/config.h"
#include "archivist/glossary.h"
#include "archivist/notes.h"
#include "archivist/rag.h"
#include "archivist/transcribe.h"
#include "archivist/vault.h"

#include <memory>
#include <spdlog/spdlog.h>
#include <string>

struct ArchivistHandle {
    archivist::Config config = archivist::Config::defaults();
    std::string last_error;
};

extern "C" {

const char* archivist_version(void) {
    return ARCHIVIST_VERSION;
}

ArchivistHandle* archivist_create(const char* config_path) {
    auto handle = std::make_unique<ArchivistHandle>();
    auto loaded = (config_path && *config_path)
        ? archivist::load_config(config_path)
        : archivist::load_config();
    if (!loaded) {
        handle->last_error = loaded.error();
    } else {
        handle->config = *loaded;
    }
    return handle.release();
}

void archivist_destroy(ArchivistHandle* handle) {
    delete handle;
}

int archivist_run_headless(
    ArchivistHandle* handle,
    const char* wav_path,
    const char* out_md_path,
    const char* subject,
    const char* teacher,
    int force_retranscribe) {
    if (!handle) {
        return 1;
    }
    if (!wav_path || !*wav_path || !out_md_path || !*out_md_path) {
        handle->last_error = "wav_path and out_md_path are required";
        return 2;
    }

    const std::string subj = (subject && *subject) ? subject : "General";
    const std::string tchr = (teacher && *teacher) ? teacher : "";
    const std::string prompt = archivist::glossary::build_whisper_initial_prompt(subj, tchr);

    auto tx = archivist::transcribe::transcribe_audio(
        handle->config,
        wav_path,
        prompt,
        force_retranscribe != 0,
        [](int pct, const std::string& stage) {
            spdlog::info("[{}%] {}", pct, stage);
        });
    if (!tx) {
        handle->last_error = tx.error();
        return 3;
    }

    auto analysis = archivist::notes::analyze_segments(
        handle->config,
        tx->segments,
        subj,
        tx->language,
        {},
        "",
        [](const std::string& msg) { spdlog::info("{}", msg); });
    if (!analysis) {
        handle->last_error = analysis.error();
        return 4;
    }

    auto written = archivist::vault::write_obsidian_note(
        handle->config,
        *analysis,
        *tx,
        subj,
        tchr,
        wav_path,
        {},
        {},
        out_md_path);
    if (!written) {
        handle->last_error = written.error();
        return 5;
    }

    auto related = archivist::rag::find_related_and_index(
        handle->config,
        *written,
        analysis->title,
        analysis->structured.summary);
    if (!related.empty()) {
        auto updated = archivist::vault::write_obsidian_note(
            handle->config,
            *analysis,
            *tx,
            subj,
            tchr,
            wav_path,
            {},
            related,
            out_md_path);
        if (updated) {
            written = *updated;
        }
    }

    spdlog::info("Wrote Obsidian note to {}", written->string());
    return 0;
}

const char* archivist_last_error(const ArchivistHandle* handle) {
    if (!handle) {
        return "null handle";
    }
    return handle->last_error.c_str();
}

} // extern "C"
