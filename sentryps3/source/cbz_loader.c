/* ============================================================================
 * cbz_loader.c - Core Loader Unificado (CBZ/ZIP + Pastas IMG), Natural Sort,
 *                Auto-Crop de Bordas, Thumbnails de Capa, Downscaler e Slicer
 * ============================================================================ */

#include "cbz_loader.h"
#include "mobi_manga.h"
#include "sent_loader.h"
#include "sentry_extfs.h"
#include "sentry_net.h"
#include "sentry_smb.h"
#include "spu_dxt1.h"

#include <ctype.h>
#include <malloc.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if CBZ_PLATFORM_PS3
    #include <ppu-asm.h>
    #include <ppu-lv2.h>
    #include <sys/file.h>
    #include <sys/mutex.h>
    #include <sysmodule/sysmodule.h>
    #include <jpgdec/jpgdec.h>
    #include <pngdec/pngdec.h>
    #include <jpeglib.h>
    #include <webp/decode.h>
    #include "cbz_avif.h"
#endif

#include "miniz.h"
#include "stb_image.h"

static volatile int g_auto_crop_enabled    = 0;
static volatile int g_dxt1_compress_enabled = 0;

void cbz_set_auto_crop(int enabled) {
    g_auto_crop_enabled = enabled ? 1 : 0;
}

int cbz_get_auto_crop(void) {
    return g_auto_crop_enabled;
}

void cbz_set_dxt1_compress(int enabled) {
    g_dxt1_compress_enabled = enabled ? 1 : 0;
}

int cbz_get_dxt1_compress(void) {
    return g_dxt1_compress_enabled;
}

/* ============================================================================
 * Alocacao Alinhada a 128 Bytes (Cell BE Cache Line / RSX)
 * ============================================================================ */
static void *cbz_aligned_alloc(size_t alignment, size_t size) {
    if (size == 0U) return NULL;
#if CBZ_PLATFORM_PS3
    return memalign(alignment, size);
#elif defined(_WIN32)
    return _aligned_malloc(size, alignment);
#else
    void *ptr = NULL;
    if (posix_memalign(&ptr, alignment, size) != 0) return NULL;
    return ptr;
#endif
}

static void cbz_aligned_free(void *ptr) {
    if (!ptr) return;
#if CBZ_PLATFORM_PS3
    free(ptr);
#elif defined(_WIN32)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

/* ============================================================================
 * Camada de I/O 64-bit com Cache Read-Ahead (256 KB) para miniz e IMG
 * ============================================================================ */
typedef struct CbzFileStream {
#if CBZ_PLATFORM_PS3
    s32      fd;
#else
    FILE    *fp;
#endif
    int      is_smb;
    void            *smb_fh;
    int              is_extfs;
    SentryExtFsFile *extfs_fh;
    uint64_t         file_size;
    uint64_t cur_pos;
    uint8_t *io_buf;
    uint64_t io_buf_ofs;
    size_t   io_buf_len;
} CbzFileStream;

static int cbz_stream_open(CbzFileStream *stream, const char *filepath) {
    memset(stream, 0, sizeof(*stream));
#if CBZ_PLATFORM_PS3
    stream->fd = -1;
#endif
    if (strncmp(filepath, "smb://", 6) == 0) {
        uint64_t sz = 0ULL;
        void *fh = sentry_smb_file_open(filepath + 6, &sz);
        if (!fh) return -1;
        stream->is_smb    = 1;
        stream->smb_fh    = fh;
        stream->file_size = sz;
        stream->cur_pos   = 0ULL;
        stream->io_buf    = (uint8_t *)malloc(CBZ_IO_CACHE_SIZE);
        return 0;
    }
    if (sentry_extfs_is_path(filepath)) {
        uint64_t sz = 0ULL;
        SentryExtFsFile *fh = sentry_extfs_open(filepath, &sz);
        if (!fh) return -1;
        stream->is_extfs  = 1;
        stream->extfs_fh  = fh;
        stream->file_size = sz;
        stream->cur_pos   = 0ULL;
        stream->io_buf    = (uint8_t *)malloc(CBZ_IO_CACHE_SIZE);
        return 0;
    }
#if CBZ_PLATFORM_PS3
    s32 fd = -1;
    if (sysLv2FsOpen(filepath, SYS_O_RDONLY, &fd, 0, NULL, 0) != 0) {
        return -1;
    }
    sysFSStat st;
    memset(&st, 0, sizeof(st));
    if (sysLv2FsFStat(fd, &st) != 0) {
        sysLv2FsClose(fd);
        return -1;
    }
    stream->fd        = fd;
    stream->file_size = (uint64_t)st.st_size;
    stream->cur_pos   = 0ULL;
    stream->io_buf    = (uint8_t *)malloc(CBZ_IO_CACHE_SIZE);
    return 0;
#else
    FILE *fp = fopen(filepath, "rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < 0) { fclose(fp); return -1; }
    stream->fp        = fp;
    stream->file_size = (uint64_t)sz;
    stream->cur_pos   = 0ULL;
    stream->io_buf    = (uint8_t *)malloc(CBZ_IO_CACHE_SIZE);
    return 0;
#endif
}

static void cbz_stream_close(CbzFileStream *stream) {
    if (!stream) return;
    if (stream->is_smb) {
        if (stream->smb_fh) {
            sentry_smb_file_close(stream->smb_fh);
            stream->smb_fh = NULL;
        }
        stream->is_smb = 0;
    }
    if (stream->is_extfs) {
        if (stream->extfs_fh) {
            sentry_extfs_close(stream->extfs_fh);
            stream->extfs_fh = NULL;
        }
        stream->is_extfs = 0;
    }
#if CBZ_PLATFORM_PS3
    if (stream->fd >= 0) {
        sysLv2FsClose(stream->fd);
        stream->fd = -1;
    }
#else
    if (stream->fp) {
        fclose(stream->fp);
        stream->fp = NULL;
    }
#endif
    if (stream->io_buf) {
        free(stream->io_buf);
        stream->io_buf = NULL;
    }
    stream->io_buf_ofs = 0ULL;
    stream->io_buf_len = 0U;
    stream->file_size  = 0ULL;
    stream->cur_pos    = 0ULL;
}

static size_t cbz_stream_read_raw(CbzFileStream *stream, uint64_t file_ofs, uint8_t *dst, size_t to_read) {
    if (stream->is_smb) {
        size_t got = sentry_smb_file_pread(stream->smb_fh, file_ofs, dst, to_read);
        stream->cur_pos = file_ofs + (uint64_t)got;
        return got;
    }
    if (stream->is_extfs) {
        size_t got = sentry_extfs_pread(stream->extfs_fh, file_ofs, dst, to_read);
        stream->cur_pos = file_ofs + (uint64_t)got;
        return got;
    }
#if CBZ_PLATFORM_PS3
    if (stream->fd < 0) return 0U;
    if (stream->cur_pos != file_ofs) {
        u64 new_pos = 0ULL;
        if (sysLv2FsLSeek64(stream->fd, (s64)file_ofs, SEEK_SET, &new_pos) != 0) {
            return 0U;
        }
        stream->cur_pos = new_pos;
    }
    size_t total_read = 0U;
    while (total_read < to_read) {
        u64 chunk = 0ULL;
        if (sysLv2FsRead(stream->fd, dst + total_read, (u64)(to_read - total_read), &chunk) != 0 || chunk == 0ULL) {
            break;
        }
        total_read      += (size_t)chunk;
        stream->cur_pos += chunk;
    }
    return total_read;
#else
    if (!stream->fp) return 0U;
    if (stream->cur_pos != file_ofs) {
        if (fseek(stream->fp, (long)file_ofs, SEEK_SET) != 0) return 0U;
        stream->cur_pos = file_ofs;
    }
    size_t got = fread(dst, 1U, to_read, stream->fp);
    stream->cur_pos += (uint64_t)got;
    return got;
#endif
}

static size_t cbz_miniz_read_callback(void *pOpaque, mz_uint64 file_ofs, void *pBuf, size_t n) {
    CbzFileStream *stream = (CbzFileStream *)pOpaque;
    if (!stream || !pBuf || n == 0U || file_ofs >= stream->file_size) {
        return 0U;
    }

    uint64_t avail = stream->file_size - file_ofs;
    size_t to_read = (n > avail) ? (size_t)avail : n;

    /* Leitura direta para blocos grandes (>= 128 KB) evita copia extra */
    if (!stream->io_buf || to_read >= (CBZ_IO_CACHE_SIZE / 2U)) {
        return cbz_stream_read_raw(stream, file_ofs, (uint8_t *)pBuf, to_read);
    }

    uint8_t *dst = (uint8_t *)pBuf;
    size_t done  = 0U;
    while (done < to_read) {
        uint64_t pos = file_ofs + done;
        if (stream->io_buf_len == 0U ||
            pos < stream->io_buf_ofs ||
            pos >= stream->io_buf_ofs + (uint64_t)stream->io_buf_len) {
            uint64_t rem = stream->file_size - pos;
            size_t want  = (rem > (uint64_t)CBZ_IO_CACHE_SIZE) ? CBZ_IO_CACHE_SIZE : (size_t)rem;
            size_t got   = cbz_stream_read_raw(stream, pos, stream->io_buf, want);
            stream->io_buf_ofs = pos;
            stream->io_buf_len = got;
            if (got == 0U) break;
        }
        size_t off_in_buf = (size_t)(pos - stream->io_buf_ofs);
        size_t can_copy   = stream->io_buf_len - off_in_buf;
        size_t need       = to_read - done;
        if (can_copy > need) can_copy = need;
        memcpy(dst + done, stream->io_buf + off_in_buf, can_copy);
        done += can_copy;
    }
    return done;
}

static CbzResult cbz_read_entire_disk_file(const char *path, uint8_t **out_buf, size_t *out_size) {
    *out_buf  = NULL;
    *out_size = 0U;

    CbzFileStream st;
    if (cbz_stream_open(&st, path) != 0) {
        return CBZ_ERR_IO_OPEN;
    }
    if (st.file_size == 0ULL || st.file_size > (uint64_t)CBZ_MAX_COMPRESSED_PAGE_BYTES) {
        cbz_stream_close(&st);
        return CBZ_ERR_IMAGE_TOO_LARGE;
    }

    size_t sz = (size_t)st.file_size;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf) {
        cbz_stream_close(&st);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    size_t got = cbz_miniz_read_callback(&st, 0ULL, buf, sz);
    cbz_stream_close(&st);
    if (got != sz) {
        free(buf);
        return CBZ_ERR_IO_READ;
    }

    *out_buf  = buf;
    *out_size = sz;
    return CBZ_OK;
}

/* ============================================================================
 * Estrutura Interna CbzArchive (ZIP/CBZ ou Pasta IMG)
 * ============================================================================ */
struct CbzArchive {
    int            is_img_folder;
    int            is_http_chapter;
    int            is_epub;
    int            is_mobi;
    int            is_sent;
    int            is_rtl;
    SentBook      *sent;
    CbzFileStream  stream;
    mz_zip_archive zip;
    int            zip_initialized;
    CbzPageEntry  *pages;
    uint32_t       page_count;
#if CBZ_PLATFORM_PS3
    sys_mutex_t    io_mutex;
    int            mutex_initialized;
#endif
};

static int cbz_lock_io(CbzArchive *archive) {
#if CBZ_PLATFORM_PS3
    if (archive->mutex_initialized) {
        return (sysMutexLock(archive->io_mutex, 0) == 0) ? 0 : -1;
    }
#else
    (void)archive;
#endif
    return 0;
}

static void cbz_unlock_io(CbzArchive *archive) {
#if CBZ_PLATFORM_PS3
    if (archive->mutex_initialized) {
        sysMutexUnlock(archive->io_mutex);
    }
#else
    (void)archive;
#endif
}

/* ============================================================================
 * Utilitarios de String, Filtro de Extensoes e Natural Sort
 * ============================================================================ */
static char *cbz_strdup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s) + 1U;
    char *copy = (char *)malloc(len);
    if (copy) memcpy(copy, s, len);
    return copy;
}

static int cbz_strcasecmp_ascii(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        ++a;
        ++b;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int cbz_has_macosx_artifact(const char *path) {
    const char *p = path;
    while (*p) {
        if (strncmp(p, "__MACOSX/", 9) == 0 || strncmp(p, "__MACOSX\\", 9) == 0) return 1;
        if (p[0] == '.' && p[1] == '_') return 1;
        while (*p && *p != '/' && *p != '\\') ++p;
        while (*p == '/' || *p == '\\') ++p;
    }
    return 0;
}

int cbz_is_supported_image_name(const char *filename) {
    if (!filename || filename[0] == '\0' || cbz_has_macosx_artifact(filename)) return 0;
    const char *dot = strrchr(filename, '.');
    if (!dot || dot[1] == '\0') return 0;
    const char *s1 = strrchr(filename, '/');
    const char *s2 = strrchr(filename, '\\');
    const char *ls = (s1 > s2) ? s1 : s2;
    if (ls && dot < ls) return 0;

    return (cbz_strcasecmp_ascii(dot, ".jpg")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".jpeg") == 0 ||
            cbz_strcasecmp_ascii(dot, ".png")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".webp") == 0 ||
            cbz_strcasecmp_ascii(dot, ".avif") == 0 ||
            cbz_strcasecmp_ascii(dot, ".bmp")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".gif")  == 0);
}

int cbz_is_epub_filename(const char *filename) {
    if (!filename || filename[0] == '\0') return 0;
    const char *dot = strrchr(filename, '.');
    if (!dot || dot[1] == '\0') return 0;
    return (cbz_strcasecmp_ascii(dot, ".epub") == 0);
}

int cbz_is_mobi_filename(const char *filename) {
    if (!filename || filename[0] == '\0') return 0;
    const char *dot = strrchr(filename, '.');
    if (!dot || dot[1] == '\0') return 0;
    return (cbz_strcasecmp_ascii(dot, ".mobi") == 0 ||
            cbz_strcasecmp_ascii(dot, ".azw")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".azw3") == 0);
}

int cbz_is_sent_filename(const char *filename) {
    if (!filename || filename[0] == '\0') return 0;
    const char *dot = strrchr(filename, '.');
    if (!dot || dot[1] == '\0') return 0;
    return (cbz_strcasecmp_ascii(dot, ".sent")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".sentr") == 0);
}

int cbz_is_archive_filename(const char *filename) {
    if (!filename || filename[0] == '\0') return 0;
    const char *dot = strrchr(filename, '.');
    if (!dot || dot[1] == '\0') return 0;
    return (cbz_strcasecmp_ascii(dot, ".cbz")   == 0 ||
            cbz_strcasecmp_ascii(dot, ".zip")   == 0 ||
            cbz_strcasecmp_ascii(dot, ".epub")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".mobi")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".azw")   == 0 ||
            cbz_strcasecmp_ascii(dot, ".azw3")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".sent")  == 0 ||
            cbz_strcasecmp_ascii(dot, ".sentr") == 0);
}

int cbz_is_sent(const CbzArchive *archive) {
    return archive ? archive->is_sent : 0;
}

int cbz_is_rtl(const CbzArchive *archive) {
    return archive ? archive->is_rtl : 0;
}

int cbz_natural_compare(const char *a, const char *b) {
    if (a == b) return 0;
    if (!a) return -1;
    if (!b) return 1;

    int zero_tiebreak = 0;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a;
        unsigned char cb = (unsigned char)*b;

        if (isdigit(ca) && isdigit(cb)) {
            const char *za = a, *zb = b;
            while (*a == '0') ++a;
            while (*b == '0') ++b;
            size_t lz_a = (size_t)(a - za);
            size_t lz_b = (size_t)(b - zb);

            const char *da = a, *db = b;
            while (isdigit((unsigned char)*a)) ++a;
            while (isdigit((unsigned char)*b)) ++b;
            size_t len_a = (size_t)(a - da);
            size_t len_b = (size_t)(b - db);

            if (len_a != len_b) return (len_a < len_b) ? -1 : 1;
            for (size_t i = 0U; i < len_a; ++i) {
                if (da[i] != db[i]) return ((unsigned char)da[i] < (unsigned char)db[i]) ? -1 : 1;
            }
            if (zero_tiebreak == 0 && lz_a != lz_b) {
                zero_tiebreak = (lz_a > lz_b) ? -1 : 1;
            }
        } else {
            int la = (ca == '\\') ? '/' : tolower(ca);
            int lb = (cb == '\\') ? '/' : tolower(cb);
            if (la != lb) return (la < lb) ? -1 : 1;
            ++a;
            ++b;
        }
    }
    if (*a != *b) return (*a == '\0') ? -1 : 1;
    return zero_tiebreak;
}

static int cbz_page_entry_qsort_cmp(const void *lhs, const void *rhs) {
    const CbzPageEntry *ea = (const CbzPageEntry *)lhs;
    const CbzPageEntry *eb = (const CbzPageEntry *)rhs;
    int cmp = cbz_natural_compare(ea->filename, eb->filename);
    if (cmp != 0) return cmp;
    if (ea->zip_index < eb->zip_index) return -1;
    return (ea->zip_index > eb->zip_index) ? 1 : 0;
}

/* ============================================================================
 * Abertura Unificada: Pasta IMG ou Arquivo CBZ/ZIP
 * ============================================================================ */
#if CBZ_PLATFORM_PS3
static CbzResult cbz_open_img_folder(const char *dirpath, CbzArchive *archive) {
    s32 dfd = -1;
    if (sysLv2FsOpenDir(dirpath, &dfd) != 0) {
        return CBZ_ERR_IO_OPEN;
    }

    uint32_t cap = 64U;
    uint32_t cnt = 0U;
    CbzPageEntry *list = (CbzPageEntry *)calloc(cap, sizeof(CbzPageEntry));
    if (!list) {
        sysLv2FsCloseDir(dfd);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    sysFSDirent dent;
    u64 read_len = 0ULL;
    size_t dlen = strlen(dirpath);

    while (sysLv2FsReadDir(dfd, &dent, &read_len) == 0 && read_len > 0ULL) {
        if (dent.d_name[0] == '\0' || strcmp(dent.d_name, ".") == 0 || strcmp(dent.d_name, "..") == 0) {
            continue;
        }
        if (!cbz_is_supported_image_name(dent.d_name)) {
            continue;
        }

        char full[1024];
        if (dlen > 0U && dirpath[dlen - 1U] == '/') {
            snprintf(full, sizeof(full), "%.700s%.255s", dirpath, dent.d_name);
        } else {
            snprintf(full, sizeof(full), "%.700s/%.255s", dirpath, dent.d_name);
        }

        sysFSStat st;
        memset(&st, 0, sizeof(st));
        if (sysLv2FsStat(full, &st) != 0 || S_ISDIR(st.st_mode) || st.st_size == 0) {
            continue;
        }

        if (cnt >= cap) {
            uint32_t new_cap = cap * 2U;
            CbzPageEntry *tmp = (CbzPageEntry *)realloc(list, new_cap * sizeof(CbzPageEntry));
            if (!tmp) {
                for (uint32_t i = 0U; i < cnt; ++i) free(list[i].filename);
                free(list);
                sysLv2FsCloseDir(dfd);
                return CBZ_ERR_OUT_OF_MEMORY;
            }
            list = tmp;
            cap  = new_cap;
        }

        list[cnt].zip_index   = cnt;
        list[cnt].comp_size   = (uint64_t)st.st_size;
        list[cnt].uncomp_size = (uint64_t)st.st_size;
        list[cnt].filename    = cbz_strdup(full);
        if (!list[cnt].filename) {
            for (uint32_t i = 0U; i < cnt; ++i) free(list[i].filename);
            free(list);
            sysLv2FsCloseDir(dfd);
            return CBZ_ERR_OUT_OF_MEMORY;
        }
        ++cnt;
    }

    sysLv2FsCloseDir(dfd);

    if (cnt == 0U) {
        free(list);
        return CBZ_ERR_NO_IMAGES;
    }

    if (cnt > 1U) {
        qsort(list, cnt, sizeof(CbzPageEntry), cbz_page_entry_qsort_cmp);
    }

    archive->is_img_folder = 1;
    archive->pages         = list;
    archive->page_count    = cnt;
    return CBZ_OK;
}
#endif

/* ============================================================================
 * Parser Leve de EPUB (OPF + Spine + XHTML <img>/<image> para Manga/HQ)
 * ============================================================================ */
typedef struct EpubManifestItem {
    char id[96];
    char href[384];
    char media_type[64];
    int  is_cover;
} EpubManifestItem;

static int epub_strnicmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0U; i < n; ++i) {
        int ca = tolower((unsigned char)a[i]);
        int cb = tolower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
        if (ca == 0) return 0;
    }
    return 0;
}

static const char *epub_stristr(const char *haystack, const char *needle) {
    if (!haystack || !needle || !*needle) return haystack;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; ++p) {
        if (epub_strnicmp(p, needle, nlen) == 0) return p;
    }
    return NULL;
}

static int epub_extract_attr(const char *tag_start, const char *tag_end, const char *attr, char *out, size_t out_sz) {
    if (!tag_start || !tag_end || !attr || !out || out_sz == 0U) return 0;
    out[0] = '\0';
    size_t alen = strlen(attr);
    const char *p = tag_start;
    while (p < tag_end) {
        if (epub_strnicmp(p, attr, alen) == 0) {
            int prev_ok = (p == tag_start) || isspace((unsigned char)p[-1]) || p[-1] == ':';
            const char *q = p + alen;
            while (q < tag_end && isspace((unsigned char)*q)) ++q;
            if (prev_ok && q < tag_end && *q == '=') {
                ++q;
                while (q < tag_end && isspace((unsigned char)*q)) ++q;
                if (q < tag_end && (*q == '"' || *q == '\'')) {
                    char quote = *q++;
                    const char *val_end = q;
                    while (val_end < tag_end && *val_end != quote) ++val_end;
                    size_t len = (size_t)(val_end - q);
                    if (len >= out_sz) len = out_sz - 1U;
                    memcpy(out, q, len);
                    out[len] = '\0';
                    return 1;
                }
            }
        }
        ++p;
    }
    return 0;
}

static void epub_url_decode_inplace(char *s) {
    char *r = s, *w = s;
    while (*r) {
        if (r[0] == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {
            char hex[3] = { r[1], r[2], '\0' };
            *w++ = (char)strtol(hex, NULL, 16);
            r += 3;
        } else if (strncmp(r, "&amp;", 5) == 0) {
            *w++ = '&';
            r += 5;
        } else if (*r == '#' || *r == '?') {
            break;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
}

static void epub_resolve_path(const char *base_dir, const char *rel_href, char *out, size_t out_sz) {
    char clean_rel[384];
    snprintf(clean_rel, sizeof(clean_rel), "%s", rel_href ? rel_href : "");
    epub_url_decode_inplace(clean_rel);

    const char *src = clean_rel;
    if (src[0] == '/') ++src;

    char combined[512];
    if (base_dir && base_dir[0] != '\0' && rel_href && rel_href[0] != '/') {
        snprintf(combined, sizeof(combined), "%s%s", base_dir, src);
    } else {
        snprintf(combined, sizeof(combined), "%s", src);
    }

    /* Normaliza segmentos "." e ".." */
    const char *segs[64];
    int seg_lens[64];
    int sc = 0;
    const char *p = combined;
    while (*p) {
        while (*p == '/' || *p == '\\') ++p;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/' && *p != '\\') ++p;
        int len = (int)(p - start);
        if (len == 1 && start[0] == '.') {
            continue;
        } else if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (sc > 0) --sc;
        } else if (sc < 64) {
            segs[sc] = start;
            seg_lens[sc] = len;
            ++sc;
        }
    }

    size_t pos = 0U;
    for (int i = 0; i < sc && pos + 2U < out_sz; ++i) {
        if (i > 0) out[pos++] = '/';
        size_t copy_n = (size_t)seg_lens[i];
        if (pos + copy_n >= out_sz) copy_n = out_sz - pos - 1U;
        memcpy(out + pos, segs[i], copy_n);
        pos += copy_n;
    }
    out[pos] = '\0';
}

static void epub_dirname(const char *path, char *out_dir, size_t out_sz) {
    if (!path || !out_dir || out_sz == 0U) return;
    const char *slash = strrchr(path, '/');
    if (!slash) {
        out_dir[0] = '\0';
        return;
    }
    size_t len = (size_t)(slash - path + 1);
    if (len >= out_sz) len = out_sz - 1U;
    memcpy(out_dir, path, len);
    out_dir[len] = '\0';
}

static int epub_locate_zip_entry(mz_zip_archive *zip, const char *path, mz_uint *out_idx) {
    if (!zip || !path || path[0] == '\0') return 0;
    int idx = mz_zip_reader_locate_file(zip, path, NULL, 0);
    if (idx >= 0) {
        *out_idx = (mz_uint)idx;
        return 1;
    }
    mz_uint total = mz_zip_reader_get_num_files(zip);
    mz_zip_archive_file_stat st;
    for (mz_uint i = 0U; i < total; ++i) {
        if (mz_zip_reader_is_file_a_directory(zip, i)) continue;
        if (!mz_zip_reader_file_stat(zip, i, &st)) continue;
        if (cbz_strcasecmp_ascii(st.m_filename, path) == 0) {
            *out_idx = i;
            return 1;
        }
    }
    return 0;
}

static char *epub_extract_text_entry(mz_zip_archive *zip, mz_uint idx, size_t max_bytes, size_t *out_len) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(zip, idx, &st)) return NULL;
    if (st.m_is_encrypted || st.m_uncomp_size == 0ULL || st.m_uncomp_size > (mz_uint64)max_bytes) return NULL;
    size_t sz = (size_t)st.m_uncomp_size;
    char *buf = (char *)malloc(sz + 1U);
    if (!buf) return NULL;
    if (!mz_zip_reader_extract_to_mem(zip, idx, buf, sz, 0)) {
        free(buf);
        return NULL;
    }
    buf[sz] = '\0';
    if (out_len) *out_len = sz;
    return buf;
}

static int epub_append_zip_image(
    CbzArchive    *archive,
    mz_uint        zip_idx,
    CbzPageEntry **pages,
    uint32_t      *count,
    uint32_t      *cap,
    int            insert_front
) {
    for (uint32_t i = 0U; i < *count; ++i) {
        if ((*pages)[i].zip_index == (uint32_t)zip_idx) return 1; /* ja existe */
    }
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&archive->zip, zip_idx, &st)) return 0;
    if (st.m_is_encrypted || st.m_uncomp_size == 0ULL) return 0;
    if (!cbz_is_supported_image_name(st.m_filename)) return 0;

    if (*count >= *cap) {
        uint32_t ncap = (*cap == 0U) ? 64U : (*cap * 2U);
        CbzPageEntry *np = (CbzPageEntry *)realloc(*pages, (size_t)ncap * sizeof(CbzPageEntry));
        if (!np) return 0;
        *pages = np;
        *cap   = ncap;
    }
    char *name_copy = cbz_strdup(st.m_filename);
    if (!name_copy) return 0;

    CbzPageEntry ent;
    ent.zip_index   = (uint32_t)zip_idx;
    ent.comp_size   = (uint64_t)st.m_comp_size;
    ent.uncomp_size = (uint64_t)st.m_uncomp_size;
    ent.filename    = name_copy;

    if (insert_front && *count > 0U) {
        memmove(&(*pages)[1], &(*pages)[0], (size_t)(*count) * sizeof(CbzPageEntry));
        (*pages)[0] = ent;
    } else {
        (*pages)[*count] = ent;
    }
    (*count)++;
    return 1;
}

static CbzResult cbz_open_epub_pages(CbzArchive *archive) {
    mz_uint cont_idx = 0U;
    char opf_path[512] = { 0 };

    if (epub_locate_zip_entry(&archive->zip, "META-INF/container.xml", &cont_idx)) {
        char *cxml = epub_extract_text_entry(&archive->zip, cont_idx, 256U * 1024U, NULL);
        if (cxml) {
            const char *rf = epub_stristr(cxml, "<rootfile");
            if (rf) {
                const char *rf_end = strchr(rf, '>');
                if (rf_end) epub_extract_attr(rf, rf_end, "full-path", opf_path, sizeof(opf_path));
            }
            free(cxml);
        }
    }

    mz_uint opf_idx = 0U;
    if (opf_path[0] == '\0' || !epub_locate_zip_entry(&archive->zip, opf_path, &opf_idx)) {
        mz_uint total = mz_zip_reader_get_num_files(&archive->zip);
        mz_zip_archive_file_stat st;
        int found_opf = 0;
        for (mz_uint i = 0U; i < total; ++i) {
            if (!mz_zip_reader_file_stat(&archive->zip, i, &st)) continue;
            size_t flen = strlen(st.m_filename);
            if (flen > 4U && cbz_strcasecmp_ascii(st.m_filename + flen - 4U, ".opf") == 0) {
                snprintf(opf_path, sizeof(opf_path), "%s", st.m_filename);
                opf_idx = i;
                found_opf = 1;
                break;
            }
        }
        if (!found_opf) return CBZ_ERR_NO_IMAGES;
    }

    char *opf = epub_extract_text_entry(&archive->zip, opf_idx, 2U * 1024U * 1024U, NULL);
    if (!opf) return CBZ_ERR_NO_IMAGES;

    char opf_dir[256] = { 0 };
    epub_dirname(opf_path, opf_dir, sizeof(opf_dir));

    /* 1. Coleta <meta name="cover" content="..."/> se existir */
    char cover_meta_id[96] = { 0 };
    const char *mp = opf;
    while ((mp = epub_stristr(mp, "<meta")) != NULL) {
        const char *me = strchr(mp, '>');
        if (!me) break;
        char mname[64], mcont[96];
        if (epub_extract_attr(mp, me, "name", mname, sizeof(mname)) &&
            cbz_strcasecmp_ascii(mname, "cover") == 0) {
            if (epub_extract_attr(mp, me, "content", mcont, sizeof(mcont))) {
                snprintf(cover_meta_id, sizeof(cover_meta_id), "%s", mcont);
                break;
            }
        }
        mp = me + 1;
    }

    /* 2. Coleta itens do <manifest> */
    uint32_t m_cap = 256U, m_cnt = 0U;
    EpubManifestItem *mitems = (EpubManifestItem *)calloc(m_cap, sizeof(EpubManifestItem));
    if (!mitems) {
        free(opf);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    const char *ip = opf;
    while ((ip = epub_stristr(ip, "<item")) != NULL) {
        if (isspace((unsigned char)ip[5])) {
            const char *ie = strchr(ip, '>');
            if (!ie) break;
            if (m_cnt >= m_cap) {
                uint32_t ncap = m_cap * 2U;
                EpubManifestItem *nm = (EpubManifestItem *)realloc(mitems, (size_t)ncap * sizeof(EpubManifestItem));
                if (!nm) break;
                mitems = nm;
                m_cap = ncap;
            }
            EpubManifestItem *it = &mitems[m_cnt];
            memset(it, 0, sizeof(*it));
            char props[96] = { 0 };
            if (epub_extract_attr(ip, ie, "id", it->id, sizeof(it->id)) &&
                epub_extract_attr(ip, ie, "href", it->href, sizeof(it->href))) {
                epub_extract_attr(ip, ie, "media-type", it->media_type, sizeof(it->media_type));
                epub_extract_attr(ip, ie, "properties", props, sizeof(props));
                if (epub_stristr(props, "cover-image") != NULL ||
                    (cover_meta_id[0] != '\0' && strcmp(it->id, cover_meta_id) == 0)) {
                    it->is_cover = 1;
                }
                m_cnt++;
            }
            ip = ie + 1;
        } else {
            ip += 5;
        }
    }

    /* 3. Verifica <spine page-progression-direction="rtl"> e percorre <itemref> */
    CbzPageEntry *pages = NULL;
    uint32_t p_cnt = 0U, p_cap = 0U;

    const char *sp = epub_stristr(opf, "<spine");
    if (sp) {
        const char *se = strchr(sp, '>');
        if (se) {
            char dir_val[32];
            if (epub_extract_attr(sp, se, "page-progression-direction", dir_val, sizeof(dir_val)) &&
                cbz_strcasecmp_ascii(dir_val, "rtl") == 0) {
                archive->is_rtl = 1;
            }
        }
        const char *rp = sp;
        while ((rp = epub_stristr(rp, "<itemref")) != NULL) {
            const char *re = strchr(rp, '>');
            if (!re) break;
            char idref[96];
            if (epub_extract_attr(rp, re, "idref", idref, sizeof(idref))) {
                const EpubManifestItem *found = NULL;
                for (uint32_t k = 0U; k < m_cnt; ++k) {
                    if (strcmp(mitems[k].id, idref) == 0) {
                        found = &mitems[k];
                        break;
                    }
                }
                if (found) {
                    char resolved[512];
                    epub_resolve_path(opf_dir, found->href, resolved, sizeof(resolved));
                    mz_uint zidx = 0U;
                    if (epub_locate_zip_entry(&archive->zip, resolved, &zidx)) {
                        if (cbz_is_supported_image_name(resolved)) {
                            epub_append_zip_image(archive, zidx, &pages, &p_cnt, &p_cap, 0);
                        } else {
                            char *xhtml = epub_extract_text_entry(&archive->zip, zidx, 512U * 1024U, NULL);
                            if (xhtml) {
                                char xdir[256] = { 0 };
                                epub_dirname(resolved, xdir, sizeof(xdir));
                                const char *xp = xhtml;
                                while (*xp) {
                                    const char *tag_img   = epub_stristr(xp, "<img");
                                    const char *tag_image = epub_stristr(xp, "<image");
                                    const char *tag = NULL;
                                    if (tag_img && tag_image) tag = (tag_img < tag_image) ? tag_img : tag_image;
                                    else tag = tag_img ? tag_img : tag_image;
                                    if (!tag) break;
                                    const char *te = strchr(tag, '>');
                                    if (!te) break;
                                    char src[384] = { 0 };
                                    if (!epub_extract_attr(tag, te, "src", src, sizeof(src))) {
                                        epub_extract_attr(tag, te, "href", src, sizeof(src));
                                    }
                                    if (src[0] != '\0') {
                                        char img_path[512];
                                        epub_resolve_path(xdir, src, img_path, sizeof(img_path));
                                        mz_uint izidx = 0U;
                                        if (epub_locate_zip_entry(&archive->zip, img_path, &izidx)) {
                                            epub_append_zip_image(archive, izidx, &pages, &p_cnt, &p_cap, 0);
                                        }
                                    }
                                    xp = te + 1;
                                }
                                free(xhtml);
                            }
                        }
                    }
                }
            }
            rp = re + 1;
        }
    }

    /* 4. Garante que a capa (se existir no manifest) fique disponivel se nao estiver no spine */
    for (uint32_t k = 0U; k < m_cnt; ++k) {
        if (mitems[k].is_cover) {
            char cov_path[512];
            epub_resolve_path(opf_dir, mitems[k].href, cov_path, sizeof(cov_path));
            mz_uint czidx = 0U;
            if (epub_locate_zip_entry(&archive->zip, cov_path, &czidx)) {
                epub_append_zip_image(archive, czidx, &pages, &p_cnt, &p_cap, 1);
            }
            break;
        }
    }

    free(mitems);
    free(opf);

    if (p_cnt == 0U) {
        free(pages);
        return CBZ_ERR_NO_IMAGES;
    }

    archive->pages      = pages;
    archive->page_count = p_cnt;
    return CBZ_OK;
}

/* ============================================================================
 * MOBI / AZW3: indexa as imagens e reaproveita o mesmo pipeline de paginas
 * ============================================================================ */
static size_t cbz_mobi_read(void *opaque, uint64_t off, void *buf, size_t n) {
    return cbz_miniz_read_callback(opaque, (mz_uint64)off, buf, n);
}

static int cbz_stream_is_mobi(CbzFileStream *stream) {
    uint8_t magic[8];
    return cbz_mobi_read(stream, 60ULL, magic, sizeof(magic)) == sizeof(magic) &&
           memcmp(magic, "BOOKMOBI", 8) == 0;
}

static CbzResult cbz_open_mobi(CbzArchive *archive) {
    mm_book book;
    mm_result r = mm_index(&book, cbz_mobi_read, &archive->stream, archive->stream.file_size);
    switch (r) {
        case MM_OK:          break;
        case MM_ERR_DRM:     return CBZ_ERR_DRM;
        case MM_ERR_MEMORY:  return CBZ_ERR_OUT_OF_MEMORY;
        case MM_ERR_NOPAGES: return CBZ_ERR_NO_IMAGES;
        case MM_ERR_READ:    return CBZ_ERR_IO_READ;
        default:             return CBZ_ERR_UNSUPPORTED_FMT;
    }

    archive->pages = (CbzPageEntry *)calloc((size_t)book.count, sizeof(CbzPageEntry));
    if (!archive->pages) {
        mm_free(&book);
        return CBZ_ERR_OUT_OF_MEMORY;
    }
    archive->is_mobi = 1;
    for (int i = 0; i < book.count; ++i) {
        char name[24];
        snprintf(name, sizeof(name), "pagina%05d", i + 1);
        char *ncopy = cbz_strdup(name);
        if (!ncopy) {
            mm_free(&book);
            return CBZ_ERR_OUT_OF_MEMORY;
        }
        archive->pages[i].zip_index   = book.pages[i].offset; /* offset no arquivo */
        archive->pages[i].comp_size   = book.pages[i].size;
        archive->pages[i].uncomp_size = book.pages[i].size;
        archive->pages[i].filename    = ncopy;
        archive->page_count = (uint32_t)i + 1U;
    }
    mm_free(&book);
    return CBZ_OK;
}

CbzResult cbz_open(const char *filepath, CbzArchive **out_archive) {
    if (!filepath || filepath[0] == '\0' || !out_archive) {
        return CBZ_ERR_INVALID_ARG;
    }
    *out_archive = NULL;

    CbzArchive *archive = (CbzArchive *)calloc(1U, sizeof(CbzArchive));
    if (!archive) return CBZ_ERR_OUT_OF_MEMORY;

#if CBZ_PLATFORM_PS3
    archive->stream.fd = -1;
    sys_mutex_attr_t mutex_attr;
    sysMutexAttrInitialize(mutex_attr);
    if (sysMutexCreate(&archive->io_mutex, &mutex_attr) != 0) {
        free(archive);
        return CBZ_ERR_MUTEX;
    }
    archive->mutex_initialized = 1;

    /* Detecta capitulo remoto via SENTRYweb HTTP ("swchap://<id>?pages=<N>") */
    if (strncmp(filepath, "swchap://", 9) == 0) {
        char cid[128];
        uint32_t pcnt = 0U;
        const char *id_start = filepath + 9;
        const char *q = strchr(id_start, '?');
        size_t id_len = q ? (size_t)(q - id_start) : strlen(id_start);
        if (id_len == 0U || id_len >= sizeof(cid)) {
            cbz_close(archive);
            return CBZ_ERR_INVALID_ARG;
        }
        memcpy(cid, id_start, id_len);
        cid[id_len] = '\0';
        if (q) {
            const char *pp = strstr(q, "pages=");
            if (pp) pcnt = (uint32_t)atoi(pp + 6);
        }
        if (pcnt == 0U) pcnt = 1U;
        if (pcnt > 2000U) pcnt = 2000U;

        archive->pages = (CbzPageEntry *)calloc(pcnt, sizeof(CbzPageEntry));
        if (!archive->pages) {
            cbz_close(archive);
            return CBZ_ERR_OUT_OF_MEMORY;
        }
        archive->is_http_chapter = 1;
        archive->page_count      = pcnt;
        for (uint32_t i = 0U; i < pcnt; ++i) {
            char url[256];
            snprintf(url, sizeof(url), "/api/chapters/%s/page/%u", cid, i);
            archive->pages[i].filename = cbz_strdup(url);
        }
        *out_archive = archive;
        return CBZ_OK;
    }

    /* Detecta pasta de imagens IMG remota via SMB ("smb://<rel_dir>") */
    if (strncmp(filepath, "smb://", 6) == 0) {
        int is_dir = 0;
        uint64_t sz = 0ULL;
        if (sentry_smb_stat(filepath + 6, &is_dir, &sz) == 0 && is_dir) {
            SentrySmbEntry *ents = NULL;
            int cnt = 0;
            if (sentry_smb_list_dir(filepath + 6, &ents, &cnt) != 0 || cnt <= 0) {
                free(ents);
                cbz_close(archive);
                return CBZ_ERR_NO_IMAGES;
            }
            uint32_t img_cnt = 0U;
            for (int i = 0; i < cnt; ++i) {
                if (!ents[i].is_dir && cbz_is_supported_image_name(ents[i].name)) img_cnt++;
            }
            if (img_cnt == 0U) {
                free(ents);
                cbz_close(archive);
                return CBZ_ERR_NO_IMAGES;
            }
            archive->pages = (CbzPageEntry *)calloc(img_cnt, sizeof(CbzPageEntry));
            if (!archive->pages) {
                free(ents);
                cbz_close(archive);
                return CBZ_ERR_OUT_OF_MEMORY;
            }
            archive->is_img_folder = 1;
            uint32_t k = 0U;
            for (int i = 0; i < cnt && k < img_cnt; ++i) {
                if (!ents[i].is_dir && cbz_is_supported_image_name(ents[i].name)) {
                    char full[512];
                    snprintf(full, sizeof(full), "%.300s/%.190s", filepath, ents[i].name);
                    archive->pages[k].filename    = cbz_strdup(full);
                    archive->pages[k].uncomp_size = ents[i].size_bytes;
                    archive->pages[k].comp_size   = ents[i].size_bytes;
                    k++;
                }
            }
            free(ents);
            archive->page_count = k;
            if (k > 1U) qsort(archive->pages, k, sizeof(CbzPageEntry), cbz_page_entry_qsort_cmp);
            *out_archive = archive;
            return CBZ_OK;
        }
    }

    /* Detecta pasta de imagens IMG em USB NTFS / exFAT ("ntfs0:/..." ou "exfat0:/...") */
    if (sentry_extfs_is_path(filepath)) {
        int is_dir = 0;
        uint64_t sz = 0ULL;
        if (sentry_extfs_stat(filepath, &is_dir, &sz) == 0 && is_dir) {
            SentryExtFsEntry *ents = NULL;
            int cnt = 0;
            if (sentry_extfs_list_dir(filepath, &ents, &cnt) != 0 || cnt <= 0) {
                free(ents);
                cbz_close(archive);
                return CBZ_ERR_NO_IMAGES;
            }
            uint32_t img_cnt = 0U;
            for (int i = 0; i < cnt; ++i) {
                if (!ents[i].is_dir && cbz_is_supported_image_name(ents[i].name)) img_cnt++;
            }
            if (img_cnt == 0U) {
                free(ents);
                cbz_close(archive);
                return CBZ_ERR_NO_IMAGES;
            }
            archive->pages = (CbzPageEntry *)calloc(img_cnt, sizeof(CbzPageEntry));
            if (!archive->pages) {
                free(ents);
                cbz_close(archive);
                return CBZ_ERR_OUT_OF_MEMORY;
            }
            archive->is_img_folder = 1;
            uint32_t k = 0U;
            for (int i = 0; i < cnt && k < img_cnt; ++i) {
                if (!ents[i].is_dir && cbz_is_supported_image_name(ents[i].name)) {
                    char full[512];
                    snprintf(full, sizeof(full), "%.300s/%.190s", filepath, ents[i].name);
                    archive->pages[k].filename    = cbz_strdup(full);
                    archive->pages[k].uncomp_size = ents[i].size_bytes;
                    archive->pages[k].comp_size   = ents[i].size_bytes;
                    k++;
                }
            }
            free(ents);
            archive->page_count = k;
            if (k > 1U) qsort(archive->pages, k, sizeof(CbzPageEntry), cbz_page_entry_qsort_cmp);
            *out_archive = archive;
            return CBZ_OK;
        }
    }

    /* Detecta se o caminho e uma pasta de imagens (IMG) */
    sysFSStat path_st;
    memset(&path_st, 0, sizeof(path_st));
    if (sysLv2FsStat(filepath, &path_st) == 0 && S_ISDIR(path_st.st_mode)) {
        CbzResult ires = cbz_open_img_folder(filepath, archive);
        if (ires != CBZ_OK) {
            cbz_close(archive);
            return ires;
        }
        *out_archive = archive;
        return CBZ_OK;
    }
#endif

    if (cbz_stream_open(&archive->stream, filepath) != 0) {
        /* Suporte a subcapitulo virtual dentro de um CBZ de volume: "caminho.cbz#Subpasta/" */
        const char *hash = strchr(filepath, '#');
        if (hash && hash > filepath) {
            char base_path[512];
            size_t blen = (size_t)(hash - filepath);
            if (blen >= sizeof(base_path)) blen = sizeof(base_path) - 1U;
            memcpy(base_path, filepath, blen);
            base_path[blen] = '\0';
            if (cbz_stream_open(&archive->stream, base_path) != 0) {
                cbz_close(archive);
                return CBZ_ERR_IO_OPEN;
            }
        } else {
            cbz_close(archive);
            return CBZ_ERR_IO_OPEN;
        }
    }

    const char *sub_prefix = NULL;
    size_t      sub_len    = 0U;
    {
        const char *hash = strchr(filepath, '#');
        if (hash && hash[1] != '\0') {
            sub_prefix = hash + 1;
            sub_len    = strlen(sub_prefix);
        }
    }

    if (archive->stream.file_size < 22ULL) {
        cbz_close(archive);
        return CBZ_ERR_ZIP_INVALID;
    }

    if (sent_probe_magic(cbz_mobi_read, &archive->stream)) {
        CbzResult sres = CBZ_ERR_UNSUPPORTED_FMT;
        archive->sent = sent_open(cbz_mobi_read, &archive->stream, archive->stream.file_size, &sres);
        if (!archive->sent) {
            cbz_close(archive);
            return sres;
        }
        archive->is_sent    = 1;
        archive->is_rtl     = sent_is_rtl(archive->sent);
        archive->page_count = sent_get_logical_page_count(archive->sent);
        *out_archive = archive;
        return CBZ_OK;
    }

    if (cbz_stream_is_mobi(&archive->stream)) {
        CbzResult mres = cbz_open_mobi(archive);
        if (mres != CBZ_OK) {
            cbz_close(archive);
            return mres;
        }
        *out_archive = archive;
        return CBZ_OK;
    }

    mz_zip_zero_struct(&archive->zip);
    archive->zip.m_pRead      = cbz_miniz_read_callback;
    archive->zip.m_pIO_opaque = &archive->stream;

    if (!mz_zip_reader_init(&archive->zip, archive->stream.file_size, 0)) {
        cbz_close(archive);
        return CBZ_ERR_ZIP_INVALID;
    }
    archive->zip_initialized = 1;
    archive->is_epub         = cbz_is_epub_filename(filepath);

    if (archive->is_epub) {
        if (cbz_open_epub_pages(archive) == CBZ_OK && archive->page_count > 0U) {
            *out_archive = archive;
            return CBZ_OK;
        }
    }

    mz_uint total_entries = mz_zip_reader_get_num_files(&archive->zip);
    if (total_entries == 0U) {
        cbz_close(archive);
        return CBZ_ERR_NO_IMAGES;
    }

    uint32_t image_count = 0U;
    mz_zip_archive_file_stat stat;
    for (mz_uint i = 0U; i < total_entries; ++i) {
        if (mz_zip_reader_is_file_a_directory(&archive->zip, i)) continue;
        if (!mz_zip_reader_file_stat(&archive->zip, i, &stat)) continue;
        if (stat.m_is_encrypted || stat.m_uncomp_size == 0ULL) continue;
        if (sub_prefix && strncmp(stat.m_filename, sub_prefix, sub_len) != 0) continue;
        if (cbz_is_supported_image_name(stat.m_filename)) ++image_count;
    }

    if (image_count == 0U) {
        cbz_close(archive);
        return CBZ_ERR_NO_IMAGES;
    }

    archive->pages = (CbzPageEntry *)calloc(image_count, sizeof(CbzPageEntry));
    if (!archive->pages) {
        cbz_close(archive);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    uint32_t out_idx = 0U;
    for (mz_uint i = 0U; i < total_entries && out_idx < image_count; ++i) {
        if (mz_zip_reader_is_file_a_directory(&archive->zip, i)) continue;
        if (!mz_zip_reader_file_stat(&archive->zip, i, &stat)) continue;
        if (stat.m_is_encrypted || stat.m_uncomp_size == 0ULL) continue;
        if (sub_prefix && strncmp(stat.m_filename, sub_prefix, sub_len) != 0) continue;
        if (!cbz_is_supported_image_name(stat.m_filename)) continue;

        char *name_copy = cbz_strdup(stat.m_filename);
        if (!name_copy) {
            archive->page_count = out_idx;
            cbz_close(archive);
            return CBZ_ERR_OUT_OF_MEMORY;
        }
        archive->pages[out_idx].zip_index   = (uint32_t)i;
        archive->pages[out_idx].comp_size   = (uint64_t)stat.m_comp_size;
        archive->pages[out_idx].uncomp_size = (uint64_t)stat.m_uncomp_size;
        archive->pages[out_idx].filename    = name_copy;
        ++out_idx;
    }

    archive->page_count = out_idx;
    if (archive->page_count > 1U) {
        qsort(archive->pages, archive->page_count, sizeof(CbzPageEntry), cbz_page_entry_qsort_cmp);
    }

    *out_archive = archive;
    return CBZ_OK;
}

static int cbz_prefix_qsort_cmp(const void *a, const void *b) {
    return cbz_natural_compare((const char *)a, (const char *)b);
}

int cbz_scan_internal_chapters(const char *filepath, char out_prefixes[][160], int max_chapters) {
    if (!filepath || !out_prefixes || max_chapters <= 1) return 0;
    if (cbz_is_epub_filename(filepath) || strncmp(filepath, "sw", 2) == 0) return 0;

    CbzFileStream stream;
    if (cbz_stream_open(&stream, filepath) != 0) return 0;
    if (stream.file_size < 22ULL) {
        cbz_stream_close(&stream);
        return 0;
    }

    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    zip.m_pRead      = cbz_miniz_read_callback;
    zip.m_pIO_opaque = &stream;
    if (!mz_zip_reader_init(&zip, stream.file_size, 0)) {
        cbz_stream_close(&stream);
        return 0;
    }

    int count = 0;
    mz_uint total = mz_zip_reader_get_num_files(&zip);
    mz_zip_archive_file_stat st;
    for (mz_uint i = 0U; i < total; ++i) {
        if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;
        if (st.m_is_encrypted || st.m_uncomp_size == 0ULL) continue;
        if (!cbz_is_supported_image_name(st.m_filename)) continue;

        const char *slash = strrchr(st.m_filename, '/');
        if (!slash) continue;
        size_t plen = (size_t)(slash - st.m_filename + 1);
        if (plen >= 160U) continue;

        char pref[160];
        memcpy(pref, st.m_filename, plen);
        pref[plen] = '\0';

        int dup = 0;
        for (int k = 0; k < count; ++k) {
            if (strcmp(out_prefixes[k], pref) == 0) {
                dup = 1;
                break;
            }
        }
        if (!dup && count < max_chapters) {
            memcpy(out_prefixes[count], pref, plen + 1U);
            count++;
        }
    }

    mz_zip_reader_end(&zip);
    cbz_stream_close(&stream);

    if (count < 2) return 0;
    qsort(out_prefixes, (size_t)count, 160U, cbz_prefix_qsort_cmp);
    return count;
}

void cbz_close(CbzArchive *archive) {
    if (!archive) return;
    if (archive->sent) {
        sent_close(archive->sent);
        archive->sent = NULL;
    }
    if (archive->pages) {
        for (uint32_t i = 0U; i < archive->page_count; ++i) {
            free(archive->pages[i].filename);
        }
        free(archive->pages);
        archive->pages      = NULL;
        archive->page_count = 0U;
    }
    if (archive->zip_initialized) {
        mz_zip_reader_end(&archive->zip);
        archive->zip_initialized = 0;
    }
    cbz_stream_close(&archive->stream);
#if CBZ_PLATFORM_PS3
    if (archive->mutex_initialized) {
        sysMutexDestroy(archive->io_mutex);
        archive->mutex_initialized = 0;
    }
#endif
    free(archive);
}

uint32_t cbz_get_page_count(const CbzArchive *archive) {
    return archive ? archive->page_count : 0U;
}

const CbzPageEntry *cbz_get_page_entry(const CbzArchive *archive, uint32_t page_index) {
    if (!archive || page_index >= archive->page_count) return NULL;
    return &archive->pages[page_index];
}

/* ============================================================================
 * Auto-Crop Seguro de Bordas Brancas/Pretas (Opcional, ativado nos Ajustes)
 * ============================================================================ */
static int is_margin_pixel(const uint8_t *p) {
    int r = p[0], g = p[1], b = p[2];
    int bright = (r >= 242 && g >= 242 && b >= 242);
    int dark   = (r <= 14  && g <= 14  && b <= 14);
    return bright || dark;
}

static void detect_auto_crop_box(
    const uint8_t *rgba,
    uint32_t       w,
    uint32_t       h,
    uint32_t      *out_x0,
    uint32_t      *out_y0,
    uint32_t      *out_cw,
    uint32_t      *out_ch
) {
    *out_x0 = 0U;
    *out_y0 = 0U;
    *out_cw = w;
    *out_ch = h;

    if (!g_auto_crop_enabled || w < 128U || h < 128U) return;

    const uint32_t max_crop_x = w / 6U; /* Limita corte maximo a ~16% por lado */
    const uint32_t max_crop_y = h / 6U;
    const size_t row_bytes = (size_t)w * 4U;

    uint32_t x0 = 0U, x1 = w - 1U, y0 = 0U, y1 = h - 1U;
    uint32_t step_x = (w > 400U) ? 4U : 2U;
    uint32_t step_y = (h > 400U) ? 4U : 2U;

    while (x0 < max_crop_x) {
        int content = 0;
        for (uint32_t y = 0U; y < h; y += step_y) {
            if (!is_margin_pixel(rgba + ((size_t)y * row_bytes) + ((size_t)x0 * 4U))) {
                content = 1;
                break;
            }
        }
        if (content) break;
        ++x0;
    }

    while (x1 > w - 1U - max_crop_x && x1 > x0 + 64U) {
        int content = 0;
        for (uint32_t y = 0U; y < h; y += step_y) {
            if (!is_margin_pixel(rgba + ((size_t)y * row_bytes) + ((size_t)x1 * 4U))) {
                content = 1;
                break;
            }
        }
        if (content) break;
        --x1;
    }

    while (y0 < max_crop_y) {
        int content = 0;
        const uint8_t *row = rgba + ((size_t)y0 * row_bytes);
        for (uint32_t x = x0; x <= x1; x += step_x) {
            if (!is_margin_pixel(row + ((size_t)x * 4U))) {
                content = 1;
                break;
            }
        }
        if (content) break;
        ++y0;
    }

    while (y1 > h - 1U - max_crop_y && y1 > y0 + 64U) {
        int content = 0;
        const uint8_t *row = rgba + ((size_t)y1 * row_bytes);
        for (uint32_t x = x0; x <= x1; x += step_x) {
            if (!is_margin_pixel(row + ((size_t)x * 4U))) {
                content = 1;
                break;
            }
        }
        if (content) break;
        --y1;
    }

    *out_x0 = x0;
    *out_y0 = y0;
    *out_cw = (x1 - x0) + 1U;
    *out_ch = (y1 - y0) + 1U;
}

/* ============================================================================
 * Conversao de Pixels e Downscaler Box/Area-Filter (Suporta Crop Sub-Retangulo)
 * ============================================================================ */
static inline uint32_t cbz_pack_pixel(uint8_t r, uint8_t g, uint8_t b, uint8_t a, CbzPixelFormat fmt) {
    if (fmt == CBZ_PIXEL_FMT_RSX_ARGB8888) {
        return cbz_pack_rsx_argb8888(r, g, b, a);
    }
#if CBZ_IS_BIG_ENDIAN
    return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | (uint32_t)a;
#else
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
#endif
}

static void cbz_convert_region_1to1(
    const uint8_t *src_rgba,
    uint32_t       src_full_w,
    uint32_t       crop_x0,
    uint32_t       crop_y0,
    uint32_t       crop_w,
    uint32_t       slice_y_start,
    uint8_t       *dst_buf,
    uint32_t       dst_stride,
    uint32_t       slice_h,
    CbzPixelFormat fmt
) {
    const size_t src_row_bytes = (size_t)src_full_w * 4U;
    const size_t active_bytes  = (size_t)crop_w * 4U;
    const size_t pad_bytes     = (dst_stride > active_bytes) ? (dst_stride - active_bytes) : 0U;

    for (uint32_t y = 0U; y < slice_h; ++y) {
        const uint8_t *src_row = src_rgba + ((size_t)(crop_y0 + slice_y_start + y) * src_row_bytes) + ((size_t)crop_x0 * 4U);
        uint32_t      *dst_row = (uint32_t *)(dst_buf + ((size_t)y * dst_stride));

        if (fmt == CBZ_PIXEL_FMT_RSX_ARGB8888) {
            for (uint32_t x = 0U; x < crop_w; ++x) {
                const uint8_t *p = src_row + ((size_t)x * 4U);
                dst_row[x] = cbz_pack_rsx_argb8888(p[0], p[1], p[2], p[3]);
            }
        } else {
            memcpy(dst_row, src_row, active_bytes);
        }

        if (pad_bytes > 0U) {
            memset(((uint8_t *)dst_row) + active_bytes, 0, pad_bytes);
        }
    }
}

static void cbz_downscale_region_box(
    const uint8_t *src_rgba,
    uint32_t       src_full_w,
    uint32_t       crop_x0,
    uint32_t       crop_y0,
    uint32_t       src_w,
    uint32_t       src_h,
    uint8_t       *dst_buf,
    uint32_t       dst_stride,
    uint32_t       total_dst_w,
    uint32_t       total_dst_h,
    uint32_t       dst_y_offset,
    uint32_t       slice_h,
    CbzPixelFormat fmt
) {
    const size_t src_row_bytes = (size_t)src_full_w * 4U;
    const size_t active_bytes  = (size_t)total_dst_w * 4U;
    const size_t pad_bytes     = (dst_stride > active_bytes) ? (dst_stride - active_bytes) : 0U;

    for (uint32_t ly = 0U; ly < slice_h; ++ly) {
        uint32_t gy  = dst_y_offset + ly;
        uint32_t sy0 = (uint32_t)(((uint64_t)gy * (uint64_t)src_h) / (uint64_t)total_dst_h);
        uint32_t sy1 = (uint32_t)(((uint64_t)(gy + 1U) * (uint64_t)src_h) / (uint64_t)total_dst_h);
        if (sy1 <= sy0) sy1 = sy0 + 1U;
        if (sy1 > src_h) sy1 = src_h;

        uint32_t *dst_row = (uint32_t *)(dst_buf + ((size_t)ly * dst_stride));

        for (uint32_t dx = 0U; dx < total_dst_w; ++dx) {
            uint32_t sx0 = (uint32_t)(((uint64_t)dx * (uint64_t)src_w) / (uint64_t)total_dst_w);
            uint32_t sx1 = (uint32_t)(((uint64_t)(dx + 1U) * (uint64_t)src_w) / (uint64_t)total_dst_w);
            if (sx1 <= sx0) sx1 = sx0 + 1U;
            if (sx1 > src_w) sx1 = src_w;

            uint32_t sr = 0U, sg = 0U, sb = 0U, sa = 0U, cnt = 0U;
            for (uint32_t sy = sy0; sy < sy1; ++sy) {
                const uint8_t *p = src_rgba + ((size_t)(crop_y0 + sy) * src_row_bytes) + ((size_t)(crop_x0 + sx0) * 4U);
                for (uint32_t sx = sx0; sx < sx1; ++sx) {
                    sr += p[0]; sg += p[1]; sb += p[2]; sa += p[3];
                    p += 4;
                    ++cnt;
                }
            }

            uint32_t half = cnt >> 1;
            dst_row[dx] = cbz_pack_pixel(
                (uint8_t)((sr + half) / cnt),
                (uint8_t)((sg + half) / cnt),
                (uint8_t)((sb + half) / cnt),
                (uint8_t)((sa + half) / cnt),
                fmt
            );
        }

        if (pad_bytes > 0U) {
            memset(((uint8_t *)dst_row) + active_bytes, 0, pad_bytes);
        }
    }
}

/* ============================================================================
 * Layout, Extracao e Pipeline Principal
 * ============================================================================ */
static CbzPageLayout cbz_detect_layout(uint32_t orig_w, uint32_t orig_h, CbzLoadMode mode) {
    if (mode == CBZ_LOAD_MODE_PAGED)   return CBZ_LAYOUT_PAGED;
    if (mode == CBZ_LOAD_MODE_WEBTOON) return CBZ_LAYOUT_WEBTOON;

    uint64_t h_scaled = (uint64_t)orig_h * (uint64_t)CBZ_WEBTOON_RATIO_DEN;
    uint64_t w_thresh = (uint64_t)orig_w * (uint64_t)CBZ_WEBTOON_RATIO_NUM;
    if (h_scaled > w_thresh) return CBZ_LAYOUT_WEBTOON;
    if (orig_h > CBZ_MAX_PAGED_DIM && (uint64_t)orig_h >= ((uint64_t)orig_w * 2ULL)) {
        return CBZ_LAYOUT_WEBTOON;
    }
    return CBZ_LAYOUT_PAGED;
}

static void cbz_compute_target_dims(
    uint32_t       orig_w,
    uint32_t       orig_h,
    CbzPageLayout  layout,
    uint32_t      *out_w,
    uint32_t      *out_h
) {
    if (layout == CBZ_LAYOUT_PAGED) {
        if (orig_w <= CBZ_MAX_PAGED_DIM && orig_h <= CBZ_MAX_PAGED_DIM) {
            *out_w = orig_w;
            *out_h = orig_h;
            return;
        }
        if (orig_w >= orig_h) {
            *out_w = CBZ_MAX_PAGED_DIM;
            uint32_t h = (uint32_t)(((uint64_t)orig_h * CBZ_MAX_PAGED_DIM + (orig_w / 2U)) / orig_w);
            *out_h = (h > 0U) ? h : 1U;
        } else {
            *out_h = CBZ_MAX_PAGED_DIM;
            uint32_t w = (uint32_t)(((uint64_t)orig_w * CBZ_MAX_PAGED_DIM + (orig_h / 2U)) / orig_h);
            *out_w = (w > 0U) ? w : 1U;
        }
    } else {
        if (orig_w <= CBZ_MAX_WEBTOON_WIDTH) {
            *out_w = orig_w;
            *out_h = orig_h;
        } else {
            *out_w = CBZ_MAX_WEBTOON_WIDTH;
            uint32_t h = (uint32_t)(((uint64_t)orig_h * CBZ_MAX_WEBTOON_WIDTH + (orig_w / 2U)) / orig_w);
            *out_h = (h > 0U) ? h : 1U;
        }
    }
}

static CbzResult cbz_extract_entry_to_memory(
    CbzArchive *archive,
    uint32_t    page_index,
    uint8_t   **out_buf,
    size_t     *out_size
) {
    *out_buf  = NULL;
    *out_size = 0U;

    const CbzPageEntry *entry = &archive->pages[page_index];
    if (archive->is_http_chapter) {
        if (!entry->filename) return CBZ_ERR_INVALID_ARG;
        int rc = sentry_net_http_get(entry->filename, out_buf, out_size,
                                     CBZ_MAX_COMPRESSED_PAGE_BYTES, 8000);
        return (rc == 0 && *out_buf && *out_size > 0U) ? CBZ_OK : CBZ_ERR_IO_READ;
    }
    if (archive->is_img_folder) {
        return cbz_read_entire_disk_file(entry->filename, out_buf, out_size);
    }

    if (entry->uncomp_size == 0ULL || entry->uncomp_size > (uint64_t)CBZ_MAX_COMPRESSED_PAGE_BYTES) {
        return CBZ_ERR_IMAGE_TOO_LARGE;
    }

    size_t alloc_size = (size_t)entry->uncomp_size;
    uint8_t *buf = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, cbz_align_up(alloc_size, CBZ_RSX_ADDR_ALIGN));
    if (!buf) return CBZ_ERR_OUT_OF_MEMORY;

    if (cbz_lock_io(archive) != 0) {
        free(buf);
        return CBZ_ERR_MUTEX;
    }

    int ok;
    if (archive->is_mobi) {
        /* a imagem fica sem compressao dentro do MOBI: leitura direta por offset */
        ok = cbz_miniz_read_callback(&archive->stream, (mz_uint64)entry->zip_index,
                                     buf, alloc_size) == alloc_size;
    } else {
        ok = mz_zip_reader_extract_to_mem(&archive->zip, entry->zip_index, buf, alloc_size, 0) ? 1 : 0;
    }
    cbz_unlock_io(archive);

    if (!ok) {
        free(buf);
        return CBZ_ERR_IO_READ;
    }

    *out_buf  = buf;
    *out_size = alloc_size;
    return CBZ_OK;
}

#if CBZ_PLATFORM_PS3
/* ============================================================================
 * Decodificador JPEG Direto via libjpeg 8.0 (Streaming Direto para Slices RSX)
 *   - 5x a 10x mais rapido que stb_image na PPU Cell BE (JDCT_IFAST + sem fancy upsampling)
 *   - ZERO buffer intermediario raw_rgba -> metade da RAM em Webtoons 720x8500+!
 *   - DCT scaling nativo (1/2, 1/4, 1/8) para capas/paginas 4K sem box downscale!
 * ============================================================================ */
typedef struct CbzJpegErr {
    struct jpeg_error_mgr pub;
    jmp_buf               setjmp_buf;
} CbzJpegErr;

static void cbz_jpeg_error_exit(j_common_ptr cinfo) {
    CbzJpegErr *err = (CbzJpegErr *)cinfo->err;
    longjmp(err->setjmp_buf, 1);
}

static CbzResult cbz_load_page_jpeg_direct(
    const uint8_t  *comp_buf,
    size_t          comp_size,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
) {
    if (!comp_buf || comp_size < 4U || comp_buf[0] != 0xFFU || comp_buf[1] != 0xD8U) {
        return CBZ_ERR_UNSUPPORTED_FMT;
    }

    struct jpeg_decompress_struct cinfo;
    CbzJpegErr jerr;
    uint8_t *volatile scan_buf = NULL;
    CbzDecodedPage tmp;
    memset(&tmp, 0, sizeof(tmp));

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = cbz_jpeg_error_exit;
    if (setjmp(jerr.setjmp_buf)) {
        free(scan_buf);
        cbz_free_page(&tmp);
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_UNSUPPORTED_FMT;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (unsigned char *)comp_buf, (unsigned long)comp_size);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_UNSUPPORTED_FMT;
    }

    uint32_t orig_w = (uint32_t)cinfo.image_width;
    uint32_t orig_h = (uint32_t)cinfo.image_height;
    if (orig_w == 0U || orig_h == 0U) {
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_DECODE_FAILED;
    }

    CbzPageLayout layout = cbz_detect_layout(orig_w, orig_h, mode);

    /* Se auto-crop estiver ligado em pagina comum, usa o caminho geral com crop */
    if (layout == CBZ_LAYOUT_PAGED && g_auto_crop_enabled) {
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_UNSUPPORTED_FMT;
    }

    unsigned int denom = 1U;
    if (layout == CBZ_LAYOUT_PAGED) {
        while (denom < 8U &&
               (((orig_w + denom - 1U) / denom) > CBZ_MAX_PAGED_DIM ||
                ((orig_h + denom - 1U) / denom) > CBZ_MAX_PAGED_DIM)) {
            denom <<= 1;
        }
    } else {
        while (denom < 8U && (((orig_w + denom - 1U) / denom) > CBZ_MAX_WEBTOON_WIDTH)) {
            denom <<= 1;
        }
    }

    cinfo.scale_num           = 1;
    cinfo.scale_denom         = denom;
    cinfo.out_color_space     = JCS_RGB;
    cinfo.dct_method          = JDCT_IFAST;
    cinfo.do_fancy_upsampling = FALSE;
    cinfo.do_block_smoothing  = FALSE;

    jpeg_start_decompress(&cinfo);

    uint32_t out_w = (uint32_t)cinfo.output_width;
    uint32_t out_h = (uint32_t)cinfo.output_height;
    if (out_w == 0U || out_h == 0U || cinfo.output_components != 3) {
        jpeg_abort_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_UNSUPPORTED_FMT;
    }
    if ((layout == CBZ_LAYOUT_PAGED && (out_w > CBZ_MAX_PAGED_DIM || out_h > CBZ_MAX_PAGED_DIM)) ||
        (layout == CBZ_LAYOUT_WEBTOON && out_w > CBZ_MAX_WEBTOON_WIDTH)) {
        jpeg_abort_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_UNSUPPORTED_FMT;
    }

    uint32_t max_slice_h = (layout == CBZ_LAYOUT_WEBTOON) ? CBZ_WEBTOON_SLICE_HEIGHT : CBZ_MAX_PAGED_DIM;
    uint32_t slice_count = (out_h + max_slice_h - 1U) / max_slice_h;
    uint32_t stride      = (uint32_t)cbz_align_up((size_t)out_w * 4U, CBZ_RSX_STRIDE_ALIGN);

    if ((uint64_t)stride * (uint64_t)out_h > (uint64_t)CBZ_MAX_RAW_RGBA_BYTES) {
        jpeg_abort_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_IMAGE_TOO_LARGE;
    }

    CbzImageSlice *slices = (CbzImageSlice *)calloc(slice_count, sizeof(CbzImageSlice));
    if (!slices) {
        jpeg_abort_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    tmp.page_index      = page_index;
    tmp.layout          = layout;
    tmp.pixel_format    = pixel_format;
    tmp.orig_width      = orig_w;
    tmp.orig_height     = orig_h;
    tmp.total_width     = out_w;
    tmp.total_height    = out_h;
    tmp.slice_count     = slice_count;
    tmp.slices          = slices;
    tmp.total_ram_bytes = 0U;

    size_t row_rgb_bytes = (size_t)out_w * 3U;
    scan_buf = (uint8_t *)malloc(row_rgb_bytes * 4U);
    if (!scan_buf) {
        cbz_free_page(&tmp);
        jpeg_abort_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    uint32_t y_cursor = 0U;
    for (uint32_t i = 0U; i < slice_count; ++i) {
        uint32_t remaining = out_h - y_cursor;
        uint32_t slice_h   = (remaining > max_slice_h) ? max_slice_h : remaining;
        size_t   data_size = (size_t)stride * (size_t)slice_h;

        uint8_t *pixels = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, data_size);
        if (!pixels) {
            free(scan_buf);
            cbz_free_page(&tmp);
            jpeg_abort_decompress(&cinfo);
            jpeg_destroy_decompress(&cinfo);
            return CBZ_ERR_OUT_OF_MEMORY;
        }

        slices[i].width     = out_w;
        slices[i].height    = slice_h;
        slices[i].stride    = stride;
        slices[i].y_offset  = y_cursor;
        slices[i].data_size = data_size;
        slices[i].pixels    = pixels;
        tmp.total_ram_bytes += data_size;

        uint32_t y = 0U;
        while (y < slice_h) {
            uint32_t batch = slice_h - y;
            if (batch > 4U) batch = 4U;
            JSAMPROW rowptrs[4];
            for (uint32_t b = 0U; b < batch; ++b) {
                rowptrs[b] = scan_buf + ((size_t)b * row_rgb_bytes);
            }
            JDIMENSION got = jpeg_read_scanlines(&cinfo, rowptrs, batch);
            if (got == 0U) break;

            for (uint32_t b = 0U; b < (uint32_t)got; ++b) {
                const uint8_t *src = rowptrs[b];
                uint8_t *dst_row   = pixels + ((size_t)(y + b) * (size_t)stride);
                if (pixel_format == CBZ_PIXEL_FMT_RSX_ARGB8888) {
                    uint32_t *dst32 = (uint32_t *)dst_row;
                    for (uint32_t x = 0U; x < out_w; ++x) {
                        dst32[x] = 0xFF000000U |
                                   ((uint32_t)src[0] << 16) |
                                   ((uint32_t)src[1] << 8)  |
                                   ((uint32_t)src[2]);
                        src += 3;
                    }
                } else {
                    uint8_t *dst8 = dst_row;
                    for (uint32_t x = 0U; x < out_w; ++x) {
                        dst8[0] = src[0];
                        dst8[1] = src[1];
                        dst8[2] = src[2];
                        dst8[3] = 255U;
                        src  += 3;
                        dst8 += 4;
                    }
                }
            }
            y += (uint32_t)got;
        }
        y_cursor += slice_h;
    }

    free(scan_buf);
    scan_buf = NULL;
    jpeg_abort_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    *out_page = tmp;
    return CBZ_OK;
}
/* ============================================================================
 * Decodificadores Oficiais Sony SPU (libjpgdec + libpngdec via SYSMODULE)
 *   - Decodifica JPEG e PNG diretamente nas SPUs reais do Cell BE!
 *   - Ate 2 handles JPEG paralelos + 1 handle PNG independente (prefetch + pagina atual)
 *   - Entrega ARGB8888 com stride 64B RSX em 1 bloco zero-copy (backing_buf)!
 *   - Fallback automatico para libjpeg / stb_image em JPEGs progressivos ou >2K PNG
 * ============================================================================ */
#define CBZ_JPG_SPU_SLOTS 2

static sys_mutex_t g_jpg_dec_mutex[CBZ_JPG_SPU_SLOTS];
static int         g_jpg_mutex_ok[CBZ_JPG_SPU_SLOTS] = { 0, 0 };
static s32         g_jpg_handles[CBZ_JPG_SPU_SLOTS]  = { -1, -1 };
static int         g_jpg_spu_modes[CBZ_JPG_SPU_SLOTS]= { 0, 0 };

static sys_mutex_t g_png_dec_mutex;
static int         g_png_mutex_ok  = 0;
static int         g_jpg_mod_ok    = 0;
static int         g_png_mod_ok    = 0;
static s32         g_png_handle    = -1;
static int         g_png_spu_mode  = 0;
static opd32       g_spu_opd_malloc;
static opd32       g_spu_opd_free;

static void *spu_cb_malloc(u32 size, void *arg) {
    (void)arg;
    return memalign(128U, (size > 0U) ? (size_t)size : 128U);
}

static void spu_cb_free(void *ptr, void *arg) {
    (void)arg;
    free(ptr);
}

void cbz_spu_init(void) {
    for (int i = 0; i < CBZ_JPG_SPU_SLOTS; ++i) {
        if (!g_jpg_mutex_ok[i]) {
            sys_mutex_attr_t attr;
            sysMutexAttrInitialize(attr);
            if (sysMutexCreate(&g_jpg_dec_mutex[i], &attr) == 0) {
                g_jpg_mutex_ok[i] = 1;
            }
        }
    }
    if (!g_png_mutex_ok) {
        sys_mutex_attr_t attr;
        sysMutexAttrInitialize(attr);
        if (sysMutexCreate(&g_png_dec_mutex, &attr) == 0) {
            g_png_mutex_ok = 1;
        }
    }

    u32 opd_m = __build_opd32(spu_cb_malloc, &g_spu_opd_malloc);
    u32 opd_f = __build_opd32(spu_cb_free,   &g_spu_opd_free);

    /* Tenta SPU Thread primeiro; se o HEN/CFW nao liberar SPU, cai para o
     * decodificador Sony na PPU (ainda mais rapido que libjpeg/stb_image). */
    if (!g_jpg_mod_ok && sysModuleLoad(SYSMODULE_JPGDEC) == 0) {
        g_jpg_mod_ok = 1;
    }
    if (g_jpg_mod_ok) {
        for (int s = 0; s < CBZ_JPG_SPU_SLOTS; ++s) {
            if (!g_jpg_mutex_ok[s]) continue;
            for (int attempt = 0; attempt < 2 && g_jpg_handles[s] < 0; ++attempt) {
                jpgDecThreadInParam  tin;
                jpgDecThreadOutParam tout;
                memset(&tin, 0, sizeof(tin));
                memset(&tout, 0, sizeof(tout));
                tin.spu_enable  = (attempt == 0) ? JPGDEC_SPU_THREAD_ENABLE : JPGDEC_SPU_THREAD_DISABLE;
                tin.ppu_prio    = 512;
                tin.spu_prio    = 200;
                tin.malloc_func = (jpgCbCtrlMalloc)(uintptr_t)opd_m;
                tin.free_func   = (jpgCbCtrlFree)(uintptr_t)opd_f;
                if (jpgDecCreate(&g_jpg_handles[s], &tin, &tout) == 0) {
                    g_jpg_spu_modes[s] = (attempt == 0) ? 1 : 0;
                } else {
                    g_jpg_handles[s] = -1;
                }
            }
        }
    }

    if (!g_png_mod_ok && sysModuleLoad(SYSMODULE_PNGDEC) == 0) {
        g_png_mod_ok = 1;
    }
    if (g_png_mod_ok && g_png_mutex_ok) {
        for (int attempt = 0; attempt < 2 && g_png_handle < 0; ++attempt) {
            pngDecThreadInParam  pt_in;
            pngDecThreadOutParam pt_out;
            memset(&pt_in, 0, sizeof(pt_in));
            memset(&pt_out, 0, sizeof(pt_out));
            pt_in.spu_enable  = (attempt == 0) ? PNGDEC_SPU_THREAD_ENABLE : PNGDEC_SPU_THREAD_DISABLE;
            pt_in.ppu_prio    = 512;
            pt_in.spu_prio    = 200;
            pt_in.malloc_func = (pngCbCtrlMalloc)(uintptr_t)opd_m;
            pt_in.free_func   = (pngCbCtrlFree)(uintptr_t)opd_f;
            if (pngDecCreate(&g_png_handle, &pt_in, &pt_out) == 0) {
                g_png_spu_mode = (attempt == 0) ? 1 : 0;
            } else {
                g_png_handle = -1;
            }
        }
    }
    spu_dxt1_init();
}

void cbz_spu_shutdown(void) {
    spu_dxt1_shutdown();
    for (int s = 0; s < CBZ_JPG_SPU_SLOTS; ++s) {
        if (g_jpg_mutex_ok[s]) sysMutexLock(g_jpg_dec_mutex[s], 0);
        if (g_jpg_handles[s] >= 0) {
            jpgDecDestroy(g_jpg_handles[s]);
            g_jpg_handles[s] = -1;
        }
        g_jpg_spu_modes[s] = 0;
        if (g_jpg_mutex_ok[s]) {
            sysMutexUnlock(g_jpg_dec_mutex[s]);
            sysMutexDestroy(g_jpg_dec_mutex[s]);
            g_jpg_mutex_ok[s] = 0;
        }
    }
    if (g_png_mutex_ok) sysMutexLock(g_png_dec_mutex, 0);
    if (g_png_handle >= 0) {
        pngDecDestroy(g_png_handle);
        g_png_handle = -1;
    }
    g_png_spu_mode = 0;
    if (g_jpg_mod_ok) {
        sysModuleUnload(SYSMODULE_JPGDEC);
        g_jpg_mod_ok = 0;
    }
    if (g_png_mod_ok) {
        sysModuleUnload(SYSMODULE_PNGDEC);
        g_png_mod_ok = 0;
    }
    if (g_png_mutex_ok) {
        sysMutexUnlock(g_png_dec_mutex);
        sysMutexDestroy(g_png_dec_mutex);
        g_png_mutex_ok = 0;
    }
}

/* Retorna: 0 = indisponivel, 1 = decodificador Sony na PPU, 2 = decodificador Sony nas SPUs */
int cbz_spu_is_jpg_ready(void) { return (g_jpg_handles[0] >= 0) ? (g_jpg_spu_modes[0] ? 2 : 1) : 0; }
int cbz_spu_is_png_ready(void) { return (g_png_handle >= 0) ? (g_png_spu_mode ? 2 : 1) : 0; }

static CbzResult cbz_build_zerocopy_slices(
    uint8_t        *backing_buf,
    uint32_t        page_index,
    CbzPageLayout   layout,
    CbzPixelFormat  pixel_format,
    uint32_t        orig_w,
    uint32_t        orig_h,
    uint32_t        out_w,
    uint32_t        out_h,
    uint32_t        stride,
    CbzDecodedPage *out_page
) {
    uint32_t max_slice_h = (layout == CBZ_LAYOUT_WEBTOON) ? CBZ_WEBTOON_SLICE_HEIGHT : CBZ_MAX_PAGED_DIM;
    uint32_t slice_count = (out_h + max_slice_h - 1U) / max_slice_h;

    CbzImageSlice *slices = (CbzImageSlice *)calloc(slice_count, sizeof(CbzImageSlice));
    if (!slices) return CBZ_ERR_OUT_OF_MEMORY;

    uint32_t y_cursor = 0U;
    for (uint32_t i = 0U; i < slice_count; ++i) {
        uint32_t rem = out_h - y_cursor;
        uint32_t sh  = (rem > max_slice_h) ? max_slice_h : rem;
        slices[i].width     = out_w;
        slices[i].height    = sh;
        slices[i].stride    = stride;
        slices[i].y_offset  = y_cursor;
        slices[i].data_size = (size_t)stride * (size_t)sh;
        slices[i].pixels    = backing_buf + ((size_t)y_cursor * (size_t)stride);
        y_cursor += sh;
    }

    out_page->page_index      = page_index;
    out_page->layout          = layout;
    out_page->pixel_format    = pixel_format;
    out_page->orig_width      = orig_w;
    out_page->orig_height     = orig_h;
    out_page->total_width     = out_w;
    out_page->total_height    = out_h;
    out_page->slice_count     = slice_count;
    out_page->slices          = slices;
    out_page->backing_buf     = backing_buf;
    out_page->total_ram_bytes = (size_t)stride * (size_t)out_h;
    return CBZ_OK;
}

static CbzResult cbz_load_page_spu_jpg(
    const uint8_t  *comp_buf,
    size_t          comp_size,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
) {
    if (!comp_buf || comp_size < 4U) return CBZ_ERR_UNSUPPORTED_FMT;

    /* Tenta pegar um slot JPEG livre sem bloquear; se ambos estiverem ocupados, aguarda */
    int slot = -1;
    for (int s = 0; s < CBZ_JPG_SPU_SLOTS; ++s) {
        if (g_jpg_handles[s] >= 0 && g_jpg_mutex_ok[s] && sysMutexTryLock(g_jpg_dec_mutex[s]) == 0) {
            slot = s;
            break;
        }
    }
    if (slot < 0) {
        int pref = (g_jpg_handles[1] >= 0 && g_jpg_mutex_ok[1]) ? (int)(page_index & 1U) : 0;
        if (g_jpg_handles[pref] < 0 || !g_jpg_mutex_ok[pref]) return CBZ_ERR_UNSUPPORTED_FMT;
        if (sysMutexLock(g_jpg_dec_mutex[pref], 0) != 0) return CBZ_ERR_MUTEX;
        slot = pref;
    }

    s32 jhandle = g_jpg_handles[slot];
    int jspu    = g_jpg_spu_modes[slot];
    CbzResult ret = CBZ_ERR_UNSUPPORTED_FMT;
    s32 sub = -1;
    uint8_t *backing = NULL;

    jpgDecSource src;
    jpgDecOpnInfo opn;
    memset(&src, 0, sizeof(src));
    memset(&opn, 0, sizeof(opn));
    src.stream_sel  = JPGDEC_BUFFER;
    src.stream_ptr  = (void *)comp_buf;
    src.stream_size = (u32)comp_size;
    src.spu_enable  = jspu ? JPGDEC_SPU_THREAD_ENABLE : JPGDEC_SPU_THREAD_DISABLE;

    if (jpgDecOpen(jhandle, &sub, &src, &opn) != 0) {
        goto done;
    }

    jpgDecInfo info;
    memset(&info, 0, sizeof(info));
    if (jpgDecReadHeader(jhandle, sub, &info) != 0 || info.width == 0U || info.height == 0U) {
        goto close_sub;
    }

    CbzPageLayout layout = cbz_detect_layout(info.width, info.height, mode);
    if (layout == CBZ_LAYOUT_PAGED && g_auto_crop_enabled) {
        goto close_sub;
    }

    u32 dscale = 1U;
    if (layout == CBZ_LAYOUT_PAGED) {
        while (dscale < 8U &&
               (((info.width  + dscale - 1U) / dscale) > CBZ_MAX_PAGED_DIM ||
                ((info.height + dscale - 1U) / dscale) > CBZ_MAX_PAGED_DIM)) {
            dscale <<= 1;
        }
    } else {
        while (dscale < 8U && (((info.width + dscale - 1U) / dscale) > CBZ_MAX_WEBTOON_WIDTH)) {
            dscale <<= 1;
        }
    }

    jpgDecInParam  in_p;
    jpgDecOutParam out_p;
    memset(&in_p, 0, sizeof(in_p));
    memset(&out_p, 0, sizeof(out_p));
    in_p.cmd_ptr      = NULL;
    in_p.down_scale   = dscale;
    in_p.quality_mode = JPGDEC_FAST;
    in_p.output_mode  = JPGDEC_TOP_TO_BOTTOM;
    in_p.color_space  = (pixel_format == CBZ_PIXEL_FMT_RSX_ARGB8888) ? JPGDEC_ARGB : JPGDEC_RGBA;
    in_p.alpha        = 0xFF;

    if (jpgDecSetParameter(jhandle, sub, &in_p, &out_p) != 0 ||
        out_p.width == 0U || out_p.height == 0U) {
        goto close_sub;
    }
    if ((layout == CBZ_LAYOUT_PAGED && (out_p.width > CBZ_MAX_PAGED_DIM || out_p.height > CBZ_MAX_PAGED_DIM)) ||
        (layout == CBZ_LAYOUT_WEBTOON && out_p.width > CBZ_MAX_WEBTOON_WIDTH)) {
        goto close_sub;
    }

    uint32_t stride = (uint32_t)cbz_align_up((size_t)out_p.width * 4U, CBZ_RSX_STRIDE_ALIGN);
    uint64_t total64 = (uint64_t)stride * (uint64_t)out_p.height;
    if (total64 > (uint64_t)CBZ_MAX_RAW_RGBA_BYTES) {
        ret = CBZ_ERR_IMAGE_TOO_LARGE;
        goto close_sub;
    }

    size_t alloc_bytes = cbz_align_up((size_t)total64, CBZ_RSX_ADDR_ALIGN);
    backing = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, alloc_bytes);
    if (!backing) {
        ret = CBZ_ERR_OUT_OF_MEMORY;
        goto close_sub;
    }

    jpgDecDataCtrlParam dctrl;
    jpgDecDataInfo      dinfo;
    memset(&dctrl, 0, sizeof(dctrl));
    memset(&dinfo, 0, sizeof(dinfo));
    dctrl.output_bytes_per_line = (u64)stride;

    if (jpgDecDecodeData(jhandle, sub, backing, &dctrl, &dinfo) != 0 ||
        dinfo.decode_status != JPGDEC_STATUS_FINISH) {
        cbz_aligned_free(backing);
        backing = NULL;
        goto close_sub;
    }

    ret = cbz_build_zerocopy_slices(backing, page_index, layout, pixel_format,
                                    info.width, info.height, out_p.width, out_p.height,
                                    stride, out_page);
    if (ret != CBZ_OK) {
        cbz_aligned_free(backing);
        backing = NULL;
    }

close_sub:
    jpgDecClose(jhandle, sub);
done:
    sysMutexUnlock(g_jpg_dec_mutex[slot]);
    return ret;
}

static CbzResult cbz_load_page_spu_png(
    const uint8_t  *comp_buf,
    size_t          comp_size,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
) {
    if (g_png_handle < 0 || !g_png_mutex_ok || !comp_buf || comp_size < 8U) {
        return CBZ_ERR_UNSUPPORTED_FMT;
    }

    if (sysMutexLock(g_png_dec_mutex, 0) != 0) return CBZ_ERR_MUTEX;

    CbzResult ret = CBZ_ERR_UNSUPPORTED_FMT;
    s32 sub = -1;
    uint8_t *backing = NULL;

    pngDecSource  src;
    pngDecOpnInfo opn;
    memset(&src, 0, sizeof(src));
    memset(&opn, 0, sizeof(opn));
    src.stream_sel  = PNGDEC_BUFFER;
    src.stream_ptr  = (void *)comp_buf;
    src.stream_size = (u32)comp_size;
    src.spu_enable  = g_png_spu_mode ? PNGDEC_SPU_THREAD_ENABLE : PNGDEC_SPU_THREAD_DISABLE;

    if (pngDecOpen(g_png_handle, &sub, &src, &opn) != 0) {
        goto done;
    }

    pngDecInfo info;
    memset(&info, 0, sizeof(info));
    if (pngDecReadHeader(g_png_handle, sub, &info) != 0 || info.width == 0U || info.height == 0U) {
        goto close_sub;
    }

    CbzPageLayout layout = cbz_detect_layout(info.width, info.height, mode);
    if (layout == CBZ_LAYOUT_PAGED &&
        (g_auto_crop_enabled || info.width > CBZ_MAX_PAGED_DIM || info.height > CBZ_MAX_PAGED_DIM)) {
        goto close_sub;
    }
    if (layout == CBZ_LAYOUT_WEBTOON && info.width > CBZ_MAX_WEBTOON_WIDTH) {
        goto close_sub;
    }

    pngDecInParam  in_p;
    pngDecOutParam out_p;
    memset(&in_p, 0, sizeof(in_p));
    memset(&out_p, 0, sizeof(out_p));
    in_p.cmd_ptr      = NULL;
    in_p.output_mode  = PNGDEC_TOP_TO_BOTTOM;
    in_p.color_space  = (pixel_format == CBZ_PIXEL_FMT_RSX_ARGB8888) ? PNGDEC_ARGB : PNGDEC_RGBA;
    in_p.bit_depth    = 8;
    in_p.pack_flag    = PNGDEC_1BYTE_PER_1PIXEL;
    in_p.alpha_select = PNGDEC_STREAM_ALPHA;
    in_p.alpha        = 0xFF;

    if (pngDecSetParameter(g_png_handle, sub, &in_p, &out_p) != 0 ||
        out_p.width == 0U || out_p.height == 0U) {
        goto close_sub;
    }

    uint32_t stride = (uint32_t)cbz_align_up((size_t)out_p.width * 4U, CBZ_RSX_STRIDE_ALIGN);
    uint64_t total64 = (uint64_t)stride * (uint64_t)out_p.height;
    if (total64 > (uint64_t)CBZ_MAX_RAW_RGBA_BYTES) {
        ret = CBZ_ERR_IMAGE_TOO_LARGE;
        goto close_sub;
    }

    size_t alloc_bytes = cbz_align_up((size_t)total64, CBZ_RSX_ADDR_ALIGN);
    backing = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, alloc_bytes);
    if (!backing) {
        ret = CBZ_ERR_OUT_OF_MEMORY;
        goto close_sub;
    }

    pngDecDataCtrlParam dctrl;
    pngDecDataInfo      dinfo;
    memset(&dctrl, 0, sizeof(dctrl));
    memset(&dinfo, 0, sizeof(dinfo));
    dctrl.output_bytes_per_line = (u64)stride;

    if (pngDecDecodeData(g_png_handle, sub, backing, &dctrl, &dinfo) != 0 ||
        dinfo.decode_status != PNGDEC_STATUS_FINISH) {
        cbz_aligned_free(backing);
        backing = NULL;
        goto close_sub;
    }

    ret = cbz_build_zerocopy_slices(backing, page_index, layout, pixel_format,
                                    info.width, info.height, out_p.width, out_p.height,
                                    stride, out_page);
    if (ret != CBZ_OK) {
        cbz_aligned_free(backing);
        backing = NULL;
    }

close_sub:
    pngDecClose(g_png_handle, sub);
done:
    sysMutexUnlock(g_png_dec_mutex);
    return ret;
}
#else
void cbz_spu_init(void) {}
void cbz_spu_shutdown(void) {}
int  cbz_spu_is_jpg_ready(void) { return 0; }
int  cbz_spu_is_png_ready(void) { return 0; }
#endif

#if CBZ_PLATFORM_PS3
static int cbz_is_webp_magic(const uint8_t *buf, size_t sz) {
    return (buf && sz >= 12U &&
            buf[0] == 'R' && buf[1] == 'I' && buf[2] == 'F' && buf[3] == 'F' &&
            buf[8] == 'W' && buf[9] == 'E' && buf[10] == 'B' && buf[11] == 'P');
}

typedef struct {
    CbzLoadMode   mode;
    CbzPageLayout layout;
} AvifPageDimCtx;

static void cbz_avif_compute_page_dims(uint32_t orig_w, uint32_t orig_h, uint32_t *tw, uint32_t *th, void *user) {
    AvifPageDimCtx *dc = (AvifPageDimCtx *)user;
    dc->layout = cbz_detect_layout(orig_w, orig_h, dc->mode);
    cbz_compute_target_dims(orig_w, orig_h, dc->layout, tw, th);
}

/* Decodificador AVIF nativo (VideoLAN dav1d) direto para ARGB8888/RGBA8888 */
static CbzResult cbz_load_page_avif(
    const uint8_t  *comp_buf,
    size_t          comp_size,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
) {
    AvifPageDimCtx dctx;
    dctx.mode   = mode;
    dctx.layout = CBZ_LAYOUT_PAGED;

    uint8_t *backing = NULL;
    uint32_t full_w = 0U, full_h = 0U, target_w = 0U, target_h = 0U, stride = 0U;
    int rc = cbz_avif_decode_scaled(
        comp_buf, comp_size, 0U, 0U, 0,
        (pixel_format == CBZ_PIXEL_FMT_RSX_ARGB8888) ? 1 : 0,
        &backing, &full_w, &full_h, &target_w, &target_h, &stride,
        cbz_avif_compute_page_dims, &dctx
    );
    if (rc == -2) return CBZ_ERR_OUT_OF_MEMORY;
    if (rc != 0 || !backing || target_w == 0U || target_h == 0U) {
        if (backing) free(backing);
        return CBZ_ERR_DECODE_FAILED;
    }

    uint32_t max_slice_h = (dctx.layout == CBZ_LAYOUT_WEBTOON) ? CBZ_WEBTOON_SLICE_HEIGHT : CBZ_MAX_PAGED_DIM;
    uint32_t slice_count = (target_h + max_slice_h - 1U) / max_slice_h;

    CbzImageSlice *slices = (CbzImageSlice *)calloc(slice_count, sizeof(CbzImageSlice));
    if (!slices) {
        free(backing);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    out_page->page_index   = page_index;
    out_page->layout       = dctx.layout;
    out_page->pixel_format = pixel_format;
    out_page->orig_width   = full_w;
    out_page->orig_height  = full_h;
    out_page->total_width  = target_w;
    out_page->total_height = target_h;
    out_page->slice_count  = slice_count;
    out_page->slices       = slices;
    out_page->backing_buf  = backing;

    for (uint32_t s = 0U; s < slice_count; ++s) {
        uint32_t sy = s * max_slice_h;
        uint32_t sh = target_h - sy;
        if (sh > max_slice_h) sh = max_slice_h;
        slices[s].width     = target_w;
        slices[s].height    = sh;
        slices[s].stride    = stride;
        slices[s].y_offset  = sy;
        slices[s].data_size = (size_t)stride * (size_t)sh;
        slices[s].pixels    = backing + ((size_t)sy * (size_t)stride);
    }
    return CBZ_OK;
}

/* Decodificador WebP nativo (Google libwebp) com scaling embutido direto em ARGB8888/RGBA8888 */
static CbzResult cbz_load_page_webp(
    const uint8_t  *comp_buf,
    size_t          comp_size,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
) {
    int info_w = 0, info_h = 0;
    if (!WebPGetInfo(comp_buf, comp_size, &info_w, &info_h) || info_w <= 0 || info_h <= 0) {
        return CBZ_ERR_DECODE_FAILED;
    }

    uint32_t full_w = (uint32_t)info_w;
    uint32_t full_h = (uint32_t)info_h;
    CbzPageLayout layout = cbz_detect_layout(full_w, full_h, mode);
    uint32_t target_w = 0U, target_h = 0U;
    cbz_compute_target_dims(full_w, full_h, layout, &target_w, &target_h);

    uint32_t max_slice_h = (layout == CBZ_LAYOUT_WEBTOON) ? CBZ_WEBTOON_SLICE_HEIGHT : CBZ_MAX_PAGED_DIM;
    uint32_t slice_count = (target_h + max_slice_h - 1U) / max_slice_h;
    uint32_t stride      = (uint32_t)cbz_align_up((size_t)target_w * 4U, CBZ_RSX_STRIDE_ALIGN);
    uint64_t total_bytes = (uint64_t)stride * (uint64_t)target_h;
    if (total_bytes > (uint64_t)CBZ_MAX_RAW_RGBA_BYTES) {
        return CBZ_ERR_IMAGE_TOO_LARGE;
    }

    uint8_t *backing = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, (size_t)total_bytes);
    if (!backing) return CBZ_ERR_OUT_OF_MEMORY;

    WebPDecoderConfig config;
    if (!WebPInitDecoderConfig(&config)) {
        free(backing);
        return CBZ_ERR_DECODE_FAILED;
    }
    config.options.no_fancy_upsampling = 1;
    if (target_w != full_w || target_h != full_h) {
        config.options.use_scaling   = 1;
        config.options.scaled_width  = (int)target_w;
        config.options.scaled_height = (int)target_h;
    }
    config.output.colorspace         = (pixel_format == CBZ_PIXEL_FMT_RSX_ARGB8888) ? MODE_ARGB : MODE_RGBA;
    config.output.is_external_memory = 1;
    config.output.u.RGBA.rgba        = backing;
    config.output.u.RGBA.stride      = (int)stride;
    config.output.u.RGBA.size        = (size_t)total_bytes;

    VP8StatusCode st = WebPDecode(comp_buf, comp_size, &config);
    WebPFreeDecBuffer(&config.output);
    if (st != VP8_STATUS_OK) {
        free(backing);
        return CBZ_ERR_DECODE_FAILED;
    }

    CbzImageSlice *slices = (CbzImageSlice *)calloc(slice_count, sizeof(CbzImageSlice));
    if (!slices) {
        free(backing);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    out_page->page_index   = page_index;
    out_page->layout       = layout;
    out_page->pixel_format = pixel_format;
    out_page->orig_width   = full_w;
    out_page->orig_height  = full_h;
    out_page->total_width  = target_w;
    out_page->total_height = target_h;
    out_page->slice_count  = slice_count;
    out_page->slices       = slices;
    out_page->backing_buf  = backing;

    for (uint32_t s = 0U; s < slice_count; ++s) {
        uint32_t sy = s * max_slice_h;
        uint32_t sh = target_h - sy;
        if (sh > max_slice_h) sh = max_slice_h;
        slices[s].width     = target_w;
        slices[s].height    = sh;
        slices[s].stride    = stride;
        slices[s].y_offset  = sy;
        slices[s].data_size = (size_t)stride * (size_t)sh;
        slices[s].pixels    = backing + ((size_t)sy * (size_t)stride);
    }
    return CBZ_OK;
}

/* Decodificador WebP escalonado para capas (evita estourar RAM em capas 4K/Webtoon) */
static uint8_t *cbz_decode_webp_scaled_rgba(
    const uint8_t *comp_buf,
    size_t         comp_size,
    uint32_t       max_w,
    uint32_t       max_h,
    uint32_t      *out_w,
    uint32_t      *out_h
) {
    if (!cbz_is_webp_magic(comp_buf, comp_size)) return NULL;
    int iw = 0, ih = 0;
    if (!WebPGetInfo(comp_buf, comp_size, &iw, &ih) || iw <= 0 || ih <= 0) return NULL;

    uint32_t dw = (uint32_t)iw;
    uint32_t dh = (uint32_t)ih;
    uint32_t cap_w = (max_w * 2U > 512U) ? (max_w * 2U) : 512U;
    uint32_t cap_h = (max_h * 2U > 768U) ? (max_h * 2U) : 768U;
    if (dw > cap_w) {
        dh = (uint32_t)(((uint64_t)dh * cap_w) / dw);
        dw = cap_w;
    }
    if (dh > cap_h * 2U) {
        uint32_t target_h = cap_h * 2U;
        dw = (uint32_t)(((uint64_t)dw * target_h) / dh);
        dh = target_h;
    }
    if (dw < 8U) dw = 8U;
    if (dh < 8U) dh = 8U;

    size_t stride = (size_t)dw * 4U;
    size_t bsz    = stride * (size_t)dh;
    uint8_t *raw  = (uint8_t *)malloc(bsz);
    if (!raw) return NULL;

    WebPDecoderConfig config;
    if (!WebPInitDecoderConfig(&config)) {
        free(raw);
        return NULL;
    }
    config.options.no_fancy_upsampling = 1;
    if (dw != (uint32_t)iw || dh != (uint32_t)ih) {
        config.options.use_scaling   = 1;
        config.options.scaled_width  = (int)dw;
        config.options.scaled_height = (int)dh;
    }
    config.output.colorspace         = MODE_RGBA;
    config.output.is_external_memory = 1;
    config.output.u.RGBA.rgba        = raw;
    config.output.u.RGBA.stride      = (int)stride;
    config.output.u.RGBA.size        = bsz;

    VP8StatusCode st = WebPDecode(comp_buf, comp_size, &config);
    WebPFreeDecBuffer(&config.output);
    if (st != VP8_STATUS_OK) {
        free(raw);
        return NULL;
    }
    *out_w = dw;
    *out_h = dh;
    return raw;
}
#endif

static CbzResult cbz_convert_page_to_dxt1(CbzDecodedPage *page) {
    if (!page || page->pixel_format != CBZ_PIXEL_FMT_RSX_ARGB8888 ||
        page->slice_count == 0U || !page->slices) {
        return CBZ_OK;
    }

    size_t total_dxt_bytes = 0U;
    for (uint32_t s = 0U; s < page->slice_count; ++s) {
        const CbzImageSlice *sl = &page->slices[s];
        uint32_t dw = (sl->width + 3U) & ~3U;
        uint32_t dh = (sl->height + 3U) & ~3U;
        uint32_t dstride = (dw >> 2) * 8U;
        size_t   dsize   = (size_t)dstride * (size_t)(dh >> 2);
        total_dxt_bytes  = cbz_align_up(total_dxt_bytes, CBZ_RSX_ADDR_ALIGN);
        total_dxt_bytes += dsize;
    }
    if (total_dxt_bytes == 0U) return CBZ_ERR_DECODE_FAILED;

    size_t alloc_bytes = cbz_align_up(total_dxt_bytes, CBZ_RSX_ADDR_ALIGN);
    uint8_t *dxt_backing = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, alloc_bytes);
    if (!dxt_backing) return CBZ_ERR_OUT_OF_MEMORY;

    size_t cur = 0U;
    for (uint32_t s = 0U; s < page->slice_count; ++s) {
        CbzImageSlice *sl = &page->slices[s];
        uint32_t dw = (sl->width + 3U) & ~3U;
        uint32_t dh = (sl->height + 3U) & ~3U;
        uint32_t dstride = (dw >> 2) * 8U;
        size_t   dsize   = (size_t)dstride * (size_t)(dh >> 2);
        cur = cbz_align_up(cur, CBZ_RSX_ADDR_ALIGN);

        spu_dxt1_compress_argb(sl->pixels, sl->stride, sl->width, sl->height,
                               dxt_backing + cur, dstride);

        if (!page->backing_buf && sl->pixels) {
            cbz_aligned_free(sl->pixels);
        }
        sl->width     = dw;
        sl->height    = dh;
        sl->stride    = dstride;
        sl->data_size = dsize;
        sl->pixels    = dxt_backing + cur;
        cur += dsize;
    }

    if (page->backing_buf) {
        cbz_aligned_free(page->backing_buf);
    }
    page->backing_buf     = dxt_backing;
    page->pixel_format    = CBZ_PIXEL_FMT_DXT1;
    page->total_ram_bytes = total_dxt_bytes;
    return CBZ_OK;
}

static CbzResult cbz_load_page_decode_raw(
    CbzArchive     *archive,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
) {
    if (!archive || !out_page) return CBZ_ERR_INVALID_ARG;
    memset(out_page, 0, sizeof(*out_page));
    if (page_index >= archive->page_count) return CBZ_ERR_OUT_OF_RANGE;

    if (archive->is_sent && archive->sent) {
        if (cbz_lock_io(archive) != 0) return CBZ_ERR_MUTEX;
        CbzResult sres = sent_load_logical_page(archive->sent, cbz_mobi_read, &archive->stream,
                                                page_index, out_page);
        cbz_unlock_io(archive);
        return sres;
    }

    uint8_t *comp_buf  = NULL;
    size_t   comp_size = 0U;
    CbzResult res = cbz_extract_entry_to_memory(archive, page_index, &comp_buf, &comp_size);
    if (res != CBZ_OK) return res;

#if CBZ_PLATFORM_PS3
    /* 1. Via Turbo SPU Sony (libjpgdec -> fallback libjpeg direto) para JPEG */
    if (comp_size >= 4U && comp_buf[0] == 0xFFU && comp_buf[1] == 0xD8U) {
        CbzResult sres = cbz_load_page_spu_jpg(comp_buf, comp_size, page_index, mode, pixel_format, out_page);
        if (sres == CBZ_OK || sres == CBZ_ERR_OUT_OF_MEMORY || sres == CBZ_ERR_IMAGE_TOO_LARGE) {
            free(comp_buf);
            return sres;
        }
        CbzResult jres = cbz_load_page_jpeg_direct(comp_buf, comp_size, page_index, mode, pixel_format, out_page);
        if (jres == CBZ_OK || jres == CBZ_ERR_OUT_OF_MEMORY || jres == CBZ_ERR_IMAGE_TOO_LARGE) {
            free(comp_buf);
            return jres;
        }
    }
    /* 2. Via Turbo SPU Sony (libpngdec) para PNG */
    if (comp_size >= 8U && comp_buf[0] == 0x89U && comp_buf[1] == 0x50U &&
        comp_buf[2] == 0x4EU && comp_buf[3] == 0x47U) {
        CbzResult pres = cbz_load_page_spu_png(comp_buf, comp_size, page_index, mode, pixel_format, out_page);
        if (pres == CBZ_OK || pres == CBZ_ERR_OUT_OF_MEMORY || pres == CBZ_ERR_IMAGE_TOO_LARGE) {
            free(comp_buf);
            return pres;
        }
    }
    /* 3. Via Google libwebp nativa para WebP (.webp) */
    if (cbz_is_webp_magic(comp_buf, comp_size)) {
        CbzResult wres = cbz_load_page_webp(comp_buf, comp_size, page_index, mode, pixel_format, out_page);
        free(comp_buf);
        return wres;
    }
    /* 4. Via VideoLAN dav1d nativa para AVIF (.avif) */
    if (cbz_is_avif_magic(comp_buf, comp_size)) {
        CbzResult ares = cbz_load_page_avif(comp_buf, comp_size, page_index, mode, pixel_format, out_page);
        free(comp_buf);
        return ares;
    }
#endif

    int info_w = 0, info_h = 0, info_comp = 0;
    if (!stbi_info_from_memory(comp_buf, (int)comp_size, &info_w, &info_h, &info_comp)) {
        free(comp_buf);
        return CBZ_ERR_UNSUPPORTED_FMT;
    }
    if (info_w <= 0 || info_h <= 0) {
        free(comp_buf);
        return CBZ_ERR_DECODE_FAILED;
    }

    uint64_t raw_bytes = (uint64_t)(uint32_t)info_w * (uint64_t)(uint32_t)info_h * 4ULL;
    if (raw_bytes > (uint64_t)CBZ_MAX_RAW_RGBA_BYTES) {
        free(comp_buf);
        return CBZ_ERR_IMAGE_TOO_LARGE;
    }

    int dec_w = 0, dec_h = 0, dec_ch = 0;
    uint8_t *raw_rgba = stbi_load_from_memory(comp_buf, (int)comp_size, &dec_w, &dec_h, &dec_ch, 4);
    free(comp_buf);
    comp_buf = NULL;

    if (!raw_rgba || dec_w <= 0 || dec_h <= 0) {
        if (raw_rgba) stbi_image_free(raw_rgba);
        return CBZ_ERR_DECODE_FAILED;
    }

    uint32_t full_w = (uint32_t)dec_w;
    uint32_t full_h = (uint32_t)dec_h;

    uint32_t crop_x0 = 0U, crop_y0 = 0U, crop_w = full_w, crop_h = full_h;
    CbzPageLayout layout = cbz_detect_layout(full_w, full_h, mode);
    if (layout == CBZ_LAYOUT_PAGED) {
        detect_auto_crop_box(raw_rgba, full_w, full_h, &crop_x0, &crop_y0, &crop_w, &crop_h);
    }

    uint32_t target_w = 0U, target_h = 0U;
    cbz_compute_target_dims(crop_w, crop_h, layout, &target_w, &target_h);

    uint32_t max_slice_h = (layout == CBZ_LAYOUT_WEBTOON) ? CBZ_WEBTOON_SLICE_HEIGHT : CBZ_MAX_PAGED_DIM;
    uint32_t slice_count = (target_h + max_slice_h - 1U) / max_slice_h;
    uint32_t stride      = (uint32_t)cbz_align_up((size_t)target_w * 4U, CBZ_RSX_STRIDE_ALIGN);

    if ((uint64_t)stride * (uint64_t)target_h > (uint64_t)CBZ_MAX_RAW_RGBA_BYTES) {
        stbi_image_free(raw_rgba);
        return CBZ_ERR_IMAGE_TOO_LARGE;
    }

    CbzImageSlice *slices = (CbzImageSlice *)calloc(slice_count, sizeof(CbzImageSlice));
    if (!slices) {
        stbi_image_free(raw_rgba);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    out_page->page_index      = page_index;
    out_page->layout          = layout;
    out_page->pixel_format    = pixel_format;
    out_page->orig_width      = full_w;
    out_page->orig_height     = full_h;
    out_page->total_width     = target_w;
    out_page->total_height    = target_h;
    out_page->slice_count     = slice_count;
    out_page->slices          = slices;
    out_page->total_ram_bytes = 0U;

    const int needs_downscale = (target_w != crop_w || target_h != crop_h);
    uint32_t y_cursor = 0U;

    for (uint32_t i = 0U; i < slice_count; ++i) {
        uint32_t remaining = target_h - y_cursor;
        uint32_t slice_h   = (remaining > max_slice_h) ? max_slice_h : remaining;
        size_t   data_size = (size_t)stride * (size_t)slice_h;

        uint8_t *pixels = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, data_size);
        if (!pixels) {
            stbi_image_free(raw_rgba);
            cbz_free_page(out_page);
            return CBZ_ERR_OUT_OF_MEMORY;
        }

        if (needs_downscale) {
            cbz_downscale_region_box(
                raw_rgba, full_w, crop_x0, crop_y0, crop_w, crop_h,
                pixels, stride, target_w, target_h, y_cursor, slice_h, pixel_format
            );
        } else {
            cbz_convert_region_1to1(
                raw_rgba, full_w, crop_x0, crop_y0, crop_w, y_cursor,
                pixels, stride, slice_h, pixel_format
            );
        }

        slices[i].width     = target_w;
        slices[i].height    = slice_h;
        slices[i].stride    = stride;
        slices[i].y_offset  = y_cursor;
        slices[i].data_size = data_size;
        slices[i].pixels    = pixels;

        out_page->total_ram_bytes += data_size;
        y_cursor += slice_h;
    }

    stbi_image_free(raw_rgba);
    return CBZ_OK;
}

CbzResult cbz_load_page_ex(
    CbzArchive     *archive,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
) {
    CbzPixelFormat decode_fmt = (pixel_format == CBZ_PIXEL_FMT_DXT1)
                                ? CBZ_PIXEL_FMT_RSX_ARGB8888
                                : pixel_format;
    CbzResult res = cbz_load_page_decode_raw(archive, page_index, mode, decode_fmt, out_page);
    if (res == CBZ_OK && !archive->is_sent &&
        (g_dxt1_compress_enabled || pixel_format == CBZ_PIXEL_FMT_DXT1)) {
        CbzResult dres = cbz_convert_page_to_dxt1(out_page);
        if (dres != CBZ_OK) {
            /* Se faltar RAM temporaria para comprimir em DXT1, entrega ARGB8888 normalmente */
        }
    }
    return res;
}

CbzResult cbz_load_page(
    CbzArchive     *archive,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzDecodedPage *out_page
) {
    CbzPixelFormat fmt = g_dxt1_compress_enabled ? CBZ_PIXEL_FMT_DXT1 : CBZ_PIXEL_FMT_RSX_ARGB8888;
    return cbz_load_page_ex(archive, page_index, mode, fmt, out_page);
}

#if CBZ_PLATFORM_PS3
/* Decodificador JPEG ultra-rapido com DCT 1/2, 1/4 ou 1/8 scaling via libjpeg:
 * Decodifica capas 4K (ex: 2881x4096 = 45MB raw) em ~500 KB de RAM e < 15 ms! */
static uint8_t *cbz_decode_jpeg_scaled_rgba(
    const uint8_t *buf,
    size_t         buf_size,
    uint32_t       min_target_w,
    uint32_t       min_target_h,
    uint32_t      *out_w,
    uint32_t      *out_h
) {
    if (!buf || buf_size < 4U || buf[0] != 0xFFU || buf[1] != 0xD8U) return NULL;

    struct jpeg_decompress_struct cinfo;
    CbzJpegErr jerr;
    uint8_t *volatile rgba = NULL;
    uint8_t *volatile scan = NULL;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = cbz_jpeg_error_exit;
    if (setjmp(jerr.setjmp_buf)) {
        free(scan);
        free(rgba);
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (unsigned char *)buf, (unsigned long)buf_size);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    /* Escolhe o maior divisor DCT (8, 4 ou 2) que ainda mantenha resolucao >= alvo */
    unsigned int denom = 1U;
    if (cinfo.image_width / 8U >= min_target_w && cinfo.image_height / 8U >= min_target_h)      denom = 8U;
    else if (cinfo.image_width / 4U >= min_target_w && cinfo.image_height / 4U >= min_target_h) denom = 4U;
    else if (cinfo.image_width / 2U >= min_target_w && cinfo.image_height / 2U >= min_target_h) denom = 2U;

    cinfo.scale_num           = 1;
    cinfo.scale_denom         = denom;
    cinfo.out_color_space     = JCS_RGB;
    cinfo.dct_method          = JDCT_IFAST;
    cinfo.do_fancy_upsampling = FALSE;
    cinfo.do_block_smoothing  = FALSE;

    jpeg_start_decompress(&cinfo);

    uint32_t w = (uint32_t)cinfo.output_width;
    uint32_t h = (uint32_t)cinfo.output_height;
    /* Para Webtoons gigantes, so precisamos ler o topo (ate 2x a largura) como capa! */
    uint32_t read_h = h;
    if (read_h > w * 2U && w >= 64U) {
        read_h = (w * 4U) / 3U;
        if (read_h > h) read_h = h;
    }

    if (w == 0U || read_h == 0U || cinfo.output_components < 3 ||
        (uint64_t)w * (uint64_t)read_h * 4ULL > (24ULL * 1024ULL * 1024ULL)) {
        jpeg_abort_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    rgba = (uint8_t *)malloc((size_t)w * (size_t)read_h * 4U);
    scan = (uint8_t *)malloc((size_t)w * (size_t)cinfo.output_components);
    if (!rgba || !scan) {
        free(scan);
        free(rgba);
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }

    for (uint32_t y = 0U; y < read_h; ++y) {
        JSAMPROW rowptr[1] = { scan };
        if (jpeg_read_scanlines(&cinfo, rowptr, 1) < 1) break;
        uint8_t *dst = rgba + ((size_t)y * (size_t)w * 4U);
        for (uint32_t x = 0U; x < w; ++x) {
            dst[x * 4U + 0U] = scan[x * 3U + 0U];
            dst[x * 4U + 1U] = scan[x * 3U + 1U];
            dst[x * 4U + 2U] = scan[x * 3U + 2U];
            dst[x * 4U + 3U] = 255U;
        }
    }

    free(scan);
    jpeg_abort_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);

    *out_w = w;
    *out_h = read_h;
    return rgba;
}
#endif

/* Carrega apenas a capa (pagina 0) ja reduzida para thumbnail leve (poupa RAM/VRAM) */
CbzResult cbz_load_thumbnail(
    const char    *filepath,
    uint32_t       max_w,
    uint32_t       max_h,
    CbzImageSlice *out_slice
) {
    if (!filepath || !out_slice || max_w == 0U || max_h == 0U) return CBZ_ERR_INVALID_ARG;
    memset(out_slice, 0, sizeof(*out_slice));

    uint8_t *comp_buf  = NULL;
    size_t   comp_size = 0U;

    if (strncmp(filepath, "swcov://", 8) == 0) {
        char url[256];
        snprintf(url, sizeof(url), "/api/covers/%s", filepath + 8);
        if (sentry_net_http_get(url, &comp_buf, &comp_size, 4U * 1024U * 1024U, 2500) != 0 ||
            !comp_buf || comp_size == 0U) {
            free(comp_buf);
            return CBZ_ERR_IO_READ;
        }
    } else {
        CbzArchive *arch = NULL;
        CbzResult res = cbz_open(filepath, &arch);
        if (res != CBZ_OK) return res;
        if (arch->is_sent && arch->sent) {
            uint64_t joff = 0ULL;
            size_t   jsz  = 0U;
            if (sent_get_cover_jpeg(arch->sent, &joff, &jsz) && jsz > 0U && jsz <= (4U * 1024U * 1024U)) {
                comp_buf = (uint8_t *)malloc(jsz);
                if (!comp_buf) { cbz_close(arch); return CBZ_ERR_OUT_OF_MEMORY; }
                if (cbz_mobi_read(&arch->stream, joff, comp_buf, jsz) != jsz) {
                    free(comp_buf);
                    cbz_close(arch);
                    return CBZ_ERR_IO_READ;
                }
                comp_size = jsz;
                cbz_close(arch);
            } else {
                res = sent_load_cover_thumbnail(arch->sent, cbz_mobi_read, &arch->stream, max_w, max_h, out_slice);
                cbz_close(arch);
                return res;
            }
        } else {
            res = cbz_extract_entry_to_memory(arch, 0U, &comp_buf, &comp_size);
            cbz_close(arch);
            if (res != CBZ_OK) return res;
        }
    }

    uint8_t *raw     = NULL;
    int      raw_is_stbi = 0;
    uint32_t full_w  = 0U;
    uint32_t full_h  = 0U;

#if CBZ_PLATFORM_PS3
    /* Caminho rapido JPEG DCT scaling: suporta capas 4K/8K em < 15ms e < 2MB RAM! */
    raw = cbz_decode_jpeg_scaled_rgba(comp_buf, comp_size, max_w, max_h, &full_w, &full_h);
    if (!raw && cbz_is_webp_magic(comp_buf, comp_size)) {
        raw = cbz_decode_webp_scaled_rgba(comp_buf, comp_size, max_w, max_h, &full_w, &full_h);
    }
    if (!raw && cbz_is_avif_magic(comp_buf, comp_size)) {
        uint32_t aw = 0U, ah = 0U;
        if (cbz_avif_decode_scaled(comp_buf, comp_size, max_w * 2U, max_h * 2U, 1, 0,
                                   &raw, NULL, NULL, &aw, &ah, NULL, NULL, NULL) == 0 && raw) {
            full_w = aw;
            full_h = ah;
        } else {
            if (raw) { free(raw); raw = NULL; }
        }
    }
#endif

    if (!raw) {
        int iw = 0, ih = 0, ic = 0;
        if (!stbi_info_from_memory(comp_buf, (int)comp_size, &iw, &ih, &ic) || iw <= 0 || ih <= 0) {
            free(comp_buf);
            return CBZ_ERR_DECODE_FAILED;
        }
        if ((uint64_t)(uint32_t)iw * (uint64_t)(uint32_t)ih * 4ULL > (64ULL * 1024ULL * 1024ULL)) {
            free(comp_buf);
            return CBZ_ERR_IMAGE_TOO_LARGE;
        }
        int dw = 0, dh = 0, dch = 0;
        raw = stbi_load_from_memory(comp_buf, (int)comp_size, &dw, &dh, &dch, 4);
        if (!raw || dw <= 0 || dh <= 0) {
            if (raw) stbi_image_free(raw);
            free(comp_buf);
            return CBZ_ERR_DECODE_FAILED;
        }
        full_w      = (uint32_t)dw;
        full_h      = (uint32_t)dh;
        raw_is_stbi = 1;
    }

    free(comp_buf);
    comp_buf = NULL;

    /* Se for um Webtoon super longo, usa apenas o topo (proporcao 3:4) como capa */
    uint32_t src_w = full_w;
    uint32_t src_h = full_h;
    if (src_h > src_w * 2U) {
        src_h = (src_w * 4U) / 3U;
        if (src_h > full_h) src_h = full_h;
    }

    uint32_t tw = max_w;
    uint32_t th = (uint32_t)(((uint64_t)src_h * max_w + (src_w / 2U)) / src_w);
    if (th > max_h) {
        th = max_h;
        tw = (uint32_t)(((uint64_t)src_w * max_h + (src_h / 2U)) / src_h);
    }
    if (tw < 8U) tw = 8U;
    if (th < 8U) th = 8U;

    uint32_t stride = (uint32_t)cbz_align_up((size_t)tw * 4U, CBZ_RSX_STRIDE_ALIGN);
    size_t data_size = (size_t)stride * (size_t)th;
    uint8_t *pixels = (uint8_t *)cbz_aligned_alloc(CBZ_RSX_ADDR_ALIGN, data_size);
    if (!pixels) {
        if (raw_is_stbi) stbi_image_free(raw);
        else free(raw);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    cbz_downscale_region_box(
        raw, full_w, 0U, 0U, src_w, src_h,
        pixels, stride, tw, th, 0U, th, CBZ_PIXEL_FMT_RSX_ARGB8888
    );

    if (raw_is_stbi) stbi_image_free(raw);
    else free(raw);

    out_slice->width     = tw;
    out_slice->height    = th;
    out_slice->stride    = stride;
    out_slice->y_offset  = 0U;
    out_slice->data_size = data_size;
    out_slice->pixels    = pixels;
    return CBZ_OK;
}

void cbz_free_slice_pixels(CbzImageSlice *slice) {
    if (!slice) return;
    if (slice->pixels) {
        cbz_aligned_free(slice->pixels);
        slice->pixels = NULL;
    }
}

void cbz_free_page(CbzDecodedPage *page) {
    if (!page) return;
    if (page->backing_buf) {
        cbz_aligned_free(page->backing_buf);
        page->backing_buf = NULL;
        free(page->slices);
    } else if (page->slices) {
        for (uint32_t i = 0U; i < page->slice_count; ++i) {
            cbz_free_slice_pixels(&page->slices[i]);
        }
        free(page->slices);
    }
    memset(page, 0, sizeof(*page));
}

const char *cbz_result_to_string(CbzResult err) {
    switch (err) {
        case CBZ_OK:                  return "OK";
        case CBZ_ERR_INVALID_ARG:     return "Argumento invalido";
        case CBZ_ERR_IO_OPEN:         return "Falha ao abrir arquivo/pasta";
        case CBZ_ERR_IO_READ:         return "Falha de leitura/descompressao";
        case CBZ_ERR_ZIP_INVALID:     return "Arquivo ZIP/CBZ invalido";
        case CBZ_ERR_NO_IMAGES:       return "Nenhuma imagem suportada encontrada";
        case CBZ_ERR_OUT_OF_RANGE:    return "Pagina fora do intervalo";
        case CBZ_ERR_OUT_OF_MEMORY:   return "Memoria RAM insuficiente no PS3";
        case CBZ_ERR_IMAGE_TOO_LARGE: return "Imagem excede orcamento seguro de RAM";
        case CBZ_ERR_DECODE_FAILED:   return "Falha ao decodificar imagem";
        case CBZ_ERR_UNSUPPORTED_FMT: return "Formato de imagem nao suportado";
        case CBZ_ERR_MUTEX:           return "Erro de sincronizacao (sysMutex)";
        case CBZ_ERR_DRM:             return "Arquivo protegido por DRM";
        default:                      return "Erro desconhecido";
    }
}
