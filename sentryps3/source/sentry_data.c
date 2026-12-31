/* ============================================================================
 * sentry_data.c - Biblioteca, Persistencia JSON (libjson-c), 16 Conquistas 1:1
 *                 do SENTRYdroid, Cache LRU de Capas e Haptics DualShock 3
 * ============================================================================ */

#include "sentry_data.h"
#include "cbz_config.h"
#include "sentry_extfs.h"
#include "sentry_i18n.h"
#include "sentry_meta.h"
#include "sentry_net.h"
#include "sentry_smb.h"
#include "sentry_theme.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <io/pad.h>
#include <json-c/json.h>
#include <sys/file.h>
#include <sys/systime.h>
#include <tiny3d.h>

#define SENTRY_DATA_DIR         "/dev_hdd0/game/SNTR00001/USRDIR/data"
#define SENTRY_STATE_JSON_PATH  "/dev_hdd0/game/SNTR00001/USRDIR/data/sentry_state.json"
#define SENTRY_COVER_CACHE_DIR  "/dev_hdd0/game/SNTR00001/USRDIR/cache"
#define SNTC_MAGIC              0x534E5443U /* 'SNTC' */

#define COVER_THUMB_MAX_W       136U
#define COVER_THUMB_MAX_H       192U

/* ============================================================================
 * Estado da Maquina de Vibracao DualShock 3 (Nao-bloqueante a 60 FPS)
 * ============================================================================ */
typedef struct HapticStep {
    u8    small_motor;  /* 0 ou 1 */
    u8    large_motor;  /* 0 .. 255 */
    float duration;     /* segundos */
} HapticStep;

static HapticStep g_hap_steps[8];
static int        g_hap_count  = 0;
static int        g_hap_cur    = 0;
static float      g_hap_timer  = 0.0f;
static int        g_hap_active = 0;

static void apply_rumble_now(u8 small_m, u8 large_m) {
    padInfo pinfo;
    ioPadGetInfo(&pinfo);
    padActParam act;
    memset(&act, 0, sizeof(act));
    act.small_motor = small_m;
    act.large_motor = large_m;
    for (u32 i = 0U; i < MAX_PADS; ++i) {
        if (pinfo.status[i]) {
            ioPadSetActDirect(i, &act);
            break;
        }
    }
}

static void start_haptic_pattern(const HapticStep *steps, int count) {
    if (count <= 0 || count > 8) return;
    memcpy(g_hap_steps, steps, (size_t)count * sizeof(HapticStep));
    g_hap_count  = count;
    g_hap_cur    = 0;
    g_hap_timer  = steps[0].duration;
    g_hap_active = 1;
    apply_rumble_now(steps[0].small_motor, steps[0].large_motor);
}

void sentry_haptic_trigger_chapter(const SentrySettings *cfg) {
    if (!cfg || !cfg->haptic_enabled) return;
    /* Padrao 1: pulso firme nos 2 motores do DualShock 3 (160ms para dar torque real) */
    static const HapticStep pat[1] = { { 1, 185, 0.160f } };
    start_haptic_pattern(pat, 1);
}

void sentry_haptic_trigger_series_done(const SentrySettings *cfg) {
    if (!cfg || !cfg->haptic_enabled) return;
    /* Padrao 2: pulso duplo forte comemorativo ao fechar 100% da obra */
    static const HapticStep pat[3] = {
        { 1, 220, 0.160f },
        { 0,   0, 0.090f },
        { 1, 255, 0.280f }
    };
    start_haptic_pattern(pat, 3);
}

void sentry_haptic_trigger_achievement(const SentrySettings *cfg) {
    if (!cfg || !cfg->haptic_enabled) return;
    /* Padrao 3: 3 pulsos nitidos estilo trofeu nos 2 motores */
    static const HapticStep pat[5] = {
        { 1, 200, 0.130f },
        { 0,   0, 0.075f },
        { 1, 230, 0.130f },
        { 0,   0, 0.075f },
        { 1, 255, 0.260f }
    };
    start_haptic_pattern(pat, 5);
}

void sentry_haptic_update(float dt) {
    if (!g_hap_active) return;
    g_hap_timer -= dt;
    if (g_hap_timer > 0.0f) return;

    g_hap_cur++;
    if (g_hap_cur >= g_hap_count) {
        g_hap_active = 0;
        apply_rumble_now(0, 0);
        return;
    }
    g_hap_timer = g_hap_steps[g_hap_cur].duration;
    apply_rumble_now(g_hap_steps[g_hap_cur].small_motor, g_hap_steps[g_hap_cur].large_motor);
}

void sentry_haptic_stop_all(void) {
    g_hap_active = 0;
    apply_rumble_now(0, 0);
}

/* ============================================================================
 * Cache LRU de Capas na VRAM (Pool Fixo via tiny3d_AllocTexture -> Zero Leak!)
 *   24 slots x 160 KB = 3.84 MB (cada capa 136x192 ARGB8888 cabe com folga)
 * ============================================================================ */
#define COVER_SLOT_VRAM_BYTES   (160U * 1024U)

typedef struct CoverCacheSlot {
    int      used;
    char     path[SENTRY_PATH_MAX];
    void    *vram_ptr;
    u32      rsx_offset;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t last_frame;
} CoverCacheSlot;

static uint8_t       *g_cover_vram_pool    = NULL;
static CoverCacheSlot g_cover_cache[SENTRY_COVER_CACHE_SLOTS];
static uint32_t       g_cover_frame_tick   = 1U;
static char           g_pending_cover_path[SENTRY_PATH_MAX] = { 0 };
static int           *g_pending_cover_failed = NULL;

static int ensure_cover_vram_pool(void) {
    if (g_cover_vram_pool) return 0;
    size_t total = (size_t)SENTRY_COVER_CACHE_SLOTS * (size_t)COVER_SLOT_VRAM_BYTES;
    g_cover_vram_pool = (uint8_t *)tiny3d_AllocTexture((u32)total);
    if (!g_cover_vram_pool) return -1;
    for (int i = 0; i < SENTRY_COVER_CACHE_SLOTS; ++i) {
        g_cover_cache[i].vram_ptr   = g_cover_vram_pool + ((size_t)i * COVER_SLOT_VRAM_BYTES);
        g_cover_cache[i].rsx_offset = tiny3d_TextureOffset(g_cover_cache[i].vram_ptr);
        g_cover_cache[i].used       = 0;
    }
    return 0;
}

void sentry_cover_clear_cache(void) {
    usleep(18000);
    for (int i = 0; i < SENTRY_COVER_CACHE_SLOTS; ++i) {
        g_cover_cache[i].used       = 0;
        g_cover_cache[i].path[0]    = '\0';
        g_cover_cache[i].width      = 0U;
        g_cover_cache[i].height     = 0U;
        g_cover_cache[i].stride     = 0U;
        g_cover_cache[i].last_frame = 0U;
    }
    g_pending_cover_path[0] = '\0';
    g_pending_cover_failed  = NULL;
}

CoverTexHandle sentry_cover_get_or_queue_path(const char *path, int *failed_flag) {
    CoverTexHandle h;
    memset(&h, 0, sizeof(h));
    if (!path || path[0] == '\0') return h;
    if (failed_flag && *failed_flag) return h;

    g_cover_frame_tick++;
    for (int i = 0; i < SENTRY_COVER_CACHE_SLOTS; ++i) {
        if (g_cover_cache[i].used && strcmp(g_cover_cache[i].path, path) == 0) {
            g_cover_cache[i].last_frame = g_cover_frame_tick;
            h.valid      = 1;
            h.rsx_offset = g_cover_cache[i].rsx_offset;
            h.width      = g_cover_cache[i].width;
            h.height     = g_cover_cache[i].height;
            h.stride     = g_cover_cache[i].stride;
            return h;
        }
    }

    if (g_pending_cover_path[0] == '\0') {
        snprintf(g_pending_cover_path, sizeof(g_pending_cover_path), "%s", path);
        g_pending_cover_failed = failed_flag;
    }
    return h;
}

CoverTexHandle sentry_cover_get_or_queue(SentryStore *st, int series_idx) {
    CoverTexHandle h;
    memset(&h, 0, sizeof(h));
    if (!st || series_idx < 0 || series_idx >= st->series_count) return h;
    SentrySeries *s = &st->series[series_idx];
    return sentry_cover_get_or_queue_path(s->cover_path, &s->cover_failed);
}

typedef struct SntcHeader {
    uint32_t magic;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
} SntcHeader;

static uint64_t cover_fnv1a_64(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
        h ^= (uint64_t)(*p);
        h *= 1099511628211ULL;
    }
    return h;
}

static void build_cover_cache_path(const char *cover_path, char *out, size_t out_sz) {
    uint64_t h = cover_fnv1a_64(cover_path);
    snprintf(out, out_sz, "%s/%016llx.sntc", SENTRY_COVER_CACHE_DIR, (unsigned long long)h);
}

static void ensure_cover_cache_dir(void) {
    sysLv2FsMkdir("/dev_hdd0/game/SNTR00001/USRDIR", 0777);
    sysLv2FsMkdir(SENTRY_COVER_CACHE_DIR, 0777);
}

static int cover_disk_cache_load(const char *cover_path, void *dst_vram, size_t max_bytes,
                                 uint32_t *out_w, uint32_t *out_h, uint32_t *out_stride) {
    char cpath[SENTRY_PATH_MAX];
    build_cover_cache_path(cover_path, cpath, sizeof(cpath));

    s32 fd = -1;
    if (sysLv2FsOpen(cpath, SYS_O_RDONLY, &fd, 0, NULL, 0) != 0) return -1;

    SntcHeader hdr;
    u64 got = 0ULL;
    if (sysLv2FsRead(fd, &hdr, sizeof(hdr), &got) != 0 || got != sizeof(hdr) ||
        hdr.magic != SNTC_MAGIC || hdr.width == 0U || hdr.height == 0U ||
        hdr.width > COVER_THUMB_MAX_W || hdr.height > COVER_THUMB_MAX_H ||
        hdr.stride < hdr.width * 4U) {
        sysLv2FsClose(fd);
        return -1;
    }

    size_t data_sz = (size_t)hdr.stride * (size_t)hdr.height;
    if (data_sz == 0U || data_sz > max_bytes) {
        sysLv2FsClose(fd);
        return -1;
    }

    /* Le para buffer RAM alinhado e copia rapido para VRAM RSX */
    uint8_t *tmp = (uint8_t *)malloc(data_sz);
    if (!tmp) {
        sysLv2FsClose(fd);
        return -1;
    }
    size_t total_read = 0U;
    while (total_read < data_sz) {
        u64 chunk = 0ULL;
        if (sysLv2FsRead(fd, tmp + total_read, (u64)(data_sz - total_read), &chunk) != 0 || chunk == 0ULL) {
            break;
        }
        total_read += (size_t)chunk;
    }
    sysLv2FsClose(fd);

    if (total_read != data_sz) {
        free(tmp);
        return -1;
    }

    memcpy(dst_vram, tmp, data_sz);
    free(tmp);

    *out_w      = hdr.width;
    *out_h      = hdr.height;
    *out_stride = hdr.stride;
    return 0;
}

static void cover_disk_cache_save(const char *cover_path, const CbzImageSlice *thumb) {
    if (!cover_path || !thumb || !thumb->pixels || thumb->data_size == 0U) return;
    ensure_cover_cache_dir();

    char cpath[SENTRY_PATH_MAX];
    build_cover_cache_path(cover_path, cpath, sizeof(cpath));

    s32 fd = -1;
    if (sysLv2FsOpen(cpath, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, 0666, NULL, 0) != 0) {
        return;
    }

    SntcHeader hdr;
    hdr.magic  = SNTC_MAGIC;
    hdr.width  = thumb->width;
    hdr.height = thumb->height;
    hdr.stride = thumb->stride;

    u64 written = 0ULL;
    sysLv2FsWrite(fd, &hdr, sizeof(hdr), &written);
    size_t sent = 0U;
    while (sent < thumb->data_size) {
        u64 w = 0ULL;
        if (sysLv2FsWrite(fd, thumb->pixels + sent, (u64)(thumb->data_size - sent), &w) != 0 || w == 0ULL) {
            break;
        }
        sent += (size_t)w;
    }
    sysLv2FsClose(fd);
}

int sentry_cover_clear_disk_cache(SentryStore *st) {
    sentry_cover_clear_cache();
    if (st) {
        for (int i = 0; i < st->series_count; ++i) {
            st->series[i].cover_failed = 0;
        }
    }

    int removed = 0;
    s32 dfd = -1;
    if (sysLv2FsOpenDir(SENTRY_COVER_CACHE_DIR, &dfd) == 0) {
        sysFSDirent dent;
        u64 rlen = 0ULL;
        while (sysLv2FsReadDir(dfd, &dent, &rlen) == 0 && rlen > 0ULL) {
            if (dent.d_name[0] == '\0' || strcmp(dent.d_name, ".") == 0 || strcmp(dent.d_name, "..") == 0) {
                continue;
            }
            char full[SENTRY_PATH_MAX];
            snprintf(full, sizeof(full), "%s/%.180s", SENTRY_COVER_CACHE_DIR, dent.d_name);
            if (sysLv2FsUnlink(full) == 0) {
                removed++;
            }
        }
        sysLv2FsCloseDir(dfd);
    }
    return removed;
}

void sentry_cover_process_one_pending(SentryStore *st) {
    (void)st;
    static int cover_cooldown = 0;
    if (cover_cooldown > 0) {
        cover_cooldown--;
        return;
    }
    if (g_pending_cover_path[0] == '\0') return;

    char cpath[SENTRY_PATH_MAX];
    snprintf(cpath, sizeof(cpath), "%s", g_pending_cover_path);
    int *failed_flag = g_pending_cover_failed;
    g_pending_cover_path[0] = '\0';
    g_pending_cover_failed  = NULL;

    if (failed_flag && *failed_flag) return;

    if (ensure_cover_vram_pool() != 0) {
        if (failed_flag) *failed_flag = 1;
        return;
    }

    for (int i = 0; i < SENTRY_COVER_CACHE_SLOTS; ++i) {
        if (g_cover_cache[i].used && strcmp(g_cover_cache[i].path, cpath) == 0) {
            return;
        }
    }

    int slot = -1;
    uint32_t oldest = 0xFFFFFFFFU;
    for (int i = 0; i < SENTRY_COVER_CACHE_SLOTS; ++i) {
        if (!g_cover_cache[i].used) {
            slot = i;
            break;
        }
        if (g_cover_cache[i].last_frame < oldest) {
            oldest = g_cover_cache[i].last_frame;
            slot   = i;
        }
    }
    if (slot < 0) return;

    if (g_cover_cache[slot].used) {
        usleep(18000);
    }

    /* 1. Tenta HIT instantaneo do Cache Persistente em Disco (USRDIR/cache/<hash>.sntc -> ~1 ms!) */
    uint32_t cw = 0U, ch = 0U, cs = 0U;
    if (cover_disk_cache_load(cpath, g_cover_cache[slot].vram_ptr, COVER_SLOT_VRAM_BYTES,
                              &cw, &ch, &cs) == 0) {
        g_cover_cache[slot].used       = 1;
        snprintf(g_cover_cache[slot].path, sizeof(g_cover_cache[slot].path), "%s", cpath);
        g_cover_cache[slot].width      = cw;
        g_cover_cache[slot].height     = ch;
        g_cover_cache[slot].stride     = cs;
        g_cover_cache[slot].last_frame = g_cover_frame_tick;
        cover_cooldown = 0; /* Cache HIT no disco e instantaneo -> sem pausa entre capas! */
        return;
    }

    /* 2. Cache MISS: decodifica do CBZ/IMG e salva no cache persistente do HD */
    cover_cooldown = 2;
    CbzImageSlice thumb;
    memset(&thumb, 0, sizeof(thumb));
    if (cbz_load_thumbnail(cpath, COVER_THUMB_MAX_W, COVER_THUMB_MAX_H, &thumb) != CBZ_OK) {
        if (failed_flag) *failed_flag = 1;
        return;
    }

    if (thumb.data_size > COVER_SLOT_VRAM_BYTES) {
        cbz_free_slice_pixels(&thumb);
        if (failed_flag) *failed_flag = 1;
        return;
    }

    memcpy(g_cover_cache[slot].vram_ptr, thumb.pixels, thumb.data_size);
    cover_disk_cache_save(cpath, &thumb);
    cbz_free_slice_pixels(&thumb);

    g_cover_cache[slot].used       = 1;
    snprintf(g_cover_cache[slot].path, sizeof(g_cover_cache[slot].path), "%s", cpath);
    g_cover_cache[slot].width      = thumb.width;
    g_cover_cache[slot].height     = thumb.height;
    g_cover_cache[slot].stride     = thumb.stride;
    g_cover_cache[slot].last_frame = g_cover_frame_tick;
}

/* ============================================================================
 * Helpers de Formato, Cor, Nome Limpo e Timestamp
 * ============================================================================ */
static uint64_t get_unix_seconds(void) {
    u64 sec = 0ULL, nsec = 0ULL;
    sysGetCurrentTime(&sec, &nsec);
    return (uint64_t)sec;
}

static void format_today_iso(char *out, size_t sz, int *out_hour) {
    time_t t = (time_t)get_unix_seconds();
    struct tm *tmv = localtime(&t);
    if (tmv) {
        snprintf(out, sz, "%04d-%02d-%02d", tmv->tm_year + 1900, tmv->tm_mon + 1, tmv->tm_mday);
        if (out_hour) *out_hour = tmv->tm_hour;
    } else {
        snprintf(out, sz, "2026-01-01");
        if (out_hour) *out_hour = 12;
    }
}

static void strip_extension(const char *name, char *out, size_t out_sz) {
    snprintf(out, out_sz, "%s", name);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

const char *sentry_format_name(SentryFormat fmt) {
    switch (fmt) {
        case FMT_CBZ:  return "CBZ";
        case FMT_IMG:  return "IMG";
        case FMT_CBR:  return "CBR";
        case FMT_PDF:  return "PDF";
        case FMT_EPUB: return "EPUB";
        case FMT_MOBI: return "MOBI";
        case FMT_SENT: return "SENT";
        default:       return "CBZ";
    }
}

uint32_t sentry_format_color(SentryFormat fmt) {
    switch (fmt) {
        case FMT_CBZ:  return COL_BADGE_CBZ;
        case FMT_IMG:  return COL_BADGE_IMG;
        case FMT_CBR:  return COL_BADGE_CBR;
        case FMT_PDF:  return COL_BADGE_PDF;
        case FMT_EPUB: return COL_BADGE_EPUB;
        case FMT_MOBI: return COL_BADGE_MOBI;
        case FMT_SENT: return COL_BADGE_SENT;
        default:       return COL_BADGE_CBZ;
    }
}

static SentryFormat archive_format_from_name(const char *name) {
    if (cbz_is_sent_filename(name)) return FMT_SENT;
    if (cbz_is_mobi_filename(name)) return FMT_MOBI;
    if (cbz_is_epub_filename(name)) return FMT_EPUB;
    return FMT_CBZ;
}

const char *sentry_status_name(ReadingStatus st) {
    switch (st) {
        case STATUS_PLAN:    return tr(STR_STATUS_PLAN);
        case STATUS_READING: return tr(STR_STATUS_READING);
        case STATUS_DONE:    return tr(STR_STATUS_DONE);
        default:             return tr(STR_STATUS_PLAN);
    }
}

uint32_t sentry_status_color(ReadingStatus st) {
    switch (st) {
        case STATUS_PLAN:    return COL_STATUS_PLAN;
        case STATUS_READING: return COL_STATUS_READING;
        case STATUS_DONE:    return COL_STATUS_DONE;
        default:             return COL_STATUS_PLAN;
    }
}

/* ============================================================================
 * Inicializacao Padrao e Persistencia JSON (libjson-c)
 * ============================================================================ */
static void free_all_series(SentryStore *st) {
    for (int i = 0; i < st->series_count; ++i) {
        free(st->series[i].chapters);
        st->series[i].chapters      = NULL;
        st->series[i].chapter_count = 0;
    }
    st->series_count = 0;
}

void sentry_store_init(SentryStore *st) {
    memset(st, 0, sizeof(*st));

    /* Padroes 1:1 do SENTRYdroid */
    st->settings.haptic_enabled    = 1;
    st->settings.ach_popup_enabled = 1;
    st->settings.auto_crop_enabled = 0;
    st->settings.auto_advance_chapter = 1;
    st->settings.dimmer_percent    = 0;
    st->settings.language          = (int)LANG_PT;
    st->settings.music_enabled     = 0;
    st->settings.music_volume      = 60;
    st->settings.ntfs_enabled      = 0;
    st->settings.show_hidden_enabled = 0;
    st->settings.chapter_individual_covers = 1;
    st->settings.spu_dxt1_enabled          = 0;
    sentry_i18n_set_lang(LANG_PT);
    st->settings.default_read_mode = READ_MODE_LTR;
    st->settings.sentryweb_enabled = 1;
    st->settings.sentryweb_ip[0]   = 192;
    st->settings.sentryweb_ip[1]   = 168;
    st->settings.sentryweb_ip[2]   = 0;
    st->settings.sentryweb_ip[3]   = 100;
    st->settings.sentryweb_port    = 8080;
    snprintf(st->settings.sentryweb_user_id,   sizeof(st->settings.sentryweb_user_id),   "default");
    snprintf(st->settings.sentryweb_user_name, sizeof(st->settings.sentryweb_user_name), "Principal");
    st->settings.sentryweb_user_pin[0] = '\0';
    st->settings.smb_enabled       = 0;
    st->settings.smb_ip[0]         = 192;
    st->settings.smb_ip[1]         = 168;
    st->settings.smb_ip[2]         = 0;
    st->settings.smb_ip[3]         = 100;
    snprintf(st->settings.smb_share, sizeof(st->settings.smb_share), "MANGAS");
    st->settings.smb_subdir[0]     = '\0';
    st->settings.smb_user[0]       = '\0';
    st->settings.smb_pass[0]       = '\0';

    /* Memoria independente de ordenacao por pilula (Lendo -> Data, resto -> Nome) */
    st->settings.pill_sort[PILL_ALL]     = SORT_BY_NAME;
    st->settings.pill_sort[PILL_READING] = SORT_BY_DATE;
    st->settings.pill_sort[PILL_PLAN]    = SORT_BY_NAME;
    st->settings.pill_sort[PILL_DONE]    = SORT_BY_DATE;
    st->settings.pill_sort[PILL_FAV]     = SORT_BY_NAME;

    /* Pastas padrao de biblioteca no PS3 (HDD0, USB e rede /net0 via webMAN/ps3netsrv) */
    const char *defaults[] = {
        "/dev_hdd0/MANGAS",
        "/dev_hdd0/comics",
        "/dev_usb000/MANGAS",
        "/dev_usb000/comics",
        "/dev_usb001/MANGAS",
        "/net0/MANGAS",
        "/net0/comics"
    };
    st->settings.scan_dir_count = 0;
    for (size_t i = 0U; i < sizeof(defaults) / sizeof(defaults[0]); ++i) {
        snprintf(st->settings.scan_dirs[st->settings.scan_dir_count++],
                 SENTRY_PATH_MAX, "%s", defaults[i]);
    }

    sentry_store_load_json(st);
    sentry_net_set_server(st->settings.sentryweb_ip, st->settings.sentryweb_port);
    sentry_net_set_user(st->settings.sentryweb_user_id, st->settings.sentryweb_user_pin);
    sentry_smb_configure(st->settings.smb_ip, st->settings.smb_share,
                         st->settings.smb_subdir, st->settings.smb_user, st->settings.smb_pass);
    cbz_set_auto_crop(st->settings.auto_crop_enabled);
    renderer_set_dimmer(0.0f);
}

void sentry_store_shutdown(SentryStore *st) {
    sentry_haptic_stop_all();
    sentry_store_save_json(st);
    sentry_cover_clear_cache();
    free_all_series(st);
}

void sentry_store_add_scan_dir(SentryStore *st, const char *dir_path) {
    if (!st || !dir_path || dir_path[0] == '\0') return;
    for (int i = 0; i < st->settings.scan_dir_count; ++i) {
        if (strcmp(st->settings.scan_dirs[i], dir_path) == 0) return;
    }
    if (st->settings.scan_dir_count < SENTRY_MAX_SCAN_DIRS) {
        snprintf(st->settings.scan_dirs[st->settings.scan_dir_count++],
                 SENTRY_PATH_MAX, "%s", dir_path);
        sentry_store_save_json(st);
    }
}

/* ============================================================================
 * Scanner de Biblioteca (Series vs Pastas IMG + Natural Sort)
 * ============================================================================ */
static int chapter_cmp(const void *a, const void *b) {
    const SentryChapter *ca = (const SentryChapter *)a;
    const SentryChapter *cb = (const SentryChapter *)b;
    return cbz_natural_compare(ca->title, cb->title);
}

static int dir_classify_contents(const char *dirpath, int *out_has_archives, int *out_has_images) {
    *out_has_archives = 0;
    *out_has_images   = 0;

    s32 dfd = -1;
    if (sysLv2FsOpenDir(dirpath, &dfd) != 0) return -1;

    sysFSDirent dent;
    u64 rlen = 0ULL;
    while (sysLv2FsReadDir(dfd, &dent, &rlen) == 0 && rlen > 0ULL) {
        if (dent.d_name[0] == '\0' || strcmp(dent.d_name, ".") == 0 || strcmp(dent.d_name, "..") == 0) {
            continue;
        }
        if (cbz_is_archive_filename(dent.d_name)) {
            *out_has_archives = 1;
        } else if (cbz_is_supported_image_name(dent.d_name)) {
            *out_has_images = 1;
        }
    }
    sysLv2FsCloseDir(dfd);
    return 0;
}

static int find_series_by_id(const SentryStore *st, const char *id) {
    for (int i = 0; i < st->series_count; ++i) {
        if (strcmp(st->series[i].id, id) == 0) return i;
    }
    return -1;
}

static void recompute_series_counters(SentrySeries *s) {
    if (!s || !s->chapters) return;
    int read_cnt = 0;
    int any_started = 0;
    uint64_t latest = s->last_read_ts;

    for (int i = 0; i < s->chapter_count; ++i) {
        if (s->chapters[i].is_finished) {
            read_cnt++;
            any_started = 1;
        } else if (s->chapters[i].current_page > 0U) {
            any_started = 1;
        }
        if (s->chapters[i].last_read_ts > latest) {
            latest = s->chapters[i].last_read_ts;
        }
    }

    s->chapters_read = read_cnt;
    s->last_read_ts  = latest;

    if (s->chapter_count > 0 && read_cnt >= s->chapter_count) {
        s->status = STATUS_DONE;
    } else if (!s->manual_status) {
        s->status = any_started ? STATUS_READING : STATUS_PLAN;
    }
}

static void scan_series_folder(SentryStore *st, const char *folder_path, const char *folder_name) {
    if (st->series_count >= SENTRY_MAX_SERIES) return;
    if (find_series_by_id(st, folder_path) >= 0) return;

    int has_arch = 0, has_img = 0;
    if (dir_classify_contents(folder_path, &has_arch, &has_img) != 0) return;

    /* Caso A: Pasta puramente IMG (tem imagens e nenhum arquivo CBZ/ZIP) */
    if (!has_arch && has_img) {
        SentrySeries *s = &st->series[st->series_count++];
        memset(s, 0, sizeof(*s));
        snprintf(s->id, sizeof(s->id), "%s", folder_path);
        snprintf(s->title, sizeof(s->title), "%.155s", folder_name);
        snprintf(s->cover_path, sizeof(s->cover_path), "%s", folder_path);
        s->format   = FMT_IMG;
        s->status   = STATUS_PLAN;
        s->chapters = (SentryChapter *)calloc(1U, sizeof(SentryChapter));
        if (s->chapters) {
            s->chapter_count = 1;
            snprintf(s->chapters[0].title, sizeof(s->chapters[0].title), "%.155s", folder_name);
            snprintf(s->chapters[0].path, sizeof(s->chapters[0].path), "%s", folder_path);
            s->chapters[0].format = FMT_IMG;
        }
        return;
    }

    /* Caso B: Diretorio de Serie contendo capitulos (.cbz/.zip e/ou subpastas IMG) */
    s32 dfd = -1;
    if (sysLv2FsOpenDir(folder_path, &dfd) != 0) return;

    SentryChapter *chaps = (SentryChapter *)calloc(SENTRY_MAX_CHAPTERS_PER_SER, sizeof(SentryChapter));
    if (!chaps) {
        sysLv2FsCloseDir(dfd);
        return;
    }

    int ccount = 0;
    sysFSDirent dent;
    u64 rlen = 0ULL;
    while (ccount < SENTRY_MAX_CHAPTERS_PER_SER &&
           sysLv2FsReadDir(dfd, &dent, &rlen) == 0 && rlen > 0ULL) {
        if (dent.d_name[0] == '\0' || strcmp(dent.d_name, ".") == 0 || strcmp(dent.d_name, "..") == 0) {
            continue;
        }

        char full[SENTRY_PATH_MAX];
        snprintf(full, sizeof(full), "%.320s/%.160s", folder_path, dent.d_name);

        sysFSStat fst;
        memset(&fst, 0, sizeof(fst));
        if (sysLv2FsStat(full, &fst) != 0) continue;

        if (S_ISDIR(fst.st_mode)) {
            int sub_arch = 0, sub_img = 0;
            if (dir_classify_contents(full, &sub_arch, &sub_img) == 0 && !sub_arch && sub_img) {
                snprintf(chaps[ccount].title, sizeof(chaps[ccount].title), "%.155s", dent.d_name);
                snprintf(chaps[ccount].path, sizeof(chaps[ccount].path), "%s", full);
                chaps[ccount].format = FMT_IMG;
                ++ccount;
            }
        } else if (cbz_is_archive_filename(dent.d_name)) {
            strip_extension(dent.d_name, chaps[ccount].title, sizeof(chaps[ccount].title));
            snprintf(chaps[ccount].path, sizeof(chaps[ccount].path), "%s", full);
            chaps[ccount].format = archive_format_from_name(dent.d_name);
            ++ccount;
        }
    }
    sysLv2FsCloseDir(dfd);

    if (ccount == 0) {
        free(chaps);
        return;
    }

    if (ccount > 1) {
        qsort(chaps, (size_t)ccount, sizeof(SentryChapter), chapter_cmp);
    }

    SentryChapter *shrunk = (SentryChapter *)realloc(chaps, (size_t)ccount * sizeof(SentryChapter));
    if (shrunk) chaps = shrunk;

    SentrySeries *s = &st->series[st->series_count++];
    memset(s, 0, sizeof(*s));
    snprintf(s->id, sizeof(s->id), "%s", folder_path);
    snprintf(s->title, sizeof(s->title), "%.155s", folder_name);
    snprintf(s->cover_path, sizeof(s->cover_path), "%s", chaps[0].path);
    s->format        = chaps[0].format;
    s->status        = STATUS_PLAN;
    s->chapters      = chaps;
    s->chapter_count = ccount;
}

static void scan_root_dir(SentryStore *st, const char *root_path) {
    s32 dfd = -1;
    if (sysLv2FsOpenDir(root_path, &dfd) != 0) return;

    sysFSDirent dent;
    u64 rlen = 0ULL;
    size_t rlen_str = strlen(root_path);

    while (st->series_count < SENTRY_MAX_SERIES &&
           sysLv2FsReadDir(dfd, &dent, &rlen) == 0 && rlen > 0ULL) {
        if (dent.d_name[0] == '\0' || dent.d_name[0] == '.' ||
            strcmp(dent.d_name, "packages") == 0 ||
            strcmp(dent.d_name, "game") == 0 ||
            strcmp(dent.d_name, "GAMES") == 0 ||
            strcmp(dent.d_name, "PS3ISO") == 0) {
            continue;
        }

        char full[SENTRY_PATH_MAX];
        if (rlen_str > 0U && root_path[rlen_str - 1U] == '/') {
            snprintf(full, sizeof(full), "%.320s%.160s", root_path, dent.d_name);
        } else {
            snprintf(full, sizeof(full), "%.320s/%.160s", root_path, dent.d_name);
        }

        sysFSStat fst;
        memset(&fst, 0, sizeof(fst));
        if (sysLv2FsStat(full, &fst) != 0) continue;

        if (S_ISDIR(fst.st_mode)) {
            scan_series_folder(st, full, dent.d_name);
        } else if (cbz_is_archive_filename(dent.d_name)) {
            if (find_series_by_id(st, full) >= 0) continue;
            SentrySeries *s = &st->series[st->series_count++];
            memset(s, 0, sizeof(*s));
            snprintf(s->id, sizeof(s->id), "%s", full);
            strip_extension(dent.d_name, s->title, sizeof(s->title));
            snprintf(s->cover_path, sizeof(s->cover_path), "%s", full);
            s->format   = archive_format_from_name(dent.d_name);
            s->status   = STATUS_PLAN;
            char (*sub_prefs)[160] = (char (*)[160])calloc(64U, 160U);
            int sub_cnt = sub_prefs ? cbz_scan_internal_chapters(full, sub_prefs, 64) : 0;
            if (sub_cnt >= 2) {
                s->chapters = (SentryChapter *)calloc((size_t)sub_cnt, sizeof(SentryChapter));
                if (s->chapters) {
                    s->chapter_count = sub_cnt;
                    for (int k = 0; k < sub_cnt; ++k) {
                        char clean_sub[160];
                        snprintf(clean_sub, sizeof(clean_sub), "%s", sub_prefs[k]);
                        size_t sl = strlen(clean_sub);
                        while (sl > 0U && clean_sub[sl - 1U] == '/') clean_sub[--sl] = '\0';
                        const char *last_sl = strrchr(clean_sub, '/');
                        snprintf(s->chapters[k].title, sizeof(s->chapters[k].title), "%.155s",
                                 last_sl ? (last_sl + 1) : clean_sub);
                        snprintf(s->chapters[k].path, sizeof(s->chapters[k].path), "%.340s#%.155s",
                                 full, sub_prefs[k]);
                        s->chapters[k].format = s->format;
                    }
                }
            } else {
                s->chapters = (SentryChapter *)calloc(1U, sizeof(SentryChapter));
                if (s->chapters) {
                    s->chapter_count = 1;
                    snprintf(s->chapters[0].title, sizeof(s->chapters[0].title), "%s", s->title);
                    snprintf(s->chapters[0].path, sizeof(s->chapters[0].path), "%s", full);
                    s->chapters[0].format = s->format;
                }
            }
            free(sub_prefs);
        }
    }
    sysLv2FsCloseDir(dfd);
}

/* ============================================================================
 * Persistencia JSON (Salvar e Restaurar estado sobre as obras escaneadas)
 * ============================================================================ */
static void apply_saved_json_to_library(SentryStore *st) {
    struct json_object *root = json_object_from_file(SENTRY_STATE_JSON_PATH);
    if (!root) return;

    struct json_object *j_series_arr = NULL;
    if (json_object_object_get_ex(root, "series", &j_series_arr) &&
        json_object_is_type(j_series_arr, json_type_array)) {
        int len = (int)json_object_array_length(j_series_arr);
        for (int i = 0; i < len; ++i) {
            struct json_object *js = json_object_array_get_idx(j_series_arr, i);
            struct json_object *jid = NULL;
            if (!js || !json_object_object_get_ex(js, "id", &jid)) continue;
            int idx = find_series_by_id(st, json_object_get_string(jid));
            if (idx < 0) continue;

            SentrySeries *s = &st->series[idx];
            struct json_object *v = NULL;
            if (json_object_object_get_ex(js, "status", &v))        s->status        = (ReadingStatus)json_object_get_int(v);
            if (json_object_object_get_ex(js, "manual_status", &v)) s->manual_status = json_object_get_int(v);
            if (json_object_object_get_ex(js, "favorite", &v))      s->is_favorite   = json_object_get_int(v);
            if (json_object_object_get_ex(js, "hidden", &v))        s->is_hidden     = json_object_get_int(v);
            if (json_object_object_get_ex(js, "last_read_ts", &v))  s->last_read_ts  = (uint64_t)json_object_get_int64(v);
            if (json_object_object_get_ex(js, "read_mode", &v)) {
                int rm = json_object_get_int(v);
                if (rm >= 0 && rm <= 3) {
                    s->has_custom_read_mode = 1;
                    s->custom_read_mode     = (ReadMode)rm;
                }
            }

            struct json_object *jchaps = NULL;
            if (s->chapters && json_object_object_get_ex(js, "chapters", &jchaps) &&
                json_object_is_type(jchaps, json_type_array)) {
                int clen = (int)json_object_array_length(jchaps);
                for (int c = 0; c < clen; ++c) {
                    struct json_object *jc = json_object_array_get_idx(jchaps, c);
                    struct json_object *jpath = NULL;
                    if (!jc || !json_object_object_get_ex(jc, "path", &jpath)) continue;
                    const char *cpath = json_object_get_string(jpath);
                    for (int k = 0; k < s->chapter_count; ++k) {
                        if (strcmp(s->chapters[k].path, cpath) == 0) {
                            if (json_object_object_get_ex(jc, "page", &v))     s->chapters[k].current_page = (uint32_t)json_object_get_int(v);
                            if (json_object_object_get_ex(jc, "total", &v))    s->chapters[k].total_pages  = (uint32_t)json_object_get_int(v);
                            if (json_object_object_get_ex(jc, "done", &v))     s->chapters[k].is_finished  = json_object_get_int(v);
                            if (json_object_object_get_ex(jc, "ts", &v))       s->chapters[k].last_read_ts = (uint64_t)json_object_get_int64(v);
                            break;
                        }
                    }
                }
            }
            recompute_series_counters(s);
        }
    }
    json_object_put(root);
}

void sentry_store_load_json(SentryStore *st) {
    struct json_object *root = json_object_from_file(SENTRY_STATE_JSON_PATH);
    if (!root) return;

    struct json_object *jset = NULL;
    if (json_object_object_get_ex(root, "settings", &jset)) {
        struct json_object *v = NULL;
        if (json_object_object_get_ex(jset, "haptic", &v))    st->settings.haptic_enabled    = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "popup", &v))     st->settings.ach_popup_enabled = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "autocrop", &v))  st->settings.auto_crop_enabled = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "auto_adv", &v))  st->settings.auto_advance_chapter = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "dimmer", &v))    st->settings.dimmer_percent    = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "lang", &v)) {
            int lg = json_object_get_int(v);
            if (lg >= 0 && lg < LANG_COUNT) st->settings.language = lg;
            sentry_i18n_set_lang((SentryLang)st->settings.language);
        }
        if (json_object_object_get_ex(jset, "music_en",  &v)) st->settings.music_enabled = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "music_vol", &v)) st->settings.music_volume  = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "music_dir", &v) && json_object_get_string(v)) {
            snprintf(st->settings.music_dir, sizeof(st->settings.music_dir), "%s", json_object_get_string(v));
        }
        if (json_object_object_get_ex(jset, "ntfs_en",   &v)) st->settings.ntfs_enabled  = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "show_hidden", &v)) st->settings.show_hidden_enabled = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "chap_covers", &v)) st->settings.chapter_individual_covers = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "spu_dxt1", &v))    st->settings.spu_dxt1_enabled          = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "read_mode", &v)) st->settings.default_read_mode = (ReadMode)json_object_get_int(v);
        if (json_object_object_get_ex(jset, "sw_en", &v))     st->settings.sentryweb_enabled = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "sw_port", &v))   st->settings.sentryweb_port    = (uint16_t)json_object_get_int(v);
        if (json_object_object_get_ex(jset, "sw_user", &v) && json_object_get_string(v)) {
            snprintf(st->settings.sentryweb_user_id, sizeof(st->settings.sentryweb_user_id), "%s", json_object_get_string(v));
        }
        if (json_object_object_get_ex(jset, "sw_uname", &v) && json_object_get_string(v)) {
            snprintf(st->settings.sentryweb_user_name, sizeof(st->settings.sentryweb_user_name), "%s", json_object_get_string(v));
        }
        if (json_object_object_get_ex(jset, "sw_pin", &v) && json_object_get_string(v)) {
            snprintf(st->settings.sentryweb_user_pin, sizeof(st->settings.sentryweb_user_pin), "%s", json_object_get_string(v));
        }
        if (json_object_object_get_ex(jset, "sw_ip", &v)) {
            int a = 192, b = 168, c = 0, d = 100;
            if (sscanf(json_object_get_string(v), "%d.%d.%d.%d", &a, &b, &c, &d) == 4) {
                st->settings.sentryweb_ip[0] = (uint8_t)(a & 0xFF);
                st->settings.sentryweb_ip[1] = (uint8_t)(b & 0xFF);
                st->settings.sentryweb_ip[2] = (uint8_t)(c & 0xFF);
                st->settings.sentryweb_ip[3] = (uint8_t)(d & 0xFF);
            }
        }
        if (json_object_object_get_ex(jset, "smb_en", &v)) st->settings.smb_enabled = json_object_get_int(v);
        if (json_object_object_get_ex(jset, "smb_ip", &v)) {
            int a = 192, b = 168, c = 0, d = 100;
            if (sscanf(json_object_get_string(v), "%d.%d.%d.%d", &a, &b, &c, &d) == 4) {
                st->settings.smb_ip[0] = (uint8_t)(a & 0xFF);
                st->settings.smb_ip[1] = (uint8_t)(b & 0xFF);
                st->settings.smb_ip[2] = (uint8_t)(c & 0xFF);
                st->settings.smb_ip[3] = (uint8_t)(d & 0xFF);
            }
        }
        if (json_object_object_get_ex(jset, "smb_share", &v) && json_object_get_string(v)) {
            snprintf(st->settings.smb_share, sizeof(st->settings.smb_share), "%s", json_object_get_string(v));
        }
        if (json_object_object_get_ex(jset, "smb_subdir", &v) && json_object_get_string(v)) {
            snprintf(st->settings.smb_subdir, sizeof(st->settings.smb_subdir), "%s", json_object_get_string(v));
        }
        if (json_object_object_get_ex(jset, "smb_user", &v) && json_object_get_string(v)) {
            snprintf(st->settings.smb_user, sizeof(st->settings.smb_user), "%s", json_object_get_string(v));
        }
        if (json_object_object_get_ex(jset, "smb_pass", &v) && json_object_get_string(v)) {
            snprintf(st->settings.smb_pass, sizeof(st->settings.smb_pass), "%s", json_object_get_string(v));
        }

        struct json_object *jsorts = NULL;
        if (json_object_object_get_ex(jset, "pill_sort", &jsorts) && json_object_is_type(jsorts, json_type_array)) {
            int n = (int)json_object_array_length(jsorts);
            if (n > PILL_COUNT) n = PILL_COUNT;
            for (int i = 0; i < n; ++i) {
                st->settings.pill_sort[i] = (SortMode)json_object_get_int(json_object_array_get_idx(jsorts, i));
            }
        }
    }

    struct json_object *jst = NULL;
    if (json_object_object_get_ex(root, "stats", &jst)) {
        struct json_object *v = NULL;
        if (json_object_object_get_ex(jst, "time_ms", &v))     st->stats.total_time_ms           = (uint64_t)json_object_get_int64(v);
        if (json_object_object_get_ex(jst, "pages", &v))       st->stats.total_pages_read        = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "chapters", &v))    st->stats.total_chapters_finished = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "streak", &v))      st->stats.current_streak_days     = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "best_streak", &v)) st->stats.best_streak_days        = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "active_days", &v)) st->stats.active_days_count       = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "morning", &v))     st->stats.slot_morning            = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "afternoon", &v))   st->stats.slot_afternoon          = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "night", &v))       st->stats.slot_night              = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "formats", &v))     st->stats.formats_read_mask       = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "notified", &v))    st->stats.notified_mask           = (uint32_t)json_object_get_int(v);
        if (json_object_object_get_ex(jst, "silent_init", &v)) st->stats.silent_init_done        = json_object_get_int(v);
        if (json_object_object_get_ex(jst, "last_date", &v)) {
            snprintf(st->stats.last_read_date, sizeof(st->stats.last_read_date), "%s", json_object_get_string(v));
        }
    }

    json_object_put(root);
}

void sentry_store_save_json(const SentryStore *st) {
    if (!st) return;
    sysLv2FsMkdir("/dev_hdd0/game/SNTR00001", 0777);
    sysLv2FsMkdir("/dev_hdd0/game/SNTR00001/USRDIR", 0777);
    sysLv2FsMkdir(SENTRY_DATA_DIR, 0777);

    struct json_object *root = json_object_new_object();

    /* Settings */
    struct json_object *jset = json_object_new_object();
    json_object_object_add(jset, "haptic",    json_object_new_int(st->settings.haptic_enabled));
    json_object_object_add(jset, "popup",     json_object_new_int(st->settings.ach_popup_enabled));
    json_object_object_add(jset, "autocrop",  json_object_new_int(st->settings.auto_crop_enabled));
    json_object_object_add(jset, "auto_adv",  json_object_new_int(st->settings.auto_advance_chapter));
    json_object_object_add(jset, "dimmer",    json_object_new_int(st->settings.dimmer_percent));
    json_object_object_add(jset, "lang",      json_object_new_int(st->settings.language));
    json_object_object_add(jset, "music_en",  json_object_new_int(st->settings.music_enabled));
    json_object_object_add(jset, "music_vol", json_object_new_int(st->settings.music_volume));
    json_object_object_add(jset, "music_dir", json_object_new_string(st->settings.music_dir));
    json_object_object_add(jset, "ntfs_en",     json_object_new_int(st->settings.ntfs_enabled));
    json_object_object_add(jset, "show_hidden", json_object_new_int(st->settings.show_hidden_enabled));
    json_object_object_add(jset, "chap_covers", json_object_new_int(st->settings.chapter_individual_covers));
    json_object_object_add(jset, "spu_dxt1",    json_object_new_int(st->settings.spu_dxt1_enabled));
    json_object_object_add(jset, "read_mode", json_object_new_int((int)st->settings.default_read_mode));
    json_object_object_add(jset, "sw_en",     json_object_new_int(st->settings.sentryweb_enabled));
    json_object_object_add(jset, "sw_port",   json_object_new_int((int)st->settings.sentryweb_port));
    json_object_object_add(jset, "sw_user",   json_object_new_string(st->settings.sentryweb_user_id));
    json_object_object_add(jset, "sw_uname",  json_object_new_string(st->settings.sentryweb_user_name));
    json_object_object_add(jset, "sw_pin",    json_object_new_string(st->settings.sentryweb_user_pin));
    {
        char ipbuf[32];
        snprintf(ipbuf, sizeof(ipbuf), "%u.%u.%u.%u",
                 st->settings.sentryweb_ip[0], st->settings.sentryweb_ip[1],
                 st->settings.sentryweb_ip[2], st->settings.sentryweb_ip[3]);
        json_object_object_add(jset, "sw_ip", json_object_new_string(ipbuf));
        snprintf(ipbuf, sizeof(ipbuf), "%u.%u.%u.%u",
                 st->settings.smb_ip[0], st->settings.smb_ip[1],
                 st->settings.smb_ip[2], st->settings.smb_ip[3]);
        json_object_object_add(jset, "smb_en",     json_object_new_int(st->settings.smb_enabled));
        json_object_object_add(jset, "smb_ip",     json_object_new_string(ipbuf));
        json_object_object_add(jset, "smb_share",  json_object_new_string(st->settings.smb_share));
        json_object_object_add(jset, "smb_subdir", json_object_new_string(st->settings.smb_subdir));
        json_object_object_add(jset, "smb_user",   json_object_new_string(st->settings.smb_user));
        json_object_object_add(jset, "smb_pass",   json_object_new_string(st->settings.smb_pass));
    }
    struct json_object *jsorts = json_object_new_array();
    for (int i = 0; i < PILL_COUNT; ++i) {
        json_object_array_add(jsorts, json_object_new_int((int)st->settings.pill_sort[i]));
    }
    json_object_object_add(jset, "pill_sort", jsorts);
    json_object_object_add(root, "settings", jset);

    /* Stats */
    struct json_object *jst = json_object_new_object();
    json_object_object_add(jst, "time_ms",     json_object_new_int64((int64_t)st->stats.total_time_ms));
    json_object_object_add(jst, "pages",       json_object_new_int((int)st->stats.total_pages_read));
    json_object_object_add(jst, "chapters",    json_object_new_int((int)st->stats.total_chapters_finished));
    json_object_object_add(jst, "streak",      json_object_new_int((int)st->stats.current_streak_days));
    json_object_object_add(jst, "best_streak", json_object_new_int((int)st->stats.best_streak_days));
    json_object_object_add(jst, "active_days", json_object_new_int((int)st->stats.active_days_count));
    json_object_object_add(jst, "morning",     json_object_new_int((int)st->stats.slot_morning));
    json_object_object_add(jst, "afternoon",   json_object_new_int((int)st->stats.slot_afternoon));
    json_object_object_add(jst, "night",       json_object_new_int((int)st->stats.slot_night));
    json_object_object_add(jst, "formats",     json_object_new_int((int)st->stats.formats_read_mask));
    json_object_object_add(jst, "notified",    json_object_new_int((int)st->stats.notified_mask));
    json_object_object_add(jst, "silent_init", json_object_new_int(st->stats.silent_init_done));
    json_object_object_add(jst, "last_date",   json_object_new_string(st->stats.last_read_date));
    json_object_object_add(root, "stats", jst);

    /* Series */
    struct json_object *jarr = json_object_new_array();
    for (int i = 0; i < st->series_count; ++i) {
        const SentrySeries *s = &st->series[i];
        struct json_object *js = json_object_new_object();
        json_object_object_add(js, "id",            json_object_new_string(s->id));
        json_object_object_add(js, "status",        json_object_new_int((int)s->status));
        json_object_object_add(js, "manual_status", json_object_new_int(s->manual_status));
        json_object_object_add(js, "favorite",      json_object_new_int(s->is_favorite));
        json_object_object_add(js, "hidden",        json_object_new_int(s->is_hidden));
        json_object_object_add(js, "last_read_ts",  json_object_new_int64((int64_t)s->last_read_ts));
        if (s->has_custom_read_mode) {
            json_object_object_add(js, "read_mode", json_object_new_int((int)s->custom_read_mode));
        }

        struct json_object *jchaps = json_object_new_array();
        if (s->chapters) {
            for (int c = 0; c < s->chapter_count; ++c) {
                const SentryChapter *ch = &s->chapters[c];
                if (ch->current_page == 0U && !ch->is_finished && ch->last_read_ts == 0ULL) continue;
                struct json_object *jc = json_object_new_object();
                json_object_object_add(jc, "path",  json_object_new_string(ch->path));
                json_object_object_add(jc, "page",  json_object_new_int((int)ch->current_page));
                json_object_object_add(jc, "total", json_object_new_int((int)ch->total_pages));
                json_object_object_add(jc, "done",  json_object_new_int(ch->is_finished));
                json_object_object_add(jc, "ts",    json_object_new_int64((int64_t)ch->last_read_ts));
                json_object_array_add(jchaps, jc);
            }
        }
        json_object_object_add(js, "chapters", jchaps);
        json_object_array_add(jarr, js);
    }
    json_object_object_add(root, "series", jarr);

    json_object_to_file_ext(SENTRY_STATE_JSON_PATH, root, JSON_C_TO_STRING_PLAIN);
    json_object_put(root);
}

static SentryFormat parse_sentryweb_format(const char *fmt) {
    if (!fmt) return FMT_CBZ;
    if (strcmp(fmt, "CBR") == 0)  return FMT_CBR;
    if (strcmp(fmt, "PDF") == 0)  return FMT_PDF;
    if (strcmp(fmt, "EPUB") == 0) return FMT_EPUB;
    if (strcmp(fmt, "MOBI") == 0 || strcmp(fmt, "AZW3") == 0) return FMT_MOBI;
    if (strcmp(fmt, "SENT") == 0 || strcmp(fmt, "SENTR") == 0) return FMT_SENT;
    if (strcmp(fmt, "IMG") == 0)  return FMT_IMG;
    return FMT_CBZ;
}

static ReadingStatus parse_sentryweb_state(const char *rs) {
    if (!rs) return STATUS_PLAN;
    if (strcmp(rs, "completed") == 0 || strcmp(rs, "done") == 0) return STATUS_DONE;
    if (strcmp(rs, "reading") == 0) return STATUS_READING;
    return STATUS_PLAN;
}

int sentry_sw_fetch_users(SentrySwUser *out_users, int max_users) {
    if (!out_users || max_users <= 0) return 0;
    uint8_t *jbuf = NULL;
    size_t jsz = 0U;
    if (sentry_net_http_get("/api/users", &jbuf, &jsz, 256U * 1024U, 2500) != 0 || !jbuf) {
        if (jbuf) free(jbuf);
        return -1;
    }
    struct json_object *root = json_tokener_parse((const char *)jbuf);
    free(jbuf);
    if (!root) return -1;

    int count = 0;
    struct json_object *jarr = NULL;
    if (json_object_object_get_ex(root, "users", &jarr) &&
        json_object_is_type(jarr, json_type_array)) {
        int len = (int)json_object_array_length(jarr);
        for (int i = 0; i < len && count < max_users; ++i) {
            struct json_object *ju = json_object_array_get_idx(jarr, i);
            if (!ju) continue;
            SentrySwUser *u = &out_users[count];
            memset(u, 0, sizeof(*u));
            struct json_object *v = NULL;
            if (json_object_object_get_ex(ju, "id", &v) && json_object_get_string(v))
                snprintf(u->id, sizeof(u->id), "%s", json_object_get_string(v));
            if (json_object_object_get_ex(ju, "name", &v) && json_object_get_string(v))
                snprintf(u->name, sizeof(u->name), "%s", json_object_get_string(v));
            if (json_object_object_get_ex(ju, "has_pin", &v))
                u->has_pin = json_object_get_boolean(v) ? 1 : 0;
            if (json_object_object_get_ex(ju, "is_admin", &v))
                u->is_admin = json_object_get_boolean(v) ? 1 : 0;
            if (u->id[0]) count++;
        }
    }
    json_object_put(root);
    return count;
}

int sentry_sw_verify_user(const char *user_id, const char *pin) {
    if (!user_id || !user_id[0]) return 0;
    struct json_object *req = json_object_new_object();
    json_object_object_add(req, "user_id", json_object_new_string(user_id));
    json_object_object_add(req, "pin", json_object_new_string(pin ? pin : ""));
    const char *body = json_object_to_json_string_ext(req, JSON_C_TO_STRING_PLAIN);

    uint8_t *rbuf = NULL;
    size_t rsz = 0U;
    int rc = sentry_net_http_post_json_resp("/api/users/verify", body, &rbuf, &rsz, 2500);
    json_object_put(req);

    int ok = 0;
    if (rbuf) {
        struct json_object *resp = json_tokener_parse((const char *)rbuf);
        if (resp) {
            struct json_object *jok = NULL;
            if (json_object_object_get_ex(resp, "ok", &jok)) {
                ok = json_object_get_boolean(jok) ? 1 : 0;
            }
            json_object_put(resp);
        }
        free(rbuf);
    }
    return (rc == 0 && ok) ? 1 : 0;
}

int sentry_store_sync_sentryweb(SentryStore *st) {
    if (!st || !st->settings.sentryweb_enabled || !sentry_net_is_ready()) return -1;
    sentry_net_set_server(st->settings.sentryweb_ip, st->settings.sentryweb_port);

    uint8_t *body = NULL;
    size_t   bsz  = 0U;
    if (sentry_net_http_get("/api/library", &body, &bsz, 4U * 1024U * 1024U, 2500) != 0 || !body) {
        free(body);
        return -2;
    }

    struct json_object *root = json_tokener_parse((const char *)body);
    free(body);
    if (!root) return -3;

    int added = 0;
    struct json_object *j_series = NULL;
    if (json_object_object_get_ex(root, "series", &j_series) &&
        json_object_is_type(j_series, json_type_array)) {
        int len = (int)json_object_array_length(j_series);
        for (int i = 0; i < len && st->series_count < SENTRY_MAX_SERIES; ++i) {
            struct json_object *js = json_object_array_get_idx(j_series, i);
            struct json_object *v  = NULL;
            if (!js || !json_object_object_get_ex(js, "id", &v)) continue;
            const char *rid = json_object_get_string(v);
            if (!rid || rid[0] == '\0') continue;

            char full_id[SENTRY_PATH_MAX];
            snprintf(full_id, sizeof(full_id), "sw://%s", rid);
            if (find_series_by_id(st, full_id) >= 0) continue;

            SentrySeries *s = &st->series[st->series_count++];
            memset(s, 0, sizeof(*s));
            snprintf(s->id, sizeof(s->id), "%s", full_id);
            snprintf(s->remote_id, sizeof(s->remote_id), "%.60s", rid);
            s->is_remote = 1;
            s->remote_chapters_loaded = 0;

            if (json_object_object_get_ex(js, "title", &v) && json_object_get_string(v)) {
                snprintf(s->title, sizeof(s->title), "%.155s", json_object_get_string(v));
            } else {
                snprintf(s->title, sizeof(s->title), "Obra SENTRYweb");
            }
            if (json_object_object_get_ex(js, "cover_hash", &v) && json_object_get_string(v) &&
                json_object_get_string(v)[0] != '\0') {
                snprintf(s->cover_path, sizeof(s->cover_path), "swcov://%s", json_object_get_string(v));
            }
            if (json_object_object_get_ex(js, "format", &v)) {
                s->format = parse_sentryweb_format(json_object_get_string(v));
            }
            if (json_object_object_get_ex(js, "reading_state", &v)) {
                s->status = parse_sentryweb_state(json_object_get_string(v));
            }
            if (json_object_object_get_ex(js, "is_favorite", &v)) {
                s->is_favorite = json_object_get_boolean(v) ? 1 : 0;
            }
            if (json_object_object_get_ex(js, "is_hidden", &v)) {
                s->is_hidden = json_object_get_boolean(v) ? 1 : 0;
            }
            if (json_object_object_get_ex(js, "total_chapters", &v)) {
                s->chapter_count = json_object_get_int(v);
            }
            if (json_object_object_get_ex(js, "completed_chapters", &v)) {
                s->chapters_read = json_object_get_int(v);
            }
            if (json_object_object_get_ex(js, "last_read_at", &v)) {
                int64_t ms = json_object_get_int64(v);
                s->last_read_ts = (ms > 1000000000000LL) ? (uint64_t)(ms / 1000LL) : (uint64_t)ms;
            }
            if (json_object_object_get_ex(js, "progress_percent", &v)) {
                int pct = json_object_get_int(v);
                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
                s->progress_percent = pct;
            }
            if (json_object_object_get_ex(js, "next_chapter_title", &v) && json_object_get_string(v)) {
                snprintf(s->next_chapter_title, sizeof(s->next_chapter_title), "%.120s", json_object_get_string(v));
            }
            if (json_object_object_get_ex(js, "author", &v) && json_object_get_string(v)) {
                snprintf(s->author, sizeof(s->author), "%.90s", json_object_get_string(v));
            }
            if (json_object_object_get_ex(js, "synopsis", &v) && json_object_get_string(v) &&
                json_object_get_string(v)[0] != '\0') {
                sentry_meta_sanitize_text(json_object_get_string(v), s->synopsis, sizeof(s->synopsis));
            }
            struct json_object *jgen = NULL;
            if (json_object_object_get_ex(js, "genres", &jgen) && json_object_is_type(jgen, json_type_array)) {
                int glen = (int)json_object_array_length(jgen);
                size_t pos = 0U;
                for (int g = 0; g < glen && g < 4; ++g) {
                    struct json_object *gv = json_object_array_get_idx(jgen, g);
                    const char *gs = gv ? json_object_get_string(gv) : NULL;
                    if (!gs || !gs[0]) continue;
                    int n = snprintf(s->genres + pos, sizeof(s->genres) - pos, "%s%s", (pos > 0U) ? ", " : "", gs);
                    if (n > 0 && pos + (size_t)n < sizeof(s->genres)) pos += (size_t)n;
                }
            }
            added++;
        }
    }

    /* Sincroniza cards "Em Andamento" (capitulo exato, % e paginas restantes) */
    struct json_object *jinp = NULL;
    if (json_object_object_get_ex(root, "in_progress", &jinp) &&
        json_object_is_type(jinp, json_type_array)) {
        int ilen = (int)json_object_array_length(jinp);
        for (int i = 0; i < ilen; ++i) {
            struct json_object *ji = json_object_array_get_idx(jinp, i);
            struct json_object *v  = NULL;
            if (!ji || !json_object_object_get_ex(ji, "series_id", &v)) continue;
            const char *sid = json_object_get_string(v);
            if (!sid || !sid[0]) continue;
            char full_id[SENTRY_PATH_MAX];
            snprintf(full_id, sizeof(full_id), "sw://%s", sid);
            int idx = find_series_by_id(st, full_id);
            if (idx < 0) continue;
            SentrySeries *s = &st->series[idx];
            if (json_object_object_get_ex(ji, "chapter_title", &v) && json_object_get_string(v)) {
                snprintf(s->next_chapter_title, sizeof(s->next_chapter_title), "%.120s", json_object_get_string(v));
            }
            if (json_object_object_get_ex(ji, "percent", &v)) {
                int p = json_object_get_int(v);
                if (p < 0) p = 0;
                if (p > 100) p = 100;
                s->in_prog_percent = p;
            }
            if (json_object_object_get_ex(ji, "remaining_pages", &v)) {
                int r = json_object_get_int(v);
                if (r < 0) r = 0;
                s->in_prog_remaining = r;
            }
            if (json_object_object_get_ex(ji, "last_read_at", &v)) {
                int64_t ms = json_object_get_int64(v);
                uint64_t ts = (ms > 1000000000000LL) ? (uint64_t)(ms / 1000LL) : (uint64_t)ms;
                if (ts > s->last_read_ts) s->last_read_ts = ts;
            }
        }
    }

    json_object_put(root);

    /* Sincroniza /api/stats do SENTRYweb (tempo, paginas, sequencia, perfil e 16 conquistas) */
    uint8_t *sbody = NULL;
    size_t   sbsz  = 0U;
    if (sentry_net_http_get("/api/stats", &sbody, &sbsz, 2U * 1024U * 1024U, 2500) == 0 && sbody) {
        struct json_object *sroot = json_tokener_parse((const char *)sbody);
        free(sbody);
        if (sroot) {
            struct json_object *v = NULL;
            st->sw_stats_valid = 1;
            if (json_object_object_get_ex(sroot, "total_reading_time_ms", &v))
                st->sw_total_time_ms = (uint64_t)json_object_get_int64(v);
            if (json_object_object_get_ex(sroot, "total_pages_read", &v))
                st->sw_total_pages_read = (uint32_t)json_object_get_int(v);
            if (json_object_object_get_ex(sroot, "total_chapters_finished", &v))
                st->sw_total_chapters_finished = (uint32_t)json_object_get_int(v);
            if (json_object_object_get_ex(sroot, "current_streak_days", &v))
                st->sw_current_streak_days = (uint32_t)json_object_get_int(v);
            if (json_object_object_get_ex(sroot, "best_streak_days", &v))
                st->sw_best_streak_days = (uint32_t)json_object_get_int(v);
            if (json_object_object_get_ex(sroot, "reader_profile_title", &v) && json_object_get_string(v)) {
                /* Remove emojis 4-byte UTF-8 para renderizacao limpa no FreeType */
                const unsigned char *src = (const unsigned char *)json_object_get_string(v);
                size_t out = 0U;
                while (*src && out + 1U < sizeof(st->sw_profile_title)) {
                    if ((*src & 0xF8U) == 0xF0U) {
                        /* Pula sequencia UTF-8 de 4 bytes (emoji) */
                        src++;
                        for (int k = 0; k < 3 && (*src & 0xC0U) == 0x80U; ++k) src++;
                        continue;
                    }
                    st->sw_profile_title[out++] = (char)(*src++);
                }
                while (out > 0U && st->sw_profile_title[out - 1U] == ' ') out--;
                st->sw_profile_title[out] = '\0';
            }
            struct json_object *jach = NULL;
            if (json_object_object_get_ex(sroot, "achievements", &jach) &&
                json_object_is_type(jach, json_type_array)) {
                static const char *ach_ids[SENTRY_ACHIEVEMENT_COUNT] = {
                    "streak_5", "pages_1000", "night_owl", "morning_owl",
                    "marathon", "collector", "speed", "finisher",
                    "centurion", "versatile", "focus", "immersion",
                    "curator", "grandmaster", "legend", "sentinel"
                };
                int alen = (int)json_object_array_length(jach);
                for (int i = 0; i < alen; ++i) {
                    struct json_object *ja = json_object_array_get_idx(jach, i);
                    if (!ja || !json_object_object_get_ex(ja, "id", &v)) continue;
                    const char *aid = json_object_get_string(v);
                    if (!aid) continue;
                    int slot = -1;
                    for (int k = 0; k < SENTRY_ACHIEVEMENT_COUNT; ++k) {
                        if (strcmp(aid, ach_ids[k]) == 0) { slot = k; break; }
                    }
                    if (slot < 0) continue;
                    if (json_object_object_get_ex(ja, "is_unlocked", &v)) {
                        st->sw_ach_unlocked[slot] = json_object_get_boolean(v) ? 1 : 0;
                    }
                    if (json_object_object_get_ex(ja, "progress_text", &v) && json_object_get_string(v)) {
                        snprintf(st->sw_ach_progress[slot], sizeof(st->sw_ach_progress[slot]),
                                 "%.92s", json_object_get_string(v));
                    }
                }
            }
            json_object_put(sroot);
        }
    } else {
        free(sbody);
    }

    return added;
}

int sentry_store_ensure_remote_chapters(SentryStore *st, int series_idx) {
    if (!st || series_idx < 0 || series_idx >= st->series_count) return -1;
    SentrySeries *s = &st->series[series_idx];
    if (!s->is_remote) return 0;
    if (s->remote_chapters_loaded && s->chapters && s->chapter_count > 0) return 0;

    char url[160];
    snprintf(url, sizeof(url), "/api/series/%s", s->remote_id);

    uint8_t *body = NULL;
    size_t   bsz  = 0U;
    if (sentry_net_http_get(url, &body, &bsz, 4U * 1024U * 1024U, 4000) != 0 || !body) {
        free(body);
        return -2;
    }

    struct json_object *root = json_tokener_parse((const char *)body);
    free(body);
    if (!root) return -3;

    struct json_object *jchaps = NULL;
    if (!json_object_object_get_ex(root, "chapters", &jchaps) ||
        !json_object_is_type(jchaps, json_type_array)) {
        json_object_put(root);
        return -4;
    }

    int clen = (int)json_object_array_length(jchaps);
    if (clen > SENTRY_MAX_CHAPTERS_PER_SER) clen = SENTRY_MAX_CHAPTERS_PER_SER;
    if (clen <= 0) {
        json_object_put(root);
        return -5;
    }

    SentryChapter *arr = (SentryChapter *)calloc((size_t)clen, sizeof(SentryChapter));
    if (!arr) {
        json_object_put(root);
        return -6;
    }

    for (int i = 0; i < clen; ++i) {
        struct json_object *jc = json_object_array_get_idx(jchaps, i);
        struct json_object *v  = NULL;
        if (!jc) continue;

        const char *cid = "";
        if (json_object_object_get_ex(jc, "id", &v) && json_object_get_string(v)) {
            cid = json_object_get_string(v);
        }
        uint32_t pcnt = 1U;
        if (json_object_object_get_ex(jc, "page_count", &v)) {
            int p = json_object_get_int(v);
            if (p > 0) pcnt = (uint32_t)p;
        }
        snprintf(arr[i].path, sizeof(arr[i].path), "swchap://%s?pages=%u", cid, pcnt);

        if (json_object_object_get_ex(jc, "title", &v) && json_object_get_string(v)) {
            snprintf(arr[i].title, sizeof(arr[i].title), "%.155s", json_object_get_string(v));
        } else {
            snprintf(arr[i].title, sizeof(arr[i].title), "Capitulo %02d", i + 1);
        }
        if (json_object_object_get_ex(jc, "format", &v)) {
            arr[i].format = parse_sentryweb_format(json_object_get_string(v));
        } else {
            arr[i].format = s->format;
        }
        arr[i].total_pages = pcnt;
        if (json_object_object_get_ex(jc, "current_page", &v)) {
            int cp = json_object_get_int(v);
            if (cp > 0) arr[i].current_page = (uint32_t)cp;
        }
        if (json_object_object_get_ex(jc, "is_completed", &v)) {
            arr[i].is_finished = json_object_get_boolean(v) ? 1 : 0;
        }
        if (json_object_object_get_ex(jc, "last_read_at", &v)) {
            int64_t ms = json_object_get_int64(v);
            arr[i].last_read_ts = (ms > 1000000000000LL) ? (uint64_t)(ms / 1000LL) : (uint64_t)ms;
        }
    }

    free(s->chapters);
    s->chapters               = arr;
    s->chapter_count          = clen;
    s->remote_chapters_loaded = 1;
    recompute_series_counters(s);

    json_object_put(root);
    return 0;
}

int sentry_store_ensure_synopsis(SentryStore *st, int series_idx) {
    if (!st || series_idx < 0 || series_idx >= st->series_count) return -1;
    SentrySeries *s = &st->series[series_idx];
    if (s->synopsis[0] == '\0' || s->synopsis_tried) return -2;
    s->synopsis_tried = 1;

    char pt_buf[1024];
    pt_buf[0] = '\0';
    int rc = sentry_meta_request_ptbr_async(series_idx, s->title, s->synopsis,
                                            sentry_lang_code((SentryLang)st->settings.language),
                                            s->author, sizeof(s->author),
                                            s->genres, sizeof(s->genres),
                                            pt_buf, sizeof(pt_buf));
    if (rc == 1 && pt_buf[0] != '\0') {
        snprintf(s->synopsis, sizeof(s->synopsis), "%s", pt_buf);
        return 0;
    }
    return rc;
}

static void scan_smb_series_folder(SentryStore *st, const char *rel_dir, const char *folder_name) {
    if (st->series_count >= SENTRY_MAX_SERIES) return;
    char full_id[SENTRY_PATH_MAX];
    snprintf(full_id, sizeof(full_id), "smb://%s", rel_dir);
    if (find_series_by_id(st, full_id) >= 0) return;

    SentrySmbEntry *ents = NULL;
    int cnt = 0;
    if (sentry_smb_list_dir(rel_dir, &ents, &cnt) != 0 || cnt <= 0) {
        free(ents);
        return;
    }

    int has_arch = 0, has_img = 0;
    for (int i = 0; i < cnt; ++i) {
        if (!ents[i].is_dir) {
            if (cbz_is_archive_filename(ents[i].name)) has_arch = 1;
            else if (cbz_is_supported_image_name(ents[i].name)) has_img = 1;
        }
    }

    if (!has_arch && has_img) {
        SentrySeries *s = &st->series[st->series_count++];
        memset(s, 0, sizeof(*s));
        snprintf(s->id, sizeof(s->id), "%s", full_id);
        snprintf(s->title, sizeof(s->title), "%.155s", folder_name);
        snprintf(s->cover_path, sizeof(s->cover_path), "%s", full_id);
        s->format   = FMT_IMG;
        s->status   = STATUS_PLAN;
        s->chapters = (SentryChapter *)calloc(1U, sizeof(SentryChapter));
        if (s->chapters) {
            s->chapter_count = 1;
            snprintf(s->chapters[0].title, sizeof(s->chapters[0].title), "%.155s", folder_name);
            snprintf(s->chapters[0].path, sizeof(s->chapters[0].path), "%s", full_id);
            s->chapters[0].format = FMT_IMG;
        }
        free(ents);
        return;
    }

    SentryChapter *chaps = (SentryChapter *)calloc(SENTRY_MAX_CHAPTERS_PER_SER, sizeof(SentryChapter));
    if (!chaps) {
        free(ents);
        return;
    }

    int ccount = 0;
    for (int i = 0; i < cnt && ccount < SENTRY_MAX_CHAPTERS_PER_SER; ++i) {
        if (!ents[i].is_dir && cbz_is_archive_filename(ents[i].name)) {
            strip_extension(ents[i].name, chaps[ccount].title, sizeof(chaps[ccount].title));
            snprintf(chaps[ccount].path, sizeof(chaps[ccount].path), "smb://%.280s/%.180s", rel_dir, ents[i].name);
            chaps[ccount].format = archive_format_from_name(ents[i].name);
            ccount++;
        }
    }
    free(ents);

    if (ccount == 0) {
        free(chaps);
        return;
    }
    if (ccount > 1) qsort(chaps, (size_t)ccount, sizeof(SentryChapter), chapter_cmp);
    SentryChapter *shrunk = (SentryChapter *)realloc(chaps, (size_t)ccount * sizeof(SentryChapter));
    if (shrunk) chaps = shrunk;

    SentrySeries *s = &st->series[st->series_count++];
    memset(s, 0, sizeof(*s));
    snprintf(s->id, sizeof(s->id), "%s", full_id);
    snprintf(s->title, sizeof(s->title), "%.155s", folder_name);
    snprintf(s->cover_path, sizeof(s->cover_path), "%s", chaps[0].path);
    s->format        = chaps[0].format;
    s->status        = STATUS_PLAN;
    s->chapters      = chaps;
    s->chapter_count = ccount;
}

int sentry_store_sync_smb(SentryStore *st) {
    if (!st || !st->settings.smb_enabled || !sentry_net_is_ready()) return -1;
    sentry_smb_configure(st->settings.smb_ip, st->settings.smb_share,
                         st->settings.smb_subdir, st->settings.smb_user, st->settings.smb_pass);
    if (sentry_smb_connect() != 0) return -2;

    const char *root = st->settings.smb_subdir;
    SentrySmbEntry *ents = NULL;
    int cnt = 0;
    if (sentry_smb_list_dir(root, &ents, &cnt) != 0) {
        free(ents);
        return -3;
    }

    int before = st->series_count;
    for (int i = 0; i < cnt && st->series_count < SENTRY_MAX_SERIES; ++i) {
        char rel[384];
        if (root && root[0] != '\0') snprintf(rel, sizeof(rel), "%.180s/%.180s", root, ents[i].name);
        else                         snprintf(rel, sizeof(rel), "%.190s", ents[i].name);

        if (ents[i].is_dir) {
            scan_smb_series_folder(st, rel, ents[i].name);
        } else if (cbz_is_archive_filename(ents[i].name)) {
            char full_id[SENTRY_PATH_MAX];
            snprintf(full_id, sizeof(full_id), "smb://%s", rel);
            if (find_series_by_id(st, full_id) >= 0) continue;
            SentrySeries *s = &st->series[st->series_count++];
            memset(s, 0, sizeof(*s));
            snprintf(s->id, sizeof(s->id), "%s", full_id);
            strip_extension(ents[i].name, s->title, sizeof(s->title));
            snprintf(s->cover_path, sizeof(s->cover_path), "%s", full_id);
            s->format   = archive_format_from_name(ents[i].name);
            s->status   = STATUS_PLAN;
            s->chapters = (SentryChapter *)calloc(1U, sizeof(SentryChapter));
            if (s->chapters) {
                s->chapter_count = 1;
                snprintf(s->chapters[0].title, sizeof(s->chapters[0].title), "%s", s->title);
                snprintf(s->chapters[0].path, sizeof(s->chapters[0].path), "%s", full_id);
                s->chapters[0].format = s->format;
            }
        }
    }
    free(ents);
    return st->series_count - before;
}

static void scan_extfs_series_folder(SentryStore *st, const char *dir_path, const char *folder_name) {
    if (st->series_count >= SENTRY_MAX_SERIES) return;
    if (find_series_by_id(st, dir_path) >= 0) return;

    SentryExtFsEntry *ents = NULL;
    int cnt = 0;
    if (sentry_extfs_list_dir(dir_path, &ents, &cnt) != 0 || cnt <= 0) {
        free(ents);
        return;
    }

    int has_arch = 0, has_img = 0;
    for (int i = 0; i < cnt; ++i) {
        if (!ents[i].is_dir) {
            if (cbz_is_archive_filename(ents[i].name)) has_arch++;
            else if (cbz_is_supported_image_name(ents[i].name)) has_img++;
        }
    }

    if (has_arch == 0 && has_img > 0) {
        SentrySeries *s = &st->series[st->series_count++];
        memset(s, 0, sizeof(*s));
        snprintf(s->id, sizeof(s->id), "%s", dir_path);
        snprintf(s->title, sizeof(s->title), "%.155s", folder_name);
        snprintf(s->cover_path, sizeof(s->cover_path), "%s", dir_path);
        s->format   = FMT_IMG;
        s->status   = STATUS_PLAN;
        s->chapters = (SentryChapter *)calloc(1U, sizeof(SentryChapter));
        if (s->chapters) {
            s->chapter_count = 1;
            snprintf(s->chapters[0].title, sizeof(s->chapters[0].title), "%s", s->title);
            snprintf(s->chapters[0].path, sizeof(s->chapters[0].path), "%s", dir_path);
            s->chapters[0].format = FMT_IMG;
        }
        free(ents);
        return;
    }

    if (has_arch == 0) { free(ents); return; }

    SentryChapter *chaps = (SentryChapter *)calloc((size_t)SENTRY_MAX_CHAPTERS_PER_SER, sizeof(SentryChapter));
    if (!chaps) { free(ents); return; }

    int ccount = 0;
    for (int i = 0; i < cnt && ccount < SENTRY_MAX_CHAPTERS_PER_SER; ++i) {
        if (!ents[i].is_dir && cbz_is_archive_filename(ents[i].name)) {
            strip_extension(ents[i].name, chaps[ccount].title, sizeof(chaps[ccount].title));
            snprintf(chaps[ccount].path, sizeof(chaps[ccount].path), "%.300s/%.180s", dir_path, ents[i].name);
            chaps[ccount].format = archive_format_from_name(ents[i].name);
            ccount++;
        }
    }
    free(ents);

    if (ccount == 0) { free(chaps); return; }
    if (ccount > 1) qsort(chaps, (size_t)ccount, sizeof(SentryChapter), chapter_cmp);
    SentryChapter *shrunk = (SentryChapter *)realloc(chaps, (size_t)ccount * sizeof(SentryChapter));
    if (shrunk) chaps = shrunk;

    SentrySeries *s = &st->series[st->series_count++];
    memset(s, 0, sizeof(*s));
    snprintf(s->id, sizeof(s->id), "%s", dir_path);
    snprintf(s->title, sizeof(s->title), "%.155s", folder_name);
    snprintf(s->cover_path, sizeof(s->cover_path), "%s", chaps[0].path);
    s->format        = chaps[0].format;
    s->status        = STATUS_PLAN;
    s->chapters      = chaps;
    s->chapter_count = ccount;
}

static void scan_extfs_root_dir(SentryStore *st, const char *root_dir) {
    SentryExtFsEntry *ents = NULL;
    int cnt = 0;
    if (sentry_extfs_list_dir(root_dir, &ents, &cnt) != 0 || cnt <= 0) {
        free(ents);
        return;
    }
    for (int i = 0; i < cnt && st->series_count < SENTRY_MAX_SERIES; ++i) {
        char full[SENTRY_PATH_MAX];
        snprintf(full, sizeof(full), "%.300s/%.180s", root_dir, ents[i].name);
        if (ents[i].is_dir) {
            scan_extfs_series_folder(st, full, ents[i].name);
        } else if (cbz_is_archive_filename(ents[i].name)) {
            if (find_series_by_id(st, full) >= 0) continue;
            SentrySeries *s = &st->series[st->series_count++];
            memset(s, 0, sizeof(*s));
            snprintf(s->id, sizeof(s->id), "%s", full);
            strip_extension(ents[i].name, s->title, sizeof(s->title));
            snprintf(s->cover_path, sizeof(s->cover_path), "%s", full);
            s->format   = archive_format_from_name(ents[i].name);
            s->status   = STATUS_PLAN;
            s->chapters = (SentryChapter *)calloc(1U, sizeof(SentryChapter));
            if (s->chapters) {
                s->chapter_count = 1;
                snprintf(s->chapters[0].title, sizeof(s->chapters[0].title), "%s", s->title);
                snprintf(s->chapters[0].path, sizeof(s->chapters[0].path), "%s", full);
                s->chapters[0].format = s->format;
            }
        }
    }
    free(ents);
}

static void sentry_store_sync_extfs(SentryStore *st) {
    int mcnt = sentry_extfs_mount_all();
    for (int m = 0; m < mcnt; ++m) {
        const char *root = sentry_extfs_get_mount_root(m);
        if (!root) continue;
        char mangas_dir[128];
        snprintf(mangas_dir, sizeof(mangas_dir), "%s/MANGAS", root);
        int is_dir = 0;
        if (sentry_extfs_stat(mangas_dir, &is_dir, NULL) == 0 && is_dir) {
            scan_extfs_root_dir(st, mangas_dir);
        } else {
            char root_slash[64];
            snprintf(root_slash, sizeof(root_slash), "%s/", root);
            scan_extfs_root_dir(st, root_slash);
        }
    }
}

void sentry_store_scan_library(SentryStore *st) {
    if (!st) return;
    free_all_series(st);
    st->sw_stats_valid = 0;
    memset(st->sw_ach_unlocked, 0, sizeof(st->sw_ach_unlocked));
    memset(st->sw_ach_progress, 0, sizeof(st->sw_ach_progress));

    for (int i = 0; i < st->settings.scan_dir_count; ++i) {
        scan_root_dir(st, st->settings.scan_dirs[i]);
    }
    if (st->settings.ntfs_enabled) {
        sentry_store_sync_extfs(st);
    } else {
        sentry_extfs_unmount_all();
    }
    if (st->settings.sentryweb_enabled) {
        sentry_store_sync_sentryweb(st);
    }
    if (st->settings.smb_enabled) {
        sentry_store_sync_smb(st);
    } else {
        sentry_smb_disconnect();
    }
    apply_saved_json_to_library(st);

    /* Recalculo silencioso no scan/toggle de rede: nunca re-dispara popups antigos */
    sentry_recompute_achievements(st, 0);
    if (!st->stats.silent_init_done) {
        st->stats.silent_init_done = 1;
        sentry_store_save_json(st);
    }
}

/* ============================================================================
 * Ciclo de Leitura (1:1 SENTRYdroid: Vou Ler / Lendo / Lido toggle / Fav)
 * ============================================================================ */
void sentry_series_set_status(SentryStore *st, int series_idx, ReadingStatus new_status) {
    if (!st || series_idx < 0 || series_idx >= st->series_count) return;
    SentrySeries *s = &st->series[series_idx];
    uint64_t now = get_unix_seconds();

    if (new_status == STATUS_DONE) {
        int was_done = (s->status == STATUS_DONE);
        if (s->chapters) {
            for (int c = 0; c < s->chapter_count; ++c) {
                s->chapters[c].is_finished = 1;
                if (s->chapters[c].total_pages > 0U) {
                    s->chapters[c].current_page = s->chapters[c].total_pages - 1U;
                }
                s->chapters[c].last_read_ts = now;
            }
        }
        s->status        = STATUS_DONE;
        s->manual_status = 1;
        s->last_read_ts  = now;
        recompute_series_counters(s);
        if (!was_done) sentry_haptic_trigger_series_done(&st->settings);
    } else if (new_status == STATUS_PLAN) {
        if (s->chapters) {
            for (int c = 0; c < s->chapter_count; ++c) {
                s->chapters[c].is_finished  = 0;
                s->chapters[c].current_page = 0U;
            }
        }
        s->status        = STATUS_PLAN;
        s->manual_status = 1;
        recompute_series_counters(s);
    } else {
        s->status        = STATUS_READING;
        s->manual_status = 1;
        s->last_read_ts  = now;
        recompute_series_counters(s);
    }

    sentry_recompute_achievements(st, 1);
    sentry_store_save_json(st);
}

int sentry_series_toggle_done(SentryStore *st, int series_idx) {
    if (!st || series_idx < 0 || series_idx >= st->series_count) return 0;
    SentrySeries *s = &st->series[series_idx];
    if (s->status == STATUS_DONE) {
        sentry_series_set_status(st, series_idx, STATUS_PLAN);
        return 0;
    } else {
        sentry_series_set_status(st, series_idx, STATUS_DONE);
        return 1;
    }
}

void sentry_series_toggle_favorite(SentryStore *st, int series_idx) {
    if (!st || series_idx < 0 || series_idx >= st->series_count) return;
    st->series[series_idx].is_favorite = !st->series[series_idx].is_favorite;
    sentry_recompute_achievements(st, 1);
    sentry_store_save_json(st);
}

void sentry_series_toggle_hidden(SentryStore *st, int series_idx) {
    if (!st || series_idx < 0 || series_idx >= st->series_count) return;
    st->series[series_idx].is_hidden = !st->series[series_idx].is_hidden;
    sentry_store_save_json(st);
}

int sentry_store_count_hidden(const SentryStore *st) {
    if (!st) return 0;
    int cnt = 0;
    for (int i = 0; i < st->series_count; ++i) {
        if (st->series[i].is_hidden) cnt++;
    }
    return cnt;
}

int sentry_series_get_resume_chapter(const SentrySeries *s) {
    if (!s || !s->chapters || s->chapter_count <= 0) return 0;
    /* Retoma o primeiro capitulo ainda nao finalizado */
    for (int i = 0; i < s->chapter_count; ++i) {
        if (!s->chapters[i].is_finished) return i;
    }
    return 0;
}

int sentry_series_get_progress_percent(const SentrySeries *s) {
    if (!s) return 0;
    if (s->status == STATUS_DONE) return 100;
    if (s->is_remote && s->progress_percent > 0) {
        int p = s->progress_percent;
        return (p > 100) ? 100 : p;
    }
    if (s->chapter_count <= 0) return 0;
    if (s->chapters_read >= s->chapter_count) return 100;
    if (s->chapters && s->chapter_count == 1 && s->chapters[0].total_pages > 0U && s->chapters[0].current_page > 0U) {
        int p = (int)(((s->chapters[0].current_page + 1U) * 100U) / s->chapters[0].total_pages);
        if (p > 100) p = 100;
        return p;
    }
    int p = (s->chapters_read * 100) / s->chapter_count;
    if (p == 0 && s->chapters_read > 0) p = 1;
    if (p > 100) p = 100;
    return p;
}

/* ============================================================================
 * Estatisticas e 16 Conquistas 1:1 do SENTRYdroid (ReadingStatsManager.kt)
 * ============================================================================ */
void sentry_record_session(SentryStore *st, uint64_t duration_ms) {
    if (!st || duration_ms < 1000ULL) return;
    st->stats.total_time_ms += duration_ms;

    char today[16];
    int hour = 12;
    format_today_iso(today, sizeof(today), &hour);

    if (strcmp(st->stats.last_read_date, today) != 0) {
        st->stats.active_days_count++;
        if (st->stats.last_read_date[0] == '\0') {
            st->stats.current_streak_days = 1U;
        } else {
            st->stats.current_streak_days++;
        }
        if (st->stats.current_streak_days > st->stats.best_streak_days) {
            st->stats.best_streak_days = st->stats.current_streak_days;
        }
        snprintf(st->stats.last_read_date, sizeof(st->stats.last_read_date), "%s", today);
    }

    if (hour >= 5 && hour <= 11)      st->stats.slot_morning++;
    else if (hour >= 12 && hour <= 17) st->stats.slot_afternoon++;
    else                               st->stats.slot_night++;

    sentry_recompute_achievements(st, 1);
    sentry_store_save_json(st);
}

void sentry_record_page_progress(
    SentryStore *st,
    int          series_idx,
    int          chapter_idx,
    uint32_t     current_page,
    uint32_t     total_pages,
    int          pages_turned_delta
) {
    if (!st || series_idx < 0 || series_idx >= st->series_count) return;
    SentrySeries *s = &st->series[series_idx];
    if (!s->chapters || chapter_idx < 0 || chapter_idx >= s->chapter_count) return;

    SentryChapter *ch = &s->chapters[chapter_idx];
    uint64_t now = get_unix_seconds();

    int was_ch_done     = ch->is_finished;
    int was_series_done = (s->status == STATUS_DONE);

    ch->current_page = current_page;
    ch->total_pages  = total_pages;
    ch->last_read_ts = now;
    s->last_read_ts  = now;
    st->stats.formats_read_mask |= (1U << (unsigned)ch->format);

    if (pages_turned_delta > 0) {
        st->stats.total_pages_read += (uint32_t)pages_turned_delta;
    }

    if (total_pages > 0U && current_page + 1U >= total_pages) {
        ch->is_finished = 1;
        if (!was_ch_done) {
            st->stats.total_chapters_finished++;
        }
    }

    recompute_series_counters(s);

    if (!was_series_done && s->status == STATUS_DONE) {
        sentry_haptic_trigger_series_done(&st->settings);
    } else if (!was_ch_done && ch->is_finished) {
        sentry_haptic_trigger_chapter(&st->settings);
    }

    sentry_recompute_achievements(st, 1);

    /* Salva progresso local em disco ao concluir capitulo ou a cada 5 paginas viradas */
    if ((!was_ch_done && ch->is_finished) || (pages_turned_delta > 0 && (current_page % 5U) == 0U)) {
        sentry_store_save_json(st);
    }

    /* Sincroniza progresso de volta para o servidor SENTRYweb (Pi 3) ao fechar,
     * concluir capitulo ou a cada 3 paginas viradas (sem travar 60 FPS!) */
    if (s->is_remote && strncmp(ch->path, "swchap://", 9) == 0 &&
        (pages_turned_delta == 0 || (!was_ch_done && ch->is_finished) || (current_page % 3U == 0U))) {
        const char *id_s = ch->path + 9;
        const char *q    = strchr(id_s, '?');
        size_t id_len    = q ? (size_t)(q - id_s) : strlen(id_s);
        if (id_len > 0U && id_len < 96U) {
            char cid[96], url[160], payload[160];
            memcpy(cid, id_s, id_len);
            cid[id_len] = '\0';
            snprintf(url, sizeof(url), "/api/chapters/%s/progress", cid);
            snprintf(payload, sizeof(payload),
                     "{\"current_page\":%u,\"page_count\":%u,\"is_completed\":%s}",
                     current_page, total_pages, ch->is_finished ? "true" : "false");
            sentry_net_http_post_json(url, payload, 1500);
        }
    }
}

static int count_bits32(uint32_t m) {
    int c = 0;
    while (m) { c += (int)(m & 1U); m >>= 1; }
    return c;
}

const char *sentry_reader_profile_title(const SentryStore *st) {
    if (!st) return tr(STR_PROF_CURIOUS);
    if (st->sw_stats_valid && st->sw_profile_title[0] != '\0' && sentry_i18n_get_lang() == LANG_PT) {
        return st->sw_profile_title;
    }
    if (st->stats.current_streak_days >= 7U) return tr(STR_PROF_UNSTOPPABLE);
    if (st->stats.current_streak_days >= 4U) return tr(STR_PROF_FOCUSED);
    if (st->stats.total_pages_read >= 1000U) return tr(STR_PROF_DEVOURER);
    if (st->stats.total_chapters_finished >= 20U) return tr(STR_PROF_MASTER);
    if (st->stats.slot_night >= st->stats.slot_morning && st->stats.slot_night > 0U) return tr(STR_PROF_NIGHT_OWL);
    if (st->stats.slot_afternoon >= st->stats.slot_morning && st->stats.slot_afternoon > 0U) return tr(STR_PROF_AFTERNOON);
    if (st->stats.slot_morning > 0U) return tr(STR_PROF_EARLY_BIRD);
    return tr(STR_PROF_CURIOUS);
}

void sentry_recompute_achievements(SentryStore *st, int allow_popup) {
    if (!st) return;

    /* Contagem REAL por OBRA (v1.8.7.9 do SENTRYdroid) */
    uint32_t total_series     = (uint32_t)st->series_count;
    uint32_t fav_series       = 0U;
    uint32_t completed_series = 0U;
    uint32_t chapters_done_lib = 0U;

    for (int i = 0; i < st->series_count; ++i) {
        if (st->series[i].is_favorite) fav_series++;
        if (st->series[i].status == STATUS_DONE) completed_series++;
        chapters_done_lib += (uint32_t)st->series[i].chapters_read;
    }

    uint32_t eff_chaps = (st->stats.total_chapters_finished > chapters_done_lib)
                       ? st->stats.total_chapters_finished : chapters_done_lib;
    uint32_t total_pages = st->stats.total_pages_read;
    uint64_t total_ms    = st->stats.total_time_ms;
    uint32_t total_min   = (uint32_t)(total_ms / 60000ULL);
    uint32_t total_hrs   = (uint32_t)(total_ms / 3600000ULL);
    uint32_t streak      = st->stats.current_streak_days;
    uint32_t best_streak = st->stats.best_streak_days;
    uint32_t sec_per_pg  = (total_pages > 0U && total_ms > 0ULL)
                         ? (uint32_t)((total_ms / 1000ULL) / total_pages) : 0U;
    uint32_t fmts_read   = (uint32_t)count_bits32(st->stats.formats_read_mask);

    static const struct {
        const char *id;
        const char *tag;
        const char *title;
        const char *desc;
    } defs[SENTRY_ACHIEVEMENT_COUNT] = {
        { "streak_5",    "5D",  "Constante",  "Leu por 5 dias seguidos sem quebrar a sequencia." },
        { "pages_1000",  "1K",  "Devorador",  "Leu mais de 1.000 paginas no SENTRYps3." },
        { "night_owl",   "NOI", "Coruja",     "Fez leituras a noite ou de madrugada." },
        { "morning_owl", "MAN", "Alvorada",   "Fez leituras no inicio da manha (05h-11h)." },
        { "marathon",    "5C",  "Maratona",   "Leu 5 ou mais capitulos no aplicativo." },
        { "collector",   "25+", "Colecao",    "Manteve 25 ou mais obras reais na biblioteca." },
        { "speed",       "45s", "Velocista",  "Ritmo de leitura agil abaixo de 45s por pagina." },
        { "finisher",    "100", "Fiel",       "Concluiu 100% de pelo menos 1 obra completa." },
        { "centurion",   "100", "Centuriao",  "Conclua a leitura de 100 capitulos." },
        { "versatile",   "3F",  "Versatil",   "Leia obras em 3 ou mais formatos diferentes." },
        { "focus",       "45m", "Foco",       "Acumulou mais de 45 minutos lendo quadrinhos." },
        { "immersion",   "10h", "Imersao",    "Acumulou mais de 10 horas de leitura." },
        { "curator",     "5*",  "Curador",    "Marque 5 ou mais obras reais como Favoritas." },
        { "grandmaster", "2.5", "Sabio",      "Leu mais de 2.500 paginas no aplicativo." },
        { "legend",      "30D", "Lenda",      "Sequencia de 30 dias ou 24h de leitura." },
        { "sentinel",    "SNT", "Sentinela",  "Guardiao supremo: 50h ou 5.000 paginas lidas." }
    };

    int unlocked[SENTRY_ACHIEVEMENT_COUNT] = {
        (streak >= 5U || best_streak >= 5U),
        (total_pages >= 1000U),
        (st->stats.slot_night > 0U),
        (st->stats.slot_morning > 0U),
        (eff_chaps >= 5U),
        (total_series >= 25U),
        (sec_per_pg >= 1U && sec_per_pg <= 45U),
        (completed_series >= 1U),
        (eff_chaps >= 100U),
        (fmts_read >= 3U),
        (total_ms >= 45ULL * 60000ULL),
        (total_ms >= 10ULL * 3600000ULL),
        (fav_series >= 5U),
        (total_pages >= 2500U),
        (best_streak >= 30U || total_ms >= 24ULL * 3600000ULL),
        (total_pages >= 5000U || total_ms >= 50ULL * 3600000ULL)
    };

    for (int i = 0; i < SENTRY_ACHIEVEMENT_COUNT; ++i) {
        SentryAchievement *a = &st->achievements[i];
        a->id          = defs[i].id;
        a->tag         = defs[i].tag;
        a->title       = sentry_i18n_ach_title(i);
        a->description = sentry_i18n_ach_desc(i);
        a->unlocked    = unlocked[i] ? 1 : 0;

        switch (i) {
            case 0:  snprintf(a->progress_text, sizeof(a->progress_text), "%u / 5 %s", streak, tr(STR_ACH_P_STREAK)); break;
            case 1:  snprintf(a->progress_text, sizeof(a->progress_text), "%u / 1.000 %s", total_pages, tr(STR_ACH_P_PAGES)); break;
            case 2:  snprintf(a->progress_text, sizeof(a->progress_text), "%u %s", st->stats.slot_night, tr(STR_ACH_P_NIGHT)); break;
            case 3:  snprintf(a->progress_text, sizeof(a->progress_text), "%u %s", st->stats.slot_morning, tr(STR_ACH_P_MORN)); break;
            case 4:  snprintf(a->progress_text, sizeof(a->progress_text), "%u / 5 %s", eff_chaps, tr(STR_ACH_P_CHAPS)); break;
            case 5:  snprintf(a->progress_text, sizeof(a->progress_text), "%u / 25 %s", total_series, tr(STR_ACH_P_SERIES)); break;
            case 6:  snprintf(a->progress_text, sizeof(a->progress_text), sec_per_pg ? "~%u s / p" : tr(STR_ACH_P_INIT), sec_per_pg); break;
            case 7:  snprintf(a->progress_text, sizeof(a->progress_text), "%u / 1 %s", completed_series, tr(STR_ACH_P_DONE1)); break;
            case 8:  snprintf(a->progress_text, sizeof(a->progress_text), "%u / 100 %s", eff_chaps, tr(STR_ACH_P_CHAPS)); break;
            case 9:  snprintf(a->progress_text, sizeof(a->progress_text), "%u / 3 %s", fmts_read, tr(STR_ACH_P_FMTS)); break;
            case 10: snprintf(a->progress_text, sizeof(a->progress_text), "%u / 45 %s", total_min, tr(STR_ACH_P_MINS)); break;
            case 11: snprintf(a->progress_text, sizeof(a->progress_text), "%u / 10 %s", total_hrs, tr(STR_ACH_P_HRS)); break;
            case 12: snprintf(a->progress_text, sizeof(a->progress_text), "%u / 5 %s", fav_series, tr(STR_ACH_P_FAVS)); break;
            case 13: snprintf(a->progress_text, sizeof(a->progress_text), "%u / 2.500 %s", total_pages, tr(STR_ACH_P_PAGES)); break;
            case 14: snprintf(a->progress_text, sizeof(a->progress_text), "%u / 30 %s | %uh / 24h", best_streak, tr(STR_KPI_DAYS), total_hrs); break;
            case 15: snprintf(a->progress_text, sizeof(a->progress_text), "%u / 5.000 %s | %uh / 50h", total_pages, tr(STR_KPI_PAGES), total_hrs); break;
        }

        if (st->sw_stats_valid) {
            if (st->sw_ach_unlocked[i]) a->unlocked = 1;
            if (st->sw_ach_progress[i][0] != '\0' && sentry_i18n_get_lang() == LANG_PT) {
                snprintf(a->progress_text, sizeof(a->progress_text), "%s", st->sw_ach_progress[i]);
            }
        }

        uint32_t bit = (1U << (unsigned)i);
        if (a->unlocked && !(st->stats.notified_mask & bit)) {
            st->stats.notified_mask |= bit;
            if (allow_popup && st->settings.ach_popup_enabled && st->popup_queue_count < SENTRY_ACHIEVEMENT_COUNT) {
                st->popup_queue[st->popup_queue_count++] = i;
            }
        }
    }
}

void sentry_update_popup(SentryStore *st, float dt) {
    if (!st) return;
    if (!st->popup.active) {
        if (st->popup_queue_count > 0) {
            st->popup.active        = 1;
            st->popup.ach_index     = st->popup_queue[0];
            st->popup.timer         = 4.5f;
            st->popup.anim_progress = 0.0f;
            memmove(&st->popup_queue[0], &st->popup_queue[1],
                    (size_t)(st->popup_queue_count - 1) * sizeof(int));
            st->popup_queue_count--;
            sentry_haptic_trigger_achievement(&st->settings);
        }
        return;
    }

    st->popup.timer -= dt;
    if (st->popup.timer > 4.0f) {
        st->popup.anim_progress = (4.5f - st->popup.timer) / 0.5f;
    } else if (st->popup.timer < 0.5f) {
        st->popup.anim_progress = st->popup.timer / 0.5f;
    } else {
        st->popup.anim_progress = 1.0f;
    }
    if (st->popup.anim_progress < 0.0f) st->popup.anim_progress = 0.0f;
    if (st->popup.anim_progress > 1.0f) st->popup.anim_progress = 1.0f;

    if (st->popup.timer <= 0.0f) {
        st->popup.active = 0;
    }
}
