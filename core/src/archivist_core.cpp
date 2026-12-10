#include "archivist/archivist_core.h"
#include "archivist/config.h"

#include <memory>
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
    const char* /*subject*/,
    const char* /*teacher*/,
    int /*force_retranscribe*/) {
    if (!handle) {
        return 1;
    }
    if (!wav_path || !*wav_path || !out_md_path || !*out_md_path) {
        handle->last_error = "wav_path and out_md_path are required";
        return 2;
    }
    handle->last_error = "Headless transcription/notes pipeline will be wired in R2/R3";
    return 3;
}

const char* archivist_last_error(const ArchivistHandle* handle) {
    if (!handle) {
        return "null handle";
    }
    return handle->last_error.c_str();
}

} // extern "C"
