/* ============================================================================
 * ui_gfx.c - Motor Grafico Moderno 10-Foot UI para RSX / Tiny3D
 *
 * Gera texturas SDF (Signed Distance Field) anti-aliased em tempo de boot
 * diretamente na VRAM (~380 KB total!) para entregar:
 *   - Cards, paineis, modais e botoes perfeitamente arredondados (9-slice)
 *   - Pilulas / capsulas semicirculares suaves
 *   - Halo neon / sombra difusa gaussiana ao redor de elementos focados
 *   - Capas com cantos arredondados sem custo de CPU por frame
 *   - 18 icones vetoriais SDF nitidos (48x48) + botoes PlayStation (X/O/Tri/Quad)
 *   - Fundo OLED pitch-black (#000000) com brilho ambiente ciano sutil
 * ============================================================================ */

#include "ui_gfx.h"
#include "cbz_config.h"
#include "sentry_theme.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <rsx/rsx.h>
#include <tiny3d.h>

/* Dimensoes das texturas procedurais SDF na VRAM (potencias de 2, alinhadas) */
#define TEX_ROUND_SZ     64U    /* 9-slice fill arredondado (corner = 24px) */
#define TEX_OUTLINE_SZ   64U    /* 9-slice borda arredondada */
#define TEX_GLOW_SZ      64U    /* 9-slice halo difuso gaussiano */
#define TEX_CORNER_SZ    32U    /* Mascara inversa de 1 canto (para arredondar capas) */
#define TEX_AMBIENT_SZ   128U   /* Brilho radial suave OLED */

#define ICON_CELL        48U
#define ICON_COLS        6U
#define ICON_ROWS        4U
#define ICON_ATLAS_TW    512U   /* Potencia de 2 estrita para RSX real (NV47) */
#define ICON_ATLAS_TH    256U   /* Potencia de 2 estrita para RSX real (NV47) */

#define PSBTN_CELL       32U
#define PSBTN_ATLAS_W    128U   /* 4 * 32 */
#define PSBTN_ATLAS_H    32U

typedef struct GfxTex {
    void    *ptr;
    u32      ofs;
    uint32_t w;
    uint32_t h;
    uint32_t stride;
} GfxTex;

static GfxTex  g_tex_round;
static GfxTex  g_tex_outline;
static GfxTex  g_tex_glow;
static GfxTex  g_tex_corner_mask;
static GfxTex  g_tex_ambient;
static GfxTex  g_tex_icons;
static GfxTex  g_tex_psbtns;
static uint8_t *g_gfx_vram_pool   = NULL;
static size_t   g_gfx_vram_cursor = 0U;
static int      g_gfx_ready       = 0;

#define GFX_VRAM_POOL_BYTES (1536U * 1024U) /* 1.5 MB dedicado via tiny3d_AllocTexture */

/* ============================================================================
 * Helpers Matematicos SDF (Signed Distance Field)
 * ============================================================================ */
static inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline float smoothstepf(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static float sd_round_box(float px, float py, float bx, float by, float r) {
    float qx = fabsf(px) - bx + r;
    float qy = fabsf(py) - by + r;
    float mx = (qx > 0.0f) ? qx : 0.0f;
    float my = (qy > 0.0f) ? qy : 0.0f;
    float inside = (qx > qy) ? qx : qy;
    if (inside > 0.0f) inside = 0.0f;
    return sqrtf(mx * mx + my * my) + inside - r;
}

static float sd_circle(float px, float py, float cx, float cy, float r) {
    float dx = px - cx;
    float dy = py - cy;
    return sqrtf(dx * dx + dy * dy) - r;
}

static float sd_segment(float px, float py, float ax, float ay, float bx, float by) {
    float pax = px - ax, pay = py - ay;
    float bax = bx - ax, bay = by - ay;
    float denom = bax * bax + bay * bay;
    float h = (denom > 1e-6f) ? clampf((pax * bax + pay * bay) / denom, 0.0f, 1.0f) : 0.0f;
    float dx = pax - bax * h;
    float dy = pay - bay * h;
    return sqrtf(dx * dx + dy * dy);
}

static float sd_triangle(float px, float py, float x0, float y0, float x1, float y1, float x2, float y2) {
    float d0 = sd_segment(px, py, x0, y0, x1, y1);
    float d1 = sd_segment(px, py, x1, y1, x2, y2);
    float d2 = sd_segment(px, py, x2, y2, x0, y0);
    float d = d0;
    if (d1 < d) d = d1;
    if (d2 < d) d = d2;

    /* Teste de sinal (ponto interno ao triangulo) */
    float c0 = (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
    float c1 = (x2 - x1) * (py - y1) - (y2 - y1) * (px - x1);
    float c2 = (x0 - x2) * (py - y2) - (y0 - y2) * (px - x2);
    int inside = ((c0 >= 0.0f && c1 >= 0.0f && c2 >= 0.0f) ||
                  (c0 <= 0.0f && c1 <= 0.0f && c2 <= 0.0f));
    return inside ? -d : d;
}

static float sd_star5(float px, float py, float r_outer, float r_inner) {
    float angle = atan2f(py, px) + 1.5707963f; /* Ponta superior apontando para cima */
    float len   = sqrtf(px * px + py * py);
    float sector = 1.25663706f; /* 2*pi/5 */
    float a = fmodf(angle + 6.2831853f, sector);
    if (a > sector * 0.5f) a = sector - a;
    float ax = 0.0f, ay = r_outer;
    float bx = r_inner * sinf(sector * 0.5f);
    float by = r_inner * cosf(sector * 0.5f);
    float qx = len * sinf(a);
    float qy = len * cosf(a);
    float d = sd_segment(qx, qy, ax, ay, bx, by);
    float cross = (bx - ax) * (qy - ay) - (by - ay) * (qx - ax);
    return (cross >= 0.0f) ? -d : d;
}

static int alloc_gfx_tex(GfxTex *t, uint32_t w, uint32_t h) {
    memset(t, 0, sizeof(*t));
    if (!g_gfx_vram_pool) return -1;
    uint32_t stride = (uint32_t)cbz_align_up((size_t)w * 4U, CBZ_RSX_STRIDE_ALIGN);
    size_t sz = (size_t)stride * (size_t)h;
    size_t aligned_cur = cbz_align_up(g_gfx_vram_cursor, CBZ_RSX_ADDR_ALIGN);
    if (aligned_cur + sz > GFX_VRAM_POOL_BYTES) return -1;

    void *ptr = g_gfx_vram_pool + aligned_cur;
    g_gfx_vram_cursor = aligned_cur + sz;
    memset(ptr, 0, sz);

    t->ptr    = ptr;
    t->ofs    = tiny3d_TextureOffset(ptr);
    t->w      = w;
    t->h      = h;
    t->stride = stride;
    return 0;
}

static void free_gfx_tex(GfxTex *t) {
    memset(t, 0, sizeof(*t));
}

/* ============================================================================
 * Geradores Procedurais de Texturas SDF na VRAM
 * ============================================================================ */
static void build_rounded_textures(void) {
    const float half = (float)TEX_ROUND_SZ * 0.5f;
    const float r    = 22.0f;

    for (uint32_t y = 0U; y < TEX_ROUND_SZ; ++y) {
        uint32_t *row_fill = (uint32_t *)((uint8_t *)g_tex_round.ptr   + (y * g_tex_round.stride));
        uint32_t *row_out  = (uint32_t *)((uint8_t *)g_tex_outline.ptr + (y * g_tex_outline.stride));
        uint32_t *row_glow = (uint32_t *)((uint8_t *)g_tex_glow.ptr    + (y * g_tex_glow.stride));

        for (uint32_t x = 0U; x < TEX_ROUND_SZ; ++x) {
            float px = ((float)x + 0.5f) - half;
            float py = ((float)y + 0.5f) - half;

            /* 1. Fill arredondado super suave (1px anti-aliasing) */
            float d_fill = sd_round_box(px, py, half - 1.5f, half - 1.5f, r);
            float a_fill = 1.0f - smoothstepf(-0.75f, 0.75f, d_fill);
            row_fill[x]  = cbz_pack_rsx_argb8888(255, 255, 255, (uint8_t)(a_fill * 255.0f));

            /* 2. Borda arredondada nitida (espessura ~3.5px na textura 64px) */
            float d_ring = fabsf(d_fill + 1.8f) - 1.7f;
            float a_out  = 1.0f - smoothstepf(-0.75f, 0.75f, d_ring);
            row_out[x]   = cbz_pack_rsx_argb8888(255, 255, 255, (uint8_t)(a_out * 255.0f));

            /* 3. Glow gaussiano suave para halo neon de foco */
            float d_glow = sd_round_box(px, py, 10.0f, 10.0f, 8.0f);
            float g_val  = (d_glow <= 0.0f) ? 1.0f : expf(-(d_glow * d_glow) / 145.0f);
            /* Atenua ate 0 exato na borda da textura para evitar recorte quadrado */
            float edge = 1.0f - smoothstepf(half - 4.0f, half - 0.5f, fmaxf(fabsf(px), fabsf(py)));
            float a_gl = clampf(g_val * edge, 0.0f, 1.0f);
            row_glow[x] = cbz_pack_rsx_argb8888(255, 255, 255, (uint8_t)(a_gl * 255.0f));
        }
    }

    /* 4. Mascara inversa de canto (quadrante superior-esquerdo): opaco FORA do arco! */
    for (uint32_t y = 0U; y < TEX_CORNER_SZ; ++y) {
        uint32_t *row = (uint32_t *)((uint8_t *)g_tex_corner_mask.ptr + (y * g_tex_corner_mask.stride));
        for (uint32_t x = 0U; x < TEX_CORNER_SZ; ++x) {
            float dx = ((float)x + 0.5f) - (float)TEX_CORNER_SZ;
            float dy = ((float)y + 0.5f) - (float)TEX_CORNER_SZ;
            float dist = sqrtf(dx * dx + dy * dy);
            float a = smoothstepf((float)TEX_CORNER_SZ - 1.2f, (float)TEX_CORNER_SZ + 0.6f, dist);
            row[x] = cbz_pack_rsx_argb8888(255, 255, 255, (uint8_t)(a * 255.0f));
        }
    }

    /* 5. Brilho radial ambiente para o fundo OLED */
    float ah = (float)TEX_AMBIENT_SZ * 0.5f;
    for (uint32_t y = 0U; y < TEX_AMBIENT_SZ; ++y) {
        uint32_t *row = (uint32_t *)((uint8_t *)g_tex_ambient.ptr + (y * g_tex_ambient.stride));
        for (uint32_t x = 0U; x < TEX_AMBIENT_SZ; ++x) {
            float dx = (((float)x + 0.5f) - ah) / ah;
            float dy = (((float)y + 0.5f) - ah) / ah;
            float r2 = dx * dx + dy * dy;
            float a  = (r2 >= 1.0f) ? 0.0f : powf(1.0f - sqrtf(r2), 2.2f);
            row[x] = cbz_pack_rsx_argb8888(255, 255, 255, (uint8_t)(a * 255.0f));
        }
    }
}

/* Avalia a distancia SDF normalizada [-1..+1] de cada um dos 18 icones */
static float eval_icon_sdf(UiIconId id, float x, float y) {
    switch (id) {
        case UI_ICON_SHIELD: {
            /* Escudo SENTRY moderno com ponta inferior */
            float top = sd_round_box(x, y + 0.22f, 0.64f, 0.42f, 0.14f);
            float bot = sd_triangle(x, y, -0.64f, 0.10f, 0.64f, 0.10f, 0.0f, 0.84f);
            float outer = (top < bot) ? top : bot;
            float inner = outer + 0.16f;
            float rim   = fmaxf(outer, -inner);
            float bar   = sd_segment(x, y, -0.24f, 0.02f, -0.04f, 0.24f) - 0.09f;
            float bar2  = sd_segment(x, y, -0.04f, 0.24f,  0.30f, -0.20f) - 0.09f;
            float chk   = (bar < bar2) ? bar : bar2;
            return (rim < chk) ? rim : chk;
        }
        case UI_ICON_BOOK: {
            /* Livro aberto (Estante / Lendo) */
            float lpage = sd_round_box(x + 0.36f, y, 0.34f, 0.54f, 0.10f);
            float rpage = sd_round_box(x - 0.36f, y, 0.34f, 0.54f, 0.10f);
            float lo = fmaxf(lpage, -(lpage + 0.13f));
            float ro = fmaxf(rpage, -(rpage + 0.13f));
            float d  = (lo < ro) ? lo : ro;
            float ln1 = sd_segment(x, y, -0.52f, -0.18f, -0.20f, -0.18f) - 0.055f;
            float ln2 = sd_segment(x, y, -0.52f,  0.08f, -0.20f,  0.08f) - 0.055f;
            float ln3 = sd_segment(x, y,  0.20f, -0.18f,  0.52f, -0.18f) - 0.055f;
            float ln4 = sd_segment(x, y,  0.20f,  0.08f,  0.52f,  0.08f) - 0.055f;
            if (ln1 < d) d = ln1;
            if (ln2 < d) d = ln2;
            if (ln3 < d) d = ln3;
            if (ln4 < d) d = ln4;
            return d;
        }
        case UI_ICON_CLOCK: {
            float ring = fabsf(sd_circle(x, y, 0.0f, 0.0f, 0.68f)) - 0.085f;
            float h1   = sd_segment(x, y, 0.0f, 0.0f, 0.0f, -0.40f) - 0.075f;
            float h2   = sd_segment(x, y, 0.0f, 0.0f, 0.32f, 0.18f) - 0.075f;
            float d = (ring < h1) ? ring : h1;
            return (h2 < d) ? h2 : d;
        }
        case UI_ICON_TROPHY: {
            float cup  = sd_round_box(x, y + 0.24f, 0.40f, 0.40f, 0.16f);
            float stem = sd_round_box(x, y - 0.32f, 0.11f, 0.24f, 0.03f);
            float base = sd_round_box(x, y - 0.62f, 0.42f, 0.10f, 0.05f);
            float hl   = fabsf(sd_circle(x, y, -0.46f, -0.24f, 0.22f)) - 0.07f;
            float hr   = fabsf(sd_circle(x, y,  0.46f, -0.24f, 0.22f)) - 0.07f;
            float d = cup;
            if (stem < d) d = stem;
            if (base < d) d = base;
            if (hl   < d) d = hl;
            if (hr   < d) d = hr;
            return d;
        }
        case UI_ICON_FOLDER: {
            float body = sd_round_box(x, y - 0.10f, 0.72f, 0.48f, 0.12f);
            float tab  = sd_round_box(x + 0.30f, y + 0.44f, 0.34f, 0.16f, 0.08f);
            return (body < tab) ? body : tab;
        }
        case UI_ICON_GEAR: {
            float a = atan2f(y, x);
            float teeth = 0.09f * cosf(a * 8.0f);
            float outer = sd_circle(x, y, 0.0f, 0.0f, 0.62f + teeth);
            float hole  = sd_circle(x, y, 0.0f, 0.0f, 0.26f);
            return fmaxf(outer, -hole);
        }
        case UI_ICON_STAR:
            return sd_star5(x, y, 0.78f, 0.34f);
        case UI_ICON_CHECK: {
            float ring = fabsf(sd_circle(x, y, 0.0f, 0.0f, 0.70f)) - 0.08f;
            float s1   = sd_segment(x, y, -0.34f, 0.04f, -0.06f, 0.32f) - 0.09f;
            float s2   = sd_segment(x, y, -0.06f, 0.32f,  0.38f, -0.24f) - 0.09f;
            float d = (ring < s1) ? ring : s1;
            return (s2 < d) ? s2 : d;
        }
        case UI_ICON_PLAY:
            return sd_triangle(x, y, -0.40f, -0.60f, -0.40f, 0.60f, 0.62f, 0.0f) - 0.04f;
        case UI_ICON_SORT: {
            float l1 = sd_segment(x, y, -0.62f, -0.40f, 0.62f, -0.40f) - 0.085f;
            float l2 = sd_segment(x, y, -0.62f,  0.00f, 0.26f,  0.00f) - 0.085f;
            float l3 = sd_segment(x, y, -0.62f,  0.40f, -0.10f, 0.40f) - 0.085f;
            float d = (l1 < l2) ? l1 : l2;
            return (l3 < d) ? l3 : d;
        }
        case UI_ICON_FILTER: {
            float top = sd_triangle(x, y, -0.68f, -0.56f, 0.68f, -0.56f, 0.0f, 0.24f);
            float st  = sd_round_box(x, y - 0.34f, 0.14f, 0.34f, 0.05f);
            return (top < st) ? top : st;
        }
        case UI_ICON_SUN: {
            float core = sd_circle(x, y, 0.0f, 0.0f, 0.32f);
            float a = atan2f(y, x);
            float ray_a = fmodf(a + 6.2831853f, 0.785398f) - 0.392699f;
            float r = sqrtf(x * x + y * y);
            float rx = r * cosf(ray_a);
            float ry = r * sinf(ray_a);
            float ray = sd_segment(rx, ry, 0.48f, 0.0f, 0.72f, 0.0f) - 0.065f;
            return (core < ray) ? core : ray;
        }
        case UI_ICON_GAMEPAD: {
            float b  = sd_round_box(x, y, 0.74f, 0.40f, 0.26f);
            float h1 = sd_circle(x, y, -0.34f, 0.0f, 0.11f);
            float h2 = sd_circle(x, y,  0.34f, 0.0f, 0.11f);
            return fmaxf(b, -fminf(h1, h2));
        }
        case UI_ICON_BOLT: {
            float t1 = sd_triangle(x, y, 0.18f, -0.78f, -0.44f, 0.08f, 0.08f, 0.08f);
            float t2 = sd_triangle(x, y, -0.18f, 0.78f, 0.44f, -0.08f, -0.08f, -0.08f);
            return (t1 < t2) ? t1 : t2;
        }
        case UI_ICON_FIRE: {
            float c1 = sd_circle(x, y, 0.0f, 0.22f, 0.48f);
            float t1 = sd_triangle(x, y, -0.44f, 0.16f, 0.44f, 0.16f, 0.0f, -0.76f);
            float outer = (c1 < t1) ? c1 : t1;
            float inner = sd_circle(x, y, 0.0f, 0.32f, 0.20f);
            return fmaxf(outer, -inner);
        }
        case UI_ICON_CROWN: {
            float base = sd_round_box(x, y - 0.44f, 0.66f, 0.16f, 0.05f);
            float p1 = sd_triangle(x, y, -0.66f, 0.32f, -0.20f, 0.32f, -0.58f, -0.46f);
            float p2 = sd_triangle(x, y, -0.32f, 0.32f,  0.32f, 0.32f,  0.00f, -0.62f);
            float p3 = sd_triangle(x, y,  0.20f, 0.32f,  0.66f, 0.32f,  0.58f, -0.46f);
            float d = base;
            if (p1 < d) d = p1;
            if (p2 < d) d = p2;
            if (p3 < d) d = p3;
            return d;
        }
        case UI_ICON_EYE: {
            float top = sd_circle(x, y, 0.0f,  0.52f, 0.92f);
            float bot = sd_circle(x, y, 0.0f, -0.52f, 0.92f);
            float eye = fmaxf(top, bot);
            float rim = fabsf(eye) - 0.08f;
            float pup = sd_circle(x, y, 0.0f, 0.0f, 0.24f);
            return (rim < pup) ? rim : pup;
        }
        case UI_ICON_MOON: {
            float c1 = sd_circle(x, y, -0.05f, 0.0f, 0.66f);
            float c2 = sd_circle(x, y,  0.32f, -0.22f, 0.56f);
            return fmaxf(c1, -c2);
        }
        case UI_ICON_MONKEY: {
            /* Cabeca + orelhas laterais do macaquinho */
            float head = sd_circle(x, y, 0.0f, 0.04f, 0.56f);
            float ear_l = sd_circle(x, y, -0.58f, -0.04f, 0.25f);
            float ear_r = sd_circle(x, y,  0.58f, -0.04f, 0.25f);
            float ears = fminf(ear_l, ear_r);
            float ear_hole = fminf(sd_circle(x, y, -0.58f, -0.04f, 0.11f),
                                   sd_circle(x, y,  0.58f, -0.04f, 0.11f));
            float sil = fminf(head, fmaxf(ears, -ear_hole));
            /* Patinhas cobrindo os olhos (recorte fino ao redor para destacar as maos!) */
            float paw_l = sd_round_box(x + 0.24f, y + 0.08f, 0.18f, 0.22f, 0.12f);
            float paw_r = sd_round_box(x - 0.24f, y + 0.08f, 0.18f, 0.22f, 0.12f);
            float paws = fminf(paw_l, paw_r);
            float gap = paws - 0.07f;
            /* Recorte do sorriso no focinho */
            float mouth = sd_round_box(x, y - 0.34f, 0.14f, 0.04f, 0.03f);
            float base = fmaxf(sil, -fminf(gap, mouth));
            return fminf(base, paws);
        }
        default:
            return sd_circle(x, y, 0.0f, 0.0f, 0.5f);
    }
}

static void build_icon_atlas(void) {
    for (int id = 0; id < UI_ICON_COUNT; ++id) {
        uint32_t ox = (uint32_t)(id % (int)ICON_COLS) * ICON_CELL;
        uint32_t oy = (uint32_t)(id / (int)ICON_COLS) * ICON_CELL;

        for (uint32_t py = 0U; py < ICON_CELL; ++py) {
            uint32_t *row = (uint32_t *)((uint8_t *)g_tex_icons.ptr + ((oy + py) * g_tex_icons.stride)) + ox;
            float ny = (((float)py + 0.5f) / (float)ICON_CELL) * 2.0f - 1.0f;
            for (uint32_t px = 0U; px < ICON_CELL; ++px) {
                float nx = (((float)px + 0.5f) / (float)ICON_CELL) * 2.0f - 1.0f;
                float d = eval_icon_sdf((UiIconId)id, nx, ny);
                float a = 1.0f - smoothstepf(-0.045f, 0.045f, d);
                row[px] = cbz_pack_rsx_argb8888(255, 255, 255, (uint8_t)(a * 255.0f));
            }
        }
    }
}

static void build_ps_button_atlas(void) {
    /* 0=Cross (Azul), 1=Circle (Coral), 2=Triangle (Esmeralda), 3=Square (Rosa) */
    static const uint8_t cols[4][3] = {
        {  96, 175, 255 }, /* Cross */
        { 255, 105, 115 }, /* Circle */
        {  52, 211, 153 }, /* Triangle */
        { 232, 121, 249 }  /* Square */
    };

    for (int b = 0; b < 4; ++b) {
        uint32_t ox = (uint32_t)b * PSBTN_CELL;
        for (uint32_t py = 0U; py < PSBTN_CELL; ++py) {
            uint32_t *row = (uint32_t *)((uint8_t *)g_tex_psbtns.ptr + (py * g_tex_psbtns.stride)) + ox;
            float ny = (((float)py + 0.5f) / (float)PSBTN_CELL) * 2.0f - 1.0f;
            for (uint32_t px = 0U; px < PSBTN_CELL; ++px) {
                float nx = (((float)px + 0.5f) / (float)PSBTN_CELL) * 2.0f - 1.0f;
                float bg_d = sd_circle(nx, ny, 0.0f, 0.0f, 0.90f);
                float bg_a = 1.0f - smoothstepf(-0.06f, 0.06f, bg_d);

                float sym_d = 1.0f;
                if (b == 0) {
                    float s1 = sd_segment(nx, ny, -0.38f, -0.38f,  0.38f,  0.38f) - 0.11f;
                    float s2 = sd_segment(nx, ny,  0.38f, -0.38f, -0.38f,  0.38f) - 0.11f;
                    sym_d = (s1 < s2) ? s1 : s2;
                } else if (b == 1) {
                    sym_d = fabsf(sd_circle(nx, ny, 0.0f, 0.0f, 0.44f)) - 0.11f;
                } else if (b == 2) {
                    float tri = sd_triangle(nx, ny, 0.0f, -0.50f, 0.48f, 0.36f, -0.48f, 0.36f);
                    sym_d = fabsf(tri) - 0.095f;
                } else {
                    float sq = sd_round_box(nx, ny, 0.42f, 0.42f, 0.05f);
                    sym_d = fabsf(sq) - 0.095f;
                }

                float sym_a = 1.0f - smoothstepf(-0.06f, 0.06f, sym_d);

                /* Mistura fundo escuro circular (#161920) com simbolo colorido */
                float r = 22.0f * (1.0f - sym_a) + (float)cols[b][0] * sym_a;
                float g = 25.0f * (1.0f - sym_a) + (float)cols[b][1] * sym_a;
                float bl = 32.0f * (1.0f - sym_a) + (float)cols[b][2] * sym_a;
                float out_a = clampf(bg_a * (0.90f + 0.10f * sym_a), 0.0f, 1.0f);
                row[px] = cbz_pack_rsx_argb8888((uint8_t)r, (uint8_t)g, (uint8_t)bl, (uint8_t)(out_a * 255.0f));
            }
        }
    }
}

/* ============================================================================
 * Ciclo de Vida Publico
 * ============================================================================ */
int ui_gfx_init(void) {
    if (g_gfx_ready) return 0;

    if (!g_gfx_vram_pool) {
        g_gfx_vram_pool = (uint8_t *)tiny3d_AllocTexture(GFX_VRAM_POOL_BYTES);
        if (!g_gfx_vram_pool) return -1;
    }
    g_gfx_vram_cursor = 0U;

    if (alloc_gfx_tex(&g_tex_round,       TEX_ROUND_SZ,   TEX_ROUND_SZ)   != 0) return -1;
    if (alloc_gfx_tex(&g_tex_outline,     TEX_OUTLINE_SZ, TEX_OUTLINE_SZ) != 0) return -2;
    if (alloc_gfx_tex(&g_tex_glow,        TEX_GLOW_SZ,    TEX_GLOW_SZ)    != 0) return -3;
    if (alloc_gfx_tex(&g_tex_corner_mask, TEX_CORNER_SZ,  TEX_CORNER_SZ)  != 0) return -4;
    if (alloc_gfx_tex(&g_tex_ambient,     TEX_AMBIENT_SZ, TEX_AMBIENT_SZ) != 0) return -5;
    if (alloc_gfx_tex(&g_tex_icons,       ICON_ATLAS_TW,  ICON_ATLAS_TH)  != 0) return -6;
    if (alloc_gfx_tex(&g_tex_psbtns,      PSBTN_ATLAS_W,  PSBTN_ATLAS_H)  != 0) return -7;

    build_rounded_textures();
    build_icon_atlas();
    build_ps_button_atlas();

    g_gfx_ready = 1;
    return 0;
}

void ui_gfx_shutdown(void) {
    if (!g_gfx_ready) return;
    free_gfx_tex(&g_tex_round);
    free_gfx_tex(&g_tex_outline);
    free_gfx_tex(&g_tex_glow);
    free_gfx_tex(&g_tex_corner_mask);
    free_gfx_tex(&g_tex_ambient);
    free_gfx_tex(&g_tex_icons);
    free_gfx_tex(&g_tex_psbtns);
    g_gfx_ready = 0;
}

/* ============================================================================
 * Primitivas de Desenho RSX (1 Quad por tiny3d_SetPolygon -> 100% Estavel)
 * ============================================================================ */
static inline void emit_quad_vertices(
    float x, float y, float w, float h, float z,
    float u0, float v0, float u1, float v1,
    uint32_t col
) {
    tiny3d_VertexPos(x,     y,     z); tiny3d_VertexColor(col); tiny3d_VertexTexture(u0, v0);
    tiny3d_VertexPos(x + w, y,     z); tiny3d_VertexColor(col); tiny3d_VertexTexture(u1, v0);
    tiny3d_VertexPos(x + w, y + h, z); tiny3d_VertexColor(col); tiny3d_VertexTexture(u1, v1);
    tiny3d_VertexPos(x,     y + h, z); tiny3d_VertexColor(col); tiny3d_VertexTexture(u0, v1);
}

static void draw_tex_subquad(
    const GfxTex *t,
    float x, float y, float w, float h, float z,
    float u0, float v0, float u1, float v1,
    uint32_t col
) {
    if (w <= 0.1f || h <= 0.1f) return;
    tiny3d_SetTextureWrap(0, t->ofs, t->w, t->h, t->stride,
                          TINY3D_TEX_FORMAT_A8R8G8B8, TEXTWRAP_CLAMP, TEXTWRAP_CLAMP, 1);
    tiny3d_SetPolygon(TINY3D_QUADS);
        emit_quad_vertices(x, y, w, h, z, u0, v0, u1, v1, col);
    tiny3d_End();
}

static void draw_9slice(
    const GfxTex *t,
    float x, float y, float w, float h,
    float corner_px, float uv_inset,
    float z, uint32_t col
) {
    if (!g_gfx_ready || w <= 0.5f || h <= 0.5f) return;
    float c = corner_px;
    if (c > w * 0.5f) c = w * 0.5f;
    if (c > h * 0.5f) c = h * 0.5f;

    float xs[4] = { x, x + c, x + w - c, x + w };
    float ys[4] = { y, y + c, y + h - c, y + h };
    float us[4] = { 0.0f, uv_inset, 1.0f - uv_inset, 1.0f };
    float vs[4] = { 0.0f, uv_inset, 1.0f - uv_inset, 1.0f };

    /* 1 unico SetTexture + 1 unico batch RSX (36 vertices) para todos os 9 quads! */
    tiny3d_SetTextureWrap(0, t->ofs, t->w, t->h, t->stride,
                          TINY3D_TEX_FORMAT_A8R8G8B8, TEXTWRAP_CLAMP, TEXTWRAP_CLAMP, 1);
    tiny3d_SetPolygon(TINY3D_QUADS);
    for (int gy = 0; gy < 3; ++gy) {
        float qh = ys[gy + 1] - ys[gy];
        if (qh <= 0.1f) continue;
        for (int gx = 0; gx < 3; ++gx) {
            float qw = xs[gx + 1] - xs[gx];
            if (qw <= 0.1f) continue;
            emit_quad_vertices(xs[gx], ys[gy], qw, qh, z,
                               us[gx], vs[gy], us[gx + 1], vs[gy + 1], col);
        }
    }
    tiny3d_End();
}

void ui_gfx_draw_oled_ambient_bg(float time_sec) {
    if (!g_gfx_ready) return;
    /* Fundo degrade OLED Navy acelerado na RSX (#0E1525 -> #07090F -> #040509) */
    ui_gfx_draw_vgradient_z(0.0f, 0.0f,   848.0f, 256.0f, Z_BG + 2.0f, 0x0E1525FFU, 0x07090FFFU);
    ui_gfx_draw_vgradient_z(0.0f, 256.0f, 848.0f, 256.0f, Z_BG + 2.0f, 0x07090FFFU, 0x040509FFU);

    float pulse = 0.85f + 0.15f * sinf(time_sec * 1.1f);
    /* Halo ciano suave no topo esquerdo e halo roxo neon no canto inferior direito */
    draw_tex_subquad(&g_tex_ambient, -140.0f, -140.0f, 580.0f, 380.0f, Z_BG,
                     0.0f, 0.0f, 1.0f, 1.0f, ui_col_alpha(0x00E5FF26U, pulse));
    draw_tex_subquad(&g_tex_ambient, 440.0f, 220.0f, 520.0f, 360.0f, Z_BG,
                     0.0f, 0.0f, 1.0f, 1.0f, ui_col_alpha(0xA855F71EU, 1.8f - pulse));
}

void ui_gfx_draw_vgradient_z(float x, float y, float w, float h, float z,
                             uint32_t col_top, uint32_t col_bot) {
    tiny3d_SetPolygon(TINY3D_QUADS);
        tiny3d_VertexPos(x,     y,     z); tiny3d_VertexColor(col_top);
        tiny3d_VertexPos(x + w, y,     z); tiny3d_VertexColor(col_top);
        tiny3d_VertexPos(x + w, y + h, z); tiny3d_VertexColor(col_bot);
        tiny3d_VertexPos(x,     y + h, z); tiny3d_VertexColor(col_bot);
    tiny3d_End();
}

void ui_gfx_draw_rounded_rect_z(float x, float y, float w, float h,
                                float radius, float z, uint32_t color_rgba) {
    draw_9slice(&g_tex_round, x, y, w, h, radius, 24.0f / 64.0f, z, color_rgba);
}

void ui_gfx_draw_rounded_outline_z(float x, float y, float w, float h,
                                   float radius, float z, uint32_t color_rgba) {
    draw_9slice(&g_tex_outline, x, y, w, h, radius, 24.0f / 64.0f, z, color_rgba);
}

void ui_gfx_draw_pill_z(float x, float y, float w, float h, float z,
                        uint32_t fill_rgba, uint32_t border_rgba) {
    float r = h * 0.5f;
    if ((fill_rgba & 0xFFU) > 0U) {
        ui_gfx_draw_rounded_rect_z(x, y, w, h, r, z, fill_rgba);
    }
    if ((border_rgba & 0xFFU) > 0U) {
        ui_gfx_draw_rounded_outline_z(x, y, w, h, r, z - 0.5f, border_rgba);
    }
}

void ui_gfx_draw_soft_glow_z(float x, float y, float w, float h,
                             float spread, float z, uint32_t color_rgba) {
    draw_9slice(&g_tex_glow, x - spread, y - spread, w + spread * 2.0f, h + spread * 2.0f,
                spread + 10.0f, 22.0f / 64.0f, z, color_rgba);
}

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
) {
    if (tex_w == 0U || tex_h == 0U || w <= 0.5f || h <= 0.5f) return;

    /* Center-Crop UV (Aspect Fill) compensando aspect ratio real da TV 16:9:
     * Nunca achata nem estica a arte da capa! */
    float real_aspect = 16.0f / 9.0f;
    if (Video_Resolution.width > 0 && Video_Resolution.height > 0) {
        real_aspect = (float)Video_Resolution.width / (float)Video_Resolution.height;
    }
    float aspect_corr = real_aspect / (848.0f / 512.0f);

    float box_aspect = (w * aspect_corr) / h;
    float img_aspect = (float)tex_w / (float)tex_h;

    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    if (img_aspect > box_aspect) {
        /* Imagem mais larga que o box -> recorta levemente esquerda/direita */
        float keep_u = box_aspect / img_aspect;
        u0 = (1.0f - keep_u) * 0.5f;
        u1 = 1.0f - u0;
    } else if (box_aspect > img_aspect) {
        /* Imagem mais alta que o box -> recorta levemente topo/base (prioriza topo da capa) */
        float keep_v = img_aspect / box_aspect;
        v0 = (1.0f - keep_v) * 0.25f;
        v1 = v0 + keep_v;
    }

    /* 1. Desenha a capa real com Center-Crop sem distorcao */
    tiny3d_SetTextureWrap(0, rsx_offset, tex_w, tex_h, tex_stride,
                          TINY3D_TEX_FORMAT_A8R8G8B8, TEXTWRAP_CLAMP, TEXTWRAP_CLAMP, 1);
    tiny3d_SetPolygon(TINY3D_QUADS);
        emit_quad_vertices(x, y, w, h, z, u0, v0, u1, v1, 0xFFFFFFFFU);
    tiny3d_End();

    /* 2. Recorta suavemente os 4 cantos em 1 unico batch RSX */
    if (g_gfx_ready && radius > 1.0f) {
        float mz = z - 0.6f;
        tiny3d_SetTextureWrap(0, g_tex_corner_mask.ofs, g_tex_corner_mask.w, g_tex_corner_mask.h,
                              g_tex_corner_mask.stride, TINY3D_TEX_FORMAT_A8R8G8B8,
                              TEXTWRAP_CLAMP, TEXTWRAP_CLAMP, 1);
        tiny3d_SetPolygon(TINY3D_QUADS);
            emit_quad_vertices(x,              y,              radius, radius, mz, 0.0f, 0.0f, 1.0f, 1.0f, card_bg_rgba);
            emit_quad_vertices(x + w - radius, y,              radius, radius, mz, 1.0f, 0.0f, 0.0f, 1.0f, card_bg_rgba);
            emit_quad_vertices(x,              y + h - radius, radius, radius, mz, 0.0f, 1.0f, 1.0f, 0.0f, card_bg_rgba);
            emit_quad_vertices(x + w - radius, y + h - radius, radius, radius, mz, 1.0f, 1.0f, 0.0f, 0.0f, card_bg_rgba);
        tiny3d_End();
    }
}

void ui_gfx_draw_icon_z(UiIconId icon, float x, float y, float size, float z, uint32_t color_rgba) {
    if (!g_gfx_ready || icon < 0 || icon >= UI_ICON_COUNT) return;
    int col = (int)icon % (int)ICON_COLS;
    int row = (int)icon / (int)ICON_COLS;

    float u0 = ((float)(col * (int)ICON_CELL) + 0.5f) / (float)ICON_ATLAS_TW;
    float v0 = ((float)(row * (int)ICON_CELL) + 0.5f) / (float)ICON_ATLAS_TH;
    float u1 = ((float)((col + 1) * (int)ICON_CELL) - 0.5f) / (float)ICON_ATLAS_TW;
    float v1 = ((float)((row + 1) * (int)ICON_CELL) - 0.5f) / (float)ICON_ATLAS_TH;

    /* Compensa levemente o aspect ratio 16:9 no espaco virtual 848x512 para icones 1:1 redondos */
    float w = size * 0.93f;
    draw_tex_subquad(&g_tex_icons, x, y, w, size, z, u0, v0, u1, v1, color_rgba);
}

void ui_gfx_draw_ps_btn_z(PsButtonIcon btn, float x, float y, float size, float z) {
    if (!g_gfx_ready || btn < 0 || btn > 3) return;
    float u0 = ((float)((int)btn * (int)PSBTN_CELL) + 0.5f) / (float)PSBTN_ATLAS_W;
    float u1 = ((float)(((int)btn + 1) * (int)PSBTN_CELL) - 0.5f) / (float)PSBTN_ATLAS_W;
    float w  = size * 0.93f;
    draw_tex_subquad(&g_tex_psbtns, x, y, w, size, z, u0, 0.02f, u1, 0.98f, 0xFFFFFFFFU);
}
