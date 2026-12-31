#include <stddef.h>
#include <stdint.h>
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <dma/spu_dma.h>
#include <sys/spu_thread.h>

#define MAX_SPU_ROW_BYTES (2048U * 4U)
#define MAX_SPU_OUT_BYTES (512U * 8U)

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

static Dxt1SpuJob g_job __attribute__((aligned(128)));
/* Double-buffer de entrada (2 x 4 linhas x 8 KB = 64 KB) e saida (2 x 4 KB = 8 KB) */
static uint8_t    g_rows[2][4][MAX_SPU_ROW_BYTES] __attribute__((aligned(128)));
static uint8_t    g_out[2][MAX_SPU_OUT_BYTES]     __attribute__((aligned(128)));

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

    out8[0] = (uint8_t)(c0 & 0xFFU);
    out8[1] = (uint8_t)((c0 >> 8) & 0xFFU);
    out8[2] = (uint8_t)(c1 & 0xFFU);
    out8[3] = (uint8_t)((c1 >> 8) & 0xFFU);

    if (c0 == c1) {
        out8[4] = 0U; out8[5] = 0U; out8[6] = 0U; out8[7] = 0U;
        return;
    }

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

static inline void issue_row_get(uint32_t buf_idx, uint32_t tag, uint32_t by,
                                 uint32_t h, uint32_t row_dma) {
    uint32_t y0 = by << 2;
    uint32_t y1 = (y0 + 1U < h) ? (y0 + 1U) : (h - 1U);
    uint32_t y2 = (y0 + 2U < h) ? (y0 + 2U) : (h - 1U);
    uint32_t y3 = (y0 + 3U < h) ? (y0 + 3U) : (h - 1U);

    spu_dma_get(g_rows[buf_idx][0], g_job.src_ea + (uint64_t)y0 * (uint64_t)g_job.src_stride, row_dma, tag, 0U, 0U);
    spu_dma_get(g_rows[buf_idx][1], g_job.src_ea + (uint64_t)y1 * (uint64_t)g_job.src_stride, row_dma, tag, 0U, 0U);
    spu_dma_get(g_rows[buf_idx][2], g_job.src_ea + (uint64_t)y2 * (uint64_t)g_job.src_stride, row_dma, tag, 0U, 0U);
    spu_dma_get(g_rows[buf_idx][3], g_job.src_ea + (uint64_t)y3 * (uint64_t)g_job.src_stride, row_dma, tag, 0U, 0U);
}

int main(uint64_t arg1, uint64_t arg2, uint64_t arg3, uint64_t arg4) {
    (void)arg2; (void)arg3; (void)arg4;

    spu_dma_get(&g_job, arg1, sizeof(Dxt1SpuJob), 0U, 0U, 0U);
    spu_dma_wait_tag_status_all(1U);

    if (g_job.by_start >= g_job.by_end) {
        spu_thread_exit(0);
        return 0;
    }

    uint32_t w  = g_job.width;
    uint32_t h  = g_job.height;
    uint32_t bw = (w + 3U) >> 2;
    uint32_t row_dma = ((w * 4U) + 15U) & ~15U;
    if (row_dma > MAX_SPU_ROW_BYTES) row_dma = MAX_SPU_ROW_BYTES;
    uint32_t out_dma = bw * 8U;
    if (out_dma > MAX_SPU_OUT_BYTES) out_dma = MAX_SPU_OUT_BYTES;

    /* Tags: 1..2 para entrada ping-pong, 3..4 para saida ping-pong */
    uint32_t cur = 0U;
    issue_row_get(cur, 1U + cur, g_job.by_start, h, row_dma);
    uint32_t out_pending = 0U;

    for (uint32_t by = g_job.by_start; by < g_job.by_end; ++by) {
        uint32_t nxt = cur ^ 1U;
        if (by + 1U < g_job.by_end) {
            issue_row_get(nxt, 1U + nxt, by + 1U, h, row_dma);
        }

        /* Aguarda entrada do lote atual e eventual saida anterior no mesmo buffer */
        spu_dma_wait_tag_status_all(1U << (1U + cur));
        if (out_pending & (1U << cur)) {
            spu_dma_wait_tag_status_all(1U << (3U + cur));
        }

        const uint32_t *r0 = (const uint32_t *)g_rows[cur][0];
        const uint32_t *r1 = (const uint32_t *)g_rows[cur][1];
        const uint32_t *r2 = (const uint32_t *)g_rows[cur][2];
        const uint32_t *r3 = (const uint32_t *)g_rows[cur][3];
        uint8_t *dst_buf = g_out[cur];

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

            dxt1_encode_block_argb(blk, dst_buf + ((size_t)bx * 8U));
        }

        spu_dma_put(dst_buf, g_job.dst_ea + (uint64_t)by * (uint64_t)g_job.dst_stride, out_dma, 3U + cur, 0U, 0U);
        out_pending |= (1U << cur);
        cur = nxt;
    }

    if (out_pending & 1U) spu_dma_wait_tag_status_all(1U << 3U);
    if (out_pending & 2U) spu_dma_wait_tag_status_all(1U << 4U);

    spu_thread_exit(0);
    return 0;
}
