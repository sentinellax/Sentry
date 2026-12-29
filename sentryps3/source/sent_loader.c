#include "sent_loader.h"

#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#define SENT_HEADER_SIZE 64U
#define SENT_TOC_ENTRY_SIZE 32U
#define SENT_PIX_DXT1 1U

typedef struct SentTocEntry {
    uint64_t offset;
    uint32_t size;
    uint16_t width;
    uint16_t height;
    uint32_t stride;
    uint32_t logical_page;
    uint16_t slice_y;
    uint8_t  pix_format;
    uint8_t  flags;
} SentTocEntry;

struct SentBook {
    uint16_t      flags;
    uint32_t      logical_pages;
    uint32_t      slice_count;
    uint32_t      thumb_offset;
    uint32_t      thumb_size;
    SentTocEntry *toc;
};

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p) {
    return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32);
}

int sent_probe_magic(sent_read_fn fn, void *opaque) {
    if (!fn) return 0;
    uint8_t m[4];
    return (fn(opaque, 0ULL, m, 4U) == 4U && memcmp(m, "SENT", 4) == 0);
}

SentBook *sent_open(sent_read_fn fn, void *opaque, uint64_t file_size, CbzResult *out_err) {
    if (out_err) *out_err = CBZ_ERR_INVALID_ARG;
    if (!fn || file_size < SENT_HEADER_SIZE) return NULL;

    uint8_t hdr[SENT_HEADER_SIZE];
    if (fn(opaque, 0ULL, hdr, sizeof(hdr)) != sizeof(hdr)) {
        if (out_err) *out_err = CBZ_ERR_IO_READ;
        return NULL;
    }
    if (memcmp(hdr, "SENT", 4) != 0 || le16(hdr + 4) != 1U) {
        if (out_err) *out_err = CBZ_ERR_UNSUPPORTED_FMT;
        return NULL;
    }

    uint16_t flags       = le16(hdr + 6);
    uint32_t lpages      = le32(hdr + 8);
    uint32_t scount      = le32(hdr + 12);
    uint32_t toc_offset  = le32(hdr + 16);
    uint32_t th_off      = le32(hdr + 24);
    uint32_t th_sz       = le32(hdr + 28);

    if (lpages == 0U || scount == 0U || scount > 65536U) {
        if (out_err) *out_err = CBZ_ERR_NO_IMAGES;
        return NULL;
    }
    uint64_t toc_bytes = (uint64_t)scount * (uint64_t)SENT_TOC_ENTRY_SIZE;
    if ((uint64_t)toc_offset + toc_bytes > file_size) {
        if (out_err) *out_err = CBZ_ERR_ZIP_INVALID;
        return NULL;
    }

    uint8_t *raw_toc = (uint8_t *)malloc((size_t)toc_bytes);
    SentTocEntry *toc = (SentTocEntry *)calloc((size_t)scount, sizeof(SentTocEntry));
    SentBook *book = (SentBook *)calloc(1U, sizeof(SentBook));
    if (!raw_toc || !toc || !book) {
        free(raw_toc);
        free(toc);
        free(book);
        if (out_err) *out_err = CBZ_ERR_OUT_OF_MEMORY;
        return NULL;
    }

    if (fn(opaque, (uint64_t)toc_offset, raw_toc, (size_t)toc_bytes) != (size_t)toc_bytes) {
        free(raw_toc);
        free(toc);
        free(book);
        if (out_err) *out_err = CBZ_ERR_IO_READ;
        return NULL;
    }

    for (uint32_t i = 0U; i < scount; ++i) {
        const uint8_t *e = raw_toc + ((size_t)i * SENT_TOC_ENTRY_SIZE);
        toc[i].offset       = le64(e + 0);
        toc[i].size         = le32(e + 8);
        toc[i].width        = le16(e + 12);
        toc[i].height       = le16(e + 14);
        toc[i].stride       = le32(e + 16);
        toc[i].logical_page = le32(e + 20);
        toc[i].slice_y      = le16(e + 24);
        toc[i].pix_format   = e[26];
        toc[i].flags        = e[27];
        if (toc[i].size == 0U || toc[i].offset + (uint64_t)toc[i].size > file_size ||
            toc[i].width == 0U || toc[i].height == 0U || toc[i].pix_format != SENT_PIX_DXT1) {
            free(raw_toc);
            free(toc);
            free(book);
            if (out_err) *out_err = CBZ_ERR_UNSUPPORTED_FMT;
            return NULL;
        }
    }
    free(raw_toc);

    book->flags         = flags;
    book->logical_pages = lpages;
    book->slice_count   = scount;
    if (th_off >= SENT_HEADER_SIZE && th_sz > 0U && (uint64_t)th_off + (uint64_t)th_sz <= file_size) {
        book->thumb_offset = th_off;
        book->thumb_size   = th_sz;
    }
    book->toc           = toc;
    if (out_err) *out_err = CBZ_OK;
    return book;
}

void sent_close(SentBook *book) {
    if (!book) return;
    free(book->toc);
    free(book);
}

uint32_t sent_get_logical_page_count(const SentBook *book) {
    return book ? book->logical_pages : 0U;
}

int sent_is_webtoon(const SentBook *book) {
    return book ? ((book->flags & 1U) != 0U) : 0;
}

int sent_is_rtl(const SentBook *book) {
    return book ? ((book->flags & 2U) != 0U) : 0;
}

int sent_get_cover_jpeg(const SentBook *book, uint64_t *out_off, size_t *out_size) {
    if (!book || book->thumb_offset == 0U || book->thumb_size == 0U) return 0;
    if (out_off)  *out_off  = (uint64_t)book->thumb_offset;
    if (out_size) *out_size = (size_t)book->thumb_size;
    return 1;
}

CbzResult sent_load_logical_page(
    SentBook       *book,
    sent_read_fn    fn,
    void           *opaque,
    uint32_t        logical_page,
    CbzDecodedPage *out_page
) {
    if (!book || !fn || !out_page) return CBZ_ERR_INVALID_ARG;
    if (logical_page >= book->logical_pages) return CBZ_ERR_OUT_OF_RANGE;
    memset(out_page, 0, sizeof(*out_page));

    uint32_t first = 0U, cnt = 0U;
    size_t total_bytes = 0U;
    uint32_t max_w = 0U, total_h = 0U;

    for (uint32_t i = 0U; i < book->slice_count; ++i) {
        if (book->toc[i].logical_page == logical_page) {
            if (cnt == 0U) first = i;
            cnt++;
            size_t aligned_sz = (book->toc[i].size + 127U) & ~(size_t)127U;
            total_bytes += aligned_sz;
            if (book->toc[i].width > max_w) max_w = book->toc[i].width;
            uint32_t bot = (uint32_t)book->toc[i].slice_y + (uint32_t)book->toc[i].height;
            if (bot > total_h) total_h = bot;
        } else if (cnt > 0U) {
            break;
        }
    }

    if (cnt == 0U || total_bytes == 0U || total_bytes > (64U * 1024U * 1024U)) {
        return CBZ_ERR_IMAGE_TOO_LARGE;
    }

    uint8_t *backing = (uint8_t *)memalign(128, total_bytes);
    CbzImageSlice *slices = (CbzImageSlice *)calloc((size_t)cnt, sizeof(CbzImageSlice));
    if (!backing || !slices) {
        free(backing);
        free(slices);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    size_t cur = 0U;
    for (uint32_t j = 0U; j < cnt; ++j) {
        const SentTocEntry *e = &book->toc[first + j];
        if (fn(opaque, e->offset, backing + cur, (size_t)e->size) != (size_t)e->size) {
            free(backing);
            free(slices);
            return CBZ_ERR_IO_READ;
        }
        slices[j].width     = e->width;
        slices[j].height    = e->height;
        slices[j].stride    = e->stride;
        slices[j].y_offset  = e->slice_y;
        slices[j].data_size = e->size;
        slices[j].pixels    = backing + cur;
        cur += (e->size + 127U) & ~(size_t)127U;
    }

    out_page->page_index      = logical_page;
    out_page->layout          = ((book->flags & 1U) || cnt > 1U) ? CBZ_LAYOUT_WEBTOON : CBZ_LAYOUT_PAGED;
    out_page->pixel_format    = CBZ_PIXEL_FMT_DXT1;
    out_page->orig_width      = max_w;
    out_page->orig_height     = total_h;
    out_page->total_width     = max_w;
    out_page->total_height    = total_h;
    out_page->slice_count     = cnt;
    out_page->slices          = slices;
    out_page->backing_buf     = backing;
    out_page->total_ram_bytes = total_bytes;
    return CBZ_OK;
}

static void decode_rgb565(uint16_t c, uint8_t *r, uint8_t *g, uint8_t *b) {
    *r = (uint8_t)(((c >> 11) & 0x1FU) * 255U / 31U);
    *g = (uint8_t)(((c >> 5)  & 0x3FU) * 255U / 63U);
    *b = (uint8_t)((c & 0x1FU) * 255U / 31U);
}

CbzResult sent_load_cover_thumbnail(
    SentBook      *book,
    sent_read_fn   fn,
    void          *opaque,
    uint32_t       max_w,
    uint32_t       max_h,
    CbzImageSlice *out_slice
) {
    if (!book || !fn || !out_slice || book->slice_count == 0U) return CBZ_ERR_INVALID_ARG;
    const SentTocEntry *e = &book->toc[0];
    uint8_t *dxt = (uint8_t *)malloc(e->size);
    if (!dxt) return CBZ_ERR_OUT_OF_MEMORY;
    if (fn(opaque, e->offset, dxt, (size_t)e->size) != (size_t)e->size) {
        free(dxt);
        return CBZ_ERR_IO_READ;
    }

    uint32_t sw = e->width, sh = e->height;
    uint32_t bw = (sw + 3U) >> 2;
    /* Decodifica a 1a fatia DXT1 em buffer RGB888 temporario para fazer box downscale nitido */
    uint8_t *rgb = (uint8_t *)malloc((size_t)sw * (size_t)sh * 3U);
    if (!rgb) {
        free(dxt);
        return CBZ_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t by = 0U; by < ((sh + 3U) >> 2); ++by) {
        for (uint32_t bx = 0U; bx < bw; ++bx) {
            const uint8_t *blk = dxt + (((size_t)by * (size_t)bw + (size_t)bx) * 8U);
            uint16_t c0 = le16(blk);
            uint16_t c1 = le16(blk + 2);
            uint32_t bits = le32(blk + 4);
            uint8_t r0, g0, b0, r1, g1, b1;
            decode_rgb565(c0, &r0, &g0, &b0);
            decode_rgb565(c1, &r1, &g1, &b1);
            uint8_t pal[4][3];
            pal[0][0] = r0; pal[0][1] = g0; pal[0][2] = b0;
            pal[1][0] = r1; pal[1][1] = g1; pal[1][2] = b1;
            if (c0 > c1) {
                pal[2][0] = (uint8_t)((2 * r0 + r1) / 3);
                pal[2][1] = (uint8_t)((2 * g0 + g1) / 3);
                pal[2][2] = (uint8_t)((2 * b0 + b1) / 3);
                pal[3][0] = (uint8_t)((r0 + 2 * r1) / 3);
                pal[3][1] = (uint8_t)((g0 + 2 * g1) / 3);
                pal[3][2] = (uint8_t)((b0 + 2 * b1) / 3);
            } else {
                pal[2][0] = (uint8_t)((r0 + r1) >> 1);
                pal[2][1] = (uint8_t)((g0 + g1) >> 1);
                pal[2][2] = (uint8_t)((b0 + b1) >> 1);
                pal[3][0] = 0; pal[3][1] = 0; pal[3][2] = 0;
            }
            for (uint32_t py = 0U; py < 4U; ++py) {
                uint32_t y = (by << 2) + py;
                if (y >= sh) break;
                for (uint32_t px_i = 0U; px_i < 4U; ++px_i) {
                    uint32_t x = (bx << 2) + px_i;
                    if (x >= sw) break;
                    uint32_t code = (bits >> (((py << 2) + px_i) * 2U)) & 3U;
                    uint8_t *dstp = rgb + (((size_t)y * (size_t)sw + (size_t)x) * 3U);
                    dstp[0] = pal[code][0];
                    dstp[1] = pal[code][1];
                    dstp[2] = pal[code][2];
                }
            }
        }
    }
    free(dxt);

    uint32_t crop_h = sh;
    if (crop_h > sw * 2U) {
        crop_h = (sw * 4U) / 3U;
        if (crop_h > sh) crop_h = sh;
    }

    float scale_w = (float)max_w / (float)sw;
    float scale_h = (float)max_h / (float)crop_h;
    float sc = (scale_w < scale_h) ? scale_w : scale_h;
    if (sc > 1.0f) sc = 1.0f;
    uint32_t dw = (uint32_t)((float)sw * sc);
    uint32_t dh = (uint32_t)((float)crop_h * sc);
    if (dw < 4U) dw = 4U;
    if (dh < 4U) dh = 4U;

    uint32_t stride = (dw * 4U + 63U) & ~63U;
    size_t dsize = (size_t)stride * (size_t)dh;
    uint8_t *px = (uint8_t *)memalign(128, dsize);
    if (!px) {
        free(rgb);
        return CBZ_ERR_OUT_OF_MEMORY;
    }

    /* Box downscale por media de area: capa nitida igual ao CBZ/EPUB */
    for (uint32_t y = 0U; y < dh; ++y) {
        uint32_t sy0 = (y * crop_h) / dh;
        uint32_t sy1 = ((y + 1U) * crop_h) / dh;
        if (sy1 <= sy0) sy1 = sy0 + 1U;
        if (sy1 > crop_h) sy1 = crop_h;
        uint32_t *row = (uint32_t *)(px + ((size_t)y * (size_t)stride));
        for (uint32_t x = 0U; x < dw; ++x) {
            uint32_t sx0 = (x * sw) / dw;
            uint32_t sx1 = ((x + 1U) * sw) / dw;
            if (sx1 <= sx0) sx1 = sx0 + 1U;
            if (sx1 > sw) sx1 = sw;
            uint32_t ar = 0U, ag = 0U, ab = 0U, cnt = 0U;
            for (uint32_t sy = sy0; sy < sy1; ++sy) {
                const uint8_t *srow = rgb + ((size_t)sy * (size_t)sw * 3U);
                for (uint32_t sx = sx0; sx < sx1; ++sx) {
                    const uint8_t *p = srow + ((size_t)sx * 3U);
                    ar += p[0]; ag += p[1]; ab += p[2];
                    cnt++;
                }
            }
            if (cnt == 0U) cnt = 1U;
            row[x] = (0xFFU << 24) | ((ar / cnt) << 16) | ((ag / cnt) << 8) | (ab / cnt);
        }
    }

    free(rgb);
    out_slice->width     = dw;
    out_slice->height    = dh;
    out_slice->stride    = stride;
    out_slice->y_offset  = 0U;
    out_slice->data_size = dsize;
    out_slice->pixels    = px;
    return CBZ_OK;
}
