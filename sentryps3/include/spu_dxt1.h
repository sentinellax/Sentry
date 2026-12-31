#ifndef SPU_DXT1_H
#define SPU_DXT1_H

#include <stdint.h>
#include <stddef.h>

/* Inicializa / encerra o acelerador DXT1 (SPU quando disponivel, fallback PPU). */
void spu_dxt1_init(void);
void spu_dxt1_shutdown(void);
int  spu_dxt1_is_spu_active(void);

/* Comprime um buffer ARGB8888 (big-endian PS3: A=[31:24], R=[23:16], G=[15:8], B=[7:0])
 * para blocos DXT1/BC1 little-endian esperados pela RSX (TINY3D_TEX_FORMAT_DXT1).
 * dst_stride deve ser >= ((w + 3) / 4) * 8 bytes. */
void spu_dxt1_compress_argb(
    const uint8_t *src_argb,
    uint32_t       src_stride,
    uint32_t       w,
    uint32_t       h,
    uint8_t       *dst_dxt1,
    uint32_t       dst_stride
);

#endif /* SPU_DXT1_H */
