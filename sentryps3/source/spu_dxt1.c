#include "spu_dxt1.h"

#include <malloc.h>
#include <string.h>

#if defined(__lv2ppu__) || defined(PS3_BIG_ENDIAN)
#define SPU_DXT1_PLATFORM_PS3 1
#include <lv2/spu.h>
#include <sys/spu.h>
#include <sys/mutex.h>
#include "dxt1_spu_bin.h"
#else
#define SPU_DXT1_PLATFORM_PS3 0
#endif

typedef struct __attribute__((aligned(128))) {
    uint64_t src_ea;
    uint64_t dst_ea;
    uint32_t src_stride;
    uint32_t dst_stride;
    uint32_t width;
    uint32_t height;
    uint32_t by_start;
    uint32_t by_end;
    uint32_t pad[4];
} Dxt1SpuJob;

static volatile int g_spu_dxt1_ready = 0;

#if SPU_DXT1_PLATFORM_PS3
static sysSpuImage  g_dxt1_img;
static int          g_dxt1_img_ok = 0;
static sys_mutex_t  g_dxt1_mtx;
static int          g_dxt1_mtx_ok = 0;
#endif

void spu_dxt1_init(void) {
#if SPU_DXT1_PLATFORM_PS3
    if (!g_dxt1_mtx_ok) {
        sys_mutex_attr_t attr;
        sysMutexAttrInitialize(attr);
        if (sysMutexCreate(&g_dxt1_mtx, &attr) == 0) {
            g_dxt1_mtx_ok = 1;
        }
    }
    /* Garante que o runtime SPU esteja inicializado (pode retornar !=0 se ja iniciado) */
    (void)sysSpuInitialize(6, 0);
    if (!g_dxt1_img_ok) {
        if (sysSpuImageImport(&g_dxt1_img, dxt1_spu_bin, SPU_IMAGE_TYPE_USER) == 0) {
            g_dxt1_img_ok = 1;
            g_spu_dxt1_ready = g_dxt1_mtx_ok ? 1 : 0;
        }
    }
#else
    g_spu_dxt1_ready = 0;
#endif
}

void spu_dxt1_shutdown(void) {
#if SPU_DXT1_PLATFORM_PS3
    g_spu_dxt1_ready = 0;
    if (g_dxt1_mtx_ok) sysMutexLock(g_dxt1_mtx, 0);
    if (g_dxt1_img_ok) {
        sysSpuImageClose(&g_dxt1_img);
        g_dxt1_img_ok = 0;
    }
    if (g_dxt1_mtx_ok) {
        sysMutexUnlock(g_dxt1_mtx);
        sysMutexDestroy(g_dxt1_mtx);
        g_dxt1_mtx_ok = 0;
    }
#else
    g_spu_dxt1_ready = 0;
#endif
}

int spu_dxt1_is_spu_active(void) {
    return g_spu_dxt1_ready;
}

#if SPU_DXT1_PLATFORM_PS3
static int spu_dxt1_run_spus(
    const uint8_t *src_argb,
    uint32_t       src_stride,
    uint32_t       w,
    uint32_t       h,
    uint8_t       *dst_dxt1,
    uint32_t       dst_stride
) {
    if (!g_spu_dxt1_ready || !g_dxt1_img_ok || !g_dxt1_mtx_ok) return -1;
    if (w > 2048U) return -1;
    if (((uintptr_t)src_argb & 15U) != 0U || (src_stride & 15U) != 0U ||
        ((uintptr_t)dst_dxt1 & 15U) != 0U || (dst_stride & 15U) != 0U) {
        return -1;
    }

    uint32_t bh = (h + 3U) >> 2;
    if (bh < 16U) return -1;

    if (sysMutexLock(g_dxt1_mtx, 0) != 0) return -1;

    const u32 n_spus = (bh >= 32U) ? 4U : 2U;
    Dxt1SpuJob *jobs = (Dxt1SpuJob *)memalign(128U, sizeof(Dxt1SpuJob) * n_spus);
    if (!jobs) {
        sysMutexUnlock(g_dxt1_mtx);
        return -1;
    }

    int ok = -1;
    for (u32 try_spus = n_spus; try_spus >= 2U; try_spus >>= 1) {
        for (u32 t = 0U; t < try_spus; ++t) {
            memset(&jobs[t], 0, sizeof(Dxt1SpuJob));
            jobs[t].src_ea     = (uint64_t)(uintptr_t)src_argb;
            jobs[t].dst_ea     = (uint64_t)(uintptr_t)dst_dxt1;
            jobs[t].src_stride = src_stride;
            jobs[t].dst_stride = dst_stride;
            jobs[t].width      = w;
            jobs[t].height     = h;
            jobs[t].by_start   = (bh * t) / try_spus;
            jobs[t].by_end     = (bh * (t + 1U)) / try_spus;
        }

        sys_spu_group_t grp = 0;
        sysSpuThreadGroupAttribute gattr;
        sysSpuThreadGroupAttributeInitialize(gattr);
        sysSpuThreadGroupAttributeName(gattr, "sentry_dxt1");

        if (sysSpuThreadGroupCreate(&grp, try_spus, 100, &gattr) == 0) {
            int threads_ok = 1;
            for (u32 t = 0U; t < try_spus; ++t) {
                sys_spu_thread_t thr = 0;
                sysSpuThreadAttribute tattr;
                sysSpuThreadArgument  targ;
                sysSpuThreadAttributeInitialize(tattr);
                sysSpuThreadAttributeName(tattr, "dxt1_w");
                sysSpuThreadArgumentInitialize(targ);
                targ.arg0 = (u64)(uintptr_t)&jobs[t];
                if (sysSpuThreadInitialize(&thr, grp, t, &g_dxt1_img, &tattr, &targ) != 0) {
                    threads_ok = 0;
                    break;
                }
            }
            if (threads_ok && sysSpuThreadGroupStart(grp) == 0) {
                u32 cause = 0U, status = 0U;
                if (sysSpuThreadGroupJoin(grp, &cause, &status) == 0) {
                    ok = 0;
                }
            }
            sysSpuThreadGroupDestroy(grp);
        }
        if (ok == 0) break;
    }

    free(jobs);
    if (ok != 0) {
        /* Se o HEN/CFW recusar SPU threads, desativa para nao tentar todo frame */
        g_spu_dxt1_ready = 0;
    }
    sysMutexUnlock(g_dxt1_mtx);
    return ok;
}
#endif

static inline uint16_t pack_rgb565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static inline void dxt1_encode_block_argb(const uint32_t blk_px[16], uint8_t *out8) {
    uint32_t min_r = 255U, min_g = 255U, min_b = 255U;
    uint32_t max_r = 0U,   max_g = 0U,   max_b = 0U;

    for (int i = 0; i < 16; ++i) {
        uint32_t px = blk_px[i];
        uint32_t r = (px >> 16) & 0xFFU;
        uint32_t g = (px >> 8)  & 0xFFU;
        uint32_t b = px & 0xFFU;
        if (r < min_r) min_r = r;
        if (g < min_g) min_g = g;
        if (b < min_b) min_b = b;
        if (r > max_r) max_r = r;
        if (g > max_g) max_g = g;
        if (b > max_b) max_b = b;
    }

    /* Inset de ~1/16 da caixa delimitadora reduz outliers e melhora gradientes */
    uint32_t ins_r = (max_r - min_r) >> 4;
    uint32_t ins_g = (max_g - min_g) >> 4;
    uint32_t ins_b = (max_b - min_b) >> 4;
    min_r += ins_r; max_r -= ins_r;
    min_g += ins_g; max_g -= ins_g;
    min_b += ins_b; max_b -= ins_b;

    uint16_t c0 = pack_rgb565(max_r, max_g, max_b);
    uint16_t c1 = pack_rgb565(min_r, min_g, min_b);

    if (c0 < c1) {
        uint16_t tmp = c0; c0 = c1; c1 = tmp;
    }

    /* Grava c0 e c1 em Little-Endian (formato nativo DXT1 na RSX) */
    out8[0] = (uint8_t)(c0 & 0xFFU);
    out8[1] = (uint8_t)((c0 >> 8) & 0xFFU);
    out8[2] = (uint8_t)(c1 & 0xFFU);
    out8[3] = (uint8_t)((c1 >> 8) & 0xFFU);

    if (c0 == c1) {
        out8[4] = 0U; out8[5] = 0U; out8[6] = 0U; out8[7] = 0U;
        return;
    }

    /* Reconstroi paleta de 4 cores em 8-bit para escolher o melhor indice (2 bits/pixel) */
    int32_t r0 = (int32_t)(((c0 >> 11) & 0x1FU) * 255 / 31);
    int32_t g0 = (int32_t)(((c0 >> 5)  & 0x3FU) * 255 / 63);
    int32_t b0 = (int32_t)((c0 & 0x1FU) * 255 / 31);

    int32_t r1 = (int32_t)(((c1 >> 11) & 0x1FU) * 255 / 31);
    int32_t g1 = (int32_t)(((c1 >> 5)  & 0x3FU) * 255 / 63);
    int32_t b1 = (int32_t)((c1 & 0x1FU) * 255 / 31);

    int32_t pal_r[4] = { r0, r1, (2 * r0 + r1) / 3, (r0 + 2 * r1) / 3 };
    int32_t pal_g[4] = { g0, g1, (2 * g0 + g1) / 3, (g0 + 2 * g1) / 3 };
    int32_t pal_b[4] = { b0, b1, (2 * b0 + b1) / 3, (b0 + 2 * b1) / 3 };

    uint32_t mask = 0U;
    for (int i = 0; i < 16; ++i) {
        uint32_t px = blk_px[i];
        int32_t pr = (int32_t)((px >> 16) & 0xFFU);
        int32_t pg = (int32_t)((px >> 8)  & 0xFFU);
        int32_t pb = (int32_t)(px & 0xFFU);

        uint32_t best_idx = 0U;
        int32_t  best_err = 0x7FFFFFFF;
        for (uint32_t k = 0U; k < 4U; ++k) {
            int32_t dr = pr - pal_r[k];
            int32_t dg = pg - pal_g[k];
            int32_t db = pb - pal_b[k];
            int32_t err = dr * dr + dg * dg + db * db;
            if (err < best_err) {
                best_err = err;
                best_idx = k;
            }
        }
        mask |= (best_idx << (i * 2));
    }

    out8[4] = (uint8_t)(mask & 0xFFU);
    out8[5] = (uint8_t)((mask >> 8) & 0xFFU);
    out8[6] = (uint8_t)((mask >> 16) & 0xFFU);
    out8[7] = (uint8_t)((mask >> 24) & 0xFFU);
}

void spu_dxt1_compress_argb(
    const uint8_t *src_argb,
    uint32_t       src_stride,
    uint32_t       w,
    uint32_t       h,
    uint8_t       *dst_dxt1,
    uint32_t       dst_stride
) {
    if (!src_argb || !dst_dxt1 || w == 0U || h == 0U) return;

#if SPU_DXT1_PLATFORM_PS3
    if (g_spu_dxt1_ready && spu_dxt1_run_spus(src_argb, src_stride, w, h, dst_dxt1, dst_stride) == 0) {
        return;
    }
#endif

    uint32_t bw = (w + 3U) >> 2;
    uint32_t bh = (h + 3U) >> 2;

    for (uint32_t by = 0U; by < bh; ++by) {
        uint8_t *dst_row = dst_dxt1 + ((size_t)by * (size_t)dst_stride);
        uint32_t y0 = by << 2;
        uint32_t y1 = (y0 + 1U < h) ? (y0 + 1U) : (h - 1U);
        uint32_t y2 = (y0 + 2U < h) ? (y0 + 2U) : (h - 1U);
        uint32_t y3 = (y0 + 3U < h) ? (y0 + 3U) : (h - 1U);

        const uint32_t *r0 = (const uint32_t *)(src_argb + (size_t)y0 * (size_t)src_stride);
        const uint32_t *r1 = (const uint32_t *)(src_argb + (size_t)y1 * (size_t)src_stride);
        const uint32_t *r2 = (const uint32_t *)(src_argb + (size_t)y2 * (size_t)src_stride);
        const uint32_t *r3 = (const uint32_t *)(src_argb + (size_t)y3 * (size_t)src_stride);

        for (uint32_t bx = 0U; bx < bw; ++bx) {
            uint32_t x0 = bx << 2;
            uint32_t x1 = (x0 + 1U < w) ? (x0 + 1U) : (w - 1U);
            uint32_t x2 = (x0 + 2U < w) ? (x0 + 2U) : (w - 1U);
            uint32_t x3 = (x0 + 3U < w) ? (x0 + 3U) : (w - 1U);

            uint32_t blk[16];
            blk[0]  = r0[x0]; blk[1]  = r0[x1]; blk[2]  = r0[x2]; blk[3]  = r0[x3];
            blk[4]  = r1[x0]; blk[5]  = r1[x1]; blk[6]  = r1[x2]; blk[7]  = r1[x3];
            blk[8]  = r2[x0]; blk[9]  = r2[x1]; blk[10] = r2[x2]; blk[11] = r2[x3];
            blk[12] = r3[x0]; blk[13] = r3[x1]; blk[14] = r3[x2]; blk[15] = r3[x3];

            dxt1_encode_block_argb(blk, dst_row + ((size_t)bx * 8U));
        }
    }
}
