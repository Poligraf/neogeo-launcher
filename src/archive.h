/* Read-only access to ROM archives: ZIP (miniz) and 7z (LZMA SDK decoder). Entries are listed with their
   name (UTF-8, '/' as separator), size and CRC32, and unpacked whole into memory. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ngl_archive ngl_archive;

typedef struct {
    const char *name;   /* valid until the next arc_stat or arc_close */
    uint64_t size;
    uint32_t crc;       /* 0 when the archive stores none */
    bool dir;
} arc_entry;

bool arc_is_archive_name(const char *path);      /* .zip or .7z */
bool arc_is_7z_name(const char *path);
ngl_archive *arc_open(const char *path);         /* NULL if not a readable ZIP or 7z */
unsigned arc_count(ngl_archive *a);
bool arc_stat(ngl_archive *a, unsigned i, arc_entry *e);
void *arc_extract(ngl_archive *a, unsigned i, size_t *size);   /* malloc'd, NULL on error */
bool arc_extract_to(ngl_archive *a, unsigned i, void *out, size_t n);   /* exactly n bytes */
void arc_close(ngl_archive *a);

#ifdef __cplusplus
}
#endif
