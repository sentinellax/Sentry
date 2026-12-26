#ifndef CBZ_CONFIG_H
#define CBZ_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Deteccao de Plataforma & Endianness (PS3 Cell BE PPU = Big-Endian)
 * ============================================================================ */
#if defined(__lv2ppu__) || defined(__PPC__) || defined(__powerpc__) || defined(PS3_BIG_ENDIAN)
    #define CBZ_PLATFORM_PS3 1
#else
    #define CBZ_PLATFORM_PS3 0
#endif

#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__)
    #if (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
        #define CBZ_IS_BIG_ENDIAN 1
    #else
        #define CBZ_IS_BIG_ENDIAN 0
    #endif
#elif CBZ_PLATFORM_PS3
    #define CBZ_IS_BIG_ENDIAN 1
#else
    #define CBZ_IS_BIG_ENDIAN 0
#endif

/* ============================================================================
 * Orcamento Rigido de Hardware do PlayStation 3
 *   - RAM principal total: 256 MB (limite seguro homebrew: ~180 MB)
 *   - VRAM RSX total:      256 MB (limite max textura HW: 4096x4096)
 * ============================================================================ */
#define CBZ_PS3_RAM_SAFE_LIMIT_BYTES    (180U * 1024U * 1024U)

/* Limite maximo para um unico arquivo de imagem comprimido extraido do ZIP */
#define CBZ_MAX_COMPRESSED_PAGE_BYTES   (32U * 1024U * 1024U)

/* Limite maximo para buffer RGBA bruto decodificado temporariamente na CPU.
 * Ex: Webtoon 800x28000x4 = 89.6 MB cabe com seguranca antes do fatiamento. */
#define CBZ_MAX_RAW_RGBA_BYTES          (96U * 1024U * 1024U)

/* Limites de textura seguros para RSX / Tiny3D */
#define CBZ_RSX_HW_MAX_TEX_DIM          4096U
#define CBZ_MAX_PAGED_DIM               2048U   /* Modo Quadrinho/Manga (<= 2048x2048) */
#define CBZ_MAX_WEBTOON_WIDTH           2048U   /* Largura maxima de um chunk Webtoon */
#define CBZ_WEBTOON_SLICE_HEIGHT        1024U   /* Altura maxima por fatia horizontal */

/* Heuristica de deteccao de Webtoon:
 *   - Razao altura / largura > 2.5 (5 / 2), OU
 *   - Altura > 2048px com formato claramente vertical (altura >= largura * 2.0)
 * Isso evita fatiar spreads horizontais (ex: 3200x2200) ou scans HD de manga
 * em proporcao padrao (ex: 1600x2300, razao 1.43). */
#define CBZ_WEBTOON_RATIO_NUM           5U
#define CBZ_WEBTOON_RATIO_DEN           2U

/* Alinhamentos otimos para Cell BE (linha de cache L1/L2 = 128B) e RSX */
#define CBZ_RSX_STRIDE_ALIGN            64U
#define CBZ_RSX_ADDR_ALIGN              128U

/* Buffer de leitura sequencial usado na callback I/O do miniz (256 KB -> menos syscalls LV2) */
#define CBZ_IO_CACHE_SIZE               (256U * 1024U)

/* ============================================================================
 * Helpers Utilitarios (Endianness-Safe e Alinhamento)
 * ============================================================================ */
static inline size_t cbz_align_up(size_t value, size_t alignment) {
    return (value + (alignment - 1U)) & ~(alignment - 1U);
}

static inline uint16_t cbz_read_u16_le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t cbz_read_u32_le(const uint8_t *p) {
    return ((uint32_t)p[0])       |
           ((uint32_t)p[1] << 8)  |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline uint16_t cbz_read_u16_be(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline uint32_t cbz_read_u32_be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           ((uint32_t)p[3]);
}

/* Empacota canais (R, G, B, A) em um pixel de 32 bits no formato RSX ARGB8888.
 *
 * IMPORTANTE (Tiny3D / RSX Big-Endian):
 * TINY3D_TEX_FORMAT_A8R8G8B8 espera o word 32-bit 0xAARRGGBB.
 * Em memoria Big-Endian (PS3 PPU), os 4 bytes consecutivos sao [A, R, G, B].
 * Escrever o uint32_t via shift (a<<24 | r<<16 | g<<8 | b) garante que o word
 * nativo seja sempre 0xAARRGGBB em Big-Endian (PS3) e consistente em testes. */
static inline uint32_t cbz_pack_rsx_argb8888(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return ((uint32_t)a << 24) |
           ((uint32_t)r << 16) |
           ((uint32_t)g << 8)  |
           ((uint32_t)b);
}

#ifdef __cplusplus
}
#endif

#endif /* CBZ_CONFIG_H */
