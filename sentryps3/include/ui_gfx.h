#ifndef UI_GFX_H
#define UI_GFX_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Biblioteca de 18 Icones Vetoriais SDF Anti-Aliased (48x48 cada no atlas RSX) */
typedef enum UiIconId {
    UI_ICON_SHIELD  = 0,    /* Escudo SENTRY */
    UI_ICON_BOOK    = 1,    /* Livro aberto (Estante / Lendo) */
    UI_ICON_CLOCK   = 2,    /* Relogio (Historico / Vou Ler) */
    UI_ICON_TROPHY  = 3,    /* Trofeu (Central / Conquistas / Pop-up) */
    UI_ICON_FOLDER  = 4,    /* Pasta (Explorar) */
    UI_ICON_GEAR    = 5,    /* Engrenagem (Ajustes) */
    UI_ICON_STAR    = 6,    /* Estrela 5 pontas (Favorito) */
    UI_ICON_CHECK   = 7,    /* Checkmark (Lido / Concluido) */
    UI_ICON_PLAY    = 8,    /* Play triangulo (Ler / Retomar) */
    UI_ICON_SORT    = 9,    /* Ordenacao */
    UI_ICON_FILTER  = 10,   /* Filtro de Formato */
    UI_ICON_SUN     = 11,   /* Brilho / Dimmer OLED */
    UI_ICON_GAMEPAD = 12,   /* DualShock 3 / Vibracao */
    UI_ICON_BOLT    = 13,   /* Raio (Maratona / Velocista) */
    UI_ICON_FIRE    = 14,   /* Chama (Sequencia / Constante) */
    UI_ICON_CROWN   = 15,   /* Coroa (Centuriao / Lenda) */
    UI_ICON_EYE     = 16,   /* Auto-crop / Visualizacao */
    UI_ICON_MOON    = 17,   /* Coruja / Noturno */
    UI_ICON_MONKEY  = 18,   /* Macaquinho (Obra Oculta) */
    UI_ICON_COUNT   = 19
} UiIconId;

/* Botao PlayStation estilizado para legendas de rodape */
typedef enum PsButtonIcon {
    PS_BTN_CROSS    = 0,    /* X azul */
    PS_BTN_CIRCLE   = 1,    /* O coral/vermelho */
    PS_BTN_TRIANGLE = 2,    /* Triangulo verde esmeralda */
    PS_BTN_SQUARE   = 3     /* Quadrado rosa/violeta */
} PsButtonIcon;

/**
 * Gera os sprites SDF anti-aliased (cards arredondados, bordas, pilulas,
 * glow gaussiano, mascara de cantos, brilho radial e atlas de 18 icones)
 * diretamente na VRAM do RSX (< 5 ms na inicializacao).
 * Deve ser chamado apos renderer_init().
 */
int  ui_gfx_init(void);
void ui_gfx_shutdown(void);

/* Fundo OLED premium (#000000) com halo ambiente ciano sutil no topo */
void ui_gfx_draw_oled_ambient_bg(float time_sec);

/* Gradiente vertical acelerado por hardware (RSX vertex colors) */
void ui_gfx_draw_vgradient_z(float x, float y, float w, float h, float z,
                             uint32_t col_top, uint32_t col_bot);

/* Retangulo perfeitamente arredondado (9-slice SDF anti-aliased) */
void ui_gfx_draw_rounded_rect_z(float x, float y, float w, float h,
                                float radius, float z, uint32_t color_rgba);

/* Borda arredondada nitida (9-slice SDF anti-aliased) */
void ui_gfx_draw_rounded_outline_z(float x, float y, float w, float h,
                                   float radius, float z, uint32_t color_rgba);

/* Capsula / Pilula perfeitamente semicircular com preenchimento + borda opcional */
void ui_gfx_draw_pill_z(float x, float y, float w, float h, float z,
                        uint32_t fill_rgba, uint32_t border_rgba);

/* Halo Neon / Sombra difusa gaussiana ao redor de cards/botoes focados */
void ui_gfx_draw_soft_glow_z(float x, float y, float w, float h,
                             float spread, float z, uint32_t color_rgba);

/* Capa de mangá/HQ com cantos arredondados (recorte suave sobre a textura da capa) */
void ui_gfx_draw_rounded_cover_z(
    uint32_t rsx_offset,
    uint32_t tex_w,
    uint32_t tex_h,
    uint32_t tex_stride,
    float    x,
    float    y,
    float    w,
    float    h,
    float    radius,
    float    z,
    uint32_t card_bg_rgba
);

/* Desenha um dos 18 icones vetoriais SDF coloridos com anti-aliasing */
void ui_gfx_draw_icon_z(UiIconId icon, float x, float y, float size, float z, uint32_t color_rgba);

/* Desenha icone circular colorido de botao PlayStation (X, O, Tri, Quad) */
void ui_gfx_draw_ps_btn_z(PsButtonIcon btn, float x, float y, float size, float z);

/* Helper para multiplicar canal alpha de uma cor 0xRRGGBBAA */
static inline uint32_t ui_col_alpha(uint32_t rgba, float alpha_scale) {
    if (alpha_scale <= 0.0f) return rgba & 0xFFFFFF00U;
    if (alpha_scale >= 1.0f) return rgba;
    uint32_t a = (uint32_t)((float)(rgba & 0xFFU) * alpha_scale);
    if (a > 255U) a = 255U;
    return (rgba & 0xFFFFFF00U) | a;
}

#ifdef __cplusplus
}
#endif

#endif /* UI_GFX_H */
