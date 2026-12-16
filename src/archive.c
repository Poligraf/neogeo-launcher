/* ROM archives: ZIP through miniz, 7z through the LZMA SDK decoder (third_party/lzma, public domain). */
#include "archive.h"
#include "platform.h"
#include "miniz.h"
#include "7z.h"
#include "7zCrc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* 7z input over plat_fopen, so UTF-8 paths work on Windows as everywhere else */
typedef struct {
    ISeekInStream vt;
    FILE *f;
} SeekFile;

static SRes seekfile_read(ISeekInStreamPtr pp, void *buf, size_t *size)
{
    SeekFile *p = Z7_CONTAINER_FROM_VTBL(pp, SeekFile, vt);
    if (*size == 0) return SZ_OK;
    *size = fread(buf, 1, *size, p->f);
    return ferror(p->f) ? SZ_ERROR_READ : SZ_OK;
}

static SRes seekfile_seek(ISeekInStreamPtr pp, Int64 *pos, ESzSeek origin)
{
    SeekFile *p = Z7_CONTAINER_FROM_VTBL(pp, SeekFile, vt);
    int whence = origin == SZ_SEEK_SET ? SEEK_SET : origin == SZ_SEEK_CUR ? SEEK_CUR : SEEK_END;
#ifdef _WIN32
    if (_fseeki64(p->f, *pos, whence)) return SZ_ERROR_READ;
    *pos = _ftelli64(p->f);
#else
    if (fseeko(p->f, (off_t)*pos, whence)) return SZ_ERROR_READ;
    *pos = ftello(p->f);
#endif
    return SZ_OK;
}

static void *sz_alloc(ISzAllocPtr p, size_t size) { (void)p; return size ? malloc(size) : NULL; }
static void sz_free(ISzAllocPtr p, void *address) { (void)p; free(address); }
static const ISzAlloc g_sz_alloc = { sz_alloc, sz_free };

struct ngl_archive {
    bool is7z;
    FILE *f;
    char name[1024];
    /* ZIP */
    mz_zip_archive zip;
    /* 7z */
    SeekFile in;
    CLookToRead2 look;
    CSzArEx db;
    UInt32 block;           /* the last unpacked solid block is kept: sets are usually one block */
    Byte *out;
    size_t out_size;
};

static bool ends_with_ci(const char *s, const char *suffix)
{
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && !strcasecmp(s + n - k, suffix);
}

bool arc_is_7z_name(const char *path) { return ends_with_ci(path, ".7z"); }
bool arc_is_archive_name(const char *path) { return ends_with_ci(path, ".zip") || arc_is_7z_name(path); }

ngl_archive *arc_open(const char *path)
{
    ngl_archive *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->f = plat_fopen(path, "rb");
    if (!a->f) { free(a); return NULL; }
    unsigned char sig[6] = { 0 };
    size_t got = fread(sig, 1, sizeof sig, a->f);
    rewind(a->f);
    a->is7z = got == 6 && !memcmp(sig, "7z\xBC\xAF\x27\x1C", 6);
    if (!a->is7z) {
        if (mz_zip_reader_init_cfile(&a->zip, a->f, 0, 0)) return a;
        fclose(a->f); free(a); return NULL;
    }
    static bool crc_ready;
    if (!crc_ready) { CrcGenerateTable(); crc_ready = true; }
    a->in.vt.Read = seekfile_read;
    a->in.vt.Seek = seekfile_seek;
    a->in.f = a->f;
    LookToRead2_CreateVTable(&a->look, False);
    a->look.buf = malloc((size_t)1 << 18);
    a->look.bufSize = (size_t)1 << 18;
    a->look.realStream = &a->in.vt;
    LookToRead2_INIT(&a->look)
    SzArEx_Init(&a->db);
    a->block = 0xFFFFFFFF;
    if (!a->look.buf || SzArEx_Open(&a->db, &a->look.vt, &g_sz_alloc, &g_sz_alloc) != SZ_OK) {
        SzArEx_Free(&a->db, &g_sz_alloc);
        free(a->look.buf);
        fclose(a->f); free(a); return NULL;
    }
    return a;
}

unsigned arc_count(ngl_archive *a)
{
    return a->is7z ? a->db.NumFiles : mz_zip_reader_get_num_files(&a->zip);
}

bool arc_stat(ngl_archive *a, unsigned i, arc_entry *e)
{
    if (i >= arc_count(a)) return false;
    if (!a->is7z) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&a->zip, i, &st)) return false;
        snprintf(a->name, sizeof a->name, "%s", st.m_filename);
        e->name = a->name; e->size = st.m_uncomp_size; e->crc = st.m_crc32; e->dir = st.m_is_directory;
        return true;
    }
    UInt16 w[512];
    size_t len = SzArEx_GetFileNameUtf16(&a->db, i, NULL);
    if (len > sizeof w / sizeof *w) return false;
    SzArEx_GetFileNameUtf16(&a->db, i, w);
    size_t o = 0;                                   /* UTF-16 to UTF-8, '\\' to '/' */
    for (size_t k = 0; k < len && w[k] && o + 4 < sizeof a->name; k++) {
        uint32_t c = w[k];
        if (c >= 0xD800 && c < 0xDC00 && k + 1 < len && w[k + 1] >= 0xDC00 && w[k + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (w[++k] - 0xDC00);
        if (c == '\\') c = '/';
        if (c < 0x80) a->name[o++] = (char)c;
        else if (c < 0x800) { a->name[o++] = (char)(0xC0 | c >> 6); a->name[o++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { a->name[o++] = (char)(0xE0 | c >> 12); a->name[o++] = (char)(0x80 | (c >> 6 & 0x3F));
                                a->name[o++] = (char)(0x80 | (c & 0x3F)); }
        else { a->name[o++] = (char)(0xF0 | c >> 18); a->name[o++] = (char)(0x80 | (c >> 12 & 0x3F));
               a->name[o++] = (char)(0x80 | (c >> 6 & 0x3F)); a->name[o++] = (char)(0x80 | (c & 0x3F)); }
    }
    a->name[o] = 0;
    e->name = a->name;
    e->size = SzArEx_GetFileSize(&a->db, i);
    e->crc = SzBitWithVals_Check(&a->db.CRCs, i) ? a->db.CRCs.Vals[i] : 0;
    e->dir = SzArEx_IsDir(&a->db, i) != 0;
    return true;
}

/* 7z: unpack the entry's solid block (kept for the next entry of the same block) */
static const Byte *extract7z(ngl_archive *a, unsigned i, size_t *size)
{
    size_t offset = 0, processed = 0;
    if (SzArEx_Extract(&a->db, &a->look.vt, i, &a->block, &a->out, &a->out_size, &offset, &processed,
                       &g_sz_alloc, &g_sz_alloc) != SZ_OK)
        return NULL;
    *size = processed;
    return a->out + offset;
}

void *arc_extract(ngl_archive *a, unsigned i, size_t *size)
{
    if (!a->is7z) return mz_zip_reader_extract_to_heap(&a->zip, i, size, 0);
    size_t n;
    const Byte *p = extract7z(a, i, &n);
    if (!p) return NULL;
    void *copy = malloc(n ? n : 1);
    if (copy) memcpy(copy, p, n);
    *size = n;
    return copy;
}

bool arc_extract_to(ngl_archive *a, unsigned i, void *out, size_t n)
{
    if (!a->is7z) return mz_zip_reader_extract_to_mem(&a->zip, i, out, n, 0);
    size_t got;
    const Byte *p = extract7z(a, i, &got);
    if (!p || got != n) return false;
    memcpy(out, p, n);
    return true;
}

void arc_close(ngl_archive *a)
{
    if (!a) return;
    if (a->is7z) {
        free(a->out);
        SzArEx_Free(&a->db, &g_sz_alloc);
        free(a->look.buf);
    } else {
        mz_zip_reader_end(&a->zip);
    }
    fclose(a->f);
    free(a);
}
