#ifndef RENDERER_H
#define RENDERER_H

#include <stddef.h>
#include <stdint.h>
#include "cbz_loader.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RENDERER_VIRTUAL_W          848.0f
#define RENDERER_VIRTUAL_H          512.0f
#define RENDERER_RING_SLOTS         6U
#define RENDERER_ZOOM_MIN           1.0f
#define RENDERER_ZOOM_MAX           4.0f

typedef enum ReadMode {
    READ_MODE_LTR         = 0,  /* Paginado Ocidental (Esquerda -> Direita) */
    READ_MODE_MANGA_RTL   = 1,  /* Manga (Direita -> Esquerda) */
    READ_MODE_DOUBLE_PAGE = 2,  /* Pagina Dupla (ideal para TV 16:9!) */
    READ_MODE_WEBTOON     = 3   /* Rolagem Vertical Continua (Webtoon) */
} ReadMode;

typedef enum FitMode {
    FIT_MODE_HEIGHT = 0,        /* Ajustar a altura da TV */
    FIT_MODE_WIDTH  = 1         /* Ajustar a largura da TV */
} FitMode;

typedef struct RendererStatus {
    int            archive_loaded;
    uint32_t       current_page;
    uint32_t       total_pages;
    CbzPageLayout  current_layout;
    ReadMode       read_mode;
    FitMode        fit_mode;
    int            rotation;            /* 0, 90, 180, 270 graus */
    float          zoom;
    float          dimmer_alpha;        /* 0.0f (brilho total) .. 0.75f (escuro noite) */
    float          webtoon_scroll_y;
    float          webtoon_max_scroll_y;
    uint32_t       active_slices_in_vram;
    uint32_t       total_slices_in_page;
    size_t         vram_used_bytes;
    int            prefetch_busy;
    CbzResult      last_error;
} RendererStatus;

/* Ciclo de vida */
int  renderer_init(void);
void renderer_shutdown(void);

/* Arquivo & Paginas */
CbzResult renderer_attach_archive(CbzArchive *archive, uint32_t start_page, ReadMode mode);
void      renderer_detach_archive(void);
CbzResult renderer_goto_page(uint32_t page_index);
CbzResult renderer_step_page(int step);

/* Modos de leitura, Fit e Dimmer */
CbzResult renderer_set_read_mode(ReadMode mode);
CbzResult renderer_cycle_read_mode(void);
void      renderer_toggle_fit_mode(void);
void      renderer_cycle_rotation(void);
int       renderer_get_rotation(void);
void      renderer_set_dimmer(float alpha);
float     renderer_get_dimmer(void);

/* Camera (Zoom, Pan e Scroll Webtoon) */
void renderer_update_camera(float pan_x, float pan_y, float zoom_in, float dt);
void renderer_reset_camera(void);

/* Ciclo de frame Tiny3D (clear_color_argb no formato 0xAARRGGBB) */
void renderer_begin_frame(uint32_t clear_color_argb);
void renderer_draw_current_page(void);
void renderer_end_frame(void);

/* Primitivas 2D com profundidade Z explicita (menor Z = mais na frente) */
void renderer_draw_rect_z(float x, float y, float w, float h, float z, uint32_t color_rgba);
void renderer_draw_border_z(float x, float y, float w, float h, float thick, float z, uint32_t color_rgba);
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
);

void renderer_get_status(RendererStatus *out_status);

#ifdef __cplusplus
}
#endif

#endif /* RENDERER_H */
