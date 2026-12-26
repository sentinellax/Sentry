/* ============================================================================
 * ui_font.c - Motor TrueType UTF-8 Desacoplado (FreeType2 + Tiny3D RSX Atlas)
 *             Cache dinamico de 1024 glifos Unicode nos mesmos 4 MB de VRAM,
 *             carga sob demanda da fonte do idioma ativo e suporte CJK/Cir/Lat
 * ============================================================================ */

#include "ui_font.h"
#include "sentry_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <tiny3d.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include "font_ttf.h"

#define TTF_CELL_SIZE       32
#define TTF_PIXEL_SIZE      25
#define TTF_BASELINE_Y      25
#define ATLAS_GRID          32
#define ATLAS_TEX_W         (ATLAS_GRID * TTF_CELL_SIZE) /* 1024 */
#define ATLAS_TEX_H         (ATLAS_GRID * TTF_CELL_SIZE) /* 1024 */
#define ATLAS_STRIDE        (ATLAS_TEX_W * 4)            /* 4096 */
#define ATLAS_MAX_SLOTS     (ATLAS_GRID * ATLAS_GRID)    /* 1024 */
#define FONT_VRAM_POOL_SIZE (4U * 1024U * 1024U)         /* 4 MB exatos */

typedef struct GlyphSlot {
    uint32_t cp;
    uint32_t lru_tick;
    uint8_t  adv;
    uint8_t  used;
} GlyphSlot;

static FT_Library g_ft_lib      = NULL;
static FT_Face    g_base_face   = NULL; /* Roboto-Medium embutida */
static FT_Face    g_extra_face  = NULL; /* Fonte extra do idioma ativo (TR/RU, KO, JA) */
static uint8_t   *g_extra_buf   = NULL;
static int        g_cur_lang    = -1;
static int        g_ft_ready    = 0;

static uint32_t  *g_atlas_ptr   = NULL;
static u32        g_atlas_ofs   = 0;
static GlyphSlot  g_slots[ATLAS_MAX_SLOTS];
static int16_t    g_ascii_slot[128];
static uint32_t   g_lru_clock   = 1U;
static float      g_cap_center_ratio = 0.49f;

static int calc_font_sx(int size_px) {
    int sx = (int)((float)size_px * 0.90f);
    return (sx < 8) ? 8 : sx;
}

static int calc_font_sy(int size_px) {
    return (size_px < 8) ? 8 : size_px;
}

static uint32_t utf8_next_cp(const char **p_in) {
    const unsigned char *p = (const unsigned char *)(*p_in);
    if (!p || *p == 0U) return 0U;

    unsigned char c = *p;
    uint32_t cp = '?';
    if (c < 0x80U) {
        cp = c;
        p += 1;
    } else if ((c & 0xE0U) == 0xC0U && (p[1] & 0xC0U) == 0x80U) {
        cp = ((uint32_t)(c & 0x1FU) << 6) | (uint32_t)(p[1] & 0x3FU);
        p += 2;
    } else if ((c & 0xF0U) == 0xE0U && (p[1] & 0xC0U) == 0x80U && (p[2] & 0xC0U) == 0x80U) {
        cp = ((uint32_t)(c & 0x0FU) << 12) | ((uint32_t)(p[1] & 0x3FU) << 6) | (uint32_t)(p[2] & 0x3FU);
        p += 3;
    } else if ((c & 0xF8U) == 0xF0U && (p[1] & 0xC0U) == 0x80U && (p[2] & 0xC0U) == 0x80U && (p[3] & 0xC0U) == 0x80U) {
        cp = ((uint32_t)(c & 0x07U) << 18) | ((uint32_t)(p[1] & 0x3FU) << 12) |
             ((uint32_t)(p[2] & 0x3FU) << 6) | (uint32_t)(p[3] & 0x3FU);
        p += 4;
    } else {
        p += 1;
    }

    if (cp == 0x2022U) cp = 0x00B7U;
    *p_in = (const char *)p;
    return cp;
}

static size_t utf8_to_cps(const char *text, uint32_t *out, size_t max_cps) {
    if (!text || !out || max_cps == 0U) return 0U;
    size_t n = 0U;
    const char *p = text;
    while (*p && n < max_cps) {
        uint32_t cp = utf8_next_cp(&p);
        if (cp == 0U) break;
        out[n++] = cp;
    }
    return n;
}

static void clear_glyph_cache(void) {
    memset(g_slots, 0, sizeof(g_slots));
    for (int i = 0; i < 128; ++i) g_ascii_slot[i] = -1;
    g_lru_clock = 1U;
}

static void rasterize_slot(int slot_idx, uint32_t cp) {
    int col = slot_idx % ATLAS_GRID;
    int row = slot_idx / ATLAS_GRID;
    uint32_t *cell_base = g_atlas_ptr + ((size_t)row * TTF_CELL_SIZE * ATLAS_TEX_W) + ((size_t)col * TTF_CELL_SIZE);

    for (int y = 0; y < TTF_CELL_SIZE; ++y) {
        memset(cell_base + ((size_t)y * ATLAS_TEX_W), 0, TTF_CELL_SIZE * sizeof(uint32_t));
    }

    FT_Face face = g_extra_face ? g_extra_face : g_base_face;
    FT_UInt gidx = face ? FT_Get_Char_Index(face, (FT_ULong)cp) : 0U;
    if (gidx == 0U && g_extra_face && g_base_face) {
        face = g_base_face;
        gidx = FT_Get_Char_Index(face, (FT_ULong)cp);
    }

    uint8_t adv_out = 10U;
    if (face && gidx != 0U && FT_Load_Glyph(face, gidx, FT_LOAD_RENDER) == 0) {
        FT_GlyphSlot slot = face->glyph;
        int bw = (int)slot->bitmap.width;
        int bh = (int)slot->bitmap.rows;

        if (cp == 'H' && bh > 0) {
            int cap_top = TTF_BASELINE_Y - slot->bitmap_top;
            int cap_bot = cap_top + bh;
            g_cap_center_ratio = ((float)(cap_top + cap_bot) * 0.5f) / (float)TTF_CELL_SIZE;
        }

        int dst_x0 = slot->bitmap_left;
        int dst_y0 = TTF_BASELINE_Y - slot->bitmap_top;

        for (int sy = 0; sy < bh; ++sy) {
            int dy = dst_y0 + sy;
            if (dy < 0 || dy >= TTF_CELL_SIZE) continue;
            const uint8_t *src_row = slot->bitmap.buffer + (sy * slot->bitmap.pitch);
            uint32_t *dst_row = cell_base + ((size_t)dy * ATLAS_TEX_W);
            for (int sx = 0; sx < bw; ++sx) {
                int dx = dst_x0 + sx;
                if (dx >= 0 && dx < TTF_CELL_SIZE) {
                    uint8_t a = src_row[sx];
                    if (a > 0U) {
                        dst_row[dx] = ((uint32_t)a << 24) | 0x00FFFFFFU;
                    }
                }
            }
        }

        int adv = (int)(slot->advance.x >> 6);
        if (cp == ' ') {
            if (adv < 6) adv = 7;
        } else {
            int min_w = dst_x0 + bw + 1;
            if (adv < min_w) adv = min_w;
        }
        if (adv < 4) adv = 4;
        if (adv > TTF_CELL_SIZE) adv = TTF_CELL_SIZE;
        adv_out = (uint8_t)adv;
    } else if (cp == ' ') {
        adv_out = 7U;
    }

    g_slots[slot_idx].cp       = cp;
    g_slots[slot_idx].adv      = adv_out;
    g_slots[slot_idx].used     = 1U;
    g_slots[slot_idx].lru_tick = ++g_lru_clock;

    if (cp < 128U) {
        g_ascii_slot[cp] = (int16_t)slot_idx;
    }
}

static int get_or_cache_glyph(uint32_t cp, uint8_t *out_adv) {
    if (cp < 128U && g_ascii_slot[cp] >= 0) {
        int s = (int)g_ascii_slot[cp];
        if (g_slots[s].used && g_slots[s].cp == cp) {
            g_slots[s].lru_tick = ++g_lru_clock;
            if (out_adv) *out_adv = g_slots[s].adv;
            return s;
        }
    }

    int free_idx = -1;
    int lru_idx  = 0;
    uint32_t min_tick = 0xFFFFFFFFU;

    for (int i = 0; i < ATLAS_MAX_SLOTS; ++i) {
        if (!g_slots[i].used) {
            if (free_idx < 0) free_idx = i;
        } else {
            if (g_slots[i].cp == cp) {
                g_slots[i].lru_tick = ++g_lru_clock;
                if (out_adv) *out_adv = g_slots[i].adv;
                return i;
            }
            if (g_slots[i].lru_tick < min_tick) {
                min_tick = g_slots[i].lru_tick;
                lru_idx  = i;
            }
        }
    }

    int target = (free_idx >= 0) ? free_idx : lru_idx;
    if (g_slots[target].used && g_slots[target].cp < 128U) {
        g_ascii_slot[g_slots[target].cp] = -1;
    }
    rasterize_slot(target, cp);
    if (out_adv) *out_adv = g_slots[target].adv;
    return target;
}

static void unload_extra_font(void) {
    if (g_extra_face) {
        FT_Done_Face(g_extra_face);
        g_extra_face = NULL;
    }
    if (g_extra_buf) {
        free(g_extra_buf);
        g_extra_buf = NULL;
    }
}

static int load_extra_font_file(const char *rel_name) {
    char p1[256], p2[256];
    snprintf(p1, sizeof(p1), "/dev_hdd0/game/SNTR00001/USRDIR/fonts/%s", rel_name);
    snprintf(p2, sizeof(p2), "USRDIR/fonts/%s", rel_name);

    FILE *fp = fopen(p1, "rb");
    if (!fp) fp = fopen(p2, "rb");
    if (!fp) return -1;

    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0 || sz > 2 * 1024 * 1024) {
        fclose(fp);
        return -2;
    }

    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(fp);
        return -3;
    }
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return -4;
    }
    fclose(fp);

    FT_Face face = NULL;
    if (FT_New_Memory_Face(g_ft_lib, (const FT_Byte *)buf, (FT_Long)sz, 0, &face) != 0) {
        free(buf);
        return -5;
    }
    FT_Set_Pixel_Sizes(face, 0, TTF_PIXEL_SIZE);
    g_extra_buf  = buf;
    g_extra_face = face;
    return 0;
}

void ui_font_set_language(int lang_id) {
    if (!g_ft_ready) return;
    if (lang_id == g_cur_lang) return;
    g_cur_lang = lang_id;

    unload_extra_font();
    if (lang_id == LANG_TR || lang_id == LANG_RU) {
        load_extra_font_file("font_tr_ru.ttf");
    } else if (lang_id == LANG_KO) {
        load_extra_font_file("font_ko.ttf");
    } else if (lang_id == LANG_JA) {
        load_extra_font_file("font_ja.ttf");
    }

    clear_glyph_cache();
    for (uint32_t c = 32U; c < 127U; ++c) {
        get_or_cache_glyph(c, NULL);
    }
}

int ui_font_init(void) {
    if (g_ft_ready) return 0;

    if (FT_Init_FreeType(&g_ft_lib) != 0) return -1;
    if (FT_New_Memory_Face(g_ft_lib, (const FT_Byte *)font_ttf, (FT_Long)font_ttf_size, 0, &g_base_face) != 0) {
        FT_Done_FreeType(g_ft_lib);
        g_ft_lib = NULL;
        return -2;
    }
    FT_Set_Pixel_Sizes(g_base_face, 0, TTF_PIXEL_SIZE);

    g_atlas_ptr = (uint32_t *)tiny3d_AllocTexture(FONT_VRAM_POOL_SIZE);
    if (!g_atlas_ptr) {
        FT_Done_Face(g_base_face);
        FT_Done_FreeType(g_ft_lib);
        g_base_face = NULL;
        g_ft_lib    = NULL;
        return -3;
    }
    memset(g_atlas_ptr, 0, FONT_VRAM_POOL_SIZE);
    g_atlas_ofs = tiny3d_TextureOffset(g_atlas_ptr);

    clear_glyph_cache();
    g_ft_ready = 1;
    g_cur_lang = -1;
    ui_font_set_language(LANG_PT);
    return 0;
}

void ui_font_shutdown(void) {
    unload_extra_font();
    if (g_base_face) {
        FT_Done_Face(g_base_face);
        g_base_face = NULL;
    }
    if (g_ft_lib) {
        FT_Done_FreeType(g_ft_lib);
        g_ft_lib = NULL;
    }
    g_ft_ready = 0;
}

static inline float glyph_step_px(uint8_t adv, int sx) {
    return (float)(((int)adv * sx) / TTF_CELL_SIZE);
}

static float measure_cps_width(int size_px, const uint32_t *cps, size_t count) {
    if (!g_ft_ready || !cps || count == 0U) return 0.0f;
    int sx = calc_font_sx(size_px);
    float total = 0.0f;
    for (size_t i = 0U; i < count; ++i) {
        uint8_t adv = 10U;
        get_or_cache_glyph(cps[i], &adv);
        total += glyph_step_px(adv, sx);
    }
    return total;
}

static void draw_cps_raw(
    float           x,
    float           y,
    float           z,
    int             size_px,
    uint32_t        color_rgba,
    const uint32_t *cps,
    size_t          count
) {
    if (!g_ft_ready || !cps || count == 0U) return;
    int sx = calc_font_sx(size_px);
    int sy = calc_font_sy(size_px);
    float scale_x = (float)sx / (float)TTF_CELL_SIZE;
    float qh      = (float)sy;

    /* Pre-aquece/rasteriza todos os glifos na VRAM antes de abrir o batch RSX
     * e evita abrir tiny3d_SetPolygon sem vertices visiveis. */
    int has_visible = 0;
    for (size_t i = 0U; i < count; ++i) {
        uint8_t dummy_adv = 10U;
        if (cps[i] != ' ' && cps[i] != '\n') {
            (void)get_or_cache_glyph(cps[i], &dummy_adv);
            has_visible = 1;
        }
    }
    if (!has_visible) return;

    tiny3d_SetTextureWrap(0, g_atlas_ofs, ATLAS_TEX_W, ATLAS_TEX_H, ATLAS_STRIDE,
                          TINY3D_TEX_FORMAT_A8R8G8B8, TEXTWRAP_CLAMP, TEXTWRAP_CLAMP, 1);
    tiny3d_SetPolygon(TINY3D_QUADS);

    float cx = x;
    for (size_t i = 0U; i < count; ++i) {
        uint8_t adv = 10U;
        int slot_idx = get_or_cache_glyph(cps[i], &adv);
        float step = glyph_step_px(adv, sx);

        if (cps[i] != ' ' && cps[i] != '\n') {
            int col = slot_idx % ATLAS_GRID;
            int row = slot_idx / ATLAS_GRID;
            float ax = (float)(col * TTF_CELL_SIZE);
            float ay = (float)(row * TTF_CELL_SIZE);
            float u0 = (ax + 0.15f) / (float)ATLAS_TEX_W;
            float v0 = (ay + 0.15f) / (float)ATLAS_TEX_H;
            float u1 = (ax + (float)adv - 0.15f) / (float)ATLAS_TEX_W;
            float v1 = (ay + (float)TTF_CELL_SIZE - 0.15f) / (float)ATLAS_TEX_H;
            float qw = (float)adv * scale_x;

            tiny3d_VertexPos(cx,      y,      z);
            tiny3d_VertexColor(color_rgba);
            tiny3d_VertexTexture(u0, v0);

            tiny3d_VertexPos(cx + qw, y,      z);
            tiny3d_VertexColor(color_rgba);
            tiny3d_VertexTexture(u1, v0);

            tiny3d_VertexPos(cx + qw, y + qh, z);
            tiny3d_VertexColor(color_rgba);
            tiny3d_VertexTexture(u1, v1);

            tiny3d_VertexPos(cx,      y + qh, z);
            tiny3d_VertexColor(color_rgba);
            tiny3d_VertexTexture(u0, v1);
        }
        cx += step;
    }

    tiny3d_End();
}

float ui_font_measure_width(int size_px, const char *text) {
    if (!g_ft_ready || !text || text[0] == '\0') return 0.0f;
    uint32_t cps[512];
    size_t n = utf8_to_cps(text, cps, 512U);
    return measure_cps_width(size_px, cps, n);
}

void ui_font_draw_z(float x, float y, float z, int size_px, uint32_t color_rgba, const char *text) {
    if (!g_ft_ready || !text || text[0] == '\0') return;
    uint32_t cps[512];
    size_t n = utf8_to_cps(text, cps, 512U);
    draw_cps_raw(x, y, z, size_px, color_rgba, cps, n);
}

void ui_font_draw_vcentered_z(
    float       x,
    float       box_y,
    float       box_h,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
) {
    if (!g_ft_ready || !text || text[0] == '\0') return;
    int sy = calc_font_sy(size_px);
    float draw_y = box_y + (box_h * 0.5f) - ((float)sy * g_cap_center_ratio);
    ui_font_draw_z(x, draw_y, z, size_px, color_rgba, text);
}

void ui_font_draw_fit_vcentered_z(
    float       x,
    float       box_y,
    float       max_w,
    float       box_h,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
) {
    if (!g_ft_ready || !text || text[0] == '\0' || max_w <= 4.0f) return;

    uint32_t cps[512];
    size_t len = utf8_to_cps(text, cps, 508U);
    if (measure_cps_width(size_px, cps, len) > max_w && len > 3U) {
        static const uint32_t ell[3] = { '.', '.', '.' };
        float ell_w = measure_cps_width(size_px, ell, 3U);
        float lim   = max_w - ell_w;
        int sx      = calc_font_sx(size_px);
        float acc   = 0.0f;
        size_t cut  = 0U;
        while (cut < len) {
            uint8_t adv = 10U;
            get_or_cache_glyph(cps[cut], &adv);
            float cw = glyph_step_px(adv, sx);
            if (acc + cw > lim) break;
            acc += cw;
            ++cut;
        }
        cps[cut]     = '.';
        cps[cut + 1] = '.';
        cps[cut + 2] = '.';
        len = cut + 3U;
    }

    int sy = calc_font_sy(size_px);
    float draw_y = box_y + (box_h * 0.5f) - ((float)sy * g_cap_center_ratio);
    draw_cps_raw(x, draw_y, z, size_px, color_rgba, cps, len);
}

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
) {
    if (!g_ft_ready || !text || text[0] == '\0' || max_w <= 4.0f) return;

    uint32_t cps[512];
    size_t len = utf8_to_cps(text, cps, 512U);
    int sy = calc_font_sy(size_px);
    float draw_y = box_y + (box_h * 0.5f) - ((float)sy * g_cap_center_ratio);

    float full_w = measure_cps_width(size_px, cps, len);
    if (full_w <= max_w || len == 0U) {
        draw_cps_raw(x, draw_y, z, size_px, color_rgba, cps, len);
        return;
    }

    uint32_t loop[1060];
    size_t lp = 0U;
    for (size_t i = 0U; i < len && lp < 500U; ++i) loop[lp++] = cps[i];
    static const uint32_t sep[7] = { ' ', ' ', ' ', 0x00B7U, ' ', ' ', ' ' };
    for (size_t i = 0U; i < 7U; ++i) loop[lp++] = sep[i];
    size_t period_len = lp;
    for (size_t i = 0U; i < len && lp < 1059U; ++i) loop[lp++] = cps[i];

    int sx = calc_font_sx(size_px);
    float period_w = measure_cps_width(size_px, loop, period_len);
    if (period_w <= 1.0f) {
        draw_cps_raw(x, draw_y, z, size_px, color_rgba, cps, len);
        return;
    }

    const float pause_sec = 0.9f;
    const float speed_px  = 42.0f;
    float cycle_t = pause_sec + (period_w / speed_px);
    float t = (anim_sec > 0.0f) ? anim_sec : 0.0f;
    if (cycle_t > 0.01f) {
        int n = (int)(t / cycle_t);
        t -= (float)n * cycle_t;
    }
    float scroll_px = (t <= pause_sec) ? 0.0f : ((t - pause_sec) * speed_px);
    if (scroll_px >= period_w) scroll_px -= period_w;

    size_t start_i = 0U;
    float  acc     = 0.0f;
    while (start_i < period_len && acc < scroll_px) {
        uint8_t adv = 10U;
        get_or_cache_glyph(loop[start_i], &adv);
        acc += glyph_step_px(adv, sx);
        start_i++;
    }
    float sub_x = acc - scroll_px;

    uint32_t vis[512];
    size_t vp = 0U;
    float vis_w = sub_x;
    for (size_t i = start_i; i < lp && vp < 512U; ++i) {
        uint8_t adv = 10U;
        get_or_cache_glyph(loop[i], &adv);
        float cw = glyph_step_px(adv, sx);
        if (vis_w + cw > max_w) break;
        vis[vp++] = loop[i];
        vis_w += cw;
    }

    if (vp > 0U) {
        draw_cps_raw(x + sub_x, draw_y, z, size_px, color_rgba, vis, vp);
    }
}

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
) {
    if (!g_ft_ready || !text || text[0] == '\0' || max_w <= 16.0f || max_lines <= 0) return 0;

    uint32_t cps[1024];
    size_t len = utf8_to_cps(text, cps, 1024U);
    int sx = calc_font_sx(size_px);

    int total_lines = 0;
    int drawn_lines = 0;
    size_t pos = 0U;

    while (pos < len) {
        while (pos < len && cps[pos] == ' ') pos++;
        if (pos >= len) break;
        if (cps[pos] == '\n') {
            pos++;
            total_lines++;
            continue;
        }

        size_t line_start = pos;
        size_t last_space = (size_t)-1;
        float  acc        = 0.0f;
        size_t i          = pos;

        while (i < len && cps[i] != '\n') {
            uint8_t adv = 10U;
            get_or_cache_glyph(cps[i], &adv);
            float cw = glyph_step_px(adv, sx);
            if (acc + cw > max_w && i > line_start) break;
            if (cps[i] == ' ') last_space = i;
            acc += cw;
            i++;
        }

        size_t line_end = i;
        if (i < len && cps[i] != '\n' && last_space != (size_t)-1 && last_space > line_start) {
            line_end = last_space;
            pos = last_space + 1U;
        } else {
            pos = i;
            if (pos < len && cps[pos] == '\n') pos++;
        }

        if (total_lines >= skip_lines && drawn_lines < max_lines) {
            uint32_t buf[256];
            size_t clen = line_end - line_start;
            if (clen > 252U) clen = 252U;
            memcpy(buf, cps + line_start, clen * sizeof(uint32_t));
            while (clen > 0U && buf[clen - 1U] == ' ') clen--;
            if (drawn_lines == max_lines - 1 && pos < len) {
                if (clen > 3U) clen -= 3U;
                buf[clen++] = '.';
                buf[clen++] = '.';
                buf[clen++] = '.';
            }
            if (clen > 0U) {
                draw_cps_raw(x, y + ((float)drawn_lines * line_h), z, size_px, color_rgba, buf, clen);
            }
            drawn_lines++;
        }
        total_lines++;
    }
    return total_lines;
}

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
) {
    if (!g_ft_ready || !text || text[0] == '\0' || max_w <= 16.0f || box_h <= line_h * 0.5f) return 0;

    uint32_t cps[1024];
    size_t len = utf8_to_cps(text, cps, 1024U);
    int sx = calc_font_sx(size_px);
    uint32_t base_rgb = color_rgba & 0xFFFFFF00U;
    float    base_a   = (float)(color_rgba & 0xFFU);

    int total_lines = 0;
    size_t pos = 0U;

    while (pos < len) {
        while (pos < len && cps[pos] == ' ') pos++;
        if (pos >= len) break;
        if (cps[pos] == '\n') {
            pos++;
            total_lines++;
            continue;
        }

        size_t line_start = pos;
        size_t last_space = (size_t)-1;
        float  acc        = 0.0f;
        size_t i          = pos;

        while (i < len && cps[i] != '\n') {
            uint8_t adv = 10U;
            get_or_cache_glyph(cps[i], &adv);
            float cw = glyph_step_px(adv, sx);
            if (acc + cw > max_w && i > line_start) break;
            if (cps[i] == ' ') last_space = i;
            acc += cw;
            i++;
        }

        size_t line_end = i;
        if (i < len && cps[i] != '\n' && last_space != (size_t)-1 && last_space > line_start) {
            line_end = last_space;
            pos = last_space + 1U;
        } else {
            pos = i;
            if (pos < len && cps[pos] == '\n') pos++;
        }

        float ly = box_y + ((float)total_lines * line_h) - scroll_px;
        float fade_zone = line_h * 0.85f;
        if (ly >= box_y - fade_zone && ly <= box_y + box_h - (line_h * 0.15f)) {
            float alpha_mul = 1.0f;
            if (ly < box_y) {
                alpha_mul = 1.0f - ((box_y - ly) / fade_zone);
            } else if (ly + line_h > box_y + box_h) {
                float over = (ly + line_h) - (box_y + box_h);
                alpha_mul = 1.0f - (over / fade_zone);
            }
            if (alpha_mul < 0.0f) alpha_mul = 0.0f;
            if (alpha_mul > 1.0f) alpha_mul = 1.0f;

            if (alpha_mul > 0.04f) {
                uint32_t buf[256];
                size_t clen = line_end - line_start;
                if (clen > 255U) clen = 255U;
                memcpy(buf, cps + line_start, clen * sizeof(uint32_t));
                while (clen > 0U && buf[clen - 1U] == ' ') clen--;
                if (clen > 0U) {
                    uint32_t col = base_rgb | (uint32_t)(base_a * alpha_mul);
                    draw_cps_raw(x, ly, z, size_px, col, buf, clen);
                }
            }
        }
        total_lines++;
    }
    return total_lines;
}

void ui_font_draw_centered_box_z(
    float       box_x,
    float       box_y,
    float       box_w,
    float       box_h,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
) {
    if (!g_ft_ready || !text || text[0] == '\0') return;
    uint32_t cps[512];
    size_t len = utf8_to_cps(text, cps, 512U);
    float tw = measure_cps_width(size_px, cps, len);
    float draw_x = box_x + ((box_w - tw) * 0.5f);
    if (draw_x < box_x + 2.0f) draw_x = box_x + 2.0f;
    int sy = calc_font_sy(size_px);
    float draw_y = box_y + (box_h * 0.5f) - ((float)sy * g_cap_center_ratio);
    draw_cps_raw(draw_x, draw_y, z, size_px, color_rgba, cps, len);
}

void ui_font_draw_clipped_z(
    float       x,
    float       y,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text,
    int         max_chars
) {
    if (!g_ft_ready || !text || max_chars <= 0) return;
    uint32_t cps[512];
    size_t len = utf8_to_cps(text, cps, 512U);
    if ((int)len > max_chars) {
        if (max_chars > 3) {
            cps[max_chars - 3] = '.';
            cps[max_chars - 2] = '.';
            cps[max_chars - 1] = '.';
        }
        len = (size_t)max_chars;
    }
    draw_cps_raw(x, y, z, size_px, color_rgba, cps, len);
}

void ui_font_draw_centered_z(
    float       x,
    float       y,
    float       box_w,
    float       z,
    int         size_px,
    uint32_t    color_rgba,
    const char *text
) {
    if (!g_ft_ready || !text || text[0] == '\0') return;
    uint32_t cps[512];
    size_t len = utf8_to_cps(text, cps, 512U);
    float tw = measure_cps_width(size_px, cps, len);
    float draw_x = x + ((box_w - tw) * 0.5f);
    if (draw_x < x + 2.0f) draw_x = x + 2.0f;
    draw_cps_raw(draw_x, y, z, size_px, color_rgba, cps, len);
}
