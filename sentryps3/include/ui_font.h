#ifndef UI_FONT_H
#define UI_FONT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Inicializa FreeType2 + libfont3d oficial do Tiny3D usando Roboto-Medium.ttf
 * (peso Medium nitido para TV 10-foot OLED, Latin-1 completo com acentos PT-BR)
 * e registra a largura real (advance) de cada glifo para centralizacao exata.
 */
int  ui_font_init(void);
void ui_font_shutdown(void);

/* Troca a fonte ativa sob demanda (descarrega a anterior da RAM e limpa o cache VRAM) */
void ui_font_set_language(int lang_id);

/* Mede a largura REAL exata em unidades virtuais (848x512) usando metricas do FreeType */
float ui_font_measure_width(int size_px, const char *text);

/* Desenha texto na coordenada (x, y) exata */
void ui_font_draw_z(float x, float y, float z, int size_px, uint32_t color_rgba, const char *text);

/* Desenha texto centralizado VERTICALMENTE em [box_y .. box_y + box_h], alinhado a esquerda em x */
void ui_font_draw_vcentered_z(
    float       x,
    float       box_y,
    float       box_h,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
);

/* Desenha texto truncado por LARGURA REAL em pixels (max_w), centralizado verticalmente */
void ui_font_draw_fit_vcentered_z(
    float       x,
    float       box_y,
    float       max_w,
    float       box_h,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
);

/* Desenha texto com rolagem horizontal suave (marquee) quando ultrapassa max_w */
void ui_font_draw_marquee_vcentered_z(
    float       x,
    float       box_y,
    float       max_w,
    float       box_h,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text,
    float       anim_sec
);

/* Desenha texto multilinha com quebra automatica por palavra (retorna total de linhas) */
int ui_font_draw_wrapped_z(
    float       x,
    float       y,
    float       max_w,
    float       line_h,
    int         max_lines,
    int         skip_lines,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
);

/* Desenha texto multilinha com rolagem vertical fluida em pixels + fade suave nas bordas */
int ui_font_draw_wrapped_smooth_z(
    float       x,
    float       box_y,
    float       max_w,
    float       box_h,
    float       line_h,
    float       scroll_px,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
);

/* Desenha texto centralizado HORIZONTAL e VERTICALMENTE dentro de uma caixa/pilula */
void ui_font_draw_centered_box_z(
    float       box_x,
    float       box_y,
    float       box_w,
    float       box_h,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
);

/* Compatibilidade: truncamento por contagem de caracteres */
void ui_font_draw_clipped_z(
    float       x,
    float       y,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text,
    int         max_chars
);

/* Compatibilidade: centralizado horizontalmente com metrica real */
void ui_font_draw_centered_z(
    float       x,
    float       y,
    float       box_w,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
);

#ifdef __cplusplus
}
#endif

#endif /* UI_FONT_H */
