#ifndef CBZ_AVIF_H
#define CBZ_AVIF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Checks whether buf starts with an ISOBMFF ftyp box identifying AVIF ('avif' or 'avis').
 */
int cbz_is_avif_magic(const uint8_t *buf, size_t sz);

/**
 * Decodes an AVIF image from memory, optionally downscaling to fit within max_w x max_h
 * (or exact target dimensions computed via compute_dims callback if provided).
 *
 * If pixel_format_argb != 0, outputs ARGB8888 (bytes A,R,G,B); otherwise RGBA8888 (bytes R,G,B,A).
 * Returns 0 on success, < 0 on error.
 * Caller must free(*out_pixels) with free().
 */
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
);

#ifdef __cplusplus
}
#endif

#endif /* CBZ_AVIF_H */
