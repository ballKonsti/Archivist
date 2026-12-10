#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ArchivistHandle ArchivistHandle;

const char* archivist_version(void);
ArchivistHandle* archivist_create(const char* config_path);
void archivist_destroy(ArchivistHandle* handle);
int archivist_run_headless(
    ArchivistHandle* handle,
    const char* wav_path,
    const char* out_md_path,
    const char* subject,
    const char* teacher,
    int force_retranscribe);
const char* archivist_last_error(const ArchivistHandle* handle);

#ifdef __cplusplus
}
#endif
