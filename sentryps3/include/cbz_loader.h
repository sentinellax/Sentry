#ifndef CBZ_LOADER_H
#define CBZ_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include "cbz_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum CbzResult {
    CBZ_OK                  =  0,
    CBZ_ERR_INVALID_ARG     = -1,
    CBZ_ERR_IO_OPEN         = -2,
    CBZ_ERR_IO_READ         = -3,
    CBZ_ERR_ZIP_INVALID     = -4,
    CBZ_ERR_NO_IMAGES       = -5,
    CBZ_ERR_OUT_OF_RANGE    = -6,
    CBZ_ERR_OUT_OF_MEMORY   = -7,
    CBZ_ERR_IMAGE_TOO_LARGE = -8,
    CBZ_ERR_DECODE_FAILED   = -9,
    CBZ_ERR_UNSUPPORTED_FMT = -10,
    CBZ_ERR_MUTEX           = -11,
    CBZ_ERR_DRM             = -12
} CbzResult;

typedef enum CbzLoadMode {
    CBZ_LOAD_MODE_AUTO    = 0,  /* Detecta automaticamente Paginado vs Webtoon */
    CBZ_LOAD_MODE_PAGED   = 1,  /* Forca 1 unica textura <= 2048x2048 */
    CBZ_LOAD_MODE_WEBTOON = 2   /* Forca fatiamento vertical em chunks <= largura x 1024 */
} CbzLoadMode;

typedef enum CbzPageLayout {
    CBZ_LAYOUT_PAGED   = 0,
    CBZ_LAYOUT_WEBTOON = 1
} CbzPageLayout;

typedef enum CbzPixelFormat {
    CBZ_PIXEL_FMT_RSX_ARGB8888 = 0,
    CBZ_PIXEL_FMT_RGBA8888     = 1,
    CBZ_PIXEL_FMT_DXT1         = 2
} CbzPixelFormat;

typedef struct CbzPageEntry {
    uint32_t zip_index;         /* Indice no Central Directory do ZIP (ou 0 em pastas IMG) */
    uint64_t comp_size;
    uint64_t uncomp_size;
    char    *filename;          /* Caminho interno no ZIP ou caminho completo no disco (IMG) */
} CbzPageEntry;

typedef struct CbzImageSlice {
    uint32_t width;
    uint32_t height;
    uint32_t stride;            /* Alinhado a 64 bytes (RSX) */
    uint32_t y_offset;
    size_t   data_size;
    uint8_t *pixels;            /* Alinhado a 128 bytes (Cell BE cache line) */
} CbzImageSlice;

typedef struct CbzDecodedPage {
    uint32_t       page_index;
    CbzPageLayout  layout;
    CbzPixelFormat pixel_format;
    uint32_t       orig_width;
    uint32_t       orig_height;
    uint32_t       total_width;
    uint32_t       total_height;
    uint32_t       slice_count;
    CbzImageSlice *slices;
    uint8_t       *backing_buf; /* Se != NULL, todas as fatias apontam dentro deste bloco (zero-copy SPU) */
    size_t         total_ram_bytes;
} CbzDecodedPage;

typedef struct CbzArchive CbzArchive;

/* Inicializa/encerra decodificadores nativos SPU do PS3 (SYSMODULE_JPGDEC / PNGDEC) */
void cbz_spu_init(void);
void cbz_spu_shutdown(void);
int  cbz_spu_is_jpg_ready(void);
int  cbz_spu_is_png_ready(void);

/* Abre arquivo .cbz/.zip OU pasta de imagens IMG (deteccao automatica, zero extracao) */
CbzResult cbz_open(const char *filepath, CbzArchive **out_archive);
void      cbz_close(CbzArchive *archive);

uint32_t            cbz_get_page_count(const CbzArchive *archive);
const CbzPageEntry *cbz_get_page_entry(const CbzArchive *archive, uint32_t page_index);

/* Ativa/desativa auto-crop de bordas brancas/pretas nas paginas carregadas */
void cbz_set_auto_crop(int enabled);
int  cbz_get_auto_crop(void);

/* Ativa/desativa compressao DXT1 em tempo real (SPU + fallback PPU) para economizar VRAM */
void cbz_set_dxt1_compress(int enabled);
int  cbz_get_dxt1_compress(void);

CbzResult cbz_load_page(
    CbzArchive     *archive,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzDecodedPage *out_page
);

CbzResult cbz_load_page_ex(
    CbzArchive     *archive,
    uint32_t        page_index,
    CbzLoadMode     mode,
    CbzPixelFormat  pixel_format,
    CbzDecodedPage *out_page
);

/* Carrega a 1a pagina (capa) de um .cbz/.zip ou pasta IMG ja reduzida para thumbnail RSX */
CbzResult cbz_load_thumbnail(
    const char    *filepath,
    uint32_t       max_w,
    uint32_t       max_h,
    CbzImageSlice *out_slice
);

void cbz_free_slice_pixels(CbzImageSlice *slice);
void cbz_free_page(CbzDecodedPage *page);

int         cbz_natural_compare(const char *a, const char *b);
int         cbz_is_supported_image_name(const char *filename);
int         cbz_is_archive_filename(const char *filename);
int         cbz_is_epub_filename(const char *filename);
int         cbz_is_mobi_filename(const char *filename);
int         cbz_is_sent_filename(const char *filename);
int         cbz_is_rtl(const CbzArchive *archive);
int         cbz_is_sent(const CbzArchive *archive);
int         cbz_scan_internal_chapters(const char *filepath, char out_prefixes[][160], int max_chapters);
const char *cbz_result_to_string(CbzResult err);

#ifdef __cplusplus
}
#endif

#endif /* CBZ_LOADER_H */
