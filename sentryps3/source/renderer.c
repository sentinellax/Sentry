/* ============================================================================
 * renderer.c - Engine Tiny3D 2D OLED (Pool Fixo RSX via tiny3d_AllocTexture),
 *              Ring Buffer 3 Slots, Modo Pagina Dupla 16:9, Streaming Webtoon
 *              (6 Slots Reutilizaveis) e Prefetch Multi-Thread na PPU
 * ============================================================================ */

#include "renderer.h"
#include "cbz_config.h"
#include "sentry_theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <tiny3d.h>
#include <ppu-lv2.h>
#include <sys/mutex.h>
#include <sys/cond.h>
#include <sys/thread.h>

#define PREFETCH_THREAD_PRIORITY    1500
#define PREFETCH_THREAD_STACK_SIZE  (256U * 1024U)
#define PREFETCH_CONSERVATIVE_RAM   (64U * 1024U * 1024U)

/* Pool compartilhado de 96 MB na VRAM via tiny3d_AllocTexture() (fallback 48 MB):
 *   - Modo Paginado / Pagina Dupla: 6 slots x 16 MB (cada slot <= 2048x2048x4)
 *   - Modo Webtoon Streaming:      12 slots x  8 MB (cada fatia <= 2048x1024x4)
 * Zero fragmentacao, zero vazamento, 100% compativel com Tiny3D rsxtiny heap! */
#define READER_VRAM_POOL_BYTES      (96U * 1024U * 1024U)
#define READER_VRAM_FALLBACK_BYTES  (48U * 1024U * 1024U)
#define PAGED_SLOT_STRIDE_BYTES      (16U * 1024U * 1024U)
#define DXT1_PAGED_SLOT_STRIDE_BYTES (4U  * 1024U * 1024U)
#define RENDERER_DXT1_RING_SLOTS     24U
#define WEBTOON_VRAM_SLOTS           12U
#define WEBTOON_VRAM_MAX_SLOTS      48U
#define WEBTOON_SLOT_STRIDE_BYTES   (8U  * 1024U * 1024U)
#define SENT_SLOT_STRIDE_BYTES      (2U  * 1024U * 1024U)
#define TINY3D_TEX_FORMAT_DXT1      ((text_format)0x0600)

typedef struct VramTexture {
    void          *vram_ptr;
    u32            rsx_offset;
    uint32_t       width;
    uint32_t       height;
    uint32_t       stride;
    size_t         size_bytes;
    CbzPixelFormat pix_fmt;
    int            loaded;
    int            pool_slot;     /* Indice do slot fisico no pool Webtoon ou -1 */
} VramTexture;

typedef struct RingPageSlot {
    int            valid;
    uint32_t       page_index;
    CbzPageLayout  layout;
    uint32_t       orig_width;
    uint32_t       orig_height;
    uint32_t       total_width;
    uint32_t       total_height;
    uint32_t       last_used_frame;
    VramTexture    tex;
} RingPageSlot;

typedef struct WebtoonStrip {
    int            valid;
    CbzDecodedPage decoded;
    VramTexture   *vram_slices;
} WebtoonStrip;

typedef struct WebtoonPoolSlot {
    int      used;
    uint32_t page_index;
    uint32_t slice_idx;
} WebtoonPoolSlot;

typedef struct PrefetchWorker {
    sys_ppu_thread_t thread_id;
    sys_mutex_t      mutex;
    sys_cond_t       cond;
    int              initialized;
    int              shutdown_req;

    int              has_job;
    int              busy;
    uint32_t         generation;
    CbzArchive      *job_archive;
    uint32_t         job_page_index;
    CbzLoadMode      job_load_mode;

    int              has_ready;
    uint32_t         ready_generation;
    CbzDecodedPage   ready_page;
} PrefetchWorker;

typedef struct RendererState {
    int               initialized;
    float             aspect_x_corr;
    uint8_t          *vram_pool;
    uint32_t          vram_pool_bytes;
    uint32_t          ring_slots;
    uint32_t          ring_slot_stride;
    uint32_t          wt_slots;
    uint32_t          frame_seq;
    uint32_t          wt_last_active_frame;

    CbzArchive       *archive;
    uint32_t          current_page;
    ReadMode          read_mode;
    FitMode           fit_mode;
    int               rotation_deg;
    float             dimmer_alpha;
    CbzResult         last_error;

    RingPageSlot      ring[RENDERER_DXT1_RING_SLOTS];
    int               active_ring_slot;

    /* Esteira Continua Webtoon (Scroll Infinito Real: faixa atual + proxima coladas!) */
    WebtoonStrip      wt_cur;
    WebtoonStrip      wt_next;
    WebtoonPoolSlot   wt_pool[WEBTOON_VRAM_MAX_SLOTS];
    uint32_t          wt_slot_stride;
    int               wt_next_pool_slot;
    uint32_t          wt_vram_loaded_count;

    float             zoom;
    float             pan_x;
    float             pan_y;
    float             webtoon_scroll_y;
    float             webtoon_max_scroll_y;
    float             webtoon_scroll_vel;

    size_t            vram_used_bytes;
    PrefetchWorker    prefetch;
} RendererState;

static RendererState g_r;

static CbzLoadMode load_mode_for_read_mode(ReadMode rm) {
    if (rm == READ_MODE_WEBTOON)     return CBZ_LOAD_MODE_WEBTOON;
    if (rm == READ_MODE_DOUBLE_PAGE) return CBZ_LOAD_MODE_PAGED;
    return CBZ_LOAD_MODE_AUTO;
}

static void recompute_vram_usage(void) {
    size_t used = 0U;
    uint32_t wt_cnt = 0U;
    int rlim = g_r.ring_slots ? (int)g_r.ring_slots : (int)RENDERER_RING_SLOTS;
    if (rlim > (int)RENDERER_DXT1_RING_SLOTS) rlim = (int)RENDERER_DXT1_RING_SLOTS;
    for (int i = 0; i < rlim; ++i) {
        if (g_r.ring[i].valid && g_r.ring[i].tex.loaded) {
            used += g_r.ring[i].tex.size_bytes;
        }
    }
    if (g_r.wt_cur.valid && g_r.wt_cur.vram_slices) {
        for (uint32_t i = 0U; i < g_r.wt_cur.decoded.slice_count; ++i) {
            if (g_r.wt_cur.vram_slices[i].loaded) {
                used += g_r.wt_cur.vram_slices[i].size_bytes;
                wt_cnt++;
            }
        }
    }
    if (g_r.wt_next.valid && g_r.wt_next.vram_slices) {
        for (uint32_t i = 0U; i < g_r.wt_next.decoded.slice_count; ++i) {
            if (g_r.wt_next.vram_slices[i].loaded) {
                used += g_r.wt_next.vram_slices[i].size_bytes;
                wt_cnt++;
            }
        }
    }
    g_r.wt_vram_loaded_count = wt_cnt;
    g_r.vram_used_bytes = used;
}

/* ============================================================================
 * Ring Buffer (3 Slots Fixos de 16 MB no Pool Tiny3D)
 * ============================================================================ */
static void wait_rsx_idle(void) {
    /* Nunca misturar rsxFinish (librsx) com Tiny3D (rsxtiny) no PS3 real:
     * aguarda > 1 frame (~18ms) para garantir que o RSX concluiu leituras pendentes. */
    usleep(18000);
}

static int ensure_reader_vram_pool(void) {
    if (g_r.vram_pool) return 0;
    g_r.vram_pool = (uint8_t *)tiny3d_AllocTexture(READER_VRAM_POOL_BYTES);
    if (g_r.vram_pool) {
        g_r.vram_pool_bytes = READER_VRAM_POOL_BYTES;
        g_r.ring_slots = RENDERER_RING_SLOTS;
        g_r.wt_slots   = WEBTOON_VRAM_SLOTS;
        return 0;
    }
    /* Fallback seguro para 48 MB se o console tiver pouca VRAM livre */
    g_r.vram_pool = (uint8_t *)tiny3d_AllocTexture(READER_VRAM_FALLBACK_BYTES);
    if (g_r.vram_pool) {
        g_r.vram_pool_bytes = READER_VRAM_FALLBACK_BYTES;
        g_r.ring_slots = 3U;
        g_r.wt_slots   = 6U;
        return 0;
    }
    return -1;
}

static void ring_clear_all(void) {
    int need_wait = 0;
    for (int i = 0; i < (int)RENDERER_DXT1_RING_SLOTS; ++i) {
        if (g_r.ring[i].valid && g_r.ring[i].last_used_frame != 0U &&
            (g_r.frame_seq - g_r.ring[i].last_used_frame) < 3U) {
            need_wait = 1;
            break;
        }
    }
    if (need_wait) wait_rsx_idle();
    for (int i = 0; i < (int)RENDERER_DXT1_RING_SLOTS; ++i) {
        memset(&g_r.ring[i], 0, sizeof(g_r.ring[i]));
    }
    g_r.active_ring_slot = -1;
    recompute_vram_usage();
}

static int ring_find_page(uint32_t page_index) {
    int lim = g_r.ring_slots ? (int)g_r.ring_slots : (int)RENDERER_RING_SLOTS;
    for (int i = 0; i < lim; ++i) {
        if (g_r.ring[i].valid && g_r.ring[i].page_index == page_index) return i;
    }
    return -1;
}

static int ring_select_victim_slot(uint32_t target_page) {
    int lim = g_r.ring_slots ? (int)g_r.ring_slots : (int)RENDERER_RING_SLOTS;
    for (int i = 0; i < lim; ++i) {
        if (!g_r.ring[i].valid) return i;
    }
    int best_slot = 0;
    uint32_t best_dist = 0U;
    for (int i = 0; i < lim; ++i) {
        if (i == g_r.active_ring_slot) continue;
        uint32_t p = g_r.ring[i].page_index;
        if (g_r.read_mode == READ_MODE_DOUBLE_PAGE && p == g_r.current_page + 1U) continue;
        uint32_t dist = (p > g_r.current_page) ? (p - g_r.current_page) : (g_r.current_page - p);
        if (p == target_page) return i;
        if (dist >= best_dist) {
            best_dist = dist;
            best_slot = i;
        }
    }
    return best_slot;
}

static int ring_store_decoded_paged(CbzDecodedPage *decoded) {
    if (!g_r.vram_pool || !decoded || decoded->slice_count == 0U) return -1;
    const CbzImageSlice *sl = &decoded->slices[0];
    uint32_t slot_stride = g_r.ring_slot_stride ? g_r.ring_slot_stride : PAGED_SLOT_STRIDE_BYTES;
    if (!sl->pixels || sl->data_size == 0U || sl->data_size > slot_stride) return -1;

    int existing = ring_find_page(decoded->page_index);
    int slot = (existing >= 0) ? existing : ring_select_victim_slot(decoded->page_index);

    /* Aguarda RSX apenas se este slot foi desenhado nos ultimos 2 frames */
    if (g_r.ring[slot].valid && g_r.ring[slot].last_used_frame != 0U &&
        (g_r.frame_seq - g_r.ring[slot].last_used_frame) < 3U) {
        wait_rsx_idle();
    }

    void *dst_vram = g_r.vram_pool + ((size_t)slot * slot_stride);
    memcpy(dst_vram, sl->pixels, sl->data_size);

    g_r.ring[slot].valid           = 1;
    g_r.ring[slot].page_index      = decoded->page_index;
    g_r.ring[slot].layout          = decoded->layout;
    g_r.ring[slot].orig_width      = decoded->orig_width;
    g_r.ring[slot].orig_height     = decoded->orig_height;
    g_r.ring[slot].total_width     = decoded->total_width;
    g_r.ring[slot].total_height    = decoded->total_height;
    g_r.ring[slot].last_used_frame = 0U;

    g_r.ring[slot].tex.vram_ptr   = dst_vram;
    g_r.ring[slot].tex.rsx_offset = tiny3d_TextureOffset(dst_vram);
    g_r.ring[slot].tex.width      = sl->width;
    g_r.ring[slot].tex.height     = sl->height;
    g_r.ring[slot].tex.stride     = sl->stride;
    g_r.ring[slot].tex.size_bytes = sl->data_size;
    g_r.ring[slot].tex.pix_fmt    = decoded->pixel_format;
    g_r.ring[slot].tex.loaded     = 1;
    g_r.ring[slot].tex.pool_slot  = slot;

    cbz_free_page(decoded);
    recompute_vram_usage();
    return slot;
}

/* ============================================================================
 * Webtoon Streaming Continuo (Scroll Infinito: wt_cur + wt_next em 6 Slots VRAM)
 * ============================================================================ */
static void wt_strip_release_slice(WebtoonStrip *st, uint32_t slice_idx) {
    if (!st || !st->valid || !st->vram_slices || slice_idx >= st->decoded.slice_count) return;
    VramTexture *vt = &st->vram_slices[slice_idx];
    if (!vt->loaded) return;
    if (vt->pool_slot >= 0 && vt->pool_slot < (int)WEBTOON_VRAM_MAX_SLOTS) {
        g_r.wt_pool[vt->pool_slot].used = 0;
    }
    memset(vt, 0, sizeof(*vt));
    vt->pool_slot = -1;
}

static void wt_strip_clear(WebtoonStrip *st) {
    if (!st) return;
    if (st->valid && st->vram_slices) {
        for (uint32_t i = 0U; i < st->decoded.slice_count; ++i) {
            wt_strip_release_slice(st, i);
        }
        free(st->vram_slices);
        st->vram_slices = NULL;
    }
    cbz_free_page(&st->decoded);
    st->valid = 0;
}

static int wt_strip_upload_slice(WebtoonStrip *st, uint32_t slice_idx) {
    if (!g_r.vram_pool || !st || !st->valid || !st->vram_slices || slice_idx >= st->decoded.slice_count) return -1;
    if (st->vram_slices[slice_idx].loaded) return 0;

    const CbzImageSlice *sl = &st->decoded.slices[slice_idx];
    uint32_t slot_stride = g_r.wt_slot_stride ? g_r.wt_slot_stride : WEBTOON_SLOT_STRIDE_BYTES;
    if (!sl->pixels || sl->data_size == 0U || sl->data_size > slot_stride) return -1;

    /* Round-robin nos slots VRAM: nunca sobrescreve fatia sendo desenhada pelo RSX */
    int wt_lim = g_r.wt_slots ? (int)g_r.wt_slots : (int)WEBTOON_VRAM_SLOTS;
    int free_slot = -1;
    for (int k = 0; k < wt_lim; ++k) {
        int s = (g_r.wt_next_pool_slot + k) % wt_lim;
        if (!g_r.wt_pool[s].used) {
            free_slot = s;
            g_r.wt_next_pool_slot = (s + 1) % wt_lim;
            break;
        }
    }
    if (free_slot < 0) return -1;

    void *dst_vram = g_r.vram_pool + ((size_t)free_slot * slot_stride);
    memcpy(dst_vram, sl->pixels, sl->data_size);

    VramTexture *vt = &st->vram_slices[slice_idx];
    vt->vram_ptr   = dst_vram;
    vt->rsx_offset = tiny3d_TextureOffset(dst_vram);
    vt->width      = sl->width;
    vt->height     = sl->height;
    vt->stride     = sl->stride;
    vt->size_bytes = sl->data_size;
    vt->pix_fmt    = st->decoded.pixel_format;
    vt->loaded     = 1;
    vt->pool_slot  = free_slot;

    g_r.wt_pool[free_slot].used       = 1;
    g_r.wt_pool[free_slot].page_index = st->decoded.page_index;
    g_r.wt_pool[free_slot].slice_idx  = slice_idx;
    return 0;
}

static int wt_strip_init_from_decoded(WebtoonStrip *st, CbzDecodedPage *decoded) {
    wt_strip_clear(st);
    if (!decoded || decoded->slice_count == 0U) return -1;

    VramTexture *arr = (VramTexture *)calloc(decoded->slice_count, sizeof(VramTexture));
    if (!arr) {
        cbz_free_page(decoded);
        return -1;
    }
    for (uint32_t i = 0U; i < decoded->slice_count; ++i) {
        arr[i].pool_slot = -1;
    }

    st->decoded     = *decoded;
    memset(decoded, 0, sizeof(*decoded));
    st->vram_slices = arr;
    st->valid       = 1;
    return 0;
}

static void webtoon_clear_next_cache(void) {
    wt_strip_clear(&g_r.wt_next);
    recompute_vram_usage();
}

static void webtoon_clear_active(void) {
    if ((g_r.wt_cur.valid || g_r.wt_next.valid) &&
        g_r.wt_last_active_frame != 0U &&
        (g_r.frame_seq - g_r.wt_last_active_frame) < 3U) {
        wait_rsx_idle();
    }
    wt_strip_clear(&g_r.wt_cur);
    wt_strip_clear(&g_r.wt_next);
    memset(g_r.wt_pool, 0, sizeof(g_r.wt_pool));
    recompute_vram_usage();
}

static int webtoon_activate_decoded(CbzDecodedPage *decoded) {
    webtoon_clear_active();
    if (wt_strip_init_from_decoded(&g_r.wt_cur, decoded) != 0) return -1;

    g_r.active_ring_slot   = -1;
    g_r.webtoon_scroll_y   = 0.0f;
    g_r.webtoon_scroll_vel = 0.0f;

    /* Pre-sobe fatia 0 (e fatia 1) para a VRAM imediatamente na ativacao */
    wt_strip_upload_slice(&g_r.wt_cur, 0U);
    if (g_r.wt_cur.decoded.slice_count > 1U) {
        wt_strip_upload_slice(&g_r.wt_cur, 1U);
    }
    recompute_vram_usage();
    return 0;
}

/* ============================================================================
 * Thread de Prefetch PPU
 * ============================================================================ */
static void prefetch_thread_entry(void *arg) {
    (void)arg;
    PrefetchWorker *w = &g_r.prefetch;

    for (;;) {
        sysMutexLock(w->mutex, 0);
        while (!w->shutdown_req && !w->has_job) {
            sysCondWait(w->cond, 0);
        }
        if (w->shutdown_req) {
            sysMutexUnlock(w->mutex);
            break;
        }

        CbzArchive *archive    = w->job_archive;
        uint32_t    page_index = w->job_page_index;
        CbzLoadMode load_mode  = w->job_load_mode;
        uint32_t    gen        = w->generation;
        w->has_job = 0;
        w->busy    = 1;
        sysMutexUnlock(w->mutex);

        CbzDecodedPage decoded;
        memset(&decoded, 0, sizeof(decoded));
        CbzResult res = archive ? cbz_load_page(archive, page_index, load_mode, &decoded) : CBZ_ERR_INVALID_ARG;

        sysMutexLock(w->mutex, 0);
        w->busy = 0;
        if (res == CBZ_OK && !w->shutdown_req && w->generation == gen) {
            if (w->has_ready) cbz_free_page(&w->ready_page);
            w->ready_page       = decoded;
            w->ready_generation = gen;
            w->has_ready        = 1;
        } else if (res == CBZ_OK) {
            cbz_free_page(&decoded);
        }
        sysMutexUnlock(w->mutex);
    }
    sysThreadExit(0);
}

static void prefetch_cancel_and_wait_idle(void) {
    PrefetchWorker *w = &g_r.prefetch;
    if (!w->initialized) return;

    sysMutexLock(w->mutex, 0);
    w->generation++;
    w->has_job     = 0;
    w->job_archive = NULL;
    if (w->has_ready) {
        cbz_free_page(&w->ready_page);
        w->has_ready = 0;
    }
    sysMutexUnlock(w->mutex);

    for (;;) {
        sysMutexLock(w->mutex, 0);
        int busy = w->busy;
        if (!busy && w->has_ready) {
            cbz_free_page(&w->ready_page);
            w->has_ready = 0;
        }
        sysMutexUnlock(w->mutex);
        if (!busy) break;
        sysThreadYield();
    }
}

static void prefetch_schedule_neighbors(void) {
    PrefetchWorker *w = &g_r.prefetch;
    if (!w->initialized || !g_r.archive) return;
    uint32_t total = cbz_get_page_count(g_r.archive);
    if (total <= 1U) return;
    if (g_r.wt_cur.valid && g_r.wt_cur.decoded.total_ram_bytes > PREFETCH_CONSERVATIVE_RAM) return;

    int have_target = 0;
    uint32_t target = 0U;
    uint32_t lookahead[3] = {
        g_r.current_page + 1U,
        (!g_r.wt_cur.valid) ? (g_r.current_page + 2U) : total,
        (g_r.current_page > 0U && !g_r.wt_cur.valid) ? (g_r.current_page - 1U) : total
    };

    for (int i = 0; i < 3; ++i) {
        uint32_t p = lookahead[i];
        if (p >= total) continue;
        int in_ring = (ring_find_page(p) >= 0);
        int in_wt   = (g_r.wt_next.valid && g_r.wt_next.decoded.page_index == p);
        if (!in_ring && !in_wt) {
            target      = p;
            have_target = 1;
            break;
        }
    }

    if (!have_target) return;

    sysMutexLock(w->mutex, 0);
    if (!w->busy && !w->has_job && !w->has_ready) {
        w->job_archive    = g_r.archive;
        w->job_page_index = target;
        w->job_load_mode  = load_mode_for_read_mode(g_r.read_mode);
        w->has_job        = 1;
        sysCondSignal(w->cond);
    }
    sysMutexUnlock(w->mutex);
}

static void prefetch_poll_handoff(void) {
    PrefetchWorker *w = &g_r.prefetch;
    if (!w->initialized || !g_r.archive) return;

    CbzDecodedPage ready;
    int got_ready = 0;

    sysMutexLock(w->mutex, 0);
    if (w->has_ready && w->ready_generation == w->generation) {
        ready        = w->ready_page;
        memset(&w->ready_page, 0, sizeof(w->ready_page));
        w->has_ready = 0;
        got_ready    = 1;
    } else if (w->has_ready) {
        cbz_free_page(&w->ready_page);
        w->has_ready = 0;
    }
    sysMutexUnlock(w->mutex);

    if (!got_ready) return;

    /* Nao sobrescreve o pool compartilhado se estivermos em modo Webtoon ativo! */
    if (!g_r.wt_cur.valid && g_r.read_mode != READ_MODE_WEBTOON &&
        ready.layout == CBZ_LAYOUT_PAGED && ready.slice_count == 1U) {
        if (ring_store_decoded_paged(&ready) < 0) cbz_free_page(&ready);
    } else {
        if (wt_strip_init_from_decoded(&g_r.wt_next, &ready) != 0) {
            cbz_free_page(&ready);
        }
    }
    prefetch_schedule_neighbors();
}

/* ============================================================================
 * Matematica de Camera, Fit e Clamp
 * ============================================================================ */
static void compute_paged_base_rect(uint32_t img_w, uint32_t img_h, float *out_w, float *out_h) {
    if (img_w == 0U || img_h == 0U) {
        *out_w = RENDERER_VIRTUAL_W;
        *out_h = RENDERER_VIRTUAL_H;
        return;
    }
    int rot90 = (g_r.rotation_deg == 90 || g_r.rotation_deg == 270);
    float lw = rot90 ? (float)img_h : (float)img_w;
    float lh = rot90 ? (float)img_w : (float)img_h;
    float eff_w = lw / g_r.aspect_x_corr;
    float eff_h = lh;
    float sx    = RENDERER_VIRTUAL_W / eff_w;
    float sy    = RENDERER_VIRTUAL_H / eff_h;
    float scale = (g_r.fit_mode == FIT_MODE_WIDTH) ? sx : ((sx < sy) ? sx : sy);

    *out_w = eff_w * scale;
    *out_h = eff_h * scale;
}

static void clamp_paged_camera(void) {
    if (g_r.active_ring_slot < 0 || !g_r.ring[g_r.active_ring_slot].valid) {
        g_r.pan_x = g_r.pan_y = 0.0f;
        return;
    }
    if (g_r.zoom < RENDERER_ZOOM_MIN) g_r.zoom = RENDERER_ZOOM_MIN;
    if (g_r.zoom > RENDERER_ZOOM_MAX) g_r.zoom = RENDERER_ZOOM_MAX;

    const RingPageSlot *slot = &g_r.ring[g_r.active_ring_slot];
    float bw = 0.0f, bh = 0.0f;
    if (g_r.read_mode == READ_MODE_DOUBLE_PAGE) {
        bw = RENDERER_VIRTUAL_W;
        bh = RENDERER_VIRTUAL_H;
    } else {
        compute_paged_base_rect(slot->total_width, slot->total_height, &bw, &bh);
    }

    float dw = bw * g_r.zoom;
    float dh = bh * g_r.zoom;
    float max_x = (dw > RENDERER_VIRTUAL_W) ? ((dw - RENDERER_VIRTUAL_W) * 0.5f) : 0.0f;
    float max_y = (dh > RENDERER_VIRTUAL_H) ? ((dh - RENDERER_VIRTUAL_H) * 0.5f) : 0.0f;

    if (g_r.pan_x >  max_x) g_r.pan_x =  max_x;
    if (g_r.pan_x < -max_x) g_r.pan_x = -max_x;
    if (g_r.pan_y >  max_y) g_r.pan_y =  max_y;
    if (g_r.pan_y < -max_y) g_r.pan_y = -max_y;
}

static float wt_compute_draw_w(void) {
    float base_ratio = (g_r.fit_mode == FIT_MODE_WIDTH) ? 0.96f : 0.72f;
    if (g_r.rotation_deg == 90) {
        float target_h = RENDERER_VIRTUAL_H * ((g_r.fit_mode == FIT_MODE_WIDTH) ? 0.98f : 0.86f) * g_r.zoom;
        if (target_h > RENDERER_VIRTUAL_H * RENDERER_ZOOM_MAX) {
            target_h = RENDERER_VIRTUAL_H * RENDERER_ZOOM_MAX;
        }
        return target_h;
    }
    float target_w = RENDERER_VIRTUAL_W * base_ratio * g_r.zoom;
    if (target_w > RENDERER_VIRTUAL_W * RENDERER_ZOOM_MAX) {
        target_w = RENDERER_VIRTUAL_W * RENDERER_ZOOM_MAX;
    }
    return target_w;
}

static float wt_strip_scale_y(const CbzDecodedPage *p, float draw_w) {
    if (!p || p->total_width == 0U) return 1.0f;
    if (g_r.rotation_deg == 90) {
        return (draw_w / (float)p->total_width) / g_r.aspect_x_corr;
    }
    return (draw_w * g_r.aspect_x_corr) / (float)p->total_width;
}

static float compute_webtoon_scale_y(float *out_draw_w) {
    float target_w = wt_compute_draw_w();
    if (out_draw_w) *out_draw_w = target_w;
    if (!g_r.wt_cur.valid || g_r.wt_cur.decoded.total_width == 0U) return 1.0f;
    return wt_strip_scale_y(&g_r.wt_cur.decoded, target_w);
}

/* Promocao instantanea (zero salto, zero recarga de VRAM) de wt_next -> wt_cur! */
static void wt_promote_next_to_cur(float draw_w, float cur_sy) {
    if (!g_r.wt_cur.valid || !g_r.wt_next.valid) return;
    float overflow_scr = (g_r.webtoon_scroll_y - (float)g_r.wt_cur.decoded.total_height) * cur_sy;
    if (overflow_scr < 0.0f) overflow_scr = 0.0f;

    /* Libera APENAS wt_cur (preservando todas as fatias ja na VRAM de wt_next!) */
    wt_strip_clear(&g_r.wt_cur);
    g_r.wt_cur = g_r.wt_next;
    memset(&g_r.wt_next, 0, sizeof(g_r.wt_next));
    g_r.current_page = g_r.wt_cur.decoded.page_index;

    float new_sy = wt_strip_scale_y(&g_r.wt_cur.decoded, draw_w);
    g_r.webtoon_scroll_y = (new_sy > 0.001f) ? (overflow_scr / new_sy) : 0.0f;
    recompute_vram_usage();
    prefetch_schedule_neighbors();
}

static void clamp_webtoon_camera(void) {
    if (!g_r.wt_cur.valid) {
        g_r.webtoon_scroll_y = g_r.webtoon_max_scroll_y = 0.0f;
        return;
    }
    if (g_r.zoom < 0.6f) g_r.zoom = 0.6f;
    if (g_r.zoom > 3.5f) g_r.zoom = 3.5f;

    float draw_w = 0.0f;
    float cur_sy = compute_webtoon_scale_y(&draw_w);
    float cur_h  = (float)g_r.wt_cur.decoded.total_height;

    /* Scroll Infinito Real: se wt_next esta pronto (colado embaixo), deixa rolar
     * direto atraves da emenda e promove wt_next -> wt_cur sem nenhum salto! */
    int has_next_glued = (g_r.wt_next.valid &&
                          g_r.wt_next.decoded.page_index == g_r.current_page + 1U);

    if (has_next_glued) {
        if (g_r.webtoon_scroll_y >= cur_h) {
            wt_promote_next_to_cur(draw_w, cur_sy);
            cur_sy = compute_webtoon_scale_y(&draw_w);
            cur_h  = (float)g_r.wt_cur.decoded.total_height;
            has_next_glued = (g_r.wt_next.valid &&
                              g_r.wt_next.decoded.page_index == g_r.current_page + 1U);
        }
    }

    float view_len = (g_r.rotation_deg == 90) ? RENDERER_VIRTUAL_W : RENDERER_VIRTUAL_H;
    float max_scroll = cur_h - (view_len / cur_sy);
    if (max_scroll < 0.0f) max_scroll = 0.0f;
    g_r.webtoon_max_scroll_y = has_next_glued ? cur_h : max_scroll;

    if (g_r.webtoon_scroll_y < 0.0f) {
        g_r.webtoon_scroll_y   = 0.0f;
        g_r.webtoon_scroll_vel = 0.0f;
    } else if (!has_next_glued && g_r.webtoon_scroll_y > max_scroll) {
        g_r.webtoon_scroll_y   = max_scroll;
        g_r.webtoon_scroll_vel = 0.0f;
    }

    float max_trans = (g_r.rotation_deg == 90)
                    ? ((draw_w > RENDERER_VIRTUAL_H) ? ((draw_w - RENDERER_VIRTUAL_H) * 0.5f) : 0.0f)
                    : ((draw_w > RENDERER_VIRTUAL_W) ? ((draw_w - RENDERER_VIRTUAL_W) * 0.5f) : 0.0f);
    if (g_r.pan_x >  max_trans) g_r.pan_x =  max_trans;
    if (g_r.pan_x < -max_trans) g_r.pan_x = -max_trans;
}

/* ============================================================================
 * Inicializacao e Encerramento
 * ============================================================================ */
int renderer_init(void) {
    if (g_r.initialized) return 0;
    memset(&g_r, 0, sizeof(g_r));
    g_r.active_ring_slot = -1;
    g_r.zoom             = 1.0f;
    g_r.read_mode        = READ_MODE_LTR;
    g_r.fit_mode         = FIT_MODE_HEIGHT;
    g_r.dimmer_alpha     = 0.0f;

    /* 1 MB de vertex buffer (padrao estavel do Tiny3D no PS3 real -> 2 MB GCM IO) */
    tiny3d_Init(1024 * 1024);

    /* Pool VRAM do leitor sera alocado sob demanda ao abrir o 1o capitulo,
     * deixando o boot da Estante ultra-leve (< 7 MB de texturas)! */
    g_r.vram_pool = NULL;

    float real_aspect = 16.0f / 9.0f;
    if (Video_Resolution.width > 0 && Video_Resolution.height > 0) {
        real_aspect = (float)Video_Resolution.width / (float)Video_Resolution.height;
        tiny3d_UserViewport(
            1,
            0.0f,
            0.0f,
            (float)Video_Resolution.width  / RENDERER_VIRTUAL_W,
            (float)Video_Resolution.height / RENDERER_VIRTUAL_H,
            (float)Video_Resolution.width  / 1920.0f,
            (float)Video_Resolution.height / 1080.0f
        );
    }
    g_r.aspect_x_corr = real_aspect / (RENDERER_VIRTUAL_W / RENDERER_VIRTUAL_H);

    sys_mutex_attr_t mattr;
    sysMutexAttrInitialize(mattr);
    if (sysMutexCreate(&g_r.prefetch.mutex, &mattr) != 0) return -2;

    sys_cond_attr_t cattr;
    sysCondAttrInitialize(cattr);
    if (sysCondCreate(&g_r.prefetch.cond, g_r.prefetch.mutex, &cattr) != 0) {
        sysMutexDestroy(g_r.prefetch.mutex);
        return -3;
    }

    if (sysThreadCreate(
            &g_r.prefetch.thread_id,
            prefetch_thread_entry,
            NULL,
            PREFETCH_THREAD_PRIORITY,
            PREFETCH_THREAD_STACK_SIZE,
            THREAD_JOINABLE,
            "sentry_prefetch") != 0) {
        sysCondDestroy(g_r.prefetch.cond);
        sysMutexDestroy(g_r.prefetch.mutex);
        return -4;
    }

    g_r.prefetch.initialized = 1;
    g_r.initialized          = 1;
    return 0;
}

void renderer_shutdown(void) {
    if (!g_r.initialized) return;
    renderer_detach_archive();

    if (g_r.prefetch.initialized) {
        sysMutexLock(g_r.prefetch.mutex, 0);
        g_r.prefetch.shutdown_req = 1;
        sysCondSignal(g_r.prefetch.cond);
        sysMutexUnlock(g_r.prefetch.mutex);

        u64 exit_status = 0ULL;
        sysThreadJoin(g_r.prefetch.thread_id, &exit_status);
        if (g_r.prefetch.has_ready) {
            cbz_free_page(&g_r.prefetch.ready_page);
            g_r.prefetch.has_ready = 0;
        }
        sysCondDestroy(g_r.prefetch.cond);
        sysMutexDestroy(g_r.prefetch.mutex);
        g_r.prefetch.initialized = 0;
    }
    g_r.initialized = 0;
}

/* ============================================================================
 * Navegacao e Modos de Leitura
 * ============================================================================ */
void renderer_detach_archive(void) {
    prefetch_cancel_and_wait_idle();
    ring_clear_all();
    webtoon_clear_active();
    webtoon_clear_next_cache();

    g_r.archive          = NULL;
    g_r.current_page     = 0U;
    g_r.active_ring_slot = -1;
    g_r.rotation_deg     = 0;
    g_r.last_error       = CBZ_OK;
    renderer_reset_camera();
}

CbzResult renderer_attach_archive(CbzArchive *archive, uint32_t start_page, ReadMode mode) {
    renderer_detach_archive();
    if (!archive) return CBZ_ERR_INVALID_ARG;
    if (ensure_reader_vram_pool() != 0) return CBZ_ERR_OUT_OF_MEMORY;
    uint32_t total = cbz_get_page_count(archive);
    if (total == 0U) return CBZ_ERR_NO_IMAGES;
    if (start_page >= total) start_page = 0U;

    g_r.archive   = archive;
    g_r.read_mode = mode;
    uint32_t pool_bytes = g_r.vram_pool_bytes ? g_r.vram_pool_bytes : READER_VRAM_FALLBACK_BYTES;
    if (cbz_is_sent(archive) || cbz_get_dxt1_compress()) {
        g_r.ring_slot_stride = DXT1_PAGED_SLOT_STRIDE_BYTES;
        g_r.ring_slots = pool_bytes / DXT1_PAGED_SLOT_STRIDE_BYTES;
        if (g_r.ring_slots > RENDERER_DXT1_RING_SLOTS) g_r.ring_slots = RENDERER_DXT1_RING_SLOTS;

        g_r.wt_slot_stride = SENT_SLOT_STRIDE_BYTES;
        g_r.wt_slots = pool_bytes / SENT_SLOT_STRIDE_BYTES;
        if (g_r.wt_slots > WEBTOON_VRAM_MAX_SLOTS) g_r.wt_slots = WEBTOON_VRAM_MAX_SLOTS;
    } else {
        g_r.ring_slot_stride = PAGED_SLOT_STRIDE_BYTES;
        g_r.ring_slots = pool_bytes / PAGED_SLOT_STRIDE_BYTES;
        if (g_r.ring_slots > RENDERER_RING_SLOTS) g_r.ring_slots = RENDERER_RING_SLOTS;

        g_r.wt_slot_stride = WEBTOON_SLOT_STRIDE_BYTES;
        g_r.wt_slots = pool_bytes / WEBTOON_SLOT_STRIDE_BYTES;
        if (g_r.wt_slots > WEBTOON_VRAM_SLOTS) g_r.wt_slots = WEBTOON_VRAM_SLOTS;
    }
    return renderer_goto_page(start_page);
}

static CbzResult ensure_page_in_ring(uint32_t page_index, int *out_slot) {
    int slot = ring_find_page(page_index);
    if (slot >= 0) {
        if (out_slot) *out_slot = slot;
        return CBZ_OK;
    }

    CbzDecodedPage decoded;
    memset(&decoded, 0, sizeof(decoded));
    CbzResult res = cbz_load_page(g_r.archive, page_index, CBZ_LOAD_MODE_PAGED, &decoded);
    if (res != CBZ_OK) return res;

    slot = ring_store_decoded_paged(&decoded);
    if (slot < 0) {
        cbz_free_page(&decoded);
        return CBZ_ERR_OUT_OF_MEMORY;
    }
    if (out_slot) *out_slot = slot;
    return CBZ_OK;
}

CbzResult renderer_goto_page(uint32_t page_index) {
    if (!g_r.archive) return CBZ_ERR_INVALID_ARG;
    uint32_t total = cbz_get_page_count(g_r.archive);
    if (page_index >= total) return CBZ_ERR_OUT_OF_RANGE;

    prefetch_poll_handoff();
    g_r.current_page = page_index;
    g_r.last_error   = CBZ_OK;
    if (g_r.read_mode == READ_MODE_WEBTOON) {
        g_r.pan_y = 0.0f;
        g_r.webtoon_scroll_y = 0.0f;
        g_r.webtoon_scroll_vel = 0.0f;
    } else {
        renderer_reset_camera();
    }

    if (g_r.read_mode == READ_MODE_DOUBLE_PAGE) {
        webtoon_clear_active();
        int slot1 = -1;
        CbzResult r1 = ensure_page_in_ring(page_index, &slot1);
        if (r1 != CBZ_OK) {
            g_r.last_error = r1;
            return r1;
        }
        g_r.active_ring_slot = slot1;
        if (page_index + 1U < total) ensure_page_in_ring(page_index + 1U, NULL);
        clamp_paged_camera();
        prefetch_schedule_neighbors();
        return CBZ_OK;
    }

    int hit_slot = ring_find_page(page_index);
    if (hit_slot >= 0 && g_r.read_mode != READ_MODE_WEBTOON) {
        webtoon_clear_active();
        g_r.active_ring_slot = hit_slot;
        clamp_paged_camera();
        prefetch_schedule_neighbors();
        return CBZ_OK;
    }

    if (g_r.wt_next.valid && g_r.wt_next.decoded.page_index == page_index) {
        int force_wt = (g_r.read_mode == READ_MODE_WEBTOON);
        if (!force_wt && g_r.wt_next.decoded.layout == CBZ_LAYOUT_PAGED && g_r.wt_next.decoded.slice_count == 1U) {
            CbzDecodedPage ready = g_r.wt_next.decoded;
            memset(&g_r.wt_next.decoded, 0, sizeof(ready));
            webtoon_clear_active();
            int slot = ring_store_decoded_paged(&ready);
            if (slot < 0) { cbz_free_page(&ready); g_r.last_error = CBZ_ERR_OUT_OF_MEMORY; return g_r.last_error; }
            g_r.active_ring_slot = slot;
            clamp_paged_camera();
        } else {
            ring_clear_all();
            wt_strip_clear(&g_r.wt_cur);
            g_r.wt_cur = g_r.wt_next;
            memset(&g_r.wt_next, 0, sizeof(g_r.wt_next));
            g_r.active_ring_slot   = -1;
            g_r.webtoon_scroll_y   = 0.0f;
            g_r.webtoon_scroll_vel = 0.0f;
            wt_strip_upload_slice(&g_r.wt_cur, 0U);
            if (g_r.wt_cur.decoded.slice_count > 1U) wt_strip_upload_slice(&g_r.wt_cur, 1U);
            recompute_vram_usage();
            clamp_webtoon_camera();
        }
        prefetch_schedule_neighbors();
        return CBZ_OK;
    }

    CbzDecodedPage decoded;
    memset(&decoded, 0, sizeof(decoded));
    CbzResult res = cbz_load_page(g_r.archive, page_index, load_mode_for_read_mode(g_r.read_mode), &decoded);
    if (res != CBZ_OK) {
        g_r.last_error = res;
        return res;
    }

    if (g_r.read_mode != READ_MODE_WEBTOON && decoded.layout == CBZ_LAYOUT_PAGED && decoded.slice_count == 1U) {
        webtoon_clear_active();
        int slot = ring_store_decoded_paged(&decoded);
        if (slot < 0) {
            cbz_free_page(&decoded);
            g_r.last_error = CBZ_ERR_OUT_OF_MEMORY;
            return g_r.last_error;
        }
        g_r.active_ring_slot = slot;
        clamp_paged_camera();
    } else {
        ring_clear_all();
        if (webtoon_activate_decoded(&decoded) != 0) {
            g_r.last_error = CBZ_ERR_OUT_OF_MEMORY;
            return g_r.last_error;
        }
        clamp_webtoon_camera();
    }

    prefetch_schedule_neighbors();
    return CBZ_OK;
}

CbzResult renderer_step_page(int step) {
    if (!g_r.archive || step == 0) return CBZ_OK;
    uint32_t total = cbz_get_page_count(g_r.archive);
    if (total == 0U) return CBZ_ERR_NO_IMAGES;

    int mult = (g_r.read_mode == READ_MODE_DOUBLE_PAGE) ? 2 : 1;
    int64_t next = (int64_t)g_r.current_page + ((int64_t)step * (int64_t)mult);
    if (next < 0) next = 0;
    if (next >= (int64_t)total) next = (int64_t)(total - 1U);
    if ((uint32_t)next == g_r.current_page) return CBZ_OK;
    return renderer_goto_page((uint32_t)next);
}

CbzResult renderer_set_read_mode(ReadMode mode) {
    g_r.read_mode = mode;
    if (!g_r.archive) return CBZ_OK;
    uint32_t cur = g_r.current_page;
    prefetch_cancel_and_wait_idle();
    ring_clear_all();
    webtoon_clear_active();
    webtoon_clear_next_cache();
    return renderer_goto_page(cur);
}

CbzResult renderer_cycle_read_mode(void) {
    return renderer_set_read_mode((ReadMode)(((int)g_r.read_mode + 1) % 4));
}

void renderer_toggle_fit_mode(void) {
    g_r.fit_mode = (g_r.fit_mode == FIT_MODE_HEIGHT) ? FIT_MODE_WIDTH : FIT_MODE_HEIGHT;
    g_r.pan_x = g_r.pan_y = 0.0f;
    if (g_r.wt_cur.valid) clamp_webtoon_camera();
    else clamp_paged_camera();
}

void renderer_cycle_rotation(void) {
    g_r.rotation_deg = (g_r.rotation_deg == 0) ? 90 : 0;
    g_r.pan_x = g_r.pan_y = 0.0f;
    if (g_r.wt_cur.valid) clamp_webtoon_camera();
    else clamp_paged_camera();
}

int renderer_get_rotation(void) {
    return g_r.rotation_deg;
}

void renderer_set_dimmer(float alpha) {
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 0.75f) alpha = 0.75f;
    g_r.dimmer_alpha = alpha;
}

float renderer_get_dimmer(void) {
    return g_r.dimmer_alpha;
}

void renderer_reset_camera(void) {
    g_r.zoom = 1.0f;
    g_r.pan_x = g_r.pan_y = 0.0f;
    g_r.webtoon_scroll_y = g_r.webtoon_scroll_vel = 0.0f;
}

void renderer_update_camera(float pan_x, float pan_y, float zoom_in, float dt) {
    if (dt <= 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;
    if (fabsf(zoom_in) > 0.001f) g_r.zoom += zoom_in * (1.65f * g_r.zoom) * dt;

    if (g_r.wt_cur.valid) {
        float scale_y = compute_webtoon_scale_y(NULL);
        float max_spd = 1550.0f / (scale_y > 0.25f ? scale_y : 0.25f);
        float target_v = pan_y * max_spd;
        float sm = 16.0f * dt;
        if (sm > 1.0f) sm = 1.0f;
        g_r.webtoon_scroll_vel += (target_v - g_r.webtoon_scroll_vel) * sm;
        if (fabsf(pan_y) < 0.001f && fabsf(g_r.webtoon_scroll_vel) < 2.0f) g_r.webtoon_scroll_vel = 0.0f;
        g_r.webtoon_scroll_y += g_r.webtoon_scroll_vel * dt;
        if (fabsf(pan_x) > 0.001f) g_r.pan_x -= pan_x * 460.0f * dt;
        clamp_webtoon_camera();
    } else if (g_r.active_ring_slot >= 0) {
        if (g_r.zoom > 1.001f || g_r.fit_mode == FIT_MODE_WIDTH) {
            float spd = 380.0f * g_r.zoom;
            g_r.pan_x -= pan_x * spd * dt;
            g_r.pan_y -= pan_y * spd * dt;
        }
        clamp_paged_camera();
    }
}

/* ============================================================================
 * Primitivas 2D Tiny3D com Z Explicito
 * ============================================================================ */
static void renderer_draw_vram_tex_rot_z(
    uint32_t       rsx_offset,
    uint32_t       tex_w,
    uint32_t       tex_h,
    uint32_t       tex_stride,
    float          x,
    float          y,
    float          w,
    float          h,
    float          z,
    int            rot_deg,
    CbzPixelFormat pix_fmt
) {
    if (tex_w == 0U || tex_h == 0U) return;
    static const float uv[4][4][2] = {
        { {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f} }, /* 0 */
        { {0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f} }, /* 90 */
        { {1.0f, 1.0f}, {0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f} }, /* 180 */
        { {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, {0.0f, 0.0f} }  /* 270 */
    };
    int ri = (rot_deg / 90) & 3;
    text_format tfmt = (pix_fmt == CBZ_PIXEL_FMT_DXT1) ? TINY3D_TEX_FORMAT_DXT1 : TINY3D_TEX_FORMAT_A8R8G8B8;
    tiny3d_SetTextureWrap(0, rsx_offset, tex_w, tex_h, tex_stride,
                          tfmt, TEXTWRAP_CLAMP, TEXTWRAP_CLAMP, 1);
    tiny3d_SetPolygon(TINY3D_QUADS);
        tiny3d_VertexPos(x,     y,     z); tiny3d_VertexColor(0xFFFFFFFF); tiny3d_VertexTexture(uv[ri][0][0], uv[ri][0][1]);
        tiny3d_VertexPos(x + w, y,     z); tiny3d_VertexColor(0xFFFFFFFF); tiny3d_VertexTexture(uv[ri][1][0], uv[ri][1][1]);
        tiny3d_VertexPos(x + w, y + h, z); tiny3d_VertexColor(0xFFFFFFFF); tiny3d_VertexTexture(uv[ri][2][0], uv[ri][2][1]);
        tiny3d_VertexPos(x,     y + h, z); tiny3d_VertexColor(0xFFFFFFFF); tiny3d_VertexTexture(uv[ri][3][0], uv[ri][3][1]);
    tiny3d_End();
}

void renderer_draw_vram_tex_z(
    uint32_t rsx_offset,
    uint32_t tex_w,
    uint32_t tex_h,
    uint32_t tex_stride,
    float    x,
    float    y,
    float    w,
    float    h,
    float    z
) {
    renderer_draw_vram_tex_rot_z(rsx_offset, tex_w, tex_h, tex_stride, x, y, w, h, z, 0, CBZ_PIXEL_FMT_RSX_ARGB8888);
}

void renderer_draw_rect_z(float x, float y, float w, float h, float z, uint32_t color_rgba) {
    tiny3d_SetPolygon(TINY3D_QUADS);
        tiny3d_VertexPos(x,     y,     z); tiny3d_VertexColor(color_rgba);
        tiny3d_VertexPos(x + w, y,     z); tiny3d_VertexColor(color_rgba);
        tiny3d_VertexPos(x + w, y + h, z); tiny3d_VertexColor(color_rgba);
        tiny3d_VertexPos(x,     y + h, z); tiny3d_VertexColor(color_rgba);
    tiny3d_End();
}

void renderer_draw_border_z(float x, float y, float w, float h, float t, float z, uint32_t color_rgba) {
    renderer_draw_rect_z(x,         y,         w, t, z, color_rgba);
    renderer_draw_rect_z(x,         y + h - t, w, t, z, color_rgba);
    renderer_draw_rect_z(x,         y,         t, h, z, color_rgba);
    renderer_draw_rect_z(x + w - t, y,         t, h, z, color_rgba);
}

static void wt_strip_manage_vram(WebtoonStrip *st, float strip_top_y, float sy, int release_only) {
    if (!st || !st->valid || !st->vram_slices) return;
    const float view_len = (g_r.rotation_deg == 90) ? RENDERER_VIRTUAL_W : RENDERER_VIRTUAL_H;
    const float keep_top = -640.0f;
    const float keep_bot = view_len + 860.0f;

    for (uint32_t i = 0U; i < st->decoded.slice_count; ++i) {
        const CbzImageSlice *s = &st->decoded.slices[i];
        float s_top = strip_top_y + ((float)s->y_offset * sy);
        float s_bot = s_top + ((float)s->height * sy);
        int want = (s_bot >= keep_top && s_top <= keep_bot);
        if (release_only) {
            if (!want && st->vram_slices[i].loaded) {
                wt_strip_release_slice(st, i);
            }
        } else {
            if (want && !st->vram_slices[i].loaded) {
                wt_strip_upload_slice(st, i);
            }
        }
    }
}

static void wt_strip_draw_visible(const WebtoonStrip *st, float draw_x, float draw_w, float strip_top_y, float sy) {
    if (!st || !st->valid || !st->vram_slices) return;
    float view_len = (g_r.rotation_deg == 90) ? RENDERER_VIRTUAL_W : RENDERER_VIRTUAL_H;
    for (uint32_t i = 0U; i < st->decoded.slice_count; ++i) {
        const CbzImageSlice *s  = &st->decoded.slices[i];
        const VramTexture   *vt = &st->vram_slices[i];
        if (!vt->loaded) continue;
        float s_top = strip_top_y + ((float)s->y_offset * sy);
        float s_h   = (float)s->height * sy;
        if (s_top + s_h < -2.0f || s_top > view_len + 2.0f) continue;
        if (g_r.rotation_deg == 90) {
            float rx = RENDERER_VIRTUAL_W - (s_top + s_h);
            float ry = ((RENDERER_VIRTUAL_H - draw_w) * 0.5f) + g_r.pan_x;
            renderer_draw_vram_tex_rot_z(vt->rsx_offset, vt->width, vt->height, vt->stride,
                                         rx, ry, s_h, draw_w, Z_COVER, 90, vt->pix_fmt);
        } else {
            renderer_draw_vram_tex_rot_z(vt->rsx_offset, vt->width, vt->height, vt->stride,
                                         draw_x, s_top, draw_w, s_h, Z_COVER, 0, vt->pix_fmt);
        }
    }
}

static void draw_webtoon_streaming(void) {
    if (!g_r.wt_cur.valid || g_r.wt_cur.decoded.slice_count == 0U) return;
    g_r.wt_last_active_frame = g_r.frame_seq;

    float draw_w = 0.0f;
    float cur_sy = compute_webtoon_scale_y(&draw_w);
    float draw_x = ((RENDERER_VIRTUAL_W - draw_w) * 0.5f) + g_r.pan_x;
    float view_len = (g_r.rotation_deg == 90) ? RENDERER_VIRTUAL_W : RENDERER_VIRTUAL_H;

    float cur_top_y = -g_r.webtoon_scroll_y * cur_sy;
    float cur_bot_y = cur_top_y + ((float)g_r.wt_cur.decoded.total_height * cur_sy);

    int has_next = (g_r.wt_next.valid &&
                    g_r.wt_next.decoded.page_index == g_r.current_page + 1U);
    float next_sy = has_next ? wt_strip_scale_y(&g_r.wt_next.decoded, draw_w) : cur_sy;

    /* 1. Libera primeiro fatias fora da janela de lookahead (abre espaco nos 6 slots VRAM) */
    wt_strip_manage_vram(&g_r.wt_cur, cur_top_y, cur_sy, 1);
    if (has_next) wt_strip_manage_vram(&g_r.wt_next, cur_bot_y, next_sy, 1);

    /* 2. Sobe apenas fatias visiveis e proximas da emenda */
    wt_strip_manage_vram(&g_r.wt_cur, cur_top_y, cur_sy, 0);
    if (has_next) wt_strip_manage_vram(&g_r.wt_next, cur_bot_y, next_sy, 0);
    recompute_vram_usage();

    /* 3. Desenha faixa atual + proxima faixa colada pixel a pixel (Scroll Infinito Real!) */
    wt_strip_draw_visible(&g_r.wt_cur, draw_x, draw_w, cur_top_y, cur_sy);
    if (has_next && cur_bot_y < view_len + 2.0f) {
        wt_strip_draw_visible(&g_r.wt_next, draw_x, draw_w, cur_bot_y, next_sy);
    }
}

static void draw_double_page_spread(void) {
    if (g_r.active_ring_slot < 0 || !g_r.ring[g_r.active_ring_slot].valid) return;
    g_r.ring[g_r.active_ring_slot].last_used_frame = g_r.frame_seq;
    const RingPageSlot *s1 = &g_r.ring[g_r.active_ring_slot];
    int slot2 = ring_find_page(g_r.current_page + 1U);
    if (slot2 >= 0 && g_r.ring[slot2].valid) g_r.ring[slot2].last_used_frame = g_r.frame_seq;
    const RingPageSlot *s2 = (slot2 >= 0 && g_r.ring[slot2].valid) ? &g_r.ring[slot2] : NULL;

    if (!s2 || s1->total_width > s1->total_height) {
        float bw = 0.0f, bh = 0.0f;
        compute_paged_base_rect(s1->total_width, s1->total_height, &bw, &bh);
        float dw = bw * g_r.zoom, dh = bh * g_r.zoom;
        float dx = ((RENDERER_VIRTUAL_W - dw) * 0.5f) + g_r.pan_x;
        float dy = ((RENDERER_VIRTUAL_H - dh) * 0.5f) + g_r.pan_y;
        renderer_draw_vram_tex_z(s1->tex.rsx_offset, s1->tex.width, s1->tex.height, s1->tex.stride,
                                 dx, dy, dw, dh, Z_COVER);
        return;
    }

    float half_w = RENDERER_VIRTUAL_W * 0.5f;
    float w1 = ((float)s1->total_width / g_r.aspect_x_corr) * (RENDERER_VIRTUAL_H / (float)s1->total_height);
    float w2 = ((float)s2->total_width / g_r.aspect_x_corr) * (RENDERER_VIRTUAL_H / (float)s2->total_height);
    float scale = 1.0f;
    if (w1 > half_w) scale = half_w / w1;
    if (w2 * scale > half_w) scale = half_w / w2;

    float dw1 = w1 * scale * g_r.zoom, dh1 = RENDERER_VIRTUAL_H * scale * g_r.zoom;
    float dw2 = w2 * scale * g_r.zoom, dh2 = RENDERER_VIRTUAL_H * scale * g_r.zoom;
    float cx  = (RENDERER_VIRTUAL_W * 0.5f) + g_r.pan_x;
    float cy  = (RENDERER_VIRTUAL_H * 0.5f) + g_r.pan_y;

    renderer_draw_vram_tex_z(s1->tex.rsx_offset, s1->tex.width, s1->tex.height, s1->tex.stride,
                             cx - dw1, cy - (dh1 * 0.5f), dw1, dh1, Z_COVER);
    renderer_draw_vram_tex_z(s2->tex.rsx_offset, s2->tex.width, s2->tex.height, s2->tex.stride,
                             cx, cy - (dh2 * 0.5f), dw2, dh2, Z_COVER);
}

void renderer_begin_frame(uint32_t clear_color_argb) {
    g_r.frame_seq++;
    prefetch_poll_handoff();

    tiny3d_Clear(clear_color_argb, TINY3D_CLEAR_ALL);
    tiny3d_AlphaTest(1, 0x01, TINY3D_ALPHA_FUNC_GEQUAL);
    tiny3d_BlendFunc(
        1,
        TINY3D_BLEND_FUNC_SRC_RGB_SRC_ALPHA | TINY3D_BLEND_FUNC_SRC_ALPHA_SRC_ALPHA,
        TINY3D_BLEND_FUNC_DST_RGB_ONE_MINUS_SRC_ALPHA | TINY3D_BLEND_FUNC_DST_ALPHA_ZERO,
        TINY3D_BLEND_RGB_FUNC_ADD | TINY3D_BLEND_ALPHA_FUNC_ADD
    );
    tiny3d_Project2D();
    tiny3d_SetMatrixModelView(NULL);
}

void renderer_draw_current_page(void) {
    if (!g_r.archive) return;

    if (g_r.wt_cur.valid) {
        draw_webtoon_streaming();
    } else if (g_r.read_mode == READ_MODE_DOUBLE_PAGE) {
        draw_double_page_spread();
    } else if (g_r.active_ring_slot >= 0 && g_r.ring[g_r.active_ring_slot].valid) {
        g_r.ring[g_r.active_ring_slot].last_used_frame = g_r.frame_seq;
        const RingPageSlot *slot = &g_r.ring[g_r.active_ring_slot];
        float bw = 0.0f, bh = 0.0f;
        compute_paged_base_rect(slot->total_width, slot->total_height, &bw, &bh);
        float dw = bw * g_r.zoom, dh = bh * g_r.zoom;
        float dx = ((RENDERER_VIRTUAL_W - dw) * 0.5f) + g_r.pan_x;
        float dy = ((RENDERER_VIRTUAL_H - dh) * 0.5f) + g_r.pan_y;
        renderer_draw_vram_tex_rot_z(slot->tex.rsx_offset, slot->tex.width, slot->tex.height, slot->tex.stride,
                                     dx, dy, dw, dh, Z_COVER, g_r.rotation_deg, slot->tex.pix_fmt);
    }

    if (g_r.dimmer_alpha > 0.01f) {
        uint8_t a = (uint8_t)(g_r.dimmer_alpha * 255.0f);
        renderer_draw_rect_z(0.0f, 0.0f, RENDERER_VIRTUAL_W, RENDERER_VIRTUAL_H, Z_BADGE, (uint32_t)a);
    }
}

void renderer_end_frame(void) {
    tiny3d_Flip();
    /* No PS3 real, tiny3d_Flip() retorna logo apos enfileirar o flip na FIFO
     * e zera o ponteiro do vertex buffer antes da RSX concluir o frame atual.
     * Aguardar gcmGetFlipStatus() == 0 (sem resetar o status) garante que a RSX
     * ja terminou de ler os vertices deste frame antes do proximo tiny3d_Clear(). */
    int spins = 250; /* max ~50 ms */
    while (gcmGetFlipStatus() > 0 && spins-- > 0) {
        usleep(200);
    }
}

void renderer_get_status(RendererStatus *out_status) {
    if (!out_status) return;
    memset(out_status, 0, sizeof(*out_status));
    out_status->archive_loaded       = (g_r.archive != NULL);
    out_status->current_page         = g_r.current_page;
    out_status->total_pages          = g_r.archive ? cbz_get_page_count(g_r.archive) : 0U;
    out_status->read_mode            = g_r.read_mode;
    out_status->fit_mode             = g_r.fit_mode;
    out_status->rotation             = g_r.rotation_deg;
    out_status->zoom                 = g_r.zoom;
    out_status->dimmer_alpha         = g_r.dimmer_alpha;
    out_status->webtoon_scroll_y     = g_r.webtoon_scroll_y;
    out_status->webtoon_max_scroll_y = g_r.webtoon_max_scroll_y;
    out_status->vram_used_bytes      = g_r.vram_used_bytes;
    out_status->last_error           = g_r.last_error;

    if (g_r.wt_cur.valid) {
        out_status->current_layout        = CBZ_LAYOUT_WEBTOON;
        out_status->active_slices_in_vram = g_r.wt_vram_loaded_count;
        out_status->total_slices_in_page  = g_r.wt_cur.decoded.slice_count;
    } else {
        out_status->current_layout        = CBZ_LAYOUT_PAGED;
        out_status->active_slices_in_vram = (g_r.active_ring_slot >= 0) ? 1U : 0U;
        out_status->total_slices_in_page  = 1U;
    }

    if (g_r.prefetch.initialized) {
        sysMutexLock(g_r.prefetch.mutex, 0);
        out_status->prefetch_busy = g_r.prefetch.busy || g_r.prefetch.has_job;
        sysMutexUnlock(g_r.prefetch.mutex);
    }
}
