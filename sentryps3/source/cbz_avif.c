/* ============================================================================
 * cbz_avif.c - Parser ISOBMFF enxuto + Decodificador AVIF nativo (VideoLAN dav1d)
 *              com conversao direta YUV -> ARGB8888/RGBA8888 e scaling em 1 passo
 * ============================================================================ */

#include "cbz_avif.h"

#include <dav1d/dav1d.h>
#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

/* PSL1GHT newlib declara sysconf() em unistd.h mas nao implementa em libc.a */
long sysconf(int name) {
    (void)name;
    return 1L;
}

#define AVIF_FOURCC(a, b, c, d) \
    (((uint32_t)(uint8_t)(a) << 24) | ((uint32_t)(uint8_t)(b) << 16) | \
     ((uint32_t)(uint8_t)(c) << 8)  | (uint32_t)(uint8_t)(d))

static inline uint16_t avif_rd16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline uint32_t avif_rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static inline uint64_t avif_rd64(const uint8_t *p) {
    return ((uint64_t)avif_rd32(p) << 32) | (uint64_t)avif_rd32(p + 4);
}

static inline uint64_t avif_rd_var(const uint8_t *p, uint8_t sz) {
    uint64_t v = 0;
    for (uint8_t i = 0; i < sz; ++i) {
        v = (v << 8) | (uint64_t)p[i];
    }
    return v;
}

int cbz_is_avif_magic(const uint8_t *buf, size_t sz) {
    if (!buf || sz < 12U) return 0;
    if (avif_rd32(buf + 4) != AVIF_FOURCC('f', 't', 'y', 'p')) return 0;

    uint32_t box_sz = avif_rd32(buf);
    if (box_sz < 12U) return 0;
    if ((size_t)box_sz > sz) box_sz = (uint32_t)sz;

    uint32_t major = avif_rd32(buf + 8);
    if (major == AVIF_FOURCC('a', 'v', 'i', 'f') ||
        major == AVIF_FOURCC('a', 'v', 'i', 's')) {
        return 1;
    }
    for (uint32_t off = 16U; off + 4U <= box_sz; off += 4U) {
        uint32_t brand = avif_rd32(buf + off);
        if (brand == AVIF_FOURCC('a', 'v', 'i', 'f') ||
            brand == AVIF_FOURCC('a', 'v', 'i', 's')) {
            return 1;
        }
    }
    return 0;
}

typedef struct {
    const uint8_t *ptr;
    size_t         size;
    int            owned;
} AvifBitStream;

static int avif_next_box(const uint8_t *buf, size_t len, size_t *pos,
                         uint32_t *out_type, size_t *out_hdr_sz, size_t *out_box_sz) {
    if (*pos + 8U > len) return 0;
    uint64_t sz = avif_rd32(buf + *pos);
    uint32_t tp = avif_rd32(buf + *pos + 4);
    size_t hdr  = 8U;

    if (sz == 1ULL) {
        if (*pos + 16U > len) return 0;
        sz  = avif_rd64(buf + *pos + 8);
        hdr = 16U;
    } else if (sz == 0ULL) {
        sz = (uint64_t)(len - *pos);
    }
    if (sz < hdr || *pos + sz > len) return 0;

    *out_type   = tp;
    *out_hdr_sz = hdr;
    *out_box_sz = (size_t)sz;
    return 1;
}

static int avif_extract_av1_stream(const uint8_t *buf, size_t len, AvifBitStream *out) {
    memset(out, 0, sizeof(*out));

    const uint8_t *meta = NULL;
    size_t meta_len = 0;
    const uint8_t *mdat = NULL;
    size_t mdat_len = 0;

    size_t pos = 0;
    while (pos < len) {
        uint32_t tp = 0;
        size_t hdr = 0, bsz = 0;
        if (!avif_next_box(buf, len, &pos, &tp, &hdr, &bsz)) break;
        if (tp == AVIF_FOURCC('m', 'e', 't', 'a') && bsz >= hdr + 4U) {
            meta     = buf + pos + hdr + 4U; /* FullBox: skip version + flags */
            meta_len = bsz - hdr - 4U;
        } else if (tp == AVIF_FOURCC('m', 'd', 'a', 't') && bsz > hdr) {
            mdat     = buf + pos + hdr;
            mdat_len = bsz - hdr;
        }
        pos += bsz;
    }

    if (!meta || meta_len < 8U) {
        if (mdat && mdat_len > 0) {
            out->ptr = mdat;
            out->size = mdat_len;
            return 0;
        }
        return -1;
    }

    uint32_t primary_id = 0;
    int has_primary = 0;
    uint32_t av01_id = 0;
    int has_av01 = 0;

    const uint8_t *iloc = NULL;
    size_t iloc_len = 0;
    const uint8_t *idat = NULL;
    size_t idat_len = 0;

    size_t mpos = 0;
    while (mpos < meta_len) {
        uint32_t tp = 0;
        size_t hdr = 0, bsz = 0;
        if (!avif_next_box(meta, meta_len, &mpos, &tp, &hdr, &bsz)) break;
        const uint8_t *pay = meta + mpos + hdr;
        size_t plen = bsz - hdr;

        if (tp == AVIF_FOURCC('p', 'i', 't', 'm') && plen >= 6U) {
            uint8_t ver = pay[0];
            if (ver == 0 && plen >= 6U) {
                primary_id = avif_rd16(pay + 4);
                has_primary = 1;
            } else if (ver > 0 && plen >= 8U) {
                primary_id = avif_rd32(pay + 4);
                has_primary = 1;
            }
        } else if (tp == AVIF_FOURCC('i', 'l', 'o', 'c')) {
            iloc = pay;
            iloc_len = plen;
        } else if (tp == AVIF_FOURCC('i', 'd', 'a', 't')) {
            idat = pay;
            idat_len = plen;
        } else if (tp == AVIF_FOURCC('i', 'i', 'n', 'f') && plen >= 6U) {
            uint8_t ver = pay[0];
            size_t ipos = (ver == 0) ? 6U : 8U;
            uint32_t ecnt = (ver == 0) ? avif_rd16(pay + 4) : avif_rd32(pay + 4);
            for (uint32_t i = 0; i < ecnt && ipos < plen; ++i) {
                uint32_t itp = 0;
                size_t ihdr = 0, ibsz = 0;
                if (!avif_next_box(pay, plen, &ipos, &itp, &ihdr, &ibsz)) break;
                if (itp == AVIF_FOURCC('i', 'n', 'f', 'e') && ibsz >= ihdr + 8U) {
                    const uint8_t *ep = pay + ipos + ihdr;
                    size_t elen = ibsz - ihdr;
                    uint8_t ever = ep[0];
                    if (ever == 2 && elen >= 12U) {
                        uint16_t iid = avif_rd16(ep + 4);
                        uint32_t itype = avif_rd32(ep + 8);
                        if (itype == AVIF_FOURCC('a', 'v', '0', '1') && !has_av01) {
                            av01_id = iid;
                            has_av01 = 1;
                        }
                    } else if (ever == 3 && elen >= 14U) {
                        uint32_t iid = avif_rd32(ep + 4);
                        uint32_t itype = avif_rd32(ep + 10);
                        if (itype == AVIF_FOURCC('a', 'v', '0', '1') && !has_av01) {
                            av01_id = iid;
                            has_av01 = 1;
                        }
                    }
                }
                ipos += ibsz;
            }
        }
        mpos += bsz;
    }

    uint32_t target_id = has_av01 ? av01_id : (has_primary ? primary_id : 0);
    if (!iloc || iloc_len < 8U) {
        if (mdat && mdat_len > 0) {
            out->ptr = mdat;
            out->size = mdat_len;
            return 0;
        }
        return -1;
    }

    uint8_t ver = iloc[0];
    if (ver > 2U) return -1;

    uint8_t offset_sz = (iloc[4] >> 4) & 0x0FU;
    uint8_t length_sz = iloc[4] & 0x0FU;
    uint8_t base_sz   = (iloc[5] >> 4) & 0x0FU;
    uint8_t index_sz  = (ver == 1U || ver == 2U) ? (iloc[5] & 0x0FU) : 0U;
    if (offset_sz > 8U || length_sz > 8U || base_sz > 8U || index_sz > 8U) return -1;

    size_t p = 6U;
    uint32_t item_count = 0;
    if (ver < 2U) {
        if (p + 2U > iloc_len) return -1;
        item_count = avif_rd16(iloc + p);
        p += 2U;
    } else {
        if (p + 4U > iloc_len) return -1;
        item_count = avif_rd32(iloc + p);
        p += 4U;
    }

    for (uint32_t i = 0; i < item_count; ++i) {
        uint32_t item_id = 0;
        if (ver < 2U) {
            if (p + 2U > iloc_len) break;
            item_id = avif_rd16(iloc + p);
            p += 2U;
        } else {
            if (p + 4U > iloc_len) break;
            item_id = avif_rd32(iloc + p);
            p += 4U;
        }

        uint8_t cm = 0;
        if (ver == 1U || ver == 2U) {
            if (p + 2U > iloc_len) break;
            cm = iloc[p + 1] & 0x0FU;
            p += 2U;
        }

        if (p + 2U + base_sz + 2U > iloc_len) break;
        p += 2U; /* data_reference_index */
        uint64_t base_off = avif_rd_var(iloc + p, base_sz);
        p += base_sz;
        uint16_t ext_cnt = avif_rd16(iloc + p);
        p += 2U;

        size_t ext_stride = (size_t)index_sz + (size_t)offset_sz + (size_t)length_sz;
        if (p + (size_t)ext_cnt * ext_stride > iloc_len) break;

        int match = (target_id == 0U) ? (i == 0U) : (item_id == target_id);
        if (!match || ext_cnt == 0U) {
            p += (size_t)ext_cnt * ext_stride;
            continue;
        }

        const uint8_t *src_base = (cm == 1U) ? idat : buf;
        size_t src_limit        = (cm == 1U) ? idat_len : len;
        if (!src_base) return -1;

        if (ext_cnt == 1U) {
            uint64_t eoff = avif_rd_var(iloc + p + index_sz, offset_sz);
            uint64_t elen = avif_rd_var(iloc + p + index_sz + offset_sz, length_sz);
            uint64_t abs_off = base_off + eoff;
            if (elen == 0ULL || abs_off > src_limit || elen > src_limit - abs_off) return -1;
            out->ptr   = src_base + (size_t)abs_off;
            out->size  = (size_t)elen;
            out->owned = 0;
            return 0;
        }

        size_t total_sz = 0;
        size_t scan_p = p;
        for (uint16_t e = 0; e < ext_cnt; ++e) {
            uint64_t eoff = avif_rd_var(iloc + scan_p + index_sz, offset_sz);
            uint64_t elen = avif_rd_var(iloc + scan_p + index_sz + offset_sz, length_sz);
            uint64_t abs_off = base_off + eoff;
            if (abs_off > src_limit || elen > src_limit - abs_off) return -1;
            total_sz += (size_t)elen;
            scan_p += ext_stride;
        }
        if (total_sz == 0U) return -1;

        uint8_t *joined = (uint8_t *)malloc(total_sz);
        if (!joined) return -1;
        size_t woff = 0;
        for (uint16_t e = 0; e < ext_cnt; ++e) {
            uint64_t eoff = avif_rd_var(iloc + p + index_sz, offset_sz);
            uint64_t elen = avif_rd_var(iloc + p + index_sz + offset_sz, length_sz);
            memcpy(joined + woff, src_base + (size_t)(base_off + eoff), (size_t)elen);
            woff += (size_t)elen;
            p += ext_stride;
        }
        out->ptr   = joined;
        out->size  = total_sz;
        out->owned = 1;
        return 0;
    }

    return -1;
}

static void avif_noop_free(const uint8_t *data, void *cookie) {
    (void)data;
    (void)cookie;
}

static inline uint8_t avif_clamp_u8(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static void avif_yuv_to_pixels_scaled(
    const Dav1dPicture *pic,
    uint32_t            src_w,
    uint32_t            src_h,
    uint8_t            *dst,
    uint32_t            dst_w,
    uint32_t            dst_h,
    uint32_t            dst_stride,
    int                 argb
) {
    const uint8_t *y_base = (const uint8_t *)pic->data[0];
    const uint8_t *u_base = (const uint8_t *)pic->data[1];
    const uint8_t *v_base = (const uint8_t *)pic->data[2];
    ptrdiff_t y_stride = pic->stride[0];
    ptrdiff_t uv_stride = pic->stride[1];

    int bpc = pic->p.bpc;
    int shift = (bpc > 8) ? (bpc - 8) : 0;
    int is_16 = (bpc > 8);
    int full_range = (pic->seq_hdr && pic->seq_hdr->color_range != 0);
    int bt709 = (pic->seq_hdr && pic->seq_hdr->mtrx == DAV1D_MC_BT709);

    int sub_x = (pic->p.layout == DAV1D_PIXEL_LAYOUT_I420 || pic->p.layout == DAV1D_PIXEL_LAYOUT_I422) ? 1 : 0;
    int sub_y = (pic->p.layout == DAV1D_PIXEL_LAYOUT_I420) ? 1 : 0;
    int is_gray = (pic->p.layout == DAV1D_PIXEL_LAYOUT_I400 || !u_base || !v_base);

    /* Fixed-point 10-bit coefficients (scale = 1024) */
    const int cy  = full_range ? 1024 : 1192;
    const int crv = bt709 ? (full_range ? 1612 : 1836) : (full_range ? 1436 : 1634);
    const int cgu = bt709 ? (full_range ? 192  : 218)  : (full_range ? 352  : 400);
    const int cgv = bt709 ? (full_range ? 479  : 545)  : (full_range ? 731  : 833);
    const int cbu = bt709 ? (full_range ? 1900 : 2163) : (full_range ? 1815 : 2066);
    const int y_off = full_range ? 0 : 16;

    for (uint32_t dy = 0; dy < dst_h; ++dy) {
        uint32_t sy = (uint32_t)(((uint64_t)dy * src_h) / dst_h);
        if (sy >= src_h) sy = src_h - 1U;
        uint32_t sy_uv = sy >> sub_y;

        const uint8_t *y_row = y_base + (ptrdiff_t)sy * y_stride;
        const uint8_t *u_row = is_gray ? NULL : (u_base + (ptrdiff_t)sy_uv * uv_stride);
        const uint8_t *v_row = is_gray ? NULL : (v_base + (ptrdiff_t)sy_uv * uv_stride);
        uint8_t *out_row = dst + (size_t)dy * (size_t)dst_stride;

        for (uint32_t dx = 0; dx < dst_w; ++dx) {
            uint32_t sx = (uint32_t)(((uint64_t)dx * src_w) / dst_w);
            if (sx >= src_w) sx = src_w - 1U;

            int Y;
            if (is_16) {
                Y = ((const uint16_t *)y_row)[sx] >> shift;
            } else {
                Y = y_row[sx];
            }

            uint8_t r, g, b;
            if (is_gray) {
                int luma = full_range ? Y : ((cy * (Y - y_off) + 512) >> 10);
                r = g = b = avif_clamp_u8(luma);
            } else {
                uint32_t sx_uv = sx >> sub_x;
                int U, V;
                if (is_16) {
                    U = (((const uint16_t *)u_row)[sx_uv] >> shift) - 128;
                    V = (((const uint16_t *)v_row)[sx_uv] >> shift) - 128;
                } else {
                    U = (int)u_row[sx_uv] - 128;
                    V = (int)v_row[sx_uv] - 128;
                }
                int yy = cy * (Y - y_off);
                r = avif_clamp_u8((yy + crv * V + 512) >> 10);
                g = avif_clamp_u8((yy - cgu * U - cgv * V + 512) >> 10);
                b = avif_clamp_u8((yy + cbu * U + 512) >> 10);
            }

            uint8_t *px = out_row + (size_t)dx * 4U;
            if (argb) {
                px[0] = 0xFFU;
                px[1] = r;
                px[2] = g;
                px[3] = b;
            } else {
                px[0] = r;
                px[1] = g;
                px[2] = b;
                px[3] = 0xFFU;
            }
        }
    }
}

int cbz_avif_decode_scaled(
    const uint8_t *comp_buf,
    size_t         comp_size,
    uint32_t       max_w,
    uint32_t       max_h,
    int            crop_top_cover,
    int            pixel_format_argb,
    uint8_t      **out_pixels,
    uint32_t      *out_orig_w,
    uint32_t      *out_orig_h,
    uint32_t      *out_w,
    uint32_t      *out_h,
    uint32_t      *out_stride,
    void         (*compute_dims)(uint32_t orig_w, uint32_t orig_h, uint32_t *tw, uint32_t *th, void *user),
    void          *user
) {
    if (!comp_buf || comp_size < 12U || !out_pixels) return -1;
    *out_pixels = NULL;

    AvifBitStream bs;
    if (avif_extract_av1_stream(comp_buf, comp_size, &bs) != 0 || !bs.ptr || bs.size == 0U) {
        if (bs.owned && bs.ptr) free((void *)bs.ptr);
        return -1;
    }

    Dav1dSettings settings;
    dav1d_default_settings(&settings);
    settings.n_threads = 1;
    settings.max_frame_delay = 1;
    settings.apply_grain = 0;

    Dav1dContext *ctx = NULL;
    if (dav1d_open(&ctx, &settings) < 0 || !ctx) {
        if (bs.owned && bs.ptr) free((void *)bs.ptr);
        return -1;
    }

    Dav1dData data;
    memset(&data, 0, sizeof(data));
    if (dav1d_data_wrap(&data, bs.ptr, bs.size, avif_noop_free, NULL) < 0) {
        dav1d_close(&ctx);
        if (bs.owned && bs.ptr) free((void *)bs.ptr);
        return -1;
    }

    Dav1dPicture pic;
    memset(&pic, 0, sizeof(pic));

    int res = dav1d_send_data(ctx, &data);
    int got_pic = 0;
    if (res == 0 || res == DAV1D_ERR(EAGAIN)) {
        res = dav1d_get_picture(ctx, &pic);
        if (res == 0) {
            got_pic = 1;
        } else if (res == DAV1D_ERR(EAGAIN)) {
            /* Drain single frame */
            res = dav1d_get_picture(ctx, &pic);
            if (res == 0) got_pic = 1;
        }
    }
    dav1d_data_unref(&data);

    if (!got_pic || pic.p.w <= 0 || pic.p.h <= 0) {
        dav1d_picture_unref(&pic);
        dav1d_close(&ctx);
        if (bs.owned && bs.ptr) free((void *)bs.ptr);
        return -1;
    }

    uint32_t orig_w = (uint32_t)pic.p.w;
    uint32_t orig_h = (uint32_t)pic.p.h;
    uint32_t src_h  = orig_h;
    if (crop_top_cover && orig_h > (orig_w * 2U)) {
        src_h = (orig_w * 4U) / 3U;
        if (src_h > orig_h) src_h = orig_h;
    }

    uint32_t tw = orig_w;
    uint32_t th = src_h;
    if (compute_dims) {
        compute_dims(orig_w, orig_h, &tw, &th, user);
    } else if (max_w > 0U && max_h > 0U) {
        if (orig_w > max_w || src_h > max_h) {
            if ((uint64_t)orig_w * max_h >= (uint64_t)src_h * max_w) {
                tw = max_w;
                th = (uint32_t)(((uint64_t)src_h * max_w) / orig_w);
            } else {
                th = max_h;
                tw = (uint32_t)(((uint64_t)orig_w * max_h) / src_h);
            }
            if (tw == 0U) tw = 1U;
            if (th == 0U) th = 1U;
        }
    }

    uint32_t stride = compute_dims ? ((tw * 4U + 63U) & ~63U) : (tw * 4U);
    size_t total_bytes = (size_t)stride * (size_t)th;
    uint8_t *pixels = (uint8_t *)memalign(128, total_bytes);
    if (!pixels) {
        dav1d_picture_unref(&pic);
        dav1d_close(&ctx);
        if (bs.owned && bs.ptr) free((void *)bs.ptr);
        return -2;
    }

    avif_yuv_to_pixels_scaled(&pic, orig_w, src_h, pixels, tw, th, stride, pixel_format_argb);

    dav1d_picture_unref(&pic);
    dav1d_close(&ctx);
    if (bs.owned && bs.ptr) free((void *)bs.ptr);

    *out_pixels = pixels;
    if (out_orig_w) *out_orig_w = orig_w;
    if (out_orig_h) *out_orig_h = orig_h;
    if (out_w)      *out_w      = tw;
    if (out_h)      *out_h      = th;
    if (out_stride) *out_stride = stride;
    return 0;
}
