/* ============================================================================
 * main.c - SENTRYps3 (10-Foot OLED UI Alinhada Pixel-Perfect, Batch RSX,
 *          Barra Interativa do Menu de Leitura, Icones SDF e Animacoes 60 FPS)
 * ============================================================================ */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <io/pad.h>
#include <sys/file.h>
#include <sys/systime.h>
#include <sysutil/sysutil.h>
#include <tiny3d.h>

#include "cbz_config.h"
#include "cbz_loader.h"
#include "renderer.h"
#include "sentry_audio.h"
#include "sentry_data.h"
#include "sentry_extfs.h"
#include "sentry_i18n.h"
#include "sentry_meta.h"
#include "sentry_net.h"
#include "sentry_smb.h"
#include "sentry_theme.h"
#include "ui_font.h"
#include "ui_gfx.h"

#define STICK_CENTER        128
#define STICK_DEADZONE      20
#define REPEAT_DELAY        0.30f
#define REPEAT_RATE         0.08f

#define SHELF_COLS          7
#define SHELF_VISIBLE_ROWS  2
#define MAX_EXPLORE_ENTRIES 512

typedef enum MainTab {
    TAB_SHELF    = 0,
    TAB_HISTORY  = 1,
    TAB_CENTRAL  = 2,
    TAB_EXPLORE  = 3,
    TAB_SETTINGS = 4,
    TAB_COUNT    = 5
} MainTab;

typedef enum ScreenMode {
    SCR_MAIN   = 0,
    SCR_DETAIL = 1,
    SCR_READER = 2
} ScreenMode;

enum PadMask {
    P_UP       = (1U << 0),
    P_DOWN     = (1U << 1),
    P_LEFT     = (1U << 2),
    P_RIGHT    = (1U << 3),
    P_CROSS    = (1U << 4),
    P_CIRCLE   = (1U << 5),
    P_SQUARE   = (1U << 6),
    P_TRIANGLE = (1U << 7),
    P_L1       = (1U << 8),
    P_R1       = (1U << 9),
    P_L2       = (1U << 10),
    P_R2       = (1U << 11),
    P_L3       = (1U << 12),
    P_R3       = (1U << 13),
    P_START    = (1U << 14),
    P_SELECT   = (1U << 15)
};

typedef struct InputState {
    uint32_t held, prev, pressed;
    float    lx, ly, rx, ry;
    float    l2_val, r2_val;
    float    rep_t[4];
} InputState;

typedef struct ExploreEntry {
    char     name[200];
    char     full_path[SENTRY_PATH_MAX];
    int      is_dir;
    uint64_t size_bytes;
} ExploreEntry;

typedef struct HistoryRow {
    int      series_idx;
    int      chapter_idx;
    uint64_t ts;
} HistoryRow;

typedef struct FooterHint {
    int          is_ps_btn;
    PsButtonIcon ps_btn;
    const char  *key_txt;
    const char  *label;
} FooterHint;

/* ============================================================================
 * Estado Global & Animacoes
 * ============================================================================ */
static volatile int g_running = 1;
static SentryStore  g_store;

static ScreenMode   g_screen        = SCR_MAIN;
static MainTab      g_tab           = TAB_SHELF;

static float        g_anim_time     = 0.0f;
static float        g_marquee_time  = 0.0f;
static int          g_marquee_key   = -1;
static float        g_anim_tab_x    = 204.0f;
static float        g_anim_pill_x   = 52.0f;
static float        g_card_hover[SHELF_COLS * SHELF_VISIBLE_ROWS];
static float        g_qmenu_anim    = 0.0f;

/* Estante */
static ShelfPill    g_pill          = PILL_ALL;
static int          g_fmt_filter    = -1;
static int          g_shelf_list[SENTRY_MAX_SERIES];
static int          g_shelf_count   = 0;
static int          g_shelf_sel     = 0;
static int          g_shelf_row0    = 0;
static int          g_in_continue   = 0;
static int          g_cont_sel      = 0;
static int          g_cont_win      = 0;
static float        g_cont_auto_t   = 0.0f;

/* Menu Rapido (Triangulo) */
static int          g_qmenu_open    = 0;
static int          g_qmenu_series  = -1;
static int          g_qmenu_btn     = 0;

/* Detalhes */
static int          g_det_series     = -1;
static int          g_det_focus      = 0;
static int          g_det_action     = 0;
static int          g_det_chap_sel   = 0;
static int          g_det_chap_top   = 0;
static int          g_syn_modal_open  = 0;
static int          g_syn_scroll      = 0;
static int          g_syn_total_lines = 0;
static float        g_syn_auto_t      = 0.0f;
static int          g_syn_card_lines  = 0;

/* Historico */
static HistoryRow   g_hist_rows[512];
static int          g_hist_count    = 0;
static int          g_hist_sel      = 0;
static int          g_hist_top      = 0;

/* Central (16 Conquistas) */
static int          g_ach_sel       = 0;

/* Explorador */
static int          g_exp_at_root   = 1;
static char         g_exp_dir[SENTRY_PATH_MAX];
static ExploreEntry g_exp_entries[MAX_EXPLORE_ENTRIES];
static int          g_exp_count     = 0;
static int          g_exp_sel       = 0;
static int          g_exp_top       = 0;

/* Ajustes + Modais SENTRYweb & SMB (NAS) + Teclado Virtual Flutuante */
static int          g_set_sel        = 0;
static int          g_set_top        = 0;
static int          g_sw_modal_open  = 0;
static int          g_sw_field       = 0; /* 0..3 = octetos IP, 4 = porta, 5 = salvar */
static int          g_exit_modal_open= 0;
static int          g_exit_btn       = 0; /* 0 = Cancelar, 1 = Sair para XMB */
static int          g_prof_modal_open= 0;
static SentrySwUser g_prof_users[16];
static int          g_prof_count     = 0;
static int          g_prof_sel       = 0;
static char         g_prof_pin_buf[32];
static int          g_prof_pending_idx = -1;
static int          g_smb_modal_open = 0;
static int          g_smb_field      = 0; /* 0..3 = IP, 4 = share, 5 = subdir, 6 = user, 7 = pass, 8 = salvar */
static const char  *g_smb_presets[5] = { "MANGAS", "comics", "media", "public", "share" };

static int          g_osk_open       = 0;
static char         g_osk_title[64];
static char         g_osk_buf[128];
static char        *g_osk_target     = NULL;
static size_t       g_osk_max        = 64U;
static int          g_osk_is_pass    = 0;
static int          g_osk_row        = 1;
static int          g_osk_col        = 0;
static int          g_osk_shift      = 0;

static const char  *g_osk_rows_lo[4] = { "1234567890", "qwertyuiop", "asdfghjkl/", "zxcvbnm._-" };
static const char  *g_osk_rows_hi[4] = { "!@#$%^&*()", "QWERTYUIOP", "ASDFGHJKL/", "ZXCVBNM._-" };

static void osk_open(const char *title, char *target, size_t max_len, int is_pass) {
    snprintf(g_osk_title, sizeof(g_osk_title), "%s", title ? title : "Digitar Texto");
    snprintf(g_osk_buf, sizeof(g_osk_buf), "%s", target ? target : "");
    g_osk_target  = target;
    g_osk_max     = (max_len > sizeof(g_osk_buf)) ? sizeof(g_osk_buf) : max_len;
    g_osk_is_pass = is_pass;
    g_osk_row     = 1;
    g_osk_col     = 0;
    g_osk_shift   = 0;
    g_osk_open    = 1;
}

/* Leitor + Barra Interativa do Menu de Leitura */
static CbzArchive  *g_open_arch     = NULL;
static int          g_rd_series     = -1;
static int          g_rd_chapter    = -1;
static char         g_rd_title[200];
static ScreenMode   g_rd_return     = SCR_MAIN;
static int          g_rd_hud_open   = 0;
static int          g_rd_menu_focus = 0; /* 0 = Barra de Leitura (5 botoes), 1 = Gaveta Sumario */
static int          g_rd_bar_btn    = 0; /* 0=Modo, 1=Fit, 2=Lido, 3=Sumario, 4=Musica */
static int          g_rd_drawer_open = 0;
static int          g_rd_drawer_sel = 0;
static int          g_rd_music_open = 0;
static int          g_rd_music_sel  = 0;
static int          g_rd_music_top  = 0;
static double       g_rd_sess_start = 0.0;

static char         g_toast[160];
static float        g_toast_timer   = 0.0f;

static float lerpf(float a, float b, float t) {
    if (t > 1.0f) t = 1.0f;
    if (t < 0.0f) t = 0.0f;
    return a + (b - a) * t;
}

static void show_toast(const char *msg) {
    snprintf(g_toast, sizeof(g_toast), "%s", msg);
    g_toast_timer = 2.6f;
}

static void sysutil_cb(u64 status, u64 param, void *userdata) {
    (void)param; (void)userdata;
    if (status == SYSUTIL_EXIT_GAME) g_running = 0;
}

static double now_seconds(void) {
    u64 s = 0ULL, ns = 0ULL;
    sysGetCurrentTime(&s, &ns);
    return (double)s + ((double)ns * 1e-9);
}

/* Helper de ouro: centraliza horizontal e verticalmente o par [Icone + Texto] numa caixa/pilula */
static void draw_icon_label_centered(
    float       box_x,
    float       box_y,
    float       box_w,
    float       box_h,
    float       z,
    UiIconId    icon,
    float       icon_sz,
    int         font_sz,
    float       gap,
    uint32_t    icon_col,
    uint32_t    text_col,
    const char *text
) {
    float iw = icon_sz * 0.93f;
    float tw = ui_font_measure_width(font_sz, text);
    float total_w = iw + gap + tw;
    float sx = box_x + ((box_w - total_w) * 0.5f);
    if (sx < box_x + 4.0f) sx = box_x + 4.0f;
    float iy = box_y + ((box_h - icon_sz) * 0.5f);

    ui_gfx_draw_icon_z(icon, sx, iy, icon_sz, z, icon_col);
    ui_font_draw_vcentered_z(sx + iw + gap, box_y, box_h, z, font_sz, text_col, text);
}

/* ============================================================================
 * Input DualShock 3
 * ============================================================================ */
static float norm_axis(int raw) {
    int d = raw - STICK_CENTER;
    if (d > -STICK_DEADZONE && d < STICK_DEADZONE) return 0.0f;
    float sgn = (d > 0) ? 1.0f : -1.0f;
    float mag = (float)(abs(d) - STICK_DEADZONE) / (float)(127 - STICK_DEADZONE);
    if (mag > 1.0f) mag = 1.0f;
    return sgn * mag * mag;
}

static void poll_input(InputState *in, float dt) {
    /* Estado persistente do DualShock 3: no PS3 real, ioPadGetData() retorna
     * pd.len == 0 quando nenhum botao/analogico mudou desde o ultimo frame.
     * Manter o ultimo estado garante zoom R2/L2 e analogico 100% continuos! */
    static uint32_t s_raw_held = 0U;
    static float    s_lx = 0.0f, s_ly = 0.0f, s_rx = 0.0f, s_ry = 0.0f;
    static float    s_l2 = 0.0f, s_r2 = 0.0f;

    in->prev = in->held;

    padInfo pi;
    padData pd;
    ioPadGetInfo(&pi);
    int any_connected = 0;

    for (int i = 0; i < MAX_PADS; ++i) {
        if (!pi.status[i]) continue;
        any_connected = 1;
        if (ioPadGetData(i, &pd) == 0 && pd.len > 0) {
            uint32_t h = 0U;
            if (pd.BTN_UP)       h |= P_UP;
            if (pd.BTN_DOWN)     h |= P_DOWN;
            if (pd.BTN_LEFT)     h |= P_LEFT;
            if (pd.BTN_RIGHT)    h |= P_RIGHT;
            if (pd.BTN_CROSS)    h |= P_CROSS;
            if (pd.BTN_CIRCLE)   h |= P_CIRCLE;
            if (pd.BTN_SQUARE)   h |= P_SQUARE;
            if (pd.BTN_TRIANGLE) h |= P_TRIANGLE;
            if (pd.BTN_L1)       h |= P_L1;
            if (pd.BTN_R1)       h |= P_R1;
            if (pd.BTN_L2)       h |= P_L2;
            if (pd.BTN_R2)       h |= P_R2;
            if (pd.BTN_L3)       h |= P_L3;
            if (pd.BTN_R3)       h |= P_R3;
            if (pd.BTN_START)    h |= P_START;
            if (pd.BTN_SELECT)   h |= P_SELECT;

            s_raw_held = h;
            s_lx = norm_axis((int)pd.ANA_L_H);
            s_ly = norm_axis((int)pd.ANA_L_V);
            s_rx = norm_axis((int)pd.ANA_R_H);
            s_ry = norm_axis((int)pd.ANA_R_V);

            float pl2 = (float)pd.PRE_L2 / 255.0f;
            float pr2 = (float)pd.PRE_R2 / 255.0f;
            s_l2 = (pl2 > 0.05f) ? pl2 : ((h & P_L2) ? 1.0f : 0.0f);
            s_r2 = (pr2 > 0.05f) ? pr2 : ((h & P_R2) ? 1.0f : 0.0f);
        }
        break;
    }

    if (!any_connected) {
        s_raw_held = 0U;
        s_lx = s_ly = s_rx = s_ry = s_l2 = s_r2 = 0.0f;
    }

    in->held   = s_raw_held;
    in->lx     = s_lx;
    in->ly     = s_ly;
    in->rx     = s_rx;
    in->ry     = s_ry;
    in->l2_val = s_l2;
    in->r2_val = s_r2;

    if (g_screen != SCR_READER || g_rd_hud_open) {
        if (in->ly < -0.55f) in->held |= P_UP;
        if (in->ly >  0.55f) in->held |= P_DOWN;
        if (in->lx < -0.55f) in->held |= P_LEFT;
        if (in->lx >  0.55f) in->held |= P_RIGHT;
    }

    in->pressed = in->held & ~in->prev;
    static const uint32_t dirs[4] = { P_UP, P_DOWN, P_LEFT, P_RIGHT };
    for (int d = 0; d < 4; ++d) {
        if (in->held & dirs[d]) {
            if (in->pressed & dirs[d]) in->rep_t[d] = REPEAT_DELAY;
            else {
                in->rep_t[d] -= dt;
                if (in->rep_t[d] <= 0.0f) {
                    in->pressed |= dirs[d];
                    in->rep_t[d] = REPEAT_RATE;
                }
            }
        } else {
            in->rep_t[d] = 0.0f;
        }
    }
}

/* ============================================================================
 * Filtros, Estante, Historico e Explorador
 * ============================================================================ */
static SortMode g_active_sort_for_cmp = SORT_BY_NAME;

static int shelf_idx_cmp(const void *a, const void *b) {
    int ia = *(const int *)a;
    int ib = *(const int *)b;
    const SentrySeries *sa = &g_store.series[ia];
    const SentrySeries *sb = &g_store.series[ib];
    if (g_active_sort_for_cmp == SORT_BY_DATE && sa->last_read_ts != sb->last_read_ts) {
        return (sa->last_read_ts > sb->last_read_ts) ? -1 : 1;
    }
    return cbz_natural_compare(sa->title, sb->title);
}

static void rebuild_shelf_list(void) {
    g_shelf_count = 0;
    for (int i = 0; i < g_store.series_count; ++i) {
        const SentrySeries *s = &g_store.series[i];
        if (!g_store.settings.show_hidden_enabled && s->is_hidden) continue;
        if (g_fmt_filter >= 0 && (int)s->format != g_fmt_filter) continue;
        if (g_pill == PILL_READING && s->status != STATUS_READING) continue;
        if (g_pill == PILL_PLAN    && s->status != STATUS_PLAN)    continue;
        if (g_pill == PILL_DONE    && s->status != STATUS_DONE)    continue;
        if (g_pill == PILL_FAV     && !s->is_favorite)             continue;
        g_shelf_list[g_shelf_count++] = i;
    }
    g_active_sort_for_cmp = g_store.settings.pill_sort[g_pill];
    if (g_shelf_count > 1) qsort(g_shelf_list, (size_t)g_shelf_count, sizeof(int), shelf_idx_cmp);
    if (g_shelf_sel >= g_shelf_count) g_shelf_sel = (g_shelf_count > 0) ? (g_shelf_count - 1) : 0;
    if (g_shelf_sel < 0) g_shelf_sel = 0;
    g_shelf_row0 = 0;
}

static int find_continue_list(int *out_ids, int max_n) {
    if (!out_ids || max_n <= 0) return 0;
    int cnt = 0;
    for (int i = 0; i < g_store.series_count && cnt < max_n; ++i) {
        if (!g_store.settings.show_hidden_enabled && g_store.series[i].is_hidden) continue;
        if (g_store.series[i].status == STATUS_READING) {
            out_ids[cnt++] = i;
        }
    }
    /* Ordena por leitura mais recente primeiro */
    for (int i = 0; i < cnt - 1; ++i) {
        for (int j = i + 1; j < cnt; ++j) {
            if (g_store.series[out_ids[j]].last_read_ts > g_store.series[out_ids[i]].last_read_ts) {
                int tmp = out_ids[i];
                out_ids[i] = out_ids[j];
                out_ids[j] = tmp;
            }
        }
    }
    return cnt;
}

static int find_continue_series(void) {
    int ids[16];
    int cnt = find_continue_list(ids, 16);
    if (cnt <= 0) return -1;
    if (g_cont_sel >= cnt) g_cont_sel = 0;
    if (g_cont_sel < 0)    g_cont_sel = 0;
    return ids[g_cont_sel];
}

static int hist_row_cmp(const void *a, const void *b) {
    uint64_t ta = ((const HistoryRow *)a)->ts;
    uint64_t tb = ((const HistoryRow *)b)->ts;
    return (ta > tb) ? -1 : ((ta < tb) ? 1 : 0);
}

static void rebuild_history(void) {
    g_hist_count = 0;
    for (int i = 0; i < g_store.series_count; ++i) {
        const SentrySeries *s = &g_store.series[i];
        if (!g_store.settings.show_hidden_enabled && s->is_hidden) continue;
        if (!s->chapters) continue;
        for (int c = 0; c < s->chapter_count && g_hist_count < 512; ++c) {
            if (s->chapters[c].last_read_ts > 0ULL) {
                g_hist_rows[g_hist_count].series_idx  = i;
                g_hist_rows[g_hist_count].chapter_idx = c;
                g_hist_rows[g_hist_count].ts          = s->chapters[c].last_read_ts;
                g_hist_count++;
            }
        }
    }
    if (g_hist_count > 1) qsort(g_hist_rows, (size_t)g_hist_count, sizeof(HistoryRow), hist_row_cmp);
    if (g_hist_sel >= g_hist_count) g_hist_sel = (g_hist_count > 0) ? (g_hist_count - 1) : 0;
}

static int explore_cmp(const void *a, const void *b) {
    const ExploreEntry *ea = (const ExploreEntry *)a;
    const ExploreEntry *eb = (const ExploreEntry *)b;
    if (ea->is_dir != eb->is_dir) return ea->is_dir ? -1 : 1;
    return cbz_natural_compare(ea->name, eb->name);
}

static void explore_load_root(void) {
    g_exp_at_root = 1;
    g_exp_count   = 0;
    g_exp_sel     = 0;
    g_exp_top     = 0;
    snprintf(g_exp_dir, sizeof(g_exp_dir), "%s", tr(STR_EXP_ROOT));

    char d0[96], d1[96], d2[96], d3[96], d4[96];
    snprintf(d0, sizeof(d0), "%s  ·  /dev_hdd0/MANGAS", tr(STR_EXP_HDD));
    snprintf(d1, sizeof(d1), "%s  ·  /dev_hdd0/", tr(STR_EXP_HDD));
    snprintf(d2, sizeof(d2), "%s 0  ·  /dev_usb000/", tr(STR_EXP_USB));
    snprintf(d3, sizeof(d3), "%s 1  ·  /dev_usb001/", tr(STR_EXP_USB));
    snprintf(d4, sizeof(d4), "%s  ·  /net0/ (webMAN)", tr(STR_EXP_LAN));
    const struct { const char *lbl; const char *path; } roots[] = {
        { d0, "/dev_hdd0/MANGAS" },
        { d1, "/dev_hdd0"        },
        { d2, "/dev_usb000"      },
        { d3, "/dev_usb001"      },
        { d4, "/net0"            }
    };
    for (size_t i = 0U; i < sizeof(roots) / sizeof(roots[0]); ++i) {
        ExploreEntry *e = &g_exp_entries[g_exp_count++];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%s", roots[i].lbl);
        snprintf(e->full_path, sizeof(e->full_path), "%s", roots[i].path);
        e->is_dir = 1;
    }

    int ext_cnt = sentry_extfs_get_mount_count();
    for (int m = 0; m < ext_cnt && g_exp_count < MAX_EXPLORE_ENTRIES; ++m) {
        const char *rt = sentry_extfs_get_mount_root(m);
        if (!rt) continue;
        ExploreEntry *e = &g_exp_entries[g_exp_count++];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "USB NTFS/exFAT ·  %s/", rt);
        snprintf(e->full_path, sizeof(e->full_path), "%s/", rt);
        e->is_dir = 1;
    }
}

static void explore_load_dir(const char *path) {
    if (sentry_extfs_is_path(path)) {
        SentryExtFsEntry *ents = NULL;
        int cnt = 0;
        if (sentry_extfs_list_dir(path, &ents, &cnt) != 0) {
            free(ents);
            show_toast("Volume NTFS/exFAT inacessivel.");
            return;
        }
        g_exp_at_root = 0;
        g_exp_count   = 0;
        g_exp_sel     = 0;
        g_exp_top     = 0;
        snprintf(g_exp_dir, sizeof(g_exp_dir), "%s", path);
        for (int i = 0; i < cnt && g_exp_count < MAX_EXPLORE_ENTRIES; ++i) {
            if (!ents[i].is_dir && !cbz_is_archive_filename(ents[i].name)) continue;
            ExploreEntry *e = &g_exp_entries[g_exp_count++];
            memset(e, 0, sizeof(*e));
            snprintf(e->name, sizeof(e->name), "%.190s", ents[i].name);
            size_t pl = strlen(path);
            if (pl > 0U && path[pl - 1U] == '/')
                snprintf(e->full_path, sizeof(e->full_path), "%.300s%.190s", path, ents[i].name);
            else
                snprintf(e->full_path, sizeof(e->full_path), "%.300s/%.190s", path, ents[i].name);
            e->is_dir     = ents[i].is_dir;
            e->size_bytes = ents[i].size_bytes;
        }
        free(ents);
        if (g_exp_count > 1) qsort(g_exp_entries, (size_t)g_exp_count, sizeof(ExploreEntry), explore_cmp);
        return;
    }

    s32 dfd = -1;
    if (sysLv2FsOpenDir(path, &dfd) != 0) {
        show_toast("Pasta inacessivel ou USB desconectado.");
        return;
    }
    g_exp_at_root = 0;
    g_exp_count   = 0;
    g_exp_sel     = 0;
    g_exp_top     = 0;
    snprintf(g_exp_dir, sizeof(g_exp_dir), "%s", path);

    sysFSDirent dent;
    u64 rlen = 0ULL;
    size_t dlen = strlen(path);
    while (g_exp_count < MAX_EXPLORE_ENTRIES &&
           sysLv2FsReadDir(dfd, &dent, &rlen) == 0 && rlen > 0ULL) {
        if (dent.d_name[0] == '\0' || strcmp(dent.d_name, ".") == 0 || strcmp(dent.d_name, "..") == 0) continue;
        char full[SENTRY_PATH_MAX];
        if (dlen > 0U && path[dlen - 1U] == '/') snprintf(full, sizeof(full), "%.320s%.180s", path, dent.d_name);
        else snprintf(full, sizeof(full), "%.320s/%.180s", path, dent.d_name);

        sysFSStat st;
        memset(&st, 0, sizeof(st));
        int is_dir = 0;
        uint64_t fsz = 0ULL;
        if (sysLv2FsStat(full, &st) == 0) {
            is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
            fsz    = (uint64_t)st.st_size;
        }
        if (!is_dir && !cbz_is_archive_filename(dent.d_name)) continue;

        ExploreEntry *e = &g_exp_entries[g_exp_count++];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%.195s", dent.d_name);
        snprintf(e->full_path, sizeof(e->full_path), "%s", full);
        e->is_dir     = is_dir;
        e->size_bytes = fsz;
    }
    sysLv2FsCloseDir(dfd);
    if (g_exp_count > 1) qsort(g_exp_entries, (size_t)g_exp_count, sizeof(ExploreEntry), explore_cmp);
}

static void explore_go_parent(void) {
    if (g_exp_at_root) return;
    const char *ls = strrchr(g_exp_dir, '/');
    if (!ls || ls == g_exp_dir) { explore_load_root(); return; }
    char parent[SENTRY_PATH_MAX];
    size_t plen = (size_t)(ls - g_exp_dir);
    if (plen == 0U || plen >= sizeof(parent)) { explore_load_root(); return; }
    memcpy(parent, g_exp_dir, plen);
    parent[plen] = '\0';
    explore_load_dir(parent);
}

/* ============================================================================
 * Abertura / Fechamento do Leitor
 * ============================================================================ */
static void close_reader_and_save(void) {
    if (g_open_arch) {
        RendererStatus rs;
        renderer_get_status(&rs);
        if (g_rd_series >= 0 && g_rd_chapter >= 0) {
            sentry_record_page_progress(&g_store, g_rd_series, g_rd_chapter,
                                        rs.current_page, rs.total_pages, 0);
        }
        double elapsed = now_seconds() - g_rd_sess_start;
        if (elapsed >= 1.0) sentry_record_session(&g_store, (uint64_t)(elapsed * 1000.0));
        else sentry_store_save_json(&g_store);
        renderer_detach_archive();
        cbz_close(g_open_arch);
        g_open_arch = NULL;
    }
    g_rd_hud_open    = 0;
    g_rd_drawer_open = 0;
    g_rd_menu_focus  = 0;
    g_screen         = g_rd_return;
    rebuild_shelf_list();
    rebuild_history();
}

static void open_chapter_in_reader(int series_idx, int chap_idx, const char *standalone_path,
                                   const char *standalone_title, ScreenMode ret_screen) {
    const char *path = standalone_path;
    uint32_t start_page = 0U;

    if (series_idx >= 0 && series_idx < g_store.series_count) {
        SentrySeries *s = &g_store.series[series_idx];
        if (s->is_remote && !s->remote_chapters_loaded) {
            if (sentry_store_ensure_remote_chapters(&g_store, series_idx) != 0) {
                show_toast("Falha ao carregar capitulos do SENTRYweb");
                return;
            }
        }
        if (!s->chapters || s->chapter_count <= 0) {
            show_toast("Nenhum capitulo encontrado nesta obra");
            return;
        }
        if (chap_idx < 0 || chap_idx >= s->chapter_count) chap_idx = 0;
        path       = s->chapters[chap_idx].path;
        start_page = s->chapters[chap_idx].is_finished ? 0U : s->chapters[chap_idx].current_page;
        snprintf(g_rd_title, sizeof(g_rd_title), "%.90s  ·  %.90s", s->title, s->chapters[chap_idx].title);
    } else {
        snprintf(g_rd_title, sizeof(g_rd_title), "%.190s", standalone_title ? standalone_title : "Leitor");
    }

    renderer_begin_frame(SENTRY_CLEAR_OLED_BLACK);
    ui_gfx_draw_oled_ambient_bg(g_anim_time);
    ui_gfx_draw_soft_glow_z(224.0f, 206.0f, 400.0f, 96.0f, 16.0f, Z_MODAL_BG + 1.0f, 0x00E5FF34U);
    ui_gfx_draw_rounded_rect_z(224.0f, 206.0f, 400.0f, 96.0f, 14.0f, Z_MODAL_BG, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(224.0f, 206.0f, 400.0f, 96.0f, 14.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);
    draw_icon_label_centered(224.0f, 214.0f, 400.0f, 38.0f, Z_MODAL_TEXT,
                             UI_ICON_BOOK, 22.0f, 17, 8.0f, COL_CYAN_ACCENT, COL_CYAN_ACCENT, "Abrindo Capitulo...");
    ui_font_draw_fit_vcentered_z(244.0f, 256.0f, 360.0f, 28.0f, Z_MODAL_TEXT, 13, COL_TEXT_SECONDARY, g_rd_title);
    renderer_end_frame();

    CbzArchive *arch = NULL;
    CbzResult res = cbz_open(path, &arch);
    if (res != CBZ_OK) {
        char err[160];
        snprintf(err, sizeof(err), "Erro ao abrir: %s", cbz_result_to_string(res));
        show_toast(err);
        return;
    }

    ReadMode open_mode = g_store.settings.default_read_mode;
    if (series_idx >= 0 && series_idx < g_store.series_count &&
        g_store.series[series_idx].has_custom_read_mode) {
        open_mode = g_store.series[series_idx].custom_read_mode;
    } else if (cbz_is_rtl(arch)) {
        open_mode = READ_MODE_MANGA_RTL;
    }

    res = renderer_attach_archive(arch, start_page, open_mode);
    if (res != CBZ_OK) {
        cbz_close(arch);
        char err[160];
        snprintf(err, sizeof(err), "Erro na pagina: %s", cbz_result_to_string(res));
        show_toast(err);
        return;
    }

    g_open_arch      = arch;
    g_rd_series      = series_idx;
    g_rd_chapter     = chap_idx;
    g_rd_return      = ret_screen;
    g_rd_hud_open    = 0;
    g_rd_menu_focus  = 0;
    g_rd_bar_btn     = 0;
    g_rd_drawer_open = 0;
    g_rd_drawer_sel  = (chap_idx >= 0) ? chap_idx : 0;
    g_rd_sess_start  = now_seconds();
    g_screen         = SCR_READER;

    if (series_idx >= 0 && chap_idx >= 0) {
        sentry_record_page_progress(&g_store, series_idx, chap_idx,
                                    start_page, cbz_get_page_count(arch), 0);
    }
}

/* ============================================================================
 * Dock Superior Flutuante, Rodape PlayStation, Switches e Pop-ups
 * ============================================================================ */
static void draw_top_nav_dock(void) {
    const float dy = 8.0f, dh = 40.0f;
    ui_gfx_draw_rounded_rect_z(14.0f, dy, 820.0f, dh, 14.0f, Z_HEADER_BG, 0x0B0F19F2U);
    ui_gfx_draw_rounded_outline_z(14.0f, dy, 820.0f, dh, 14.0f, Z_HEADER_BG - 0.5f, COL_OLED_BORDER);

    /* Logo SENTRYps3 (Ciano + Roxo do icone oficial) + versao */
    ui_gfx_draw_soft_glow_z(24.0f, dy + 8.0f, 24.0f, 24.0f, 8.0f, Z_HEADER_BG - 0.3f, 0x00E5FF38U);
    ui_gfx_draw_icon_z(UI_ICON_SHIELD, 24.0f, dy + 8.0f, 24.0f, Z_HEADER_TEXT, COL_CYAN_ACCENT);
    ui_font_draw_vcentered_z(54.0f, dy - 3.0f, dh, Z_HEADER_TEXT, 18, COL_CYAN_ACCENT, "SENTRY");
    float sw = ui_font_measure_width(18, "SENTRY");
    ui_font_draw_vcentered_z(55.0f + sw, dy - 2.0f, dh, Z_HEADER_TEXT, 14, COL_PURPLE_ACCENT, "ps3");
    ui_font_draw_vcentered_z(54.0f, dy + 22.0f, 16.0f, Z_HEADER_TEXT, 9, COL_TEXT_MUTED, SENTRY_VERSION_STR);

    /* Pilula L1 */
    ui_gfx_draw_pill_z(170.0f, dy + 10.0f, 28.0f, 20.0f, Z_HEADER_BG - 0.8f, COL_OLED_CARD_ELEVATED, COL_OLED_BORDER_LIGHT);
    ui_font_draw_centered_box_z(170.0f, dy + 10.0f, 28.0f, 20.0f, Z_HEADER_TEXT, 11, COL_TEXT_SECONDARY, "L1");

    /* Indicador deslizante suave da aba ativa */
    const float tab_w = 114.0f, tab_h = 28.0f, tab_gap = 6.0f, tab_x0 = 204.0f, tab_y = dy + 6.0f;
    ui_gfx_draw_soft_glow_z(g_anim_tab_x, tab_y, tab_w, tab_h, 7.0f, Z_HEADER_BG - 0.4f, 0x00E5FF2AU);
    ui_gfx_draw_pill_z(g_anim_tab_x, tab_y, tab_w, tab_h, Z_HEADER_BG - 0.8f, 0x00E5FF22U, COL_CYAN_ACCENT);

    const char *tabs[TAB_COUNT] = {
        tr(STR_TAB_SHELF), tr(STR_TAB_HISTORY), tr(STR_TAB_CENTRAL), tr(STR_TAB_EXPLORE), tr(STR_TAB_SETTINGS)
    };
    static const UiIconId ticons[TAB_COUNT] = {
        UI_ICON_BOOK, UI_ICON_CLOCK, UI_ICON_TROPHY, UI_ICON_FOLDER, UI_ICON_GEAR
    };

    for (int i = 0; i < TAB_COUNT; ++i) {
        float tx = tab_x0 + ((float)i * (tab_w + tab_gap));
        int act = ((int)g_tab == i);
        draw_icon_label_centered(tx, tab_y, tab_w, tab_h, Z_HEADER_TEXT,
                                 ticons[i], 15.0f, 14, 6.0f,
                                 act ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY,
                                 act ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY,
                                 tabs[i]);
    }

    /* Pilula R1 */
    ui_gfx_draw_pill_z(798.0f, dy + 10.0f, 28.0f, 20.0f, Z_HEADER_BG - 0.8f, COL_OLED_CARD_ELEVATED, COL_OLED_BORDER_LIGHT);
    ui_font_draw_centered_box_z(798.0f, dy + 10.0f, 28.0f, 20.0f, Z_HEADER_TEXT, 11, COL_TEXT_SECONDARY, "R1");
}

static void draw_ps_footer(const FooterHint *hints, int count) {
    const float fy = 474.0f, fh = 32.0f;
    ui_gfx_draw_rounded_rect_z(14.0f, fy, 820.0f, fh, 12.0f, Z_HEADER_BG, 0x0B0F19F0U);
    ui_gfx_draw_rounded_outline_z(14.0f, fy, 820.0f, fh, 12.0f, Z_HEADER_BG - 0.5f, COL_OLED_BORDER);

    /* Mede largura total exata para centralizar todos os atalhos no rodape */
    float total_w = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (hints[i].is_ps_btn) {
            total_w += 22.0f;
        } else {
            float kw = ui_font_measure_width(11, hints[i].key_txt) + 14.0f;
            if (kw < 30.0f) kw = 30.0f;
            total_w += kw + 6.0f;
        }
        total_w += ui_font_measure_width(12, hints[i].label);
        if (i + 1 < count) total_w += 22.0f;
    }

    float fx = 14.0f + ((820.0f - total_w) * 0.5f);
    if (fx < 26.0f) fx = 26.0f;

    for (int i = 0; i < count; ++i) {
        if (hints[i].is_ps_btn) {
            ui_gfx_draw_ps_btn_z(hints[i].ps_btn, fx, fy + 7.0f, 18.0f, Z_HEADER_TEXT);
            fx += 22.0f;
        } else {
            float kw = ui_font_measure_width(11, hints[i].key_txt) + 14.0f;
            if (kw < 30.0f) kw = 30.0f;
            ui_gfx_draw_pill_z(fx, fy + 6.0f, kw, 20.0f, Z_HEADER_BG - 0.8f, COL_OLED_CARD_ELEVATED, COL_OLED_BORDER_LIGHT);
            ui_font_draw_centered_box_z(fx, fy + 6.0f, kw, 20.0f, Z_HEADER_TEXT, 11, COL_CYAN_ACCENT, hints[i].key_txt);
            fx += kw + 6.0f;
        }
        ui_font_draw_vcentered_z(fx, fy, fh, Z_HEADER_TEXT, 12, COL_TEXT_SECONDARY, hints[i].label);
        fx += ui_font_measure_width(12, hints[i].label) + 22.0f;
    }
}

static void draw_toggle_switch(float x, float y, float z, int is_on) {
    float w = 44.0f, h = 22.0f;
    ui_gfx_draw_pill_z(x, y, w, h, z, is_on ? 0x00E5FF44U : COL_OLED_SURFACE,
                       is_on ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
    float knob_x = is_on ? (x + w - 19.0f) : (x + 3.0f);
    ui_gfx_draw_pill_z(knob_x, y + 3.0f, 16.0f, 16.0f, z - 0.6f,
                       is_on ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY, 0x00000000U);
}

static void draw_achievement_popup(void) {
    if (!g_store.popup.active) return;
    const SentryAchievement *a = &g_store.achievements[g_store.popup.ach_index];

    float w = 330.0f, h = 72.0f;
    float x = RENDERER_VIRTUAL_W - w - 18.0f;
    float y = -h + (g_store.popup.anim_progress * (h + 16.0f));

    ui_gfx_draw_soft_glow_z(x, y, w, h, 14.0f, Z_TOAST_BG + 1.0f, 0xF59E0B44U);
    ui_gfx_draw_rounded_rect_z(x, y, w, h, 14.0f, Z_TOAST_BG, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(x, y, w, h, 14.0f, Z_TOAST_BORDER, COL_STATUS_PLAN);

    ui_gfx_draw_pill_z(x + 12.0f, y + 14.0f, 44.0f, 44.0f, Z_TOAST_BORDER, COL_STATUS_PLAN_BG, COL_STATUS_PLAN);
    ui_gfx_draw_icon_z(UI_ICON_TROPHY, x + 21.0f, y + 23.0f, 26.0f, Z_TOAST_TEXT, COL_STATUS_PLAN);

    ui_font_draw_vcentered_z(x + 66.0f, y + 6.0f, 18.0f, Z_TOAST_TEXT, 11, COL_STATUS_PLAN, tr(STR_ACH_UNLOCKED));
    ui_font_draw_fit_vcentered_z(x + 66.0f, y + 24.0f, 250.0f, 22.0f, Z_TOAST_TEXT, 16, COL_TEXT_PRIMARY, a->title);
    ui_font_draw_fit_vcentered_z(x + 66.0f, y + 46.0f, 250.0f, 18.0f, Z_TOAST_TEXT, 11, COL_TEXT_SECONDARY, a->description);
}

static void draw_toast_overlay(void) {
    if (g_toast_timer <= 0.0f || g_toast[0] == '\0') return;
    float tw = ui_font_measure_width(13, g_toast);
    float w = tw + 44.0f;
    if (w < 220.0f) w = 220.0f;
    if (w > 600.0f) w = 600.0f;
    float x = (RENDERER_VIRTUAL_W - w) * 0.5f;
    float y = 432.0f;
    ui_gfx_draw_soft_glow_z(x, y, w, 32.0f, 10.0f, Z_TOAST_BG + 1.0f, 0x00E5FF28U);
    ui_gfx_draw_pill_z(x, y, w, 32.0f, Z_TOAST_BG, COL_OLED_CARD_ELEVATED, COL_CYAN_ACCENT);
    ui_font_draw_centered_box_z(x, y, w, 32.0f, Z_TOAST_TEXT, 13, COL_TEXT_PRIMARY, g_toast);
}

/* ============================================================================
 * Tela 1: Estante (Alinhamento Pixel-Perfect)
 * ============================================================================ */
static void draw_shelf_tab(void) {
    const char *pill_lbls[PILL_COUNT] = {
        tr(STR_PILL_ALL), tr(STR_PILL_READING), tr(STR_PILL_PLAN), tr(STR_PILL_DONE), tr(STR_PILL_FAV)
    };
    static const UiIconId picons[PILL_COUNT] = {
        UI_ICON_BOOK, UI_ICON_PLAY, UI_ICON_CLOCK, UI_ICON_CHECK, UI_ICON_STAR
    };
    static const uint32_t pcols[PILL_COUNT] = {
        COL_CYAN_ACCENT, COL_STATUS_READING, COL_STATUS_PLAN, COL_STATUS_DONE, COL_STATUS_PLAN
    };

    const float pw = 98.0f, ph = 28.0f, pgap = 6.0f, px0 = 52.0f, py = 56.0f;

    /* Pilula L2 a esquerda (espelhando L1 no dock superior) */
    ui_gfx_draw_pill_z(18.0f, py + 4.0f, 28.0f, 20.0f, Z_CARD, COL_OLED_CARD_ELEVATED, COL_OLED_BORDER_LIGHT);
    ui_font_draw_centered_box_z(18.0f, py + 4.0f, 28.0f, 20.0f, Z_TEXT, 11, COL_CYAN_ACCENT, "L2");

    ui_gfx_draw_soft_glow_z(g_anim_pill_x, py, pw, ph, 7.0f, Z_CARD + 1.0f, ui_col_alpha(pcols[g_pill], 0.24f));

    for (int i = 0; i < PILL_COUNT; ++i) {
        float px = px0 + ((float)i * (pw + pgap));
        int act = ((int)g_pill == i);
        ui_gfx_draw_pill_z(px, py, pw, ph, Z_CARD,
                           act ? ui_col_alpha(pcols[i], 0.22f) : COL_OLED_CARD,
                           act ? pcols[i] : COL_OLED_BORDER);
        draw_icon_label_centered(px, py, pw, ph, Z_TEXT,
                                 picons[i], 14.0f, 13, 5.0f,
                                 act ? pcols[i] : COL_TEXT_SECONDARY,
                                 act ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY,
                                 pill_lbls[i]);
    }

    char fmt_btn[32];
    snprintf(fmt_btn, sizeof(fmt_btn), "%s",
             (g_fmt_filter < 0) ? tr(STR_PILL_ALL) : sentry_format_name((SentryFormat)g_fmt_filter));
    ui_gfx_draw_pill_z(582.0f, py, 104.0f, ph, Z_CARD, COL_OLED_CARD, COL_OLED_BORDER_LIGHT);
    draw_icon_label_centered(582.0f, py, 104.0f, ph, Z_TEXT,
                             UI_ICON_FILTER, 13.0f, 12, 6.0f, COL_TEXT_SECONDARY, COL_TEXT_PRIMARY, fmt_btn);

    const char *sort_btn = (g_store.settings.pill_sort[g_pill] == SORT_BY_DATE) ? tr(STR_SORT_DATE) : tr(STR_SORT_NAME);
    ui_gfx_draw_pill_z(694.0f, py, 102.0f, ph, Z_CARD, COL_OLED_CARD, COL_OLED_BORDER_LIGHT);
    draw_icon_label_centered(694.0f, py, 102.0f, ph, Z_TEXT,
                             UI_ICON_SORT, 13.0f, 12, 6.0f, COL_CYAN_ACCENT, COL_CYAN_ACCENT, sort_btn);

    /* Pilula R2 a direita (espelhando R1 no dock superior) */
    ui_gfx_draw_pill_z(802.0f, py + 4.0f, 28.0f, 20.0f, Z_CARD, COL_OLED_CARD_ELEVATED, COL_OLED_BORDER_LIGHT);
    ui_font_draw_centered_box_z(802.0f, py + 4.0f, 28.0f, 20.0f, Z_TEXT, 11, COL_CYAN_ACCENT, "R2");

    /* Carrossel Horizontal "Em Andamento" — Opcao A (ate 3 cards na linha + indicadores) */
    int cont_ids[16];
    int cont_cnt = find_continue_list(cont_ids, 16);
    int cont_idx = (cont_cnt > 0) ? cont_ids[(g_cont_sel < cont_cnt) ? g_cont_sel : 0] : -1;
    float grid_top = 96.0f;
    if (cont_cnt > 0) {
        if (g_cont_sel >= cont_cnt) g_cont_sel = 0;
        if (g_cont_sel < 0)         g_cont_sel = 0;
        int vis_n = (cont_cnt > 3) ? 3 : cont_cnt;
        if (g_cont_sel < g_cont_win) g_cont_win = g_cont_sel;
        if (g_cont_sel >= g_cont_win + vis_n) g_cont_win = g_cont_sel - vis_n + 1;
        if (g_cont_win > cont_cnt - vis_n) g_cont_win = cont_cnt - vis_n;
        if (g_cont_win < 0) g_cont_win = 0;

        /* Cabecalho compacto do carrossel + bolinhas indicadoras */
        ui_gfx_draw_icon_z(UI_ICON_PLAY, 20.0f, 88.0f, 10.0f, Z_TEXT, COL_CYAN_ACCENT);
        char chdr[96];
        if (cont_cnt > 1) {
            snprintf(chdr, sizeof(chdr), "%s  ·  %d/%d", tr(STR_IN_PROGRESS), g_cont_sel + 1, cont_cnt);
        } else {
            snprintf(chdr, sizeof(chdr), "%s  ·  %s", tr(STR_IN_PROGRESS), tr(STR_QUICK_RESUME));
        }
        ui_font_draw_vcentered_z(34.0f, 86.0f, 14.0f, Z_TEXT, 10, COL_CYAN_ACCENT, chdr);

        if (cont_cnt > 1) {
            int max_dots = (cont_cnt > 10) ? 10 : cont_cnt;
            float dot_total_w = ((float)(max_dots - 1) * 9.0f) + 16.0f;
            float dx = 830.0f - dot_total_w;
            for (int d = 0; d < max_dots; ++d) {
                int active_d = (d == (g_cont_sel % max_dots));
                float dw = active_d ? 16.0f : 5.0f;
                ui_gfx_draw_pill_z(dx, 91.0f, dw, 4.0f, Z_TEXT,
                                   active_d ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT, 0x00000000U);
                dx += dw + 4.0f;
            }
        }

        float cy = 102.0f, ch = 58.0f, gap = 10.0f;
        float cw = (812.0f - ((float)(vis_n - 1) * gap)) / (float)vis_n;

        for (int k = 0; k < vis_n; ++k) {
            int ci = g_cont_win + k;
            int sidx = cont_ids[ci];
            const SentrySeries *cs = &g_store.series[sidx];
            float cx = 18.0f + ((float)k * (cw + gap));
            int is_sel = (g_in_continue && ci == g_cont_sel);

            if (is_sel) {
                ui_gfx_draw_soft_glow_z(cx, cy, cw, ch, 9.0f, Z_CARD + 1.0f, 0x00E5FF42U);
            }
            ui_gfx_draw_rounded_rect_z(cx, cy, cw, ch, 11.0f, Z_CARD,
                                       is_sel ? COL_OLED_CARD_ELEVATED : COL_OLED_CARD);
            ui_gfx_draw_rounded_outline_z(cx, cy, cw, ch, 11.0f, Z_CARD_BORDER,
                                          is_sel ? COL_CYAN_ACCENT : COL_OLED_BORDER);

            CoverTexHandle cv = sentry_cover_get_or_queue(&g_store, sidx);
            if (cv.valid) {
                ui_gfx_draw_rounded_cover_z(cv.rsx_offset, cv.width, cv.height, cv.stride,
                                            cx + 7.0f, cy + 6.0f, 35.0f, 46.0f, 6.0f, Z_COVER,
                                            is_sel ? COL_OLED_CARD_ELEVATED : COL_OLED_CARD);
            } else {
                ui_gfx_draw_rounded_rect_z(cx + 7.0f, cy + 6.0f, 35.0f, 46.0f, 6.0f, Z_COVER, COL_OLED_SURFACE);
            }
            if (cs->is_hidden) {
                ui_gfx_draw_pill_z(cx + 25.0f, cy + 7.0f, 16.0f, 15.0f, Z_BADGE, 0x7C3AEDEEU, 0xA855F7FFU);
                ui_gfx_draw_icon_z(UI_ICON_MONKEY, cx + 27.5f, cy + 9.0f, 11.0f, Z_TEXT, COL_TEXT_PRIMARY);
            }

            int rch = sentry_series_get_resume_chapter(cs);
            int cpct = 0;
            char prog[128];
            if (cs->chapters && rch < cs->chapter_count) {
                const SentryChapter *rc = &cs->chapters[rch];
                if (rc->total_pages > 0U) {
                    cpct = (int)(((rc->current_page + 1U) * 100U) / rc->total_pages);
                    if (cpct > 100) cpct = 100;
                    int rem = (rc->total_pages > rc->current_page + 1U) ? (int)(rc->total_pages - rc->current_page - 1U) : 0;
                    snprintf(prog, sizeof(prog), "%.34s · %d pags", rc->title, rem);
                } else {
                    cpct = sentry_series_get_progress_percent(cs);
                    snprintf(prog, sizeof(prog), "Cap %d/%d · %.34s", rch + 1, cs->chapter_count, rc->title);
                }
            } else if (cs->next_chapter_title[0] != '\0' && (cs->in_prog_percent > 0 || cs->in_prog_remaining > 0)) {
                cpct = cs->in_prog_percent;
                snprintf(prog, sizeof(prog), "%.34s · %d pags", cs->next_chapter_title, cs->in_prog_remaining);
            } else {
                cpct = sentry_series_get_progress_percent(cs);
                snprintf(prog, sizeof(prog), "%d/%d caps · SENTRYweb", cs->chapters_read, cs->chapter_count);
            }

            float tx = cx + 49.0f;
            float tw = cw - 58.0f;
            char pct_str[12];
            snprintf(pct_str, sizeof(pct_str), "%d%%", cpct);
            float pct_w = ui_font_measure_width(10, pct_str) + 6.0f;

            if (is_sel) {
                ui_font_draw_marquee_vcentered_z(tx, cy + 7.0f, tw - pct_w, 18.0f, Z_TEXT, 13,
                                                 COL_TEXT_PRIMARY, cs->title, g_marquee_time);
            } else {
                ui_font_draw_fit_vcentered_z(tx, cy + 7.0f, tw - pct_w, 18.0f, Z_TEXT, 13,
                                             COL_TEXT_PRIMARY, cs->title);
            }
            ui_font_draw_vcentered_z(cx + cw - pct_w - 5.0f, cy + 8.0f, 16.0f, Z_TEXT, 10, COL_CYAN_ACCENT, pct_str);
            ui_font_draw_fit_vcentered_z(tx, cy + 26.0f, tw, 15.0f, Z_TEXT, 11, COL_TEXT_SECONDARY, prog);

            /* Barra fina de progresso dentro de cada card do carrossel */
            ui_gfx_draw_rounded_rect_z(tx, cy + 46.0f, tw, 3.0f, 1.5f, Z_BADGE, COL_PROGRESS_TRACK);
            if (cpct > 0) {
                float pw = tw * ((float)cpct / 100.0f);
                if (pw < 5.0f) pw = 5.0f;
                ui_gfx_draw_rounded_rect_z(tx, cy + 46.0f, pw, 3.0f, 1.5f, Z_TEXT, COL_CYAN_ACCENT);
            }
        }
        grid_top = 164.0f;
    }

    /* Grade 7 colunas de Cards (14 obras visiveis, sem sobrepor o rodape!) */
    if (g_shelf_count == 0) {
        ui_gfx_draw_soft_glow_z(134.0f, grid_top + 28.0f, 580.0f, 176.0f, 14.0f, Z_CARD + 1.0f, 0x00E5FF18U);
        ui_gfx_draw_rounded_rect_z(134.0f, grid_top + 28.0f, 580.0f, 176.0f, 16.0f, Z_CARD, COL_OLED_CARD);
        ui_gfx_draw_rounded_outline_z(134.0f, grid_top + 28.0f, 580.0f, 176.0f, 16.0f, Z_CARD_BORDER, COL_OLED_BORDER_LIGHT);

        ui_gfx_draw_pill_z(394.0f, grid_top + 44.0f, 60.0f, 60.0f, Z_BADGE, 0x00E5FF18U, COL_CYAN_ACCENT);
        ui_gfx_draw_icon_z(UI_ICON_BOOK, 410.0f, grid_top + 60.0f, 28.0f, Z_TEXT, COL_CYAN_ACCENT);

        ui_font_draw_centered_box_z(134.0f, grid_top + 112.0f, 580.0f, 26.0f, Z_TEXT, 17, COL_TEXT_PRIMARY,
                                    "Sua estante esta pronta para receber obras");
        ui_font_draw_centered_box_z(134.0f, grid_top + 140.0f, 580.0f, 22.0f, Z_TEXT, 13, COL_TEXT_SECONDARY,
                                    "Envie seus .cbz/.zip para /dev_hdd0/MANGAS ou conecte um USB");
        ui_font_draw_centered_box_z(134.0f, grid_top + 164.0f, 580.0f, 22.0f, Z_TEXT, 13, COL_CYAN_ACCENT,
                                    "Ou pressione R1 ate Explorar para adicionar qualquer pasta");
    } else {
        /* Grade 7 colunas compacta em proporcao retrato (cabem 2 linhas inteiras com folga acima do rodape!) */
        const float card_w = 106.0f;
        const float card_h = (cont_idx >= 0) ? 144.0f : 178.0f;
        const float gap_x  = 12.0f;
        const float gap_y  = (cont_idx >= 0) ? 7.0f   : 10.0f;
        const float row_total_w = ((float)SHELF_COLS * card_w) + ((float)(SHELF_COLS - 1) * gap_x);
        const float start_x = (RENDERER_VIRTUAL_W - row_total_w) * 0.5f;

        int start_idx = g_shelf_row0 * SHELF_COLS;
        int max_items = SHELF_COLS * SHELF_VISIBLE_ROWS;
        float glow_pulse = 0.78f + 0.22f * sinf(g_anim_time * 3.2f);

        for (int slot = 0; slot < max_items; ++slot) {
            int li = start_idx + slot;
            if (li >= g_shelf_count) break;

            int sidx = g_shelf_list[li];
            const SentrySeries *s = &g_store.series[sidx];
            int col = slot % SHELF_COLS;
            int row = slot / SHELF_COLS;

            float hv = g_card_hover[slot];
            float exp_px = hv * 4.5f;
            float cx = start_x + ((float)col * (card_w + gap_x)) - exp_px;
            float cy = grid_top + ((float)row * (card_h + gap_y)) - exp_px;
            float cw = card_w + (exp_px * 2.0f);
            float ch = card_h + (exp_px * 2.0f);
            float cov_h = ch - 39.0f;

            float z_base = (hv > 0.3f) ? (Z_CARD - 3.0f) : Z_CARD;
            uint32_t card_bg = (hv > 0.3f) ? COL_OLED_CARD_ELEVATED : COL_OLED_CARD;

            if (hv > 0.05f) {
                ui_gfx_draw_soft_glow_z(cx, cy, cw, ch, 10.0f, z_base + 1.0f,
                                        ui_col_alpha(0x00E5FF50U, hv * glow_pulse));
            }

            ui_gfx_draw_rounded_rect_z(cx, cy, cw, ch, 12.0f, z_base, card_bg);
            ui_gfx_draw_rounded_outline_z(cx, cy, cw, ch, 12.0f, z_base - 0.6f,
                                          (hv > 0.3f) ? COL_CYAN_ACCENT : COL_OLED_BORDER);

            CoverTexHandle cv = sentry_cover_get_or_queue(&g_store, sidx);
            if (cv.valid) {
                ui_gfx_draw_rounded_cover_z(cv.rsx_offset, cv.width, cv.height, cv.stride,
                                            cx + 5.0f, cy + 5.0f, cw - 10.0f, cov_h, 8.0f,
                                            z_base - 1.2f, card_bg);
                ui_gfx_draw_vgradient_z(cx + 5.0f, cy + 5.0f + cov_h - 26.0f, cw - 10.0f, 26.0f,
                                        z_base - 1.6f, 0x00000000U, 0x000000C8U);
            } else {
                ui_gfx_draw_rounded_rect_z(cx + 5.0f, cy + 5.0f, cw - 10.0f, cov_h, 8.0f,
                                           z_base - 1.2f, COL_OLED_SURFACE);
                ui_gfx_draw_icon_z(UI_ICON_BOOK, cx + (cw * 0.5f) - 13.0f, cy + (cov_h * 0.40f),
                                   26.0f, z_base - 2.0f, COL_TEXT_MUTED);
            }

            /* Badge pilula de formato (centralizacao exata!) */
            ui_gfx_draw_pill_z(cx + 10.0f, cy + 10.0f, 38.0f, 18.0f, z_base - 2.2f,
                               sentry_format_color(s->format), 0x00000000U);
            ui_font_draw_centered_box_z(cx + 10.0f, cy + 10.0f, 38.0f, 18.0f, z_base - 2.8f, 10,
                                        COL_OLED_BLACK, sentry_format_name(s->format));

            if (s->is_favorite) {
                ui_gfx_draw_pill_z(cx + cw - 30.0f, cy + 10.0f, 20.0f, 18.0f, z_base - 2.2f,
                                   0x000000C8U, COL_STATUS_PLAN);
                ui_gfx_draw_icon_z(UI_ICON_STAR, cx + cw - 26.0f, cy + 13.0f, 12.0f, z_base - 2.8f, COL_STATUS_PLAN);
            }
            if (s->is_hidden) {
                float hw = ui_font_measure_width(9, tr(STR_BADGE_HIDDEN)) + 24.0f;
                if (hw < 58.0f) hw = 58.0f;
                ui_gfx_draw_pill_z(cx + 10.0f, cy + 31.0f, hw, 17.0f, z_base - 2.2f,
                                   0x7C3AEDEEU, 0xA855F7FFU);
                draw_icon_label_centered(cx + 10.0f, cy + 31.0f, hw, 17.0f, z_base - 2.8f,
                                         UI_ICON_MONKEY, 11.0f, 9, 3.0f,
                                         COL_TEXT_PRIMARY, COL_TEXT_PRIMARY, tr(STR_BADGE_HIDDEN));
            }

            char cbadge[24];
            snprintf(cbadge, sizeof(cbadge), "%d cap%s", s->chapter_count, (s->chapter_count > 1) ? "s" : "");
            float cbw = ui_font_measure_width(10, cbadge) + 14.0f;
            if (cbw < 44.0f) cbw = 44.0f;
            ui_gfx_draw_pill_z(cx + cw - cbw - 9.0f, cy + cov_h - 15.0f, cbw, 17.0f, z_base - 2.2f,
                               0x000000D0U, COL_OLED_BORDER_LIGHT);
            ui_font_draw_centered_box_z(cx + cw - cbw - 9.0f, cy + cov_h - 15.0f, cbw, 17.0f,
                                        z_base - 2.8f, 10, COL_TEXT_PRIMARY, cbadge);

            /* Barra fina de progresso na base da capa (estilo SENTRYdroid / SENTRYweb) */
            int spct = sentry_series_get_progress_percent(s);
            if (spct > 0) {
                float btrack_w = cw - 10.0f;
                float bfill_w  = btrack_w * ((float)spct / 100.0f);
                if (bfill_w < 5.0f) bfill_w = 5.0f;
                renderer_draw_rect_z(cx + 5.0f, cy + 5.0f + cov_h - 3.0f, btrack_w, 3.0f,
                                     z_base - 2.4f, 0x000000B0U);
                renderer_draw_rect_z(cx + 5.0f, cy + 5.0f + cov_h - 3.0f, bfill_w, 3.0f,
                                     z_base - 2.6f, sentry_status_color(s->status));
            }

            /* Titulo (com side-scroller suave no card focado!) + Subtitulo com porcentagem real */
            if (hv > 0.3f) {
                ui_font_draw_marquee_vcentered_z(cx + 9.0f, cy + cov_h + 7.0f, cw - 18.0f, 18.0f,
                                                 z_base - 2.8f, 13, COL_TEXT_PRIMARY, s->title, g_marquee_time);
            } else {
                ui_font_draw_fit_vcentered_z(cx + 9.0f, cy + cov_h + 7.0f, cw - 18.0f, 18.0f,
                                             z_base - 2.8f, 13, COL_TEXT_PRIMARY, s->title);
            }
            char sub[56];
            if (spct > 0) {
                snprintf(sub, sizeof(sub), "%s · %d/%d · %d%%",
                         sentry_status_name(s->status), s->chapters_read, s->chapter_count, spct);
            } else {
                snprintf(sub, sizeof(sub), "%s · %d/%d",
                         sentry_status_name(s->status), s->chapters_read, s->chapter_count);
            }
            ui_font_draw_fit_vcentered_z(cx + 8.0f, cy + cov_h + 22.0f, cw - 16.0f, 15.0f,
                                         z_base - 2.8f, 10, sentry_status_color(s->status), sub);
        }
    }

    const FooterHint hints[] = {
        { 1, PS_BTN_CROSS,    NULL,    tr(STR_OPEN) },
        { 1, PS_BTN_TRIANGLE, NULL,    tr(STR_SERIES_MENU) },
        { 1, PS_BTN_SQUARE,   NULL,    tr(STR_FORMAT) },
        { 0, PS_BTN_CROSS,    "L2/R2", tr(STR_PILLS) },
        { 0, PS_BTN_CROSS,    "SEL",   tr(STR_SORT) },
        { 0, PS_BTN_CROSS,    "START", tr(STR_RESUME) }
    };
    draw_ps_footer(hints, 6);
}

/* ============================================================================
 * Modal Rapido da Obra (Triangulo)
 * ============================================================================ */
static void draw_quick_menu_modal(void) {
    if (g_qmenu_anim <= 0.02f || g_qmenu_series < 0 || g_qmenu_series >= g_store.series_count) return;
    const SentrySeries *s = &g_store.series[g_qmenu_series];

    renderer_draw_rect_z(0.0f, 0.0f, RENDERER_VIRTUAL_W, RENDERER_VIRTUAL_H,
                         Z_MODAL_SCRIM, ui_col_alpha(0x000000C8U, g_qmenu_anim));

    float slide_y = (1.0f - g_qmenu_anim) * 24.0f;
    float mx = 144.0f, my = 108.0f + slide_y, mw = 560.0f, mh = 286.0f;

    ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 18.0f, Z_MODAL_BG + 1.0f, ui_col_alpha(0x00E5FF38U, g_qmenu_anim));
    ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

    CoverTexHandle cv = sentry_cover_get_or_queue(&g_store, g_qmenu_series);
    if (cv.valid) {
        ui_gfx_draw_rounded_cover_z(cv.rsx_offset, cv.width, cv.height, cv.stride,
                                    mx + 20.0f, my + 20.0f, 96.0f, 134.0f, 10.0f, Z_MODAL_TEXT + 1.0f, COL_OLED_CARD);
    } else {
        ui_gfx_draw_rounded_rect_z(mx + 20.0f, my + 20.0f, 96.0f, 134.0f, 10.0f, Z_MODAL_TEXT + 1.0f, COL_OLED_SURFACE);
    }

    ui_font_draw_marquee_vcentered_z(mx + 132.0f, my + 20.0f, 404.0f, 26.0f, Z_MODAL_TEXT, 19, COL_TEXT_PRIMARY, s->title, g_marquee_time);
    int qpct = sentry_series_get_progress_percent(s);
    char meta[120];
    snprintf(meta, sizeof(meta), "%s  ·  %d/%d caps (%d%%)  ·  %s",
             sentry_format_name(s->format), s->chapters_read, s->chapter_count, qpct, sentry_status_name(s->status));
    ui_font_draw_fit_vcentered_z(mx + 132.0f, my + 46.0f, 404.0f, 18.0f, Z_MODAL_TEXT, 13, sentry_status_color(s->status), meta);

    if (s->author[0] != '\0' || s->genres[0] != '\0') {
        char info2[180];
        if (s->author[0] != '\0' && s->genres[0] != '\0')
            snprintf(info2, sizeof(info2), "%.55s  ·  %.95s", s->author, s->genres);
        else if (s->author[0] != '\0')
            snprintf(info2, sizeof(info2), "Autor: %.90s", s->author);
        else
            snprintf(info2, sizeof(info2), "%.120s", s->genres);
        ui_font_draw_fit_vcentered_z(mx + 132.0f, my + 65.0f, 404.0f, 16.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, info2);
    }

    int rch = sentry_series_get_resume_chapter(s);
    char rlbl[48];
    snprintf(rlbl, sizeof(rlbl), "%s %02d", tr(STR_READ_CAP), rch + 1);
    if (g_qmenu_btn == 0) {
        ui_gfx_draw_soft_glow_z(mx + 132.0f, my + 88.0f, 404.0f, 40.0f, 9.0f, Z_MODAL_BORDER + 0.5f, 0x00E5FF48U);
    }
    ui_gfx_draw_pill_z(mx + 132.0f, my + 88.0f, 404.0f, 40.0f, Z_MODAL_BORDER,
                       (g_qmenu_btn == 0) ? COL_CYAN_ACCENT : COL_CYAN_DARK,
                       (g_qmenu_btn == 0) ? COL_TEXT_PRIMARY : 0x00000000U);
    draw_icon_label_centered(mx + 132.0f, my + 88.0f, 404.0f, 40.0f, Z_MODAL_TEXT,
                             UI_ICON_PLAY, 16.0f, 16, 8.0f, COL_OLED_BLACK, COL_OLED_BLACK, rlbl);

    const char *rlbls[4] = { tr(STR_STATUS_PLAN), tr(STR_STATUS_READING), tr(STR_STATUS_DONE), tr(STR_FAVORITE) };
    static const UiIconId ricons[4] = { UI_ICON_CLOCK, UI_ICON_BOOK, UI_ICON_CHECK, UI_ICON_STAR };
    int aflags[4] = { (s->status == STATUS_PLAN), (s->status == STATUS_READING),
                      (s->status == STATUS_DONE), s->is_favorite };
    uint32_t acols[4] = { COL_STATUS_PLAN, COL_STATUS_READING, COL_STATUS_DONE, COL_STATUS_PLAN };

    float rx = mx + 20.0f, ry = my + 178.0f, rw = 124.0f, rh = 40.0f;
    for (int i = 0; i < 4; ++i) {
        int sel = (g_qmenu_btn == i + 1);
        uint32_t bg  = aflags[i] ? acols[i] : COL_OLED_CARD_ELEVATED;
        uint32_t fg  = aflags[i] ? COL_OLED_BLACK : COL_TEXT_PRIMARY;
        uint32_t brd = sel ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT;

        if (sel) ui_gfx_draw_soft_glow_z(rx, ry, rw, rh, 8.0f, Z_MODAL_BORDER + 0.5f, 0x00E5FF38U);
        ui_gfx_draw_pill_z(rx, ry, rw, rh, Z_MODAL_BORDER, bg, brd);
        draw_icon_label_centered(rx, ry, rw, rh, Z_MODAL_TEXT, ricons[i], 15.0f, 13, 6.0f, fg, fg, rlbls[i]);
        rx += rw + 8.0f;
    }

    ui_gfx_draw_ps_btn_z(PS_BTN_CROSS, mx + 104.0f, my + 240.0f, 18.0f, Z_MODAL_TEXT);
    ui_font_draw_vcentered_z(mx + 126.0f, my + 238.0f, 22.0f, Z_MODAL_TEXT, 12, COL_TEXT_SECONDARY, tr(STR_CONFIRM));
    ui_gfx_draw_ps_btn_z(PS_BTN_SQUARE, mx + 228.0f, my + 240.0f, 18.0f, Z_MODAL_TEXT);
    ui_font_draw_vcentered_z(mx + 250.0f, my + 238.0f, 22.0f, Z_MODAL_TEXT, 12, COL_TEXT_SECONDARY,
                             s->is_hidden ? tr(STR_BTN_UNHIDE) : tr(STR_BTN_HIDE));
    ui_gfx_draw_ps_btn_z(PS_BTN_CIRCLE, mx + 346.0f, my + 240.0f, 18.0f, Z_MODAL_TEXT);
    ui_font_draw_vcentered_z(mx + 368.0f, my + 238.0f, 22.0f, Z_MODAL_TEXT, 12, COL_TEXT_SECONDARY, tr(STR_CLOSE));
}

static void draw_exit_modal(void) {
    if (!g_exit_modal_open) return;

    renderer_draw_rect_z(0.0f, 0.0f, 848.0f, 512.0f, Z_MODAL_SCRIM, 0x000000C8U);
    float mx = 204.0f, my = 156.0f, mw = 440.0f, mh = 196.0f;
    ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG + 1.0f, 0x00E5FF34U);
    ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

    ui_font_draw_centered_box_z(mx + 20.0f, my + 24.0f, mw - 40.0f, 28.0f, Z_MODAL_TEXT, 18,
                                COL_TEXT_PRIMARY, tr(STR_EXIT_TITLE));
    ui_font_draw_centered_box_z(mx + 20.0f, my + 56.0f, mw - 40.0f, 22.0f, Z_MODAL_TEXT, 12,
                                COL_TEXT_SECONDARY, tr(STR_EXIT_SUB));

    const char *btns[2] = { tr(STR_EXIT_CANCEL), tr(STR_EXIT_CONFIRM) };
    for (int i = 0; i < 2; ++i) {
        float bx = mx + 44.0f + ((float)i * 182.0f);
        float by = my + 104.0f;
        float bw = 170.0f, bh = 40.0f;
        int sel = (g_exit_btn == i);
        uint32_t bg  = sel ? (i == 1 ? 0xEF4444FFU : COL_CYAN_ACCENT) : COL_OLED_CARD_ELEVATED;
        uint32_t fg  = sel ? COL_OLED_BLACK : COL_TEXT_PRIMARY;
        uint32_t brd = sel ? COL_TEXT_PRIMARY : COL_OLED_BORDER_LIGHT;
        if (sel) ui_gfx_draw_soft_glow_z(bx, by, bw, bh, 8.0f, Z_MODAL_BORDER + 0.5f,
                                         i == 1 ? 0xEF444448U : 0x00E5FF48U);
        ui_gfx_draw_pill_z(bx, by, bw, bh, Z_MODAL_BORDER, bg, brd);
        ui_font_draw_centered_box_z(bx, by, bw, bh, Z_MODAL_TEXT, 14, fg, btns[i]);
    }

    ui_font_draw_centered_box_z(mx + 20.0f, my + 158.0f, mw - 40.0f, 20.0f, Z_MODAL_TEXT, 11,
                                COL_TEXT_MUTED, "Esq/Dir: Escolher   ·   X: Confirmar   ·   Circulo: Cancelar");
}

/* ============================================================================
 * Tela 2: Detalhes da Serie
 * ============================================================================ */
static void draw_detail_screen(void) {
    if (g_det_series < 0 || g_det_series >= g_store.series_count) return;
    const SentrySeries *s = &g_store.series[g_det_series];

    ui_gfx_draw_rounded_rect_z(14.0f, 8.0f, 820.0f, 40.0f, 14.0f, Z_HEADER_BG, 0x0B0D12F4U);
    ui_gfx_draw_rounded_outline_z(14.0f, 8.0f, 820.0f, 40.0f, 14.0f, Z_HEADER_BG - 0.5f, COL_OLED_BORDER);
    ui_gfx_draw_icon_z(UI_ICON_BOOK, 28.0f, 18.0f, 20.0f, Z_HEADER_TEXT, COL_CYAN_ACCENT);
    if (s->is_hidden) {
        ui_font_draw_marquee_vcentered_z(58.0f, 8.0f, 650.0f, 40.0f, Z_HEADER_TEXT, 18, COL_TEXT_PRIMARY, s->title, g_anim_time);
        ui_gfx_draw_pill_z(722.0f, 16.0f, 96.0f, 24.0f, Z_HEADER_BG - 0.8f, 0x7C3AEDEEU, 0xA855F7FFU);
        draw_icon_label_centered(722.0f, 16.0f, 96.0f, 24.0f, Z_HEADER_TEXT,
                                 UI_ICON_MONKEY, 13.0f, 11, 5.0f,
                                 COL_TEXT_PRIMARY, COL_TEXT_PRIMARY, tr(STR_BADGE_HIDDEN));
    } else {
        ui_font_draw_marquee_vcentered_z(58.0f, 8.0f, 756.0f, 40.0f, Z_HEADER_TEXT, 18, COL_TEXT_PRIMARY, s->title, g_anim_time);
    }

    ui_gfx_draw_rounded_rect_z(16.0f, 58.0f, 278.0f, 406.0f, 14.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(16.0f, 58.0f, 278.0f, 406.0f, 14.0f, Z_CARD_BORDER, COL_OLED_BORDER);

    CoverTexHandle cv = sentry_cover_get_or_queue(&g_store, g_det_series);
    CoverTexHandle main_cv = cv;
    if (g_store.settings.chapter_individual_covers &&
        g_det_focus == 1 && s->chapters &&
        g_det_chap_sel >= 0 && g_det_chap_sel < s->chapter_count &&
        strncmp(s->chapters[g_det_chap_sel].path, "swchap://", 9) != 0) {
        CoverTexHandle ch_cv = sentry_cover_get_or_queue_path(s->chapters[g_det_chap_sel].path,
                                                              &s->chapters[g_det_chap_sel].cover_failed);
        if (ch_cv.valid) main_cv = ch_cv;
    }
    if (main_cv.valid) {
        ui_gfx_draw_rounded_cover_z(main_cv.rsx_offset, main_cv.width, main_cv.height, main_cv.stride,
                                    78.0f, 70.0f, 154.0f, 204.0f, 10.0f, Z_COVER, COL_OLED_CARD);
    } else {
        ui_gfx_draw_rounded_rect_z(78.0f, 70.0f, 154.0f, 204.0f, 10.0f, Z_COVER, COL_OLED_SURFACE);
    }

    float pct = (s->chapter_count > 0) ? ((float)s->chapters_read / (float)s->chapter_count) : 0.0f;
    ui_gfx_draw_pill_z(32.0f, 284.0f, 246.0f, 9.0f, Z_BADGE, COL_PROGRESS_TRACK, 0x00000000U);
    if (pct > 0.02f) {
        ui_gfx_draw_pill_z(32.0f, 284.0f, 246.0f * pct, 9.0f, Z_TEXT,
                           (s->status == STATUS_DONE) ? COL_STATUS_DONE : COL_CYAN_ACCENT, 0x00000000U);
    }
    char ptxt[64];
    snprintf(ptxt, sizeof(ptxt), "%d/%d caps (%.0f%%) · %s",
             s->chapters_read, s->chapter_count, pct * 100.0f, sentry_status_name(s->status));
    ui_font_draw_centered_box_z(22.0f, 296.0f, 266.0f, 22.0f, Z_TEXT, 12, sentry_status_color(s->status), ptxt);

    int rch = sentry_series_get_resume_chapter(s);
    char rlbl[48];
    snprintf(rlbl, sizeof(rlbl), "%s %02d", tr(STR_READ_CAP), rch + 1);
    int b0 = (g_det_focus == 0 && g_det_action == 0);
    if (b0) ui_gfx_draw_soft_glow_z(32.0f, 324.0f, 246.0f, 36.0f, 9.0f, Z_BADGE + 0.5f, 0x00E5FF48U);
    ui_gfx_draw_pill_z(32.0f, 324.0f, 246.0f, 36.0f, Z_BADGE,
                       b0 ? COL_CYAN_ACCENT : COL_CYAN_DARK, b0 ? COL_TEXT_PRIMARY : 0x00000000U);
    draw_icon_label_centered(32.0f, 324.0f, 246.0f, 36.0f, Z_TEXT,
                             UI_ICON_PLAY, 15.0f, 15, 7.0f, COL_OLED_BLACK, COL_OLED_BLACK, rlbl);

    const char *albls[4] = { tr(STR_STATUS_PLAN), tr(STR_STATUS_READING), tr(STR_STATUS_DONE), tr(STR_PILL_FAV) };
    static const UiIconId aicons[4] = { UI_ICON_CLOCK, UI_ICON_BOOK, UI_ICON_CHECK, UI_ICON_STAR };
    int aflags[4] = { (s->status == STATUS_PLAN), (s->status == STATUS_READING),
                      (s->status == STATUS_DONE), s->is_favorite };
    uint32_t acols[4] = { COL_STATUS_PLAN, COL_STATUS_READING, COL_STATUS_DONE, COL_STATUS_PLAN };
    for (int i = 0; i < 4; ++i) {
        float ax = 32.0f + ((float)(i % 2) * 126.0f);
        float ay = 372.0f + ((float)(i / 2) * 44.0f);
        int sel = (g_det_focus == 0 && g_det_action == i + 1);
        uint32_t fg = aflags[i] ? COL_OLED_BLACK : COL_TEXT_PRIMARY;
        if (sel) ui_gfx_draw_soft_glow_z(ax, ay, 118.0f, 36.0f, 7.0f, Z_BADGE + 0.5f, 0x00E5FF38U);
        ui_gfx_draw_pill_z(ax, ay, 118.0f, 36.0f, Z_BADGE,
                           aflags[i] ? acols[i] : COL_OLED_CARD_ELEVATED,
                           sel ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
        draw_icon_label_centered(ax, ay, 118.0f, 36.0f, Z_TEXT, aicons[i], 14.0f, 13, 6.0f, fg, fg, albls[i]);
    }

    /* Card Superior Direito: Sinopse com fonte grande (15px) + Auto Up-Scroller */
    ui_gfx_draw_rounded_rect_z(306.0f, 58.0f, 526.0f, 132.0f, 14.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(306.0f, 58.0f, 526.0f, 132.0f, 14.0f, Z_CARD_BORDER, COL_OLED_BORDER);

    char syn_hdr[160];
    if (s->author[0] != '\0' && s->genres[0] != '\0')
        snprintf(syn_hdr, sizeof(syn_hdr), "%s  ·  %.42s  ·  %.70s", tr(STR_SYNOPSIS), s->author, s->genres);
    else if (s->author[0] != '\0')
        snprintf(syn_hdr, sizeof(syn_hdr), "%s  ·  %.80s", tr(STR_SYNOPSIS), s->author);
    else if (s->genres[0] != '\0')
        snprintf(syn_hdr, sizeof(syn_hdr), "%s  ·  %.96s", tr(STR_SYNOPSIS), s->genres);
    else
        snprintf(syn_hdr, sizeof(syn_hdr), "%s", tr(STR_SYNOPSIS));
    ui_font_draw_fit_vcentered_z(322.0f, 64.0f, 386.0f, 18.0f, Z_TEXT, 12, COL_CYAN_ACCENT, syn_hdr);

    if (s->synopsis[0] != '\0') {
        ui_gfx_draw_pill_z(716.0f, 64.0f, 102.0f, 18.0f, Z_BADGE, COL_OLED_CARD_ELEVATED, COL_OLED_BORDER_LIGHT);
        ui_font_draw_centered_box_z(716.0f, 64.0f, 102.0f, 18.0f, Z_TEXT, 10, COL_CYAN_ACCENT,
                                    sentry_meta_is_busy() ? tr(STR_TRANSLATING) : tr(STR_READ_FULL));
        const float syn_box_y = 89.0f;
        const float syn_box_h = 92.0f; /* 4 linhas de 23px */
        const float syn_lh    = 23.0f;
        float scroll_px = 0.0f;
        if (g_syn_card_lines > 4) {
            float max_scroll = ((float)g_syn_card_lines * syn_lh) - syn_box_h;
            if (max_scroll < 0.0f) max_scroll = 0.0f;
            float pause_top  = 3.0f;
            float speed_pps  = 11.0f; /* ~2.1s por linha, fluido a 60fps! */
            float pause_end  = 3.0f;
            float scroll_dur = (speed_pps > 0.1f) ? (max_scroll / speed_pps) : 0.0f;
            float total_cyc  = pause_top + scroll_dur + pause_end;
            float t = g_syn_auto_t;
            if (total_cyc > 0.1f) {
                int cy = (int)(t / total_cyc);
                t -= (float)cy * total_cyc;
            }
            if (t <= pause_top) {
                scroll_px = 0.0f;
            } else if (t <= pause_top + scroll_dur) {
                scroll_px = (t - pause_top) * speed_pps;
            } else {
                scroll_px = max_scroll;
            }
        }
        g_syn_card_lines = ui_font_draw_wrapped_smooth_z(322.0f, syn_box_y, 494.0f, syn_box_h, syn_lh,
                                                         scroll_px, Z_TEXT, 15, COL_TEXT_PRIMARY, s->synopsis);
    } else {
        g_syn_card_lines = 0;
        ui_font_draw_wrapped_z(322.0f, 96.0f, 494.0f, 22.0f, 3, 0, Z_TEXT, 14, COL_TEXT_SECONDARY,
                               sentry_meta_is_busy() ? tr(STR_TRANSLATING) : tr(STR_NO_SYNOPSIS));
    }

    /* Card Inferior Direito: Lista de Capitulos (8 visiveis com rolagem suave) */
    ui_gfx_draw_rounded_rect_z(306.0f, 198.0f, 526.0f, 266.0f, 14.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(306.0f, 198.0f, 526.0f, 266.0f, 14.0f, Z_CARD_BORDER,
                                  (g_det_focus == 1) ? COL_CYAN_ACCENT : COL_OLED_BORDER);
    ui_font_draw_vcentered_z(324.0f, 204.0f, 20.0f, Z_TEXT, 12, COL_TEXT_SECONDARY, tr(STR_CHAPTERS_AVAIL));

    const int vis = 8;
    int end = g_det_chap_top + vis;
    if (end > s->chapter_count) end = s->chapter_count;
    if (s->chapters) for (int i = g_det_chap_top; i < end; ++i) {
        SentryChapter *ch = &s->chapters[i];
        float ry = 228.0f + ((float)(i - g_det_chap_top) * 28.5f);
        int sel = (g_det_focus == 1 && i == g_det_chap_sel);

        if (sel) ui_gfx_draw_soft_glow_z(318.0f, ry, 502.0f, 25.0f, 6.0f, Z_BADGE + 0.5f, 0x00E5FF28U);
        ui_gfx_draw_rounded_rect_z(318.0f, ry, 502.0f, 25.0f, 8.0f, Z_BADGE,
                                   sel ? COL_OLED_CARD_ELEVATED : COL_OLED_SURFACE);
        if (sel) ui_gfx_draw_rounded_outline_z(318.0f, ry, 502.0f, 25.0f, 8.0f, Z_TEXT + 0.5f, COL_CYAN_ACCENT);

        /* Miniatura de capa por capitulo (1a pagina real ou capa da obra se desativado) */
        CoverTexHandle row_cv = cv;
        if (g_store.settings.chapter_individual_covers && strncmp(ch->path, "swchap://", 9) != 0) {
            CoverTexHandle ind = sentry_cover_get_or_queue_path(ch->path, &ch->cover_failed);
            if (ind.valid) row_cv = ind;
        }
        if (row_cv.valid) {
            ui_gfx_draw_rounded_cover_z(row_cv.rsx_offset, row_cv.width, row_cv.height, row_cv.stride,
                                        323.0f, ry + 2.0f, 16.0f, 21.0f, 3.0f, Z_TEXT,
                                        sel ? COL_OLED_CARD_ELEVATED : COL_OLED_SURFACE);
        } else {
            ui_gfx_draw_rounded_rect_z(323.0f, ry + 2.0f, 16.0f, 21.0f, 3.0f, Z_TEXT, COL_OLED_CARD);
        }

        if (sel) {
            ui_font_draw_marquee_vcentered_z(345.0f, ry, 385.0f, 25.0f, Z_TEXT, 13,
                                             ch->is_finished ? COL_TEXT_SECONDARY : COL_TEXT_PRIMARY, ch->title, g_marquee_time);
        } else {
            ui_font_draw_fit_vcentered_z(345.0f, ry, 385.0f, 25.0f, Z_TEXT, 13,
                                         ch->is_finished ? COL_TEXT_SECONDARY : COL_TEXT_PRIMARY, ch->title);
        }

        if (ch->is_finished) {
            draw_icon_label_centered(738.0f, ry, 76.0f, 25.0f, Z_TEXT,
                                     UI_ICON_CHECK, 13.0f, 12, 5.0f, COL_STATUS_DONE, COL_STATUS_DONE, tr(STR_DONE_BADGE));
        } else if (ch->current_page > 0U && ch->total_pages > 0U) {
            char pg[32];
            snprintf(pg, sizeof(pg), "P.%u/%u", ch->current_page + 1U, ch->total_pages);
            ui_font_draw_centered_box_z(738.0f, ry, 76.0f, 25.0f, Z_TEXT, 12, COL_CYAN_ACCENT, pg);
        }
    }

    /* Modal Flutuante de Sinopse Completa com Rolagem (Triangulo) */
    if (g_syn_modal_open) {
        renderer_draw_rect_z(0.0f, 0.0f, 848.0f, 512.0f, Z_MODAL_SCRIM, 0x04060CD8U);
        float mx = 94.0f, my = 56.0f, mw = 660.0f, mh = 396.0f;
        ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG + 1.0f, 0x00E5FF34U);
        ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, COL_OLED_CARD);
        ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

        ui_font_draw_fit_vcentered_z(mx + 24.0f, my + 16.0f, mw - 48.0f, 26.0f, Z_MODAL_TEXT, 18, COL_CYAN_ACCENT, s->title);
        ui_font_draw_fit_vcentered_z(mx + 24.0f, my + 44.0f, mw - 48.0f, 18.0f, Z_MODAL_TEXT, 12, COL_TEXT_SECONDARY, syn_hdr);
        renderer_draw_rect_z(mx + 24.0f, my + 68.0f, mw - 48.0f, 1.0f, Z_MODAL_TEXT, COL_OLED_BORDER_LIGHT);

        g_syn_total_lines = ui_font_draw_wrapped_z(mx + 24.0f, my + 82.0f, mw - 48.0f, 23.0f, 12,
                                                   g_syn_scroll, Z_MODAL_TEXT, 15, COL_TEXT_PRIMARY,
                                                   s->synopsis[0] ? s->synopsis : tr(STR_NO_SYNOPSIS));

        char foot[96];
        snprintf(foot, sizeof(foot), "Cima/Baixo: Rolar (%d linhas)   ·   Circulo: Fechar", g_syn_total_lines);
        ui_font_draw_centered_box_z(mx + 20.0f, my + mh - 30.0f, mw - 40.0f, 22.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, foot);
    }

    const FooterHint hints[] = {
        { 1, PS_BTN_CROSS,    NULL,    tr(STR_FT_OPEN_CONFIRM) },
        { 1, PS_BTN_SQUARE,   NULL,    s->is_hidden ? tr(STR_BTN_UNHIDE) : tr(STR_BTN_HIDE) },
        { 1, PS_BTN_TRIANGLE, NULL,    tr(STR_FT_FULL_SYN) },
        { 1, PS_BTN_CIRCLE,   NULL,    tr(STR_BACK) },
        { 0, PS_BTN_CROSS,    "D-PAD", tr(STR_FT_ACT_CHAPS) }
    };
    draw_ps_footer(hints, 5);
}

/* ============================================================================
 * Tela 3, 4, 5, 6: Historico, Central, Explorar, Ajustes
 * ============================================================================ */
static void draw_history_tab(void) {
    ui_gfx_draw_icon_z(UI_ICON_CLOCK, 20.0f, 57.0f, 18.0f, Z_TEXT, COL_CYAN_ACCENT);
    ui_font_draw_vcentered_z(44.0f, 54.0f, 24.0f, Z_TEXT, 16, COL_TEXT_PRIMARY, tr(STR_HIST_HEADER));

    ui_gfx_draw_rounded_rect_z(16.0f, 84.0f, 816.0f, 380.0f, 14.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(16.0f, 84.0f, 816.0f, 380.0f, 14.0f, Z_CARD_BORDER, COL_OLED_BORDER);

    if (g_hist_count == 0) {
        ui_font_draw_centered_box_z(16.0f, 84.0f, 816.0f, 380.0f, Z_TEXT, 15, COL_TEXT_SECONDARY,
                                    tr(STR_HIST_EMPTY));
    } else {
        const int vis = 11;
        int end = g_hist_top + vis;
        if (end > g_hist_count) end = g_hist_count;
        for (int i = g_hist_top; i < end; ++i) {
            const HistoryRow *hr = &g_hist_rows[i];
            const SentrySeries *s = &g_store.series[hr->series_idx];
            const SentryChapter *ch = &s->chapters[hr->chapter_idx];
            float ry = 94.0f + ((float)(i - g_hist_top) * 33.0f);
            int sel = (i == g_hist_sel);

            if (sel) ui_gfx_draw_soft_glow_z(28.0f, ry, 792.0f, 28.0f, 6.0f, Z_BADGE + 0.5f, 0x00E5FF2AU);
            ui_gfx_draw_rounded_rect_z(28.0f, ry, 792.0f, 28.0f, 9.0f, Z_BADGE,
                                       sel ? COL_OLED_CARD_ELEVATED : COL_OLED_SURFACE);
            if (sel) ui_gfx_draw_rounded_outline_z(28.0f, ry, 792.0f, 28.0f, 9.0f, Z_TEXT + 0.5f, COL_CYAN_ACCENT);

            char line[200];
            snprintf(line, sizeof(line), "%.80s  ·  %.80s", s->title, ch->title);
            ui_font_draw_fit_vcentered_z(42.0f, ry, 668.0f, 28.0f, Z_TEXT, 14, COL_TEXT_PRIMARY, line);

            if (ch->is_finished) {
                draw_icon_label_centered(722.0f, ry, 86.0f, 28.0f, Z_TEXT,
                                         UI_ICON_CHECK, 14.0f, 12, 5.0f, COL_STATUS_DONE, COL_STATUS_DONE, tr(STR_DONE_BADGE));
            } else {
                char st_str[32];
                snprintf(st_str, sizeof(st_str), "%s %u/%u", tr(STR_PAGE_SHORT), ch->current_page + 1U, ch->total_pages);
                ui_font_draw_centered_box_z(720.0f, ry, 92.0f, 28.0f, Z_TEXT, 12, COL_CYAN_ACCENT, st_str);
            }
        }
    }

    const FooterHint hints[] = {
        { 1, PS_BTN_CROSS, NULL,    tr(STR_FT_RESUME_CH) },
        { 0, PS_BTN_CROSS, "L1/R1", tr(STR_FT_SWITCH_TAB) }
    };
    draw_ps_footer(hints, 2);
}

static void draw_central_tab(void) {
    static const UiIconId ach_icons[SENTRY_ACHIEVEMENT_COUNT] = {
        UI_ICON_FIRE,   UI_ICON_BOOK,   UI_ICON_MOON,   UI_ICON_SUN,
        UI_ICON_BOLT,   UI_ICON_FOLDER, UI_ICON_BOLT,   UI_ICON_CHECK,
        UI_ICON_CROWN,  UI_ICON_FILTER, UI_ICON_EYE,    UI_ICON_CLOCK,
        UI_ICON_STAR,   UI_ICON_TROPHY, UI_ICON_CROWN,  UI_ICON_SHIELD
    };

    int unlocked_cnt = 0;
    for (int i = 0; i < SENTRY_ACHIEVEMENT_COUNT; ++i) {
        if (g_store.achievements[i].unlocked) unlocked_cnt++;
    }

    ui_gfx_draw_rounded_rect_z(16.0f, 56.0f, 816.0f, 62.0f, 14.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(16.0f, 56.0f, 816.0f, 62.0f, 14.0f, Z_CARD_BORDER, COL_OLED_BORDER);

    ui_gfx_draw_pill_z(28.0f, 66.0f, 42.0f, 42.0f, Z_BADGE, 0x00E5FF22U, COL_CYAN_ACCENT);
    ui_gfx_draw_icon_z(UI_ICON_TROPHY, 37.0f, 75.0f, 24.0f, Z_TEXT, COL_CYAN_ACCENT);

    char prof[128];
    snprintf(prof, sizeof(prof), "%s  ·  %d / 16 %s", sentry_reader_profile_title(&g_store), unlocked_cnt, tr(STR_CONQUESTS));
    ui_font_draw_vcentered_z(82.0f, 60.0f, 26.0f, Z_TEXT, 16, COL_CYAN_ACCENT, prof);

    uint64_t show_time_ms = g_store.sw_stats_valid ? g_store.sw_total_time_ms : g_store.stats.total_time_ms;
    uint32_t show_pages   = g_store.sw_stats_valid ? g_store.sw_total_pages_read : g_store.stats.total_pages_read;
    uint32_t show_chaps   = g_store.sw_stats_valid ? g_store.sw_total_chapters_finished : g_store.stats.total_chapters_finished;
    uint32_t show_streak  = g_store.sw_stats_valid ? g_store.sw_current_streak_days : g_store.stats.current_streak_days;
    uint32_t mins = (uint32_t)(show_time_ms / 60000ULL);
    char kpi[220];
    snprintf(kpi, sizeof(kpi), "%s: %d  ·  %s: %u  ·  %s: %u  ·  %s: %uh %02um  ·  %s: %u %s",
             tr(STR_KPI_SERIES), g_store.series_count,
             tr(STR_KPI_PAGES), show_pages,
             tr(STR_KPI_CHAPS), show_chaps,
             tr(STR_KPI_TIME), mins / 60U, mins % 60U,
             tr(STR_KPI_STREAK), show_streak, tr(STR_KPI_DAYS));
    ui_font_draw_fit_vcentered_z(82.0f, 86.0f, 736.0f, 22.0f, Z_TEXT, 13, COL_TEXT_SECONDARY, kpi);

    const float gw = 197.0f, gh = 67.0f, gx0 = 16.0f, gy0 = 126.0f;
    for (int i = 0; i < SENTRY_ACHIEVEMENT_COUNT; ++i) {
        const SentryAchievement *a = &g_store.achievements[i];
        float x = gx0 + ((float)(i % 4) * (gw + 9.0f));
        float y = gy0 + ((float)(i / 4) * (gh + 8.0f));
        int sel = (i == g_ach_sel);

        if (sel) ui_gfx_draw_soft_glow_z(x, y, gw, gh, 8.0f, Z_CARD + 1.0f, a->unlocked ? 0xF59E0B44U : 0x00E5FF38U);
        ui_gfx_draw_rounded_rect_z(x, y, gw, gh, 12.0f, Z_CARD, a->unlocked ? COL_OLED_CARD_ELEVATED : COL_OLED_CARD);
        ui_gfx_draw_rounded_outline_z(x, y, gw, gh, 12.0f, Z_CARD_BORDER,
                                      sel ? COL_CYAN_ACCENT : (a->unlocked ? COL_STATUS_PLAN : COL_OLED_BORDER));

        ui_gfx_draw_pill_z(x + 10.0f, y + 14.0f, 38.0f, 38.0f, Z_BADGE,
                           a->unlocked ? COL_STATUS_PLAN_BG : COL_OLED_SURFACE,
                           a->unlocked ? COL_STATUS_PLAN : COL_OLED_BORDER);
        ui_gfx_draw_icon_z(ach_icons[i], x + 19.0f, y + 23.0f, 20.0f, Z_TEXT,
                           a->unlocked ? COL_STATUS_PLAN : COL_TEXT_MUTED);

        ui_font_draw_fit_vcentered_z(x + 56.0f, y + 12.0f, 132.0f, 22.0f, Z_TEXT, 14,
                                     a->unlocked ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY, a->title);
        ui_font_draw_fit_vcentered_z(x + 56.0f, y + 34.0f, 132.0f, 20.0f, Z_TEXT, 11,
                                     a->unlocked ? COL_STATUS_DONE : COL_TEXT_MUTED,
                                     a->unlocked ? tr(STR_ACH_UNLOCKED_BADGE) : a->progress_text);
    }

    const SentryAchievement *sa = &g_store.achievements[g_ach_sel];
    ui_gfx_draw_rounded_rect_z(16.0f, 426.0f, 816.0f, 40.0f, 12.0f, Z_CARD, COL_OLED_CARD_ELEVATED);
    ui_gfx_draw_rounded_outline_z(16.0f, 426.0f, 816.0f, 40.0f, 12.0f, Z_CARD_BORDER,
                                  sa->unlocked ? COL_STATUS_PLAN : COL_OLED_BORDER_LIGHT);
    ui_gfx_draw_icon_z(ach_icons[g_ach_sel], 28.0f, 437.0f, 18.0f, Z_TEXT,
                       sa->unlocked ? COL_STATUS_PLAN : COL_CYAN_ACCENT);
    char det[220];
    snprintf(det, sizeof(det), "%s  ·  %s (%s)", sa->title, sa->description, sa->progress_text);
    ui_font_draw_fit_vcentered_z(54.0f, 426.0f, 766.0f, 40.0f, Z_TEXT, 13, COL_TEXT_PRIMARY, det);

    const FooterHint hints[] = {
        { 0, PS_BTN_CROSS, "D-PAD", tr(STR_FT_INSPECT_ACH) },
        { 0, PS_BTN_CROSS, "L1/R1", tr(STR_FT_SWITCH_TAB) }
    };
    draw_ps_footer(hints, 2);
}

static void draw_explore_tab(void) {
    ui_gfx_draw_icon_z(UI_ICON_FOLDER, 20.0f, 57.0f, 18.0f, Z_TEXT, COL_CYAN_ACCENT);
    ui_font_draw_fit_vcentered_z(44.0f, 54.0f, 780.0f, 24.0f, Z_TEXT, 15, COL_CYAN_ACCENT, g_exp_dir);

    ui_gfx_draw_rounded_rect_z(16.0f, 84.0f, 816.0f, 380.0f, 14.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(16.0f, 84.0f, 816.0f, 380.0f, 14.0f, Z_CARD_BORDER, COL_OLED_BORDER);

    const int vis = 11;
    int end = g_exp_top + vis;
    if (end > g_exp_count) end = g_exp_count;
    for (int i = g_exp_top; i < end; ++i) {
        const ExploreEntry *e = &g_exp_entries[i];
        float ry = 94.0f + ((float)(i - g_exp_top) * 33.0f);
        int sel = (i == g_exp_sel);

        if (sel) ui_gfx_draw_soft_glow_z(28.0f, ry, 792.0f, 28.0f, 6.0f, Z_BADGE + 0.5f, 0x00E5FF2AU);
        ui_gfx_draw_rounded_rect_z(28.0f, ry, 792.0f, 28.0f, 9.0f, Z_BADGE,
                                   sel ? COL_OLED_CARD_ELEVATED : COL_OLED_SURFACE);
        if (sel) ui_gfx_draw_rounded_outline_z(28.0f, ry, 792.0f, 28.0f, 9.0f, Z_TEXT + 0.5f, COL_CYAN_ACCENT);

        ui_gfx_draw_icon_z(e->is_dir ? UI_ICON_FOLDER : UI_ICON_BOOK,
                           38.0f, ry + 6.0f, 16.0f, Z_TEXT,
                           e->is_dir ? COL_CYAN_ACCENT : COL_BADGE_CBZ);
        ui_font_draw_fit_vcentered_z(62.0f, ry, 650.0f, 28.0f, Z_TEXT, 14, COL_TEXT_PRIMARY, e->name);

        if (!e->is_dir) {
            char sz[32];
            snprintf(sz, sizeof(sz), "%.1f MB", (double)e->size_bytes / (1024.0 * 1024.0));
            ui_font_draw_centered_box_z(724.0f, ry, 86.0f, 28.0f, Z_TEXT, 12, COL_TEXT_SECONDARY, sz);
        }
    }

    const FooterHint hints[] = {
        { 1, PS_BTN_CROSS,    NULL,    tr(STR_OPEN) },
        { 1, PS_BTN_CIRCLE,   NULL,    tr(STR_BACK) },
        { 1, PS_BTN_SQUARE,   NULL,    tr(STR_FT_ADD_SHELF) },
        { 0, PS_BTN_CROSS,    "START", tr(STR_FT_MP3_FOLDER) }
    };
    draw_ps_footer(hints, 4);
}

static void draw_settings_tab(void) {
    ui_gfx_draw_icon_z(UI_ICON_GEAR, 20.0f, 57.0f, 18.0f, Z_TEXT, COL_CYAN_ACCENT);
    ui_font_draw_vcentered_z(44.0f, 54.0f, 24.0f, Z_TEXT, 16, COL_TEXT_PRIMARY, tr(STR_SET_HEADER));

    ui_gfx_draw_rounded_rect_z(16.0f, 84.0f, 816.0f, 380.0f, 14.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(16.0f, 84.0f, 816.0f, 380.0f, 14.0f, Z_CARD_BORDER, COL_OLED_BORDER);

    const char *labels[17] = {
        tr(STR_SET_LANG),
        tr(STR_SET_AUTO_ADV),
        tr(STR_SET_MODE),
        tr(STR_SET_CROP),
        tr(STR_SET_HAPTIC),
        tr(STR_SET_POPUP),
        tr(STR_SET_SHOW_HIDDEN),
        tr(STR_SET_CHAP_COVERS),
        tr(STR_SET_SENTRYWEB),
        tr(STR_SET_SW_PROFILE),
        tr(STR_SET_SMB),
        tr(STR_SET_MUSIC),
        tr(STR_SET_NTFS),
        tr(STR_SET_SPU_DXT1),
        tr(STR_SET_RESCAN),
        tr(STR_SET_CLEARCACHE),
        tr(STR_SET_EXIT)
    };
    static const UiIconId sicons[17] = {
        UI_ICON_BOOK, UI_ICON_PLAY, UI_ICON_BOOK, UI_ICON_EYE, UI_ICON_GAMEPAD, UI_ICON_TROPHY, UI_ICON_EYE, UI_ICON_BOOK,
        UI_ICON_SHIELD, UI_ICON_SHIELD, UI_ICON_FOLDER,
        UI_ICON_PLAY, UI_ICON_FOLDER, UI_ICON_GEAR, UI_ICON_SORT, UI_ICON_GEAR, UI_ICON_GEAR
    };
    static const char *cat_tags[17] = {
        "GERAL", "LEITOR", "LEITOR", "LEITOR", "GERAL", "GERAL", "GERAL", "BIBLIO",
        "REDE",  "REDE",   "REDE",
        "MIDIA", "USB",    "SPU",    "SIST.",  "SIST.",  "SIST."
    };
    static const uint32_t cat_cols[17] = {
        COL_CYAN_ACCENT, COL_STATUS_PLAN, COL_STATUS_PLAN, COL_STATUS_PLAN, COL_CYAN_ACCENT, COL_CYAN_ACCENT, COL_CYAN_ACCENT, COL_CYAN_ACCENT,
        COL_STATUS_DONE, COL_STATUS_DONE, COL_STATUS_DONE,
        0xA855F7FFU,     COL_STATUS_DONE, COL_CYAN_ACCENT, COL_TEXT_SECONDARY, COL_TEXT_SECONDARY, 0xEF4444FFU
    };
    const char *mnames[4] = {
        tr(STR_MODE_WESTERN), tr(STR_MODE_MANGA), tr(STR_MODE_DOUBLE), tr(STR_MODE_WEBTOON)
    };

    const int set_vis = 7;
    int end_i = g_set_top + set_vis;
    if (end_i > 17) end_i = 17;

    /* 3 Secoes visuais dentro do card de Ajustes (padrao SENTRYweb/SENTRYdroid) */
    const char *sec_titles[3] = {
        tr(STR_SET_SEC_READ), tr(STR_SET_SEC_NET), tr(STR_SET_SEC_SYS)
    };
    int cur_sec = (g_set_sel <= 7) ? 0 : ((g_set_sel <= 10) ? 1 : 2);
    for (int sc = 0; sc < 3; ++sc) {
        float sx = 28.0f + ((float)sc * 260.0f);
        int act = (sc == cur_sec);
        ui_gfx_draw_pill_z(sx, 93.0f, 250.0f, 22.0f, Z_BADGE,
                           act ? 0x00E5FF22U : COL_OLED_SURFACE,
                           act ? COL_CYAN_ACCENT : COL_OLED_BORDER);
        ui_font_draw_centered_box_z(sx, 93.0f, 250.0f, 22.0f, Z_TEXT, 11,
                                    act ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY, sec_titles[sc]);
    }

    for (int i = g_set_top; i < end_i; ++i) {
        float ry = 123.0f + ((float)(i - g_set_top) * 42.0f);
        int sel = (i == g_set_sel);
        if (sel) ui_gfx_draw_soft_glow_z(28.0f, ry, 774.0f, 35.0f, 6.0f, Z_BADGE + 0.5f, 0x00E5FF28U);
        ui_gfx_draw_rounded_rect_z(28.0f, ry, 774.0f, 35.0f, 10.0f, Z_BADGE,
                                   sel ? COL_OLED_CARD_ELEVATED : COL_OLED_SURFACE);
        ui_gfx_draw_rounded_outline_z(28.0f, ry, 774.0f, 35.0f, 10.0f, Z_TEXT + 0.5f,
                                      sel ? COL_CYAN_ACCENT : COL_OLED_BORDER);

        /* Etiqueta de categoria colorida a esquerda */
        ui_gfx_draw_pill_z(38.0f, ry + 8.0f, 52.0f, 19.0f, Z_TEXT + 0.2f, COL_OLED_CARD, cat_cols[i]);
        ui_font_draw_centered_box_z(38.0f, ry + 8.0f, 52.0f, 19.0f, Z_TEXT, 9, cat_cols[i], cat_tags[i]);

        ui_gfx_draw_icon_z(sicons[i], 98.0f, ry + 9.0f, 16.0f, Z_TEXT, sel ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY);
        ui_font_draw_fit_vcentered_z(122.0f, ry, 412.0f, 35.0f, Z_TEXT, 13, COL_TEXT_PRIMARY, labels[i]);

        if (i == 0) {
            ui_gfx_draw_pill_z(614.0f, ry + 5.0f, 174.0f, 24.0f, Z_TEXT + 0.2f, 0x00E5FF22U, COL_CYAN_ACCENT);
            ui_font_draw_centered_box_z(614.0f, ry + 5.0f, 174.0f, 24.0f, Z_TEXT, 12, COL_CYAN_ACCENT,
                                        sentry_lang_label((SentryLang)g_store.settings.language));
        } else if (i == 1) {
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.auto_advance_chapter);
        } else if (i == 2) {
            ui_gfx_draw_pill_z(614.0f, ry + 5.0f, 174.0f, 24.0f, Z_TEXT + 0.2f, 0x00E5FF22U, COL_CYAN_ACCENT);
            ui_font_draw_centered_box_z(614.0f, ry + 5.0f, 174.0f, 24.0f, Z_TEXT, 12, COL_CYAN_ACCENT,
                                        mnames[g_store.settings.default_read_mode % 4]);
        } else if (i == 3) {
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.auto_crop_enabled);
        } else if (i == 4) {
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.haptic_enabled);
        } else if (i == 5) {
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.ach_popup_enabled);
        } else if (i == 6) {
            char hstat[48];
            int hcnt = sentry_store_count_hidden(&g_store);
            snprintf(hstat, sizeof(hstat), "%d %s", hcnt, (hcnt == 1) ? "obra" : "obras");
            ui_gfx_draw_pill_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT + 0.2f,
                               g_store.settings.show_hidden_enabled ? 0x00E5FF22U : COL_OLED_CARD,
                               g_store.settings.show_hidden_enabled ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
            ui_font_draw_centered_box_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT, 11,
                                        g_store.settings.show_hidden_enabled ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY, hstat);
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.show_hidden_enabled);
        } else if (i == 7) {
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.chapter_individual_covers);
        } else if (i == 8) {
            char sw[64];
            snprintf(sw, sizeof(sw), "%u.%u.%u.%u:%u",
                     g_store.settings.sentryweb_ip[0], g_store.settings.sentryweb_ip[1],
                     g_store.settings.sentryweb_ip[2], g_store.settings.sentryweb_ip[3],
                     (unsigned)g_store.settings.sentryweb_port);
            ui_gfx_draw_pill_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT + 0.2f,
                               g_store.settings.sentryweb_enabled ? 0x10B98122U : COL_OLED_CARD,
                               g_store.settings.sentryweb_enabled ? COL_STATUS_DONE : COL_OLED_BORDER_LIGHT);
            ui_font_draw_centered_box_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT, 11,
                                        g_store.settings.sentryweb_enabled ? COL_STATUS_DONE : COL_TEXT_SECONDARY, sw);
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.sentryweb_enabled);
        } else if (i == 9) {
            const char *un = g_store.settings.sentryweb_user_name[0]
                             ? g_store.settings.sentryweb_user_name : "Principal";
            ui_gfx_draw_pill_z(614.0f, ry + 5.0f, 174.0f, 24.0f, Z_TEXT + 0.2f, 0x00E5FF22U, COL_CYAN_ACCENT);
            ui_font_draw_centered_box_z(614.0f, ry + 5.0f, 174.0f, 24.0f, Z_TEXT, 12, COL_CYAN_ACCENT, un);
        } else if (i == 10) {
            char sm[96];
            snprintf(sm, sizeof(sm), "%u.%u.%u.%u/%.20s",
                     g_store.settings.smb_ip[0], g_store.settings.smb_ip[1],
                     g_store.settings.smb_ip[2], g_store.settings.smb_ip[3],
                     g_store.settings.smb_share);
            ui_gfx_draw_pill_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT + 0.2f,
                               g_store.settings.smb_enabled ? 0x10B98122U : COL_OLED_CARD,
                               g_store.settings.smb_enabled ? COL_STATUS_DONE : COL_OLED_BORDER_LIGHT);
            ui_font_draw_centered_box_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT, 11,
                                        g_store.settings.smb_enabled ? COL_STATUS_DONE : COL_TEXT_SECONDARY, sm);
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.smb_enabled);
        } else if (i == 11) {
            char mstat[96];
            int tcnt = sentry_audio_get_track_count();
            if (g_store.settings.music_enabled && tcnt > 0) {
                char cur[48];
                sentry_audio_get_current_title(cur, sizeof(cur));
                snprintf(mstat, sizeof(mstat), "%.18s · %d%%", cur[0] ? cur : "MP3", g_store.settings.music_volume);
            } else {
                snprintf(mstat, sizeof(mstat), "%d MP3 · Vol %d%%", tcnt, g_store.settings.music_volume);
            }
            ui_gfx_draw_pill_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT + 0.2f,
                               g_store.settings.music_enabled ? 0x00E5FF22U : COL_OLED_CARD,
                               g_store.settings.music_enabled ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
            ui_font_draw_centered_box_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT, 11,
                                        g_store.settings.music_enabled ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY, mstat);
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.music_enabled);
        } else if (i == 12) {
            char nstat[48];
            int mcnt = sentry_extfs_get_mount_count();
            snprintf(nstat, sizeof(nstat), g_store.settings.ntfs_enabled ? "%d vol(s) OK" : "OFF (0 ms boot)", mcnt);
            ui_gfx_draw_pill_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT + 0.2f,
                               g_store.settings.ntfs_enabled ? 0x10B98122U : COL_OLED_CARD,
                               g_store.settings.ntfs_enabled ? COL_STATUS_DONE : COL_OLED_BORDER_LIGHT);
            ui_font_draw_centered_box_z(542.0f, ry + 5.0f, 190.0f, 24.0f, Z_TEXT, 11,
                                        g_store.settings.ntfs_enabled ? COL_STATUS_DONE : COL_TEXT_SECONDARY, nstat);
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.ntfs_enabled);
        } else if (i == 13) {
            draw_toggle_switch(742.0f, ry + 6.0f, Z_TEXT, g_store.settings.spu_dxt1_enabled);
        } else if (i == 16) {
            ui_gfx_draw_pill_z(668.0f, ry + 5.0f, 120.0f, 24.0f, Z_TEXT + 0.2f,
                               sel ? 0xEF4444FFU : COL_OLED_CARD, 0xEF4444FFU);
            ui_font_draw_centered_box_z(668.0f, ry + 5.0f, 120.0f, 24.0f, Z_TEXT, 12,
                                        sel ? COL_OLED_BLACK : 0xEF4444FFU, "XMB");
        } else {
            ui_gfx_draw_pill_z(668.0f, ry + 5.0f, 120.0f, 24.0f, Z_TEXT + 0.2f,
                               sel ? COL_CYAN_ACCENT : COL_OLED_CARD, COL_CYAN_ACCENT);
            ui_font_draw_centered_box_z(668.0f, ry + 5.0f, 120.0f, 24.0f, Z_TEXT, 12,
                                        sel ? COL_OLED_BLACK : COL_CYAN_ACCENT, "OK");
        }
    }

    /* Barra de Rolagem Vertical Ciano na direita do card de Ajustes */
    const float sb_x = 812.0f, sb_y = 123.0f, sb_h = 294.0f;
    ui_gfx_draw_pill_z(sb_x, sb_y, 6.0f, sb_h, Z_BADGE, COL_PROGRESS_TRACK, 0x00000000U);
    float thumb_h = sb_h * ((float)set_vis / 17.0f);
    float thumb_y = sb_y + ((sb_h - thumb_h) * ((float)g_set_top / (float)(17 - set_vis)));
    ui_gfx_draw_pill_z(sb_x, thumb_y, 6.0f, thumb_h, Z_TEXT, COL_CYAN_ACCENT, 0x00000000U);

    /* Faixa Inferior Contextual + Aviso Claro de Mais Opcoes Acima / Abaixo */
    const char *row_tip = "X: Alternar / Executar";
    if      (g_set_sel == 0)  row_tip = "X ou Esq/Dir: Trocar Idioma (Interface + Sinopse)";
    else if (g_set_sel == 1)  row_tip = tr(STR_SET_AUTO_ADV_TIP);
    else if (g_set_sel == 6)  row_tip = tr(STR_SET_SHOW_HIDDEN_TIP);
    else if (g_set_sel == 7)  row_tip = tr(STR_SET_CHAP_COVERS_TIP);
    else if (g_set_sel == 8)  row_tip = "X: Configurar IP/Porta SENTRYweb  ·  Quad: Ligar/Desligar";
    else if (g_set_sel == 9)  row_tip = tr(STR_SET_SW_PROFILE_TIP);
    else if (g_set_sel == 10) row_tip = "X: Configurar IP/Pasta/Login SMB  ·  Quad: Ligar/Desligar";
    else if (g_set_sel == 11) row_tip = "X/Quad: Ligar/Desligar  ·  Esq/Dir: Volume  ·  Pasta MP3: Explorar (START)";
    else if (g_set_sel == 12) row_tip = "X/Quad: Ativar leitura de HDs externos NTFS / exFAT";
    else if (g_set_sel == 13) row_tip = tr(STR_SET_SPU_DXT1_TIP);
    else if (g_set_sel == 16) row_tip = tr(STR_SET_EXIT_TIP);
    ui_font_draw_fit_vcentered_z(30.0f, 430.0f, 520.0f, 24.0f, Z_TEXT, 11, COL_TEXT_SECONDARY, row_tip);

    char scroll_cue[64];
    int has_more_below = (g_set_top + set_vis < 17);
    int has_more_above = (g_set_top > 0);
    if (has_more_below) {
        snprintf(scroll_cue, sizeof(scroll_cue), "v  Mais %d opcoes abaixo (%d/17)", 17 - (g_set_top + set_vis), g_set_sel + 1);
    } else if (has_more_above) {
        snprintf(scroll_cue, sizeof(scroll_cue), "^  Mais opcoes acima (%d/17)", g_set_sel + 1);
    } else {
        snprintf(scroll_cue, sizeof(scroll_cue), "%d / 17", g_set_sel + 1);
    }
    ui_gfx_draw_pill_z(562.0f, 430.0f, 240.0f, 24.0f, Z_BADGE,
                       has_more_below ? 0x00E5FF22U : COL_OLED_SURFACE,
                       has_more_below ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
    ui_font_draw_centered_box_z(562.0f, 430.0f, 240.0f, 24.0f, Z_TEXT, 11,
                                has_more_below ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY, scroll_cue);

    /* Modal 10-Foot de Configuracao SENTRYweb (IP e Porta do Raspberry Pi 3) */
    if (g_sw_modal_open) {
        renderer_draw_rect_z(0.0f, 0.0f, 848.0f, 512.0f, Z_MODAL_SCRIM, 0x000000C8U);
        float mx = 154.0f, my = 128.0f, mw = 540.0f, mh = 250.0f;
        ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG + 1.0f, 0x00E5FF30U);
        ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, COL_OLED_CARD);
        ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

        ui_font_draw_centered_box_z(mx, my + 14.0f, mw, 26.0f, Z_MODAL_TEXT, 17, COL_CYAN_ACCENT,
                                    "Configurar Servidor SENTRYweb (Pi 3 / LAN)");
        ui_font_draw_centered_box_z(mx, my + 42.0f, mw, 20.0f, Z_MODAL_TEXT, 12, COL_TEXT_SECONDARY,
                                    "D-Pad Cima/Baixo: +-1   ·   L1/R1: +-10   ·   Esq/Dir: Campo");

        const char *flbl[5] = { "IP 1", "IP 2", "IP 3", "IP 4", "Porta" };
        float fx = mx + 26.0f;
        for (int f = 0; f < 5; ++f) {
            float fw = (f == 4) ? 116.0f : 80.0f;
            int fsel = (g_sw_field == f);
            ui_font_draw_centered_box_z(fx, my + 74.0f, fw, 18.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, flbl[f]);
            ui_gfx_draw_rounded_rect_z(fx, my + 96.0f, fw, 42.0f, 10.0f, Z_MODAL_BORDER,
                                       fsel ? 0x00E5FF2AU : COL_OLED_SURFACE);
            ui_gfx_draw_rounded_outline_z(fx, my + 96.0f, fw, 42.0f, 10.0f, Z_MODAL_TEXT + 0.5f,
                                          fsel ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
            char val[16];
            if (f < 4) snprintf(val, sizeof(val), "%u", (unsigned)g_store.settings.sentryweb_ip[f]);
            else       snprintf(val, sizeof(val), "%u", (unsigned)g_store.settings.sentryweb_port);
            ui_font_draw_centered_box_z(fx, my + 96.0f, fw, 42.0f, Z_MODAL_TEXT, 16,
                                        fsel ? COL_CYAN_ACCENT : COL_TEXT_PRIMARY, val);
            fx += fw + ((f == 3) ? 22.0f : 10.0f);
        }

        int bsel = (g_sw_field == 5);
        ui_gfx_draw_pill_z(mx + 130.0f, my + 160.0f, 280.0f, 36.0f, Z_MODAL_BORDER,
                           bsel ? COL_CYAN_ACCENT : COL_OLED_CARD_ELEVATED, COL_CYAN_ACCENT);
        ui_font_draw_centered_box_z(mx + 130.0f, my + 160.0f, 280.0f, 36.0f, Z_MODAL_TEXT, 13,
                                    bsel ? COL_OLED_BLACK : COL_CYAN_ACCENT,
                                    "Salvar Endereco SENTRYweb (X)");

        ui_font_draw_centered_box_z(mx + 20.0f, my + 208.0f, mw - 40.0f, 24.0f, Z_MODAL_TEXT, 11, COL_TEXT_MUTED,
                                    "Dica: use Quadrado na linha dos Ajustes para ligar/desligar SENTRYweb");
    }

    /* Modal 10-Foot Completo de Configuracao SMB (IP, Share, Subpasta, Usuario, Senha) */
    if (g_smb_modal_open && !g_osk_open) {
        renderer_draw_rect_z(0.0f, 0.0f, 848.0f, 512.0f, Z_MODAL_SCRIM, 0x000000C8U);
        float mx = 94.0f, my = 56.0f, mw = 660.0f, mh = 394.0f;
        ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG + 1.0f, 0x00E5FF30U);
        ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, COL_OLED_CARD);
        ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

        ui_font_draw_centered_box_z(mx, my + 12.0f, mw, 26.0f, Z_MODAL_TEXT, 17, COL_CYAN_ACCENT,
                                    "Configurar Servidor SMB (NAS / Windows)");
        ui_font_draw_centered_box_z(mx, my + 38.0f, mw, 18.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY,
                                    "IP: Cima/Baixo +-1, L1/R1 +-10   ·   Campos de Texto: X abre Teclado   ·   Esq/Dir: Navegar");

        /* Linha 1: 4 Octetos de IP (campos 0..3) */
        const char *iplbl[4] = { "IP 1", "IP 2", "IP 3", "IP 4" };
        float fx = mx + 28.0f;
        for (int f = 0; f < 4; ++f) {
            float fw = 142.0f;
            int fsel = (g_smb_field == f);
            ui_font_draw_centered_box_z(fx, my + 66.0f, fw, 16.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, iplbl[f]);
            ui_gfx_draw_rounded_rect_z(fx, my + 84.0f, fw, 38.0f, 10.0f, Z_MODAL_BORDER,
                                       fsel ? 0x00E5FF2AU : COL_OLED_SURFACE);
            ui_gfx_draw_rounded_outline_z(fx, my + 84.0f, fw, 38.0f, 10.0f, Z_MODAL_TEXT + 0.5f,
                                          fsel ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
            char val[16];
            snprintf(val, sizeof(val), "%u", (unsigned)g_store.settings.smb_ip[f]);
            ui_font_draw_centered_box_z(fx, my + 84.0f, fw, 38.0f, Z_MODAL_TEXT, 16,
                                        fsel ? COL_CYAN_ACCENT : COL_TEXT_PRIMARY, val);
            fx += fw + 12.0f;
        }

        /* Linha 2: Share (campo 4) e Subpasta (campo 5) */
        const char *row2_lbl[2] = { "Compartilhamento (Share)  [L1/R1 preset | X teclado]", "Subpasta (opcional)  [X teclado]" };
        const char *row2_val[2] = {
            g_store.settings.smb_share[0] ? g_store.settings.smb_share : "(vazio)",
            g_store.settings.smb_subdir[0] ? g_store.settings.smb_subdir : "(raiz do share)"
        };
        for (int k = 0; k < 2; ++k) {
            float bx = mx + 28.0f + ((float)k * 308.0f);
            float bw = 296.0f;
            int fsel = (g_smb_field == 4 + k);
            ui_font_draw_vcentered_z(bx + 4.0f, my + 136.0f, 16.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, row2_lbl[k]);
            ui_gfx_draw_rounded_rect_z(bx, my + 154.0f, bw, 38.0f, 10.0f, Z_MODAL_BORDER,
                                       fsel ? 0x00E5FF2AU : COL_OLED_SURFACE);
            ui_gfx_draw_rounded_outline_z(bx, my + 154.0f, bw, 38.0f, 10.0f, Z_MODAL_TEXT + 0.5f,
                                          fsel ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
            ui_font_draw_fit_vcentered_z(bx + 12.0f, my + 154.0f, bw - 24.0f, 38.0f, Z_MODAL_TEXT, 14,
                                         fsel ? COL_CYAN_ACCENT : COL_TEXT_PRIMARY, row2_val[k]);
        }

        /* Linha 3: Usuario (campo 6) e Senha (campo 7) */
        char pass_mask[40];
        size_t plen = strlen(g_store.settings.smb_pass);
        if (plen == 0U) {
            snprintf(pass_mask, sizeof(pass_mask), "(sem senha)");
        } else {
            size_t show = (plen > 24U) ? 24U : plen;
            memset(pass_mask, '*', show);
            pass_mask[show] = '\0';
        }
        const char *row3_lbl[2] = { "Usuario (vazio = convidado/guest)  [X teclado]", "Senha (opcional)  [X teclado]" };
        const char *row3_val[2] = {
            g_store.settings.smb_user[0] ? g_store.settings.smb_user : "(guest)",
            pass_mask
        };
        for (int k = 0; k < 2; ++k) {
            float bx = mx + 28.0f + ((float)k * 308.0f);
            float bw = 296.0f;
            int fsel = (g_smb_field == 6 + k);
            ui_font_draw_vcentered_z(bx + 4.0f, my + 206.0f, 16.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, row3_lbl[k]);
            ui_gfx_draw_rounded_rect_z(bx, my + 224.0f, bw, 38.0f, 10.0f, Z_MODAL_BORDER,
                                       fsel ? 0x00E5FF2AU : COL_OLED_SURFACE);
            ui_gfx_draw_rounded_outline_z(bx, my + 224.0f, bw, 38.0f, 10.0f, Z_MODAL_TEXT + 0.5f,
                                          fsel ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
            ui_font_draw_fit_vcentered_z(bx + 12.0f, my + 224.0f, bw - 24.0f, 38.0f, Z_MODAL_TEXT, 14,
                                         fsel ? COL_CYAN_ACCENT : COL_TEXT_PRIMARY, row3_val[k]);
        }

        /* Botao Salvar e Conectar (campo 8) */
        int bsel = (g_smb_field == 8);
        ui_gfx_draw_pill_z(mx + 170.0f, my + 284.0f, 320.0f, 40.0f, Z_MODAL_BORDER,
                           bsel ? COL_CYAN_ACCENT : COL_OLED_CARD_ELEVATED, COL_CYAN_ACCENT);
        ui_font_draw_centered_box_z(mx + 170.0f, my + 284.0f, 320.0f, 40.0f, Z_MODAL_TEXT, 14,
                                    bsel ? COL_OLED_BLACK : COL_CYAN_ACCENT,
                                    "Salvar e Conectar SMB (X)");

        ui_font_draw_centered_box_z(mx + 20.0f, my + 340.0f, mw - 40.0f, 20.0f, Z_MODAL_TEXT, 11, COL_TEXT_MUTED,
                                    "Dica: pressione START a qualquer momento para salvar  ·  Circulo cancela");
        ui_font_draw_centered_box_z(mx + 20.0f, my + 362.0f, mw - 40.0f, 18.0f, Z_MODAL_TEXT, 11, COL_TEXT_MUTED,
                                    "Use Quadrado na linha dos Ajustes para ligar/desligar o SMB (zero custo desligado)");
    }

    /* Modal Seletor de Perfil SENTRYweb */
    if (g_prof_modal_open && !g_osk_open) {
        renderer_draw_rect_z(0.0f, 0.0f, 848.0f, 512.0f, Z_MODAL_SCRIM, 0x000000C8U);
        float mx = 164.0f, my = 86.0f, mw = 520.0f, mh = 340.0f;
        ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG + 1.0f, 0x00E5FF30U);
        ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, COL_OLED_CARD);
        ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

        ui_font_draw_centered_box_z(mx, my + 14.0f, mw, 26.0f, Z_MODAL_TEXT, 17, COL_CYAN_ACCENT,
                                    tr(STR_PROF_MODAL_TITLE));

        int vis_u = (g_prof_count < 6) ? g_prof_count : 6;
        int top_u = 0;
        if (g_prof_sel >= vis_u) top_u = g_prof_sel - vis_u + 1;
        for (int u = 0; u < vis_u; ++u) {
            int ui = top_u + u;
            const SentrySwUser *pu = &g_prof_users[ui];
            float ry = my + 52.0f + ((float)u * 40.0f);
            int sel = (ui == g_prof_sel);
            int is_cur = (strcmp(pu->id, g_store.settings.sentryweb_user_id) == 0);

            ui_gfx_draw_rounded_rect_z(mx + 22.0f, ry, mw - 44.0f, 34.0f, 9.0f, Z_MODAL_BORDER,
                                       sel ? 0x00E5FF28U : COL_OLED_SURFACE);
            ui_gfx_draw_rounded_outline_z(mx + 22.0f, ry, mw - 44.0f, 34.0f, 9.0f, Z_MODAL_TEXT + 0.5f,
                                          sel ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);

            char ulabel[128];
            snprintf(ulabel, sizeof(ulabel), "%s%s%s%s",
                     pu->name[0] ? pu->name : pu->id,
                     pu->is_admin ? "  [ADMIN]" : "",
                     pu->has_pin  ? "  [PIN]"   : "",
                     is_cur       ? "  [ATIVO]" : "");
            ui_font_draw_fit_vcentered_z(mx + 36.0f, ry, mw - 72.0f, 34.0f, Z_MODAL_TEXT, 14,
                                         sel ? COL_CYAN_ACCENT : (is_cur ? COL_STATUS_DONE : COL_TEXT_PRIMARY), ulabel);
        }

        ui_font_draw_centered_box_z(mx + 20.0f, my + mh - 32.0f, mw - 40.0f, 20.0f, Z_MODAL_TEXT, 12,
                                    COL_TEXT_SECONDARY, "Cima/Baixo: Escolher  ·  X: Selecionar  ·  Circulo: Fechar");
    }

    /* Teclado Virtual QWERTY Flutuante (para Share, Subpasta, Usuario e Senha) */
    if (g_osk_open) {
        renderer_draw_rect_z(0.0f, 0.0f, 848.0f, 512.0f, Z_MODAL_SCRIM, 0x000000D8U);
        float mx = 94.0f, my = 66.0f, mw = 660.0f, mh = 376.0f;
        ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG + 1.0f, 0x00E5FF38U);
        ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, COL_OLED_CARD);
        ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

        char otitle[96];
        snprintf(otitle, sizeof(otitle), "%s  (%s)", g_osk_title, g_osk_shift ? "MAIUSCULAS / SIMBOLOS" : "minusculas");
        ui_font_draw_centered_box_z(mx, my + 12.0f, mw, 24.0f, Z_MODAL_TEXT, 15, COL_CYAN_ACCENT, otitle);

        /* Caixa de texto digitado */
        ui_gfx_draw_rounded_rect_z(mx + 24.0f, my + 44.0f, mw - 48.0f, 40.0f, 10.0f, Z_MODAL_BORDER, COL_OLED_SURFACE);
        ui_gfx_draw_rounded_outline_z(mx + 24.0f, my + 44.0f, mw - 48.0f, 40.0f, 10.0f, Z_MODAL_TEXT + 0.5f, COL_CYAN_ACCENT);
        char preview[140];
        if (g_osk_is_pass) {
            size_t l = strlen(g_osk_buf);
            if (l > 40U) l = 40U;
            memset(preview, '*', l);
            preview[l] = '_';
            preview[l + 1U] = '\0';
        } else {
            snprintf(preview, sizeof(preview), "%s_", g_osk_buf);
        }
        ui_font_draw_fit_vcentered_z(mx + 36.0f, my + 44.0f, mw - 72.0f, 40.0f, Z_MODAL_TEXT, 16, COL_TEXT_PRIMARY, preview);

        /* Grade 4x10 de teclas QWERTY */
        const char **rows = g_osk_shift ? g_osk_rows_hi : g_osk_rows_lo;
        float kw = 56.0f, kh = 46.0f, kgx = 6.0f, kgy = 8.0f;
        float kx0 = mx + 23.0f, ky0 = my + 100.0f;
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 10; ++c) {
                float kx = kx0 + ((float)c * (kw + kgx));
                float ky = ky0 + ((float)r * (kh + kgy));
                int sel = (r == g_osk_row && c == g_osk_col);
                ui_gfx_draw_rounded_rect_z(kx, ky, kw, kh, 9.0f, Z_MODAL_BORDER,
                                           sel ? COL_CYAN_ACCENT : COL_OLED_SURFACE);
                ui_gfx_draw_rounded_outline_z(kx, ky, kw, kh, 9.0f, Z_MODAL_TEXT + 0.5f,
                                              sel ? COL_TEXT_PRIMARY : COL_OLED_BORDER_LIGHT);
                char chs[2] = { rows[r][c], '\0' };
                ui_font_draw_centered_box_z(kx, ky, kw, kh, Z_MODAL_TEXT, 17,
                                            sel ? COL_OLED_BLACK : COL_TEXT_PRIMARY, chs);
            }
        }

        ui_font_draw_centered_box_z(mx + 16.0f, my + 322.0f, mw - 32.0f, 20.0f, Z_MODAL_TEXT, 12, COL_TEXT_SECONDARY,
                                    "X: Inserir   ·   Quadrado: Apagar   ·   Triangulo: Shift   ·   R1: Espaco   ·   L1: Limpar");
        ui_font_draw_centered_box_z(mx + 16.0f, my + 346.0f, mw - 32.0f, 20.0f, Z_MODAL_TEXT, 12, COL_CYAN_ACCENT,
                                    "START: Confirmar texto   ·   Circulo: Cancelar");
    }

    const FooterHint hints[] = {
        { 1, PS_BTN_CROSS,  NULL,    tr(STR_FT_CONFIG_RUN) },
        { 1, PS_BTN_SQUARE, NULL,    tr(STR_FT_TOGGLE_NET) },
        { 0, PS_BTN_CROSS,  "L1/R1", tr(STR_FT_SWITCH_TAB) }
    };
    draw_ps_footer(hints, 3);
}

/* ============================================================================
 * Barra Interativa Completa do Menu de Leitura (START no Leitor)
 * ============================================================================ */
static void draw_reader_hud_and_bar(const RendererStatus *rs) {
    if (!g_rd_hud_open) return;

    const char *mnames[4] = {
        tr(STR_MODE_WESTERN), tr(STR_MODE_MANGA), tr(STR_MODE_DOUBLE), tr(STR_MODE_WEBTOON)
    };

    /* 1. Barra Superior OLED Arredondada (Titulo + Info VRAM/Zoom) */
    ui_gfx_draw_rounded_rect_z(14.0f, 10.0f, 820.0f, 44.0f, 14.0f, Z_MODAL_BG, 0x0A0C12EEU);
    ui_gfx_draw_rounded_outline_z(14.0f, 10.0f, 820.0f, 44.0f, 14.0f, Z_MODAL_BORDER, COL_OLED_BORDER_LIGHT);
    ui_gfx_draw_icon_z(UI_ICON_BOOK, 28.0f, 23.0f, 18.0f, Z_MODAL_TEXT, COL_CYAN_ACCENT);
    ui_font_draw_fit_vcentered_z(54.0f, 10.0f, 520.0f, 44.0f, Z_MODAL_TEXT, 15, COL_TEXT_PRIMARY, g_rd_title);

    char stat[96];
    snprintf(stat, sizeof(stat), "Zoom %.2fx  ·  VRAM %.1f MB",
             rs->zoom, (double)rs->vram_used_bytes / (1024.0 * 1024.0));
    ui_font_draw_centered_box_z(590.0f, 10.0f, 230.0f, 44.0f, Z_MODAL_TEXT, 12, COL_CYAN_ACCENT, stat);

    /* 2. Gaveta Lateral de Sumario de Capitulos (quando aberta pelo botao Sumario) */
    if (g_rd_drawer_open && g_rd_series >= 0 && g_rd_series < g_store.series_count) {
        const SentrySeries *s = &g_store.series[g_rd_series];
        ui_gfx_draw_soft_glow_z(536.0f, 62.0f, 298.0f, 306.0f, 12.0f, Z_MODAL_BG + 1.0f, 0x00E5FF2AU);
        ui_gfx_draw_rounded_rect_z(536.0f, 62.0f, 298.0f, 306.0f, 14.0f, Z_MODAL_BG, 0x0D1017F6U);
        ui_gfx_draw_rounded_outline_z(536.0f, 62.0f, 298.0f, 306.0f, 14.0f, Z_MODAL_BORDER,
                                      (g_rd_menu_focus == 1) ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT);
        ui_font_draw_vcentered_z(552.0f, 68.0f, 24.0f, Z_MODAL_TEXT, 13, COL_CYAN_ACCENT, tr(STR_RD_TOC_TITLE));

        int top = g_rd_drawer_sel - 4;
        if (top < 0) top = 0;
        int end = top + 9;
        if (end > s->chapter_count) end = s->chapter_count;

        for (int i = top; i < end; ++i) {
            const SentryChapter *ch = &s->chapters[i];
            float ry = 96.0f + ((float)(i - top) * 29.0f);
            int sel = (g_rd_menu_focus == 1 && i == g_rd_drawer_sel);
            ui_gfx_draw_rounded_rect_z(546.0f, ry, 278.0f, 25.0f, 8.0f, Z_MODAL_BORDER,
                                       sel ? COL_OLED_CARD_ELEVATED : COL_OLED_SURFACE);
            if (sel) ui_gfx_draw_rounded_outline_z(546.0f, ry, 278.0f, 25.0f, 8.0f, Z_MODAL_TEXT + 0.5f, COL_CYAN_ACCENT);

            ui_font_draw_fit_vcentered_z(556.0f, ry, 232.0f, 25.0f, Z_MODAL_TEXT, 12,
                                         (i == g_rd_chapter) ? COL_CYAN_ACCENT : COL_TEXT_PRIMARY, ch->title);
            if (ch->is_finished) {
                ui_gfx_draw_icon_z(UI_ICON_CHECK, 798.0f, ry + 5.0f, 14.0f, Z_MODAL_TEXT, COL_STATUS_DONE);
            }
        }
    }

    /* 2B. Janela Flutuante de Playlist MP3 (aberta pelo botao Musica na Barra de Leitura) */
    if (g_rd_music_open) {
        const float mx = 114.0f, my = 64.0f, mw = 620.0f, mh = 332.0f;
        ui_gfx_draw_soft_glow_z(mx, my, mw, mh, 14.0f, Z_MODAL_BG + 1.0f, 0x00E5FF32U);
        ui_gfx_draw_rounded_rect_z(mx, my, mw, mh, 16.0f, Z_MODAL_BG, 0x0B0E16F8U);
        ui_gfx_draw_rounded_outline_z(mx, my, mw, mh, 16.0f, Z_MODAL_BORDER, COL_CYAN_ACCENT);

        ui_gfx_draw_icon_z(UI_ICON_PLAY, mx + 18.0f, my + 16.0f, 18.0f, Z_MODAL_TEXT, COL_CYAN_ACCENT);
        ui_font_draw_vcentered_z(mx + 44.0f, my + 12.0f, 26.0f, Z_MODAL_TEXT, 16, COL_TEXT_PRIMARY,
                                 tr(STR_RD_MUSIC_TITLE));

        char st_pill[48];
        snprintf(st_pill, sizeof(st_pill), "%s  ·  Vol %d%%",
                 g_store.settings.music_enabled ? "ON" : "OFF",
                 g_store.settings.music_volume);
        uint32_t pill_bg  = g_store.settings.music_enabled ? 0x00E5FF2AU : COL_OLED_CARD_ELEVATED;
        uint32_t pill_brd = g_store.settings.music_enabled ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT;
        uint32_t pill_fg  = g_store.settings.music_enabled ? COL_CYAN_ACCENT : COL_TEXT_SECONDARY;
        ui_gfx_draw_pill_z(mx + mw - 172.0f, my + 12.0f, 154.0f, 26.0f, Z_MODAL_BORDER, pill_bg, pill_brd);
        ui_font_draw_centered_box_z(mx + mw - 172.0f, my + 12.0f, 154.0f, 26.0f, Z_MODAL_TEXT, 12, pill_fg, st_pill);

        int tcount = sentry_audio_get_track_count();
        int cur_idx = sentry_audio_get_current_index();
        if (tcount <= 0) {
            ui_font_draw_centered_box_z(mx + 24.0f, my + 122.0f, mw - 48.0f, 26.0f, Z_MODAL_TEXT, 15,
                                        COL_TEXT_PRIMARY, tr(STR_RD_MUSIC_EMPTY1));
            ui_font_draw_centered_box_z(mx + 24.0f, my + 154.0f, mw - 48.0f, 22.0f, Z_MODAL_TEXT, 12,
                                        COL_TEXT_SECONDARY, tr(STR_RD_MUSIC_EMPTY2));
        } else {
            const int vis = 7;
            if (g_rd_music_sel >= tcount) g_rd_music_sel = tcount - 1;
            if (g_rd_music_sel < 0) g_rd_music_sel = 0;
            if (g_rd_music_sel < g_rd_music_top) g_rd_music_top = g_rd_music_sel;
            if (g_rd_music_sel >= g_rd_music_top + vis) g_rd_music_top = g_rd_music_sel - vis + 1;
            int end = g_rd_music_top + vis;
            if (end > tcount) end = tcount;

            for (int i = g_rd_music_top; i < end; ++i) {
                float ry = my + 50.0f + ((float)(i - g_rd_music_top) * 34.0f);
                int sel = (i == g_rd_music_sel);
                int playing = (g_store.settings.music_enabled && i == cur_idx);
                ui_gfx_draw_rounded_rect_z(mx + 16.0f, ry, mw - 32.0f, 30.0f, 8.0f, Z_MODAL_BORDER,
                                           sel ? COL_OLED_CARD_ELEVATED : COL_OLED_SURFACE);
                if (sel) {
                    ui_gfx_draw_rounded_outline_z(mx + 16.0f, ry, mw - 32.0f, 30.0f, 8.0f,
                                                  Z_MODAL_TEXT + 0.5f, COL_CYAN_ACCENT);
                }

                char tname[160];
                sentry_audio_get_track_title(i, tname, sizeof(tname));
                if (playing) {
                    ui_gfx_draw_icon_z(UI_ICON_PLAY, mx + 26.0f, ry + 7.0f, 15.0f, Z_MODAL_TEXT, COL_STATUS_DONE);
                } else {
                    char idx_s[12];
                    snprintf(idx_s, sizeof(idx_s), "%02d", i + 1);
                    ui_font_draw_centered_box_z(mx + 22.0f, ry, 24.0f, 30.0f, Z_MODAL_TEXT, 11,
                                                COL_TEXT_SECONDARY, idx_s);
                }
                ui_font_draw_fit_vcentered_z(mx + 52.0f, ry, mw - 140.0f, 30.0f, Z_MODAL_TEXT, 13,
                                             playing ? COL_STATUS_DONE : (sel ? COL_CYAN_ACCENT : COL_TEXT_PRIMARY),
                                             tname);
                if (playing) {
                    ui_font_draw_centered_box_z(mx + mw - 86.0f, ry, 64.0f, 30.0f, Z_MODAL_TEXT, 11,
                                                COL_STATUS_DONE, tr(STR_RD_PLAYING));
                }
            }
        }

        ui_font_draw_centered_box_z(mx + 16.0f, my + mh - 32.0f, mw - 32.0f, 22.0f, Z_MODAL_TEXT, 12,
                                    COL_TEXT_SECONDARY, tr(STR_RD_MUSIC_LEGEND));
    }

    /* 3. BARRA INFERIOR DO MENU DE LEITURA (Seekbar de Paginas + 5 Acoes Interativas!) */
    const float by = 374.0f, bh = 94.0f;
    ui_gfx_draw_soft_glow_z(14.0f, by, 820.0f, bh, 10.0f, Z_MODAL_BG + 1.0f, 0x00E5FF24U);
    ui_gfx_draw_rounded_rect_z(14.0f, by, 820.0f, bh, 16.0f, Z_MODAL_BG, 0x0B0E15F4U);
    ui_gfx_draw_rounded_outline_z(14.0f, by, 820.0f, bh, 16.0f, Z_MODAL_BORDER, COL_OLED_BORDER_LIGHT);

    /* Linha 1 da Barra: Seekbar de Pagina (L1 / R1 pula paginas!) */
    char pgl[32];
    snprintf(pgl, sizeof(pgl), "%s %u / %u", tr(STR_PAGE_SHORT), rs->current_page + 1U, rs->total_pages);
    ui_font_draw_vcentered_z(30.0f, by + 8.0f, 24.0f, Z_MODAL_TEXT, 13, COL_TEXT_PRIMARY, pgl);

    float bar_x = 128.0f, bar_w = 594.0f, bar_y = by + 16.0f;
    float prog = (rs->total_pages > 1U) ? ((float)rs->current_page / (float)(rs->total_pages - 1U)) : 1.0f;
    ui_gfx_draw_pill_z(bar_x, bar_y, bar_w, 8.0f, Z_MODAL_BORDER, COL_PROGRESS_TRACK, 0x00000000U);
    if (prog > 0.01f) {
        float fill_w = bar_w * prog;
        if (fill_w < 10.0f) fill_w = 10.0f;
        ui_gfx_draw_pill_z(bar_x, bar_y, fill_w, 8.0f, Z_MODAL_TEXT + 0.5f, COL_CYAN_ACCENT, 0x00000000U);
    }
    /* Bolinha indicadora da pagina atual */
    float knob_x = bar_x + (bar_w * prog) - 7.0f;
    ui_gfx_draw_pill_z(knob_x, bar_y - 3.0f, 14.0f, 14.0f, Z_MODAL_TEXT, COL_TEXT_PRIMARY, COL_CYAN_ACCENT);

    ui_font_draw_centered_box_z(732.0f, by + 8.0f, 88.0f, 24.0f, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, tr(STR_RD_PAGE_STEP));

    /* Linha 2 da Barra: 6 Botoes Interativos (Modo, Fit, Lido, Sumario, Musica, Girar) */
    int ch_done = (g_rd_series >= 0 && g_rd_chapter >= 0 &&
                   g_store.series[g_rd_series].chapters &&
                   g_store.series[g_rd_series].chapters[g_rd_chapter].is_finished);

    char btxt[6][32];
    snprintf(btxt[0], sizeof(btxt[0]), "%s: %s", tr(STR_RD_MODE_PREFIX), mnames[rs->read_mode % 4]);
    snprintf(btxt[1], sizeof(btxt[1]), "%s", (rs->fit_mode == FIT_MODE_WIDTH) ? tr(STR_RD_FIT_WIDTH) : tr(STR_RD_FIT_HEIGHT));
    snprintf(btxt[2], sizeof(btxt[2]), "%s", ch_done ? tr(STR_RD_CH_DONE) : tr(STR_RD_MARK_DONE));
    snprintf(btxt[3], sizeof(btxt[3]), "%s", g_rd_drawer_open ? tr(STR_RD_TOC_CLOSE) : tr(STR_RD_TOC_OPEN));
    snprintf(btxt[4], sizeof(btxt[4]), "%s", g_store.settings.music_enabled ? tr(STR_RD_MUSIC_ON) : tr(STR_RD_MUSIC));
    snprintf(btxt[5], sizeof(btxt[5]), "Girar: %d", rs->rotation);

    static const UiIconId bicons[6] = {
        UI_ICON_BOOK, UI_ICON_EYE, UI_ICON_CHECK, UI_ICON_SORT, UI_ICON_PLAY, UI_ICON_SUN
    };

    float bx = 24.0f, bw = 127.0f, bh_btn = 36.0f, by_btn = by + 46.0f, bgap = 7.0f;
    for (int i = 0; i < 6; ++i) {
        int sel = (g_rd_menu_focus == 0 && !g_rd_music_open && g_rd_bar_btn == i);
        int is_green = (i == 2 && ch_done);
        int is_music_on = (i == 4 && g_store.settings.music_enabled);
        int is_rot_on = (i == 5 && rs->rotation != 0);
        uint32_t bg  = is_green ? COL_STATUS_DONE : (sel ? 0x00E5FF2AU : ((is_music_on || is_rot_on) ? 0x00E5FF1AU : COL_OLED_CARD_ELEVATED));
        uint32_t brd = sel ? COL_CYAN_ACCENT : (is_green ? COL_STATUS_DONE : ((is_music_on || is_rot_on) ? COL_CYAN_ACCENT : COL_OLED_BORDER_LIGHT));
        uint32_t fg  = is_green ? COL_OLED_BLACK : ((sel || is_music_on || is_rot_on) ? COL_CYAN_ACCENT : COL_TEXT_PRIMARY);

        if (sel) ui_gfx_draw_soft_glow_z(bx, by_btn, bw, bh_btn, 7.0f, Z_MODAL_BORDER + 0.5f, 0x00E5FF38U);
        ui_gfx_draw_pill_z(bx, by_btn, bw, bh_btn, Z_MODAL_BORDER, bg, brd);
        draw_icon_label_centered(bx, by_btn, bw, bh_btn, Z_MODAL_TEXT,
                                 bicons[i], 13.0f, 11, 4.0f, fg, fg, btxt[i]);
        bx += bw + bgap;
    }

    /* 4. Rodape de Atalhos do Controle (PS3 DualShock 3) no Leitor */
    {
        const FooterHint rhints[] = {
            { 1, PS_BTN_CROSS,    NULL,    tr(STR_CONFIRM) },
            { 1, PS_BTN_TRIANGLE, NULL,    "Girar" },
            { 1, PS_BTN_SQUARE,   NULL,    "Ajuste" },
            { 0, PS_BTN_CROSS,    "SEL",   tr(STR_RD_MODE_PREFIX) },
            { 0, PS_BTN_CROSS,    "L1/R1", tr(STR_PAGE_SHORT) },
            { 0, PS_BTN_CROSS,    "L2/R2", "Zoom" },
            { 0, PS_BTN_CROSS,    "L3/R3", "Reset" },
            { 1, PS_BTN_CIRCLE,   NULL,    tr(STR_CLOSE) }
        };
        const float fy = 474.0f, fh = 32.0f;
        const int rcount = 8;
        ui_gfx_draw_rounded_rect_z(14.0f, fy, 820.0f, fh, 12.0f, Z_MODAL_BG, 0x0B0F19F0U);
        ui_gfx_draw_rounded_outline_z(14.0f, fy, 820.0f, fh, 12.0f, Z_MODAL_BORDER, COL_OLED_BORDER_LIGHT);

        float total_w = 0.0f;
        for (int i = 0; i < rcount; ++i) {
            if (rhints[i].is_ps_btn) {
                total_w += 22.0f;
            } else {
                float kw = ui_font_measure_width(11, rhints[i].key_txt) + 12.0f;
                if (kw < 28.0f) kw = 28.0f;
                total_w += kw + 5.0f;
            }
            total_w += ui_font_measure_width(11, rhints[i].label);
            if (i + 1 < rcount) total_w += 16.0f;
        }
        float fx = 14.0f + ((820.0f - total_w) * 0.5f);
        if (fx < 24.0f) fx = 24.0f;
        for (int i = 0; i < rcount; ++i) {
            if (rhints[i].is_ps_btn) {
                ui_gfx_draw_ps_btn_z(rhints[i].ps_btn, fx, fy + 7.0f, 18.0f, Z_MODAL_TEXT);
                fx += 22.0f;
            } else {
                float kw = ui_font_measure_width(11, rhints[i].key_txt) + 12.0f;
                if (kw < 28.0f) kw = 28.0f;
                ui_gfx_draw_pill_z(fx, fy + 6.0f, kw, 20.0f, Z_MODAL_BORDER, COL_OLED_CARD_ELEVATED, COL_OLED_BORDER_LIGHT);
                ui_font_draw_centered_box_z(fx, fy + 6.0f, kw, 20.0f, Z_MODAL_TEXT, 10, COL_CYAN_ACCENT, rhints[i].key_txt);
                fx += kw + 5.0f;
            }
            ui_font_draw_vcentered_z(fx, fy, fh, Z_MODAL_TEXT, 11, COL_TEXT_SECONDARY, rhints[i].label);
            fx += ui_font_measure_width(11, rhints[i].label) + 16.0f;
        }
    }
}

/* ============================================================================
 * Log de Diagnostico de Boot (USRDIR/sentry_boot.log) + Splash Imediato OLED
 * ============================================================================ */
static void boot_log_step(const char *msg, int reset_file) {
    s32 fd = -1;
    s32 flags = SYS_O_WRONLY | SYS_O_CREAT | (reset_file ? SYS_O_TRUNC : SYS_O_APPEND);
    if (sysLv2FsOpen("/dev_hdd0/game/SNTR00001/USRDIR/sentry_boot.log", flags, &fd, 0666, NULL, 0) == 0) {
        u64 w = 0ULL;
        sysLv2FsWrite(fd, msg, (u64)strlen(msg), &w);
        sysLv2FsWrite(fd, "\n", 1ULL, &w);
        sysLv2FsClose(fd);
    }
}

static void draw_boot_splash(const char *status_msg) {
    renderer_begin_frame(SENTRY_CLEAR_OLED_BLACK);
    ui_gfx_draw_oled_ambient_bg(0.0f);
    ui_gfx_draw_rounded_rect_z(244.0f, 176.0f, 360.0f, 152.0f, 18.0f, Z_CARD, COL_OLED_CARD);
    ui_gfx_draw_rounded_outline_z(244.0f, 176.0f, 360.0f, 152.0f, 18.0f, Z_CARD_BORDER, COL_CYAN_ACCENT);
    ui_gfx_draw_icon_z(UI_ICON_SHIELD, 404.0f, 196.0f, 40.0f, Z_TEXT, COL_CYAN_ACCENT);
    ui_font_draw_centered_box_z(254.0f, 244.0f, 340.0f, 26.0f, Z_TEXT, 22, COL_TEXT_PRIMARY,
                                "SENTRYps3 " SENTRY_VERSION_STR);
    ui_font_draw_centered_box_z(254.0f, 280.0f, 340.0f, 22.0f, Z_TEXT, 13, COL_TEXT_SECONDARY,
                                status_msg ? status_msg : "Iniciando...");
    renderer_end_frame();
}

/* ============================================================================
 * Loop Principal 60 FPS
 * ============================================================================ */
int main(int argc, const char *argv[]) {
    (void)argc; (void)argv;

    boot_log_step("1:main_start " SENTRY_VERSION_STR, 1);
    ioPadInit(7);
    boot_log_step("2:pad_ok", 0);

    if (renderer_init() != 0) {
        boot_log_step("ERR:renderer_init_failed", 0);
        ioPadEnd();
        return -1;
    }
    boot_log_step("3:renderer_ok", 0);
    sysUtilRegisterCallback(1, sysutil_cb, NULL);

    cbz_spu_init();
    {
        char spu_msg[64];
        snprintf(spu_msg, sizeof(spu_msg), "3b:spu_jpg=%d_png=%d",
                 cbz_spu_is_jpg_ready(), cbz_spu_is_png_ready());
        boot_log_step(spu_msg, 0);
    }

    int net_rc = sentry_net_init();
    boot_log_step(net_rc == 0 ? "3c:net_ok" : "3c:net_fail", 0);

    sentry_audio_init();

    int f_rc = ui_font_init();
    boot_log_step(f_rc == 0 ? "4:font_ok" : "4:font_fail", 0);
    int g_rc = ui_gfx_init();
    boot_log_step(g_rc == 0 ? "5:gfx_ok" : "5:gfx_fail", 0);

    /* Exibe splash OLED imediatamente antes de ler JSON/varrer pastas (evita tela preta!) */
    draw_boot_splash("Carregando configuracoes e biblioteca...");
    boot_log_step("6:splash_drawn", 0);

    sentry_store_init(&g_store);
    ui_font_set_language(g_store.settings.language);
    if (g_store.settings.music_dir[0] != '\0') {
        sentry_audio_set_custom_dir(g_store.settings.music_dir);
    }
    sentry_audio_set_volume(g_store.settings.music_volume);
    sentry_audio_set_enabled(g_store.settings.music_enabled);
    cbz_set_auto_crop(g_store.settings.auto_crop_enabled);
    cbz_set_dxt1_compress(g_store.settings.spu_dxt1_enabled);
    boot_log_step("7:store_init_ok", 0);

    sentry_store_scan_library(&g_store);
    boot_log_step("8:scan_ok", 0);

    rebuild_shelf_list();
    rebuild_history();
    explore_load_root();
    boot_log_step("9:loop_enter", 0);

    int logged_frame1 = 0;
    InputState in;
    memset(&in, 0, sizeof(in));
    double prev_t = now_seconds();

    while (g_running) {
        sysUtilCheckCallback();
        if (!logged_frame1) {
            boot_log_step(tiny3d_MenuActive() ? "10:frame1_menu_active" : "10:frame1_ok", 0);
            logged_frame1 = 1;
        }

        double now = now_seconds();
        float dt = (float)(now - prev_t);
        prev_t = now;
        if (dt <= 0.0f || dt > 0.1f) dt = 1.0f / 60.0f;

        if (tiny3d_MenuActive()) {
            renderer_begin_frame(SENTRY_CLEAR_OLED_BLACK);
            renderer_end_frame();
            continue;
        }

        g_anim_time += dt;
        int cur_mkey = ((int)g_screen << 20) | ((int)g_tab << 16) |
                       (g_qmenu_open ? (0x8000 | g_qmenu_series) :
                        (g_screen == SCR_DETAIL ? (0x4000 | (g_det_focus << 12) | g_det_chap_sel) :
                         (g_in_continue ? (0x2000 | g_cont_sel) : g_shelf_sel)));
        if (cur_mkey != g_marquee_key) {
            g_marquee_key  = cur_mkey;
            g_marquee_time = 0.0f;
        } else {
            g_marquee_time += dt;
        }

        /* Auto-slide suave do carrossel "Em Andamento" quando ha mais de 3 obras e o foco esta na estante */
        if (g_screen == SCR_MAIN && g_tab == TAB_SHELF && !g_in_continue && !g_qmenu_open) {
            int cids[16];
            int ccnt = find_continue_list(cids, 16);
            if (ccnt > 3) {
                g_cont_auto_t += dt;
                if (g_cont_auto_t >= 4.5f) {
                    g_cont_auto_t = 0.0f;
                    g_cont_sel = (g_cont_sel + 1) % ccnt;
                }
            } else {
                g_cont_auto_t = 0.0f;
            }
        } else {
            g_cont_auto_t = 0.0f;
        }
        if (g_toast_timer > 0.0f) {
            g_toast_timer -= dt;
            if (g_toast_timer <= 0.0f) g_toast[0] = '\0';
        }

        float smooth = 1.0f - expf(-14.0f * dt);
        g_anim_tab_x  = lerpf(g_anim_tab_x,  204.0f + ((float)g_tab * 120.0f), smooth);
        g_anim_pill_x = lerpf(g_anim_pill_x, 52.0f  + ((float)g_pill * 104.0f), smooth);
        g_qmenu_anim  = lerpf(g_qmenu_anim,  g_qmenu_open ? 1.0f : 0.0f, 1.0f - expf(-16.0f * dt));

        int start_idx = g_shelf_row0 * SHELF_COLS;
        for (int slot = 0; slot < SHELF_COLS * SHELF_VISIBLE_ROWS; ++slot) {
            int focused = (g_screen == SCR_MAIN && g_tab == TAB_SHELF && !g_in_continue &&
                           !g_qmenu_open && (start_idx + slot) == g_shelf_sel);
            g_card_hover[slot] = lerpf(g_card_hover[slot], focused ? 1.0f : 0.0f, smooth);
        }

        sentry_haptic_update(dt);
        sentry_update_popup(&g_store, dt);
        poll_input(&in, dt);

        if (((in.held & P_START) && (in.held & P_SELECT)) &&
            ((in.pressed & P_START) || (in.pressed & P_SELECT))) {
            g_exit_modal_open = 1;
            g_exit_btn = 0;
        }

        if (g_exit_modal_open) {
            if (in.pressed & P_CIRCLE) {
                g_exit_modal_open = 0;
            } else if (in.pressed & (P_LEFT | P_RIGHT)) {
                g_exit_btn = !g_exit_btn;
            } else if (in.pressed & P_CROSS) {
                if (g_exit_btn == 1) {
                    if (g_screen == SCR_READER) close_reader_and_save();
                    g_running = 0;
                    break;
                } else {
                    g_exit_modal_open = 0;
                }
            }
            in.pressed = 0U;
        }

        if (g_screen != SCR_READER) {
            sentry_cover_process_one_pending(&g_store);
        }

        if (g_screen == SCR_MAIN) {
            if (g_qmenu_open) {
                if (in.pressed & P_CIRCLE) g_qmenu_open = 0;
                else if (in.pressed & (P_UP | P_DOWN)) g_qmenu_btn = (g_qmenu_btn == 0) ? 1 : 0;
                else if ((in.pressed & P_LEFT) && g_qmenu_btn >= 1) g_qmenu_btn = (g_qmenu_btn == 1) ? 4 : (g_qmenu_btn - 1);
                else if ((in.pressed & P_RIGHT) && g_qmenu_btn >= 1) g_qmenu_btn = (g_qmenu_btn == 4) ? 1 : (g_qmenu_btn + 1);
                else if (in.pressed & P_SQUARE) {
                    int si = g_qmenu_series;
                    sentry_series_toggle_hidden(&g_store, si);
                    show_toast(g_store.series[si].is_hidden ? tr(STR_TOAST_HIDDEN) : tr(STR_TOAST_UNHIDDEN));
                    rebuild_shelf_list();
                    rebuild_history();
                    if (!g_store.settings.show_hidden_enabled && g_store.series[si].is_hidden) {
                        g_qmenu_open = 0;
                    }
                }
                else if (in.pressed & P_CROSS) {
                    int si = g_qmenu_series;
                    if (g_qmenu_btn == 0) {
                        g_qmenu_open = 0;
                        int ch = sentry_series_get_resume_chapter(&g_store.series[si]);
                        open_chapter_in_reader(si, ch, NULL, NULL, SCR_MAIN);
                    } else if (g_qmenu_btn == 1) {
                        sentry_series_set_status(&g_store, si, STATUS_PLAN);
                        show_toast("Status: Vou Ler");
                        rebuild_shelf_list();
                    } else if (g_qmenu_btn == 2) {
                        sentry_series_set_status(&g_store, si, STATUS_READING);
                        show_toast("Status: Lendo");
                        rebuild_shelf_list();
                    } else if (g_qmenu_btn == 3) {
                        int m = sentry_series_toggle_done(&g_store, si);
                        show_toast(m ? "Obra marcada 100% como Lida!" : "Obra desmarcada");
                        rebuild_shelf_list();
                    } else if (g_qmenu_btn == 4) {
                        sentry_series_toggle_favorite(&g_store, si);
                        show_toast(g_store.series[si].is_favorite ? "Adicionada aos Favoritos" : "Removida dos Favoritos");
                        rebuild_shelf_list();
                    }
                }
            } else {
                if (!g_sw_modal_open && !g_smb_modal_open && (in.pressed & P_L1)) {
                    g_tab = (MainTab)(((int)g_tab + TAB_COUNT - 1) % TAB_COUNT);
                    if (g_tab == TAB_HISTORY) rebuild_history();
                } else if (!g_sw_modal_open && !g_smb_modal_open && (in.pressed & P_R1)) {
                    g_tab = (MainTab)(((int)g_tab + 1) % TAB_COUNT);
                    if (g_tab == TAB_HISTORY) rebuild_history();
                }

                if (g_tab == TAB_SHELF) {
                    int cont_idx = find_continue_series();
                    if (in.pressed & P_L2) {
                        g_pill = (ShelfPill)(((int)g_pill + PILL_COUNT - 1) % PILL_COUNT);
                        g_in_continue = 0;
                        rebuild_shelf_list();
                    } else if (in.pressed & P_R2) {
                        g_pill = (ShelfPill)(((int)g_pill + 1) % PILL_COUNT);
                        g_in_continue = 0;
                        rebuild_shelf_list();
                    } else if (in.pressed & P_SQUARE) {
                        g_fmt_filter = (g_fmt_filter == -1) ? FMT_CBZ
                                     : (g_fmt_filter == FMT_CBZ) ? FMT_IMG
                                     : (g_fmt_filter == FMT_IMG) ? FMT_EPUB
                                     : (g_fmt_filter == FMT_EPUB) ? FMT_MOBI
                                     : (g_fmt_filter == FMT_MOBI) ? FMT_SENT
                                     : -1;
                        rebuild_shelf_list();
                    } else if (in.pressed & P_SELECT) {
                        g_store.settings.pill_sort[g_pill] =
                            (g_store.settings.pill_sort[g_pill] == SORT_BY_NAME) ? SORT_BY_DATE : SORT_BY_NAME;
                        sentry_store_save_json(&g_store);
                        rebuild_shelf_list();
                    } else if ((in.pressed & P_START) && cont_idx >= 0) {
                        int ch = sentry_series_get_resume_chapter(&g_store.series[cont_idx]);
                        open_chapter_in_reader(cont_idx, ch, NULL, NULL, SCR_MAIN);
                    } else if (g_in_continue && cont_idx >= 0) {
                        int cids[16];
                        int ccnt = find_continue_list(cids, 16);
                        if (in.pressed & P_LEFT) {
                            if (ccnt > 1) g_cont_sel = (g_cont_sel + ccnt - 1) % ccnt;
                        } else if (in.pressed & P_RIGHT) {
                            if (ccnt > 1) g_cont_sel = (g_cont_sel + 1) % ccnt;
                        } else if (in.pressed & P_DOWN) {
                            g_in_continue = 0;
                        } else if (in.pressed & P_SQUARE) {
                    int si = g_qmenu_series;
                    sentry_series_toggle_hidden(&g_store, si);
                    show_toast(g_store.series[si].is_hidden ? tr(STR_TOAST_HIDDEN) : tr(STR_TOAST_UNHIDDEN));
                    rebuild_shelf_list();
                    rebuild_history();
                    if (!g_store.settings.show_hidden_enabled && g_store.series[si].is_hidden) {
                        g_qmenu_open = 0;
                    }
                } else if (in.pressed & P_CROSS) {
                            int target_s = (ccnt > 0 && g_cont_sel < ccnt) ? cids[g_cont_sel] : cont_idx;
                            int ch = sentry_series_get_resume_chapter(&g_store.series[target_s]);
                            open_chapter_in_reader(target_s, ch, NULL, NULL, SCR_MAIN);
                        } else if (in.pressed & P_TRIANGLE) {
                            int target_s = (ccnt > 0 && g_cont_sel < ccnt) ? cids[g_cont_sel] : cont_idx;
                            g_qmenu_series = target_s;
                            g_qmenu_btn    = 0;
                            g_qmenu_open   = 1;
                        }
                    } else if (g_shelf_count > 0) {
                        if (in.pressed & P_LEFT)  { if (g_shelf_sel > 0) g_shelf_sel--; }
                        if (in.pressed & P_RIGHT) { if (g_shelf_sel + 1 < g_shelf_count) g_shelf_sel++; }
                        if (in.pressed & P_UP) {
                            if (g_shelf_sel >= SHELF_COLS) g_shelf_sel -= SHELF_COLS;
                            else if (cont_idx >= 0) g_in_continue = 1;
                        }
                        if (in.pressed & P_DOWN) {
                            if (g_shelf_sel + SHELF_COLS < g_shelf_count) g_shelf_sel += SHELF_COLS;
                            else g_shelf_sel = g_shelf_count - 1;
                        }

                        int cur_row = g_shelf_sel / SHELF_COLS;
                        if (cur_row < g_shelf_row0) g_shelf_row0 = cur_row;
                        if (cur_row >= g_shelf_row0 + SHELF_VISIBLE_ROWS) g_shelf_row0 = cur_row - SHELF_VISIBLE_ROWS + 1;

                        if (in.pressed & P_CROSS) {
                            g_det_series = g_shelf_list[g_shelf_sel];
                            if (g_store.series[g_det_series].is_remote &&
                                !g_store.series[g_det_series].remote_chapters_loaded) {
                                show_toast("Carregando capitulos do SENTRYweb...");
                                sentry_store_ensure_remote_chapters(&g_store, g_det_series);
                            }
                            if (!g_store.series[g_det_series].synopsis_tried) {
                                sentry_store_ensure_synopsis(&g_store, g_det_series);
                            }
                            g_det_focus      = 0;
                            g_det_action     = 0;
                            g_det_chap_sel   = sentry_series_get_resume_chapter(&g_store.series[g_det_series]);
                            g_det_chap_top   = 0;
                            g_syn_modal_open = 0;
                            g_syn_scroll     = 0;
                            g_syn_auto_t     = 0.0f;
                            g_syn_card_lines = 0;
                            g_screen         = SCR_DETAIL;
                            in.pressed       = 0U;
                        } else if (in.pressed & P_TRIANGLE) {
                            g_qmenu_series = g_shelf_list[g_shelf_sel];
                            g_qmenu_btn    = 0;
                            g_qmenu_open   = 1;
                        }
                    }
                } else if (g_tab == TAB_HISTORY) {
                    if (g_hist_count > 0) {
                        if (in.pressed & P_UP)   { if (g_hist_sel > 0) g_hist_sel--; }
                        if (in.pressed & P_DOWN) { if (g_hist_sel + 1 < g_hist_count) g_hist_sel++; }
                        if (g_hist_sel < g_hist_top) g_hist_top = g_hist_sel;
                        if (g_hist_sel >= g_hist_top + 11) g_hist_top = g_hist_sel - 10;
                        if (in.pressed & P_CROSS) {
                            open_chapter_in_reader(g_hist_rows[g_hist_sel].series_idx,
                                                   g_hist_rows[g_hist_sel].chapter_idx, NULL, NULL, SCR_MAIN);
                        }
                    }
                } else if (g_tab == TAB_CENTRAL) {
                    if (in.pressed & P_LEFT)  g_ach_sel = (g_ach_sel % 4 == 0) ? (g_ach_sel + 3) : (g_ach_sel - 1);
                    if (in.pressed & P_RIGHT) g_ach_sel = (g_ach_sel % 4 == 3) ? (g_ach_sel - 3) : (g_ach_sel + 1);
                    if (in.pressed & P_UP)    g_ach_sel = (g_ach_sel < 4) ? (g_ach_sel + 12) : (g_ach_sel - 4);
                    if (in.pressed & P_DOWN)  g_ach_sel = (g_ach_sel >= 12) ? (g_ach_sel - 12) : (g_ach_sel + 4);
                } else if (g_tab == TAB_EXPLORE) {
                    if (g_exp_count > 0) {
                        if (in.pressed & P_UP)   { if (g_exp_sel > 0) g_exp_sel--; }
                        if (in.pressed & P_DOWN) { if (g_exp_sel + 1 < g_exp_count) g_exp_sel++; }
                        if (g_exp_sel < g_exp_top) g_exp_top = g_exp_sel;
                        if (g_exp_sel >= g_exp_top + 11) g_exp_top = g_exp_sel - 10;
                    }
                    if (in.pressed & P_CIRCLE) {
                        if (!g_exp_at_root) explore_go_parent();
                        else {
                            g_exit_modal_open = 1;
                            g_exit_btn = 0;
                        }
                    }
                    else if (in.pressed & P_TRIANGLE) {
                        if (g_exp_at_root) explore_load_root();
                        else {
                            char tmp[SENTRY_PATH_MAX];
                            snprintf(tmp, sizeof(tmp), "%s", g_exp_dir);
                            explore_load_dir(tmp);
                        }
                    } else if ((in.pressed & P_START) && g_exp_count > 0 && g_exp_entries[g_exp_sel].is_dir) {
                        snprintf(g_store.settings.music_dir, sizeof(g_store.settings.music_dir),
                                 "%s", g_exp_entries[g_exp_sel].full_path);
                        g_store.settings.music_enabled = 1;
                        sentry_audio_set_custom_dir(g_store.settings.music_dir);
                        sentry_audio_set_enabled(1);
                        sentry_store_save_json(&g_store);
                        char mmsg[96];
                        snprintf(mmsg, sizeof(mmsg), "Pasta MP3 definida! (%d musicas)", sentry_audio_get_track_count());
                        show_toast(mmsg);
                    } else if ((in.pressed & P_SQUARE) && g_exp_count > 0 && g_exp_entries[g_exp_sel].is_dir) {
                        sentry_store_add_scan_dir(&g_store, g_exp_entries[g_exp_sel].full_path);
                        sentry_store_scan_library(&g_store);
                        rebuild_shelf_list();
                        show_toast("Pasta adicionada a Estante e escaneada!");
                    } else if ((in.pressed & P_CROSS) && g_exp_count > 0) {
                        const ExploreEntry *e = &g_exp_entries[g_exp_sel];
                        if (e->is_dir) {
                            char tgt[SENTRY_PATH_MAX];
                            snprintf(tgt, sizeof(tgt), "%s", e->full_path);
                            explore_load_dir(tgt);
                        } else {
                            open_chapter_in_reader(-1, -1, e->full_path, e->name, SCR_MAIN);
                        }
                    }
                } else if (g_tab == TAB_SETTINGS) {
                    if (g_sw_modal_open) {
                        if (in.pressed & P_CIRCLE) {
                            g_sw_modal_open = 0;
                        } else if (in.pressed & P_LEFT) {
                            g_sw_field = (g_sw_field + 5) % 6;
                        } else if (in.pressed & P_RIGHT) {
                            g_sw_field = (g_sw_field + 1) % 6;
                        } else if (g_sw_field < 5) {
                            int delta = 0;
                            if (in.pressed & P_UP)   delta = 1;
                            if (in.pressed & P_DOWN) delta = -1;
                            if (in.pressed & P_R1)   delta = 10;
                            if (in.pressed & P_L1)   delta = -10;
                            if (delta != 0) {
                                if (g_sw_field < 4) {
                                    int v = (int)g_store.settings.sentryweb_ip[g_sw_field] + delta;
                                    if (v < 0) v = 255;
                                    if (v > 255) v = 0;
                                    g_store.settings.sentryweb_ip[g_sw_field] = (uint8_t)v;
                                } else {
                                    int p = (int)g_store.settings.sentryweb_port + delta;
                                    if (p < 1) p = 65535;
                                    if (p > 65535) p = 1;
                                    g_store.settings.sentryweb_port = (uint16_t)p;
                                }
                            }
                            if (in.pressed & P_CROSS) {
                                g_store.settings.sentryweb_enabled = 1;
                                sentry_net_set_server(g_store.settings.sentryweb_ip, g_store.settings.sentryweb_port);
                                sentry_store_save_json(&g_store);
                                g_sw_modal_open = 0;
                                sentry_store_scan_library(&g_store);
                                rebuild_shelf_list();
                                int rcnt = 0;
                                for (int k = 0; k < g_store.series_count; ++k) if (g_store.series[k].is_remote) rcnt++;
                                char smsg[96];
                                if (rcnt > 0) snprintf(smsg, sizeof(smsg), "SENTRYweb conectado! %d obras sincronizadas!", rcnt);
                                else          snprintf(smsg, sizeof(smsg), "Salvo! Servidor SENTRYweb nao respondeu agora.");
                                show_toast(smsg);
                            }
                        } else if (in.pressed & P_SQUARE) {
                    int si = g_qmenu_series;
                    sentry_series_toggle_hidden(&g_store, si);
                    show_toast(g_store.series[si].is_hidden ? tr(STR_TOAST_HIDDEN) : tr(STR_TOAST_UNHIDDEN));
                    rebuild_shelf_list();
                    rebuild_history();
                    if (!g_store.settings.show_hidden_enabled && g_store.series[si].is_hidden) {
                        g_qmenu_open = 0;
                    }
                } else if (in.pressed & P_CROSS) {
                            g_store.settings.sentryweb_enabled = 1;
                            sentry_net_set_server(g_store.settings.sentryweb_ip, g_store.settings.sentryweb_port);
                            sentry_store_save_json(&g_store);
                            g_sw_modal_open = 0;
                            sentry_store_scan_library(&g_store);
                            rebuild_shelf_list();
                            int rcnt = 0;
                            for (int k = 0; k < g_store.series_count; ++k) if (g_store.series[k].is_remote) rcnt++;
                            char smsg[96];
                            if (rcnt > 0) snprintf(smsg, sizeof(smsg), "SENTRYweb conectado! %d obras sincronizadas!", rcnt);
                            else          snprintf(smsg, sizeof(smsg), "Salvo! Servidor SENTRYweb nao respondeu agora.");
                            show_toast(smsg);
                        }
                    } else if (g_osk_open) {
                        if (in.pressed & P_CIRCLE) {
                            g_osk_open = 0;
                        } else if (in.pressed & P_START) {
                            if (g_osk_target && g_osk_max > 0U) {
                                snprintf(g_osk_target, g_osk_max, "%s", g_osk_buf);
                            }
                            g_osk_open = 0;
                            if (g_osk_target == g_prof_pin_buf && g_prof_pending_idx >= 0 && g_prof_pending_idx < g_prof_count) {
                                const SentrySwUser *pu = &g_prof_users[g_prof_pending_idx];
                                g_prof_pending_idx = -1;
                                if (sentry_sw_verify_user(pu->id, g_prof_pin_buf)) {
                                    snprintf(g_store.settings.sentryweb_user_id,   sizeof(g_store.settings.sentryweb_user_id),   "%s", pu->id);
                                    snprintf(g_store.settings.sentryweb_user_name, sizeof(g_store.settings.sentryweb_user_name), "%s", pu->name[0] ? pu->name : pu->id);
                                    snprintf(g_store.settings.sentryweb_user_pin,  sizeof(g_store.settings.sentryweb_user_pin),  "%s", g_prof_pin_buf);
                                    sentry_net_set_user(g_store.settings.sentryweb_user_id, g_store.settings.sentryweb_user_pin);
                                    sentry_store_save_json(&g_store);
                                    g_prof_modal_open = 0;
                                    sentry_store_scan_library(&g_store);
                                    rebuild_shelf_list();
                                    rebuild_history();
                                    char pmsg[96];
                                    snprintf(pmsg, sizeof(pmsg), "Perfil: %s", g_store.settings.sentryweb_user_name);
                                    show_toast(pmsg);
                                } else {
                                    show_toast("PIN incorreto!");
                                }
                            }
                        } else if (in.pressed & P_UP) {
                            g_osk_row = (g_osk_row + 3) % 4;
                        } else if (in.pressed & P_DOWN) {
                            g_osk_row = (g_osk_row + 1) % 4;
                        } else if (in.pressed & P_LEFT) {
                            g_osk_col = (g_osk_col + 9) % 10;
                        } else if (in.pressed & P_RIGHT) {
                            g_osk_col = (g_osk_col + 1) % 10;
                        } else if (in.pressed & P_TRIANGLE) {
                            g_osk_shift = !g_osk_shift;
                        } else if (in.pressed & P_SQUARE) {
                            size_t l = strlen(g_osk_buf);
                            if (l > 0U) g_osk_buf[l - 1U] = '\0';
                        } else if (in.pressed & P_L1) {
                            g_osk_buf[0] = '\0';
                        } else if (in.pressed & P_R1) {
                            size_t l = strlen(g_osk_buf);
                            if (l + 1U < g_osk_max) {
                                g_osk_buf[l] = ' ';
                                g_osk_buf[l + 1U] = '\0';
                            }
                        } else if (in.pressed & P_CROSS) {
                            const char **rows = g_osk_shift ? g_osk_rows_hi : g_osk_rows_lo;
                            size_t l = strlen(g_osk_buf);
                            if (l + 1U < g_osk_max) {
                                g_osk_buf[l] = rows[g_osk_row][g_osk_col];
                                g_osk_buf[l + 1U] = '\0';
                            }
                        }
                    } else if (g_prof_modal_open) {
                        if (in.pressed & P_CIRCLE) {
                            g_prof_modal_open = 0;
                        } else if (in.pressed & P_UP) {
                            if (g_prof_count > 0) g_prof_sel = (g_prof_sel + g_prof_count - 1) % g_prof_count;
                        } else if (in.pressed & P_DOWN) {
                            if (g_prof_count > 0) g_prof_sel = (g_prof_sel + 1) % g_prof_count;
                        } else if (in.pressed & P_CROSS) {
                            if (g_prof_sel >= 0 && g_prof_sel < g_prof_count) {
                                const SentrySwUser *pu = &g_prof_users[g_prof_sel];
                                if (!pu->has_pin) {
                                    snprintf(g_store.settings.sentryweb_user_id,   sizeof(g_store.settings.sentryweb_user_id),   "%s", pu->id);
                                    snprintf(g_store.settings.sentryweb_user_name, sizeof(g_store.settings.sentryweb_user_name), "%s", pu->name[0] ? pu->name : pu->id);
                                    g_store.settings.sentryweb_user_pin[0] = '\0';
                                    sentry_net_set_user(g_store.settings.sentryweb_user_id, "");
                                    sentry_store_save_json(&g_store);
                                    g_prof_modal_open = 0;
                                    sentry_store_scan_library(&g_store);
                                    rebuild_shelf_list();
                                    rebuild_history();
                                    char pmsg[96];
                                    snprintf(pmsg, sizeof(pmsg), "Perfil: %s", g_store.settings.sentryweb_user_name);
                                    show_toast(pmsg);
                                } else {
                                    g_prof_pending_idx = g_prof_sel;
                                    g_prof_pin_buf[0] = '\0';
                                    osk_open("PIN do Perfil SENTRYweb", g_prof_pin_buf, sizeof(g_prof_pin_buf), 1);
                                }
                            }
                        }
                    } else if (g_smb_modal_open) {
                        int do_save_smb = 0;
                        if (in.pressed & P_CIRCLE) {
                            g_smb_modal_open = 0;
                        } else if (in.pressed & P_START) {
                            do_save_smb = 1;
                        } else if (in.pressed & P_LEFT) {
                            g_smb_field = (g_smb_field + 8) % 9;
                        } else if (in.pressed & P_RIGHT) {
                            g_smb_field = (g_smb_field + 1) % 9;
                        } else if (g_smb_field < 4) {
                            int delta = 0;
                            if (in.pressed & P_UP)   delta = 1;
                            if (in.pressed & P_DOWN) delta = -1;
                            if (in.pressed & P_R1)   delta = 10;
                            if (in.pressed & P_L1)   delta = -10;
                            if (delta != 0) {
                                int v = (int)g_store.settings.smb_ip[g_smb_field] + delta;
                                if (v < 0) v = 255;
                                if (v > 255) v = 0;
                                g_store.settings.smb_ip[g_smb_field] = (uint8_t)v;
                            }
                            if (in.pressed & P_CROSS) g_smb_field = 4;
                        } else if (g_smb_field < 8) {
                            if (in.pressed & P_UP) {
                                g_smb_field = (g_smb_field <= 5) ? 0 : (g_smb_field - 2);
                            } else if (in.pressed & P_DOWN) {
                                g_smb_field = (g_smb_field >= 6) ? 8 : (g_smb_field + 2);
                            } else if (g_smb_field == 4 && ((in.pressed & P_L1) || (in.pressed & P_R1))) {
                                int cur_p = 0;
                                for (int k = 0; k < 5; ++k) {
                                    if (strcmp(g_store.settings.smb_share, g_smb_presets[k]) == 0) { cur_p = k; break; }
                                }
                                cur_p = (cur_p + ((in.pressed & P_R1) ? 1 : 4)) % 5;
                                snprintf(g_store.settings.smb_share, sizeof(g_store.settings.smb_share), "%s", g_smb_presets[cur_p]);
                            } else if (in.pressed & P_CROSS) {
                                if (g_smb_field == 4)
                                    osk_open("Compartilhamento SMB (Share)", g_store.settings.smb_share, sizeof(g_store.settings.smb_share), 0);
                                else if (g_smb_field == 5)
                                    osk_open("Subpasta SMB (opcional)", g_store.settings.smb_subdir, sizeof(g_store.settings.smb_subdir), 0);
                                else if (g_smb_field == 6)
                                    osk_open("Usuario SMB (vazio = guest)", g_store.settings.smb_user, sizeof(g_store.settings.smb_user), 0);
                                else if (g_smb_field == 7)
                                    osk_open("Senha SMB (opcional)", g_store.settings.smb_pass, sizeof(g_store.settings.smb_pass), 1);
                            }
                        } else {
                            if (in.pressed & P_UP)    g_smb_field = 6;
                            if (in.pressed & P_DOWN)  g_smb_field = 0;
                            if (in.pressed & P_CROSS) do_save_smb = 1;
                        }

                        if (do_save_smb) {
                            g_store.settings.smb_enabled = 1;
                            sentry_store_save_json(&g_store);
                            g_smb_modal_open = 0;
                            sentry_store_scan_library(&g_store);
                            rebuild_shelf_list();
                            show_toast(sentry_smb_is_connected()
                                       ? "SMB conectado e biblioteca atualizada!"
                                       : "SMB salvo, mas share nao respondeu agora.");
                        }
                    } else {
                        if (in.pressed & P_UP)   g_set_sel = (g_set_sel + 16) % 17;
                        if (in.pressed & P_DOWN) g_set_sel = (g_set_sel + 1) % 17;
                        if (g_set_sel < g_set_top) g_set_top = g_set_sel;
                        if (g_set_sel >= g_set_top + 7) g_set_top = g_set_sel - 6;

                        if (g_set_sel == 0 && ((in.pressed & P_LEFT) || (in.pressed & P_RIGHT))) {
                            int dir = (in.pressed & P_RIGHT) ? 1 : (LANG_COUNT - 1);
                            g_store.settings.language = (g_store.settings.language + dir) % LANG_COUNT;
                            sentry_i18n_set_lang((SentryLang)g_store.settings.language);
                            ui_font_set_language(g_store.settings.language);
                            if (g_exp_at_root) explore_load_root();
                            sentry_recompute_achievements(&g_store, 0);
                            for (int k = 0; k < g_store.series_count; ++k) g_store.series[k].synopsis_tried = 0;
                            sentry_store_save_json(&g_store);
                            show_toast(sentry_lang_label((SentryLang)g_store.settings.language));
                        } else if (g_set_sel == 11 && ((in.pressed & P_LEFT) || (in.pressed & P_RIGHT))) {
                            int nv = g_store.settings.music_volume + ((in.pressed & P_RIGHT) ? 10 : -10);
                            if (nv < 10)  nv = 10;
                            if (nv > 100) nv = 100;
                            g_store.settings.music_volume = nv;
                            sentry_audio_set_volume(nv);
                            sentry_store_save_json(&g_store);
                            char vm[48];
                            snprintf(vm, sizeof(vm), "Volume MP3: %d%%", nv);
                            show_toast(vm);
                        }
                        if (in.pressed & P_SQUARE) {
                            if (g_set_sel == 1) {
                                g_store.settings.auto_advance_chapter = !g_store.settings.auto_advance_chapter;
                                sentry_store_save_json(&g_store);
                            } else if (g_set_sel == 6) {
                                g_store.settings.show_hidden_enabled = !g_store.settings.show_hidden_enabled;
                                sentry_store_save_json(&g_store);
                                rebuild_shelf_list();
                                rebuild_history();
                            } else if (g_set_sel == 7) {
                                g_store.settings.chapter_individual_covers = !g_store.settings.chapter_individual_covers;
                                sentry_store_save_json(&g_store);
                            } else if (g_set_sel == 8) {
                                g_store.settings.sentryweb_enabled = !g_store.settings.sentryweb_enabled;
                                sentry_store_save_json(&g_store);
                                sentry_store_scan_library(&g_store);
                                rebuild_shelf_list();
                                show_toast(g_store.settings.sentryweb_enabled ? "SENTRYweb ON" : "SENTRYweb OFF");
                            } else if (g_set_sel == 10) {
                                g_store.settings.smb_enabled = !g_store.settings.smb_enabled;
                                sentry_store_save_json(&g_store);
                                sentry_store_scan_library(&g_store);
                                rebuild_shelf_list();
                                show_toast(g_store.settings.smb_enabled
                                           ? (sentry_smb_is_connected() ? "SMB ON (OK)" : "SMB ON (offline)")
                                           : "SMB OFF");
                            } else if (g_set_sel == 11) {
                                g_store.settings.music_enabled = !g_store.settings.music_enabled;
                                sentry_audio_set_enabled(g_store.settings.music_enabled);
                                sentry_store_save_json(&g_store);
                                show_toast(g_store.settings.music_enabled
                                           ? (sentry_audio_get_track_count() > 0 ? "Musica MP3 ON" : "Nenhum .mp3 em /dev_hdd0/MUSIC")
                                           : "Musica MP3 OFF");
                            } else if (g_set_sel == 12) {
                                g_store.settings.ntfs_enabled = !g_store.settings.ntfs_enabled;
                                sentry_store_save_json(&g_store);
                                sentry_store_scan_library(&g_store);
                                rebuild_shelf_list();
                                explore_load_root();
                                show_toast(g_store.settings.ntfs_enabled ? "USB NTFS/exFAT ON" : "USB NTFS/exFAT OFF");
                            } else if (g_set_sel == 13) {
                                g_store.settings.spu_dxt1_enabled = !g_store.settings.spu_dxt1_enabled;
                                cbz_set_dxt1_compress(g_store.settings.spu_dxt1_enabled);
                                sentry_store_save_json(&g_store);
                                show_toast(g_store.settings.spu_dxt1_enabled ? "DXT1 SPU ON (8x VRAM)" : "DXT1 SPU OFF (ARGB)");
                            }
                        }
                        if (in.pressed & P_CROSS) {
                            if (g_set_sel == 0) {
                                g_store.settings.language = (g_store.settings.language + 1) % LANG_COUNT;
                                sentry_i18n_set_lang((SentryLang)g_store.settings.language);
                                ui_font_set_language(g_store.settings.language);
                                if (g_exp_at_root) explore_load_root();
                                sentry_recompute_achievements(&g_store, 0);
                                for (int k = 0; k < g_store.series_count; ++k) g_store.series[k].synopsis_tried = 0;
                                show_toast(sentry_lang_label((SentryLang)g_store.settings.language));
                            } else if (g_set_sel == 1) {
                                g_store.settings.auto_advance_chapter = !g_store.settings.auto_advance_chapter;
                            } else if (g_set_sel == 2) {
                                g_store.settings.default_read_mode = (ReadMode)(((int)g_store.settings.default_read_mode + 1) % 4);
                            } else if (g_set_sel == 3) {
                                g_store.settings.auto_crop_enabled = !g_store.settings.auto_crop_enabled;
                                cbz_set_auto_crop(g_store.settings.auto_crop_enabled);
                            } else if (g_set_sel == 4) {
                                g_store.settings.haptic_enabled = !g_store.settings.haptic_enabled;
                                if (g_store.settings.haptic_enabled) {
                                    sentry_haptic_trigger_series_done(&g_store.settings);
                                    show_toast("DualShock 3 ON");
                                }
                            } else if (g_set_sel == 5) {
                                g_store.settings.ach_popup_enabled = !g_store.settings.ach_popup_enabled;
                            } else if (g_set_sel == 6) {
                                g_store.settings.show_hidden_enabled = !g_store.settings.show_hidden_enabled;
                                rebuild_shelf_list();
                                rebuild_history();
                            } else if (g_set_sel == 7) {
                                g_store.settings.chapter_individual_covers = !g_store.settings.chapter_individual_covers;
                            } else if (g_set_sel == 8) {
                                g_sw_field = 0;
                                g_sw_modal_open = 1;
                            } else if (g_set_sel == 9) {
                                g_prof_count = sentry_sw_fetch_users(g_prof_users, 16);
                                if (g_prof_count <= 0) {
                                    show_toast("SENTRYweb offline ou sem perfis.");
                                } else {
                                    g_prof_sel = 0;
                                    for (int u = 0; u < g_prof_count; ++u) {
                                        if (strcmp(g_prof_users[u].id, g_store.settings.sentryweb_user_id) == 0) {
                                            g_prof_sel = u;
                                            break;
                                        }
                                    }
                                    g_prof_modal_open = 1;
                                }
                            } else if (g_set_sel == 10) {
                                g_smb_field = 0;
                                g_smb_modal_open = 1;
                            } else if (g_set_sel == 11) {
                                g_store.settings.music_enabled = !g_store.settings.music_enabled;
                                sentry_audio_set_enabled(g_store.settings.music_enabled);
                                show_toast(g_store.settings.music_enabled
                                           ? (sentry_audio_get_track_count() > 0 ? "Musica MP3 ON" : "Coloque .mp3 em /dev_hdd0/MUSIC")
                                           : "Musica MP3 OFF");
                            } else if (g_set_sel == 12) {
                                g_store.settings.ntfs_enabled = !g_store.settings.ntfs_enabled;
                                sentry_store_save_json(&g_store);
                                sentry_store_scan_library(&g_store);
                                rebuild_shelf_list();
                                explore_load_root();
                                show_toast(g_store.settings.ntfs_enabled ? "USB NTFS/exFAT ON" : "USB NTFS/exFAT OFF");
                            } else if (g_set_sel == 13) {
                                g_store.settings.spu_dxt1_enabled = !g_store.settings.spu_dxt1_enabled;
                                cbz_set_dxt1_compress(g_store.settings.spu_dxt1_enabled);
                                show_toast(g_store.settings.spu_dxt1_enabled ? "DXT1 SPU ON (8x VRAM)" : "DXT1 SPU OFF (ARGB)");
                            } else if (g_set_sel == 14) {
                                sentry_store_scan_library(&g_store);
                                rebuild_shelf_list();
                                explore_load_root();
                                show_toast("OK!");
                            } else if (g_set_sel == 15) {
                                int rem = sentry_cover_clear_disk_cache(&g_store);
                                char cmsg[96];
                                snprintf(cmsg, sizeof(cmsg), "Cache OK (%d)", rem);
                                show_toast(cmsg);
                            } else if (g_set_sel == 16) {
                                g_exit_modal_open = 1;
                                g_exit_btn = 0;
                            }
                            sentry_store_save_json(&g_store);
                        }
                    }
                }

                if ((in.pressed & P_CIRCLE) && !g_sw_modal_open && !g_smb_modal_open &&
                    !g_prof_modal_open && !g_osk_open && g_tab != TAB_EXPLORE) {
                    g_exit_modal_open = 1;
                    g_exit_btn = 0;
                }
            }

            renderer_begin_frame(SENTRY_CLEAR_OLED_BLACK);
            ui_gfx_draw_oled_ambient_bg(g_anim_time);
            draw_top_nav_dock();
            if      (g_tab == TAB_SHELF)    draw_shelf_tab();
            else if (g_tab == TAB_HISTORY)  draw_history_tab();
            else if (g_tab == TAB_CENTRAL)  draw_central_tab();
            else if (g_tab == TAB_EXPLORE)  draw_explore_tab();
            else if (g_tab == TAB_SETTINGS) draw_settings_tab();
            draw_quick_menu_modal();
            draw_exit_modal();
            draw_achievement_popup();
            draw_toast_overlay();
            renderer_end_frame();
        } else if (g_screen == SCR_DETAIL) {
            if (!g_syn_modal_open) g_syn_auto_t += dt;
            /* Recebe busca/traducao concluida pela thread background (0 ms, sem travar!) */
            int pt_sidx = -1;
            char pt_auth[96], pt_gen[128], pt_syn[1024];
            if (sentry_meta_poll_ptbr_result(&pt_sidx, pt_auth, sizeof(pt_auth),
                                             pt_gen, sizeof(pt_gen),
                                             pt_syn, sizeof(pt_syn)) &&
                pt_sidx >= 0 && pt_sidx < g_store.series_count) {
                if (pt_auth[0] && g_store.series[pt_sidx].author[0] == '\0')
                    snprintf(g_store.series[pt_sidx].author, sizeof(g_store.series[pt_sidx].author), "%s", pt_auth);
                if (pt_gen[0] && g_store.series[pt_sidx].genres[0] == '\0')
                    snprintf(g_store.series[pt_sidx].genres, sizeof(g_store.series[pt_sidx].genres), "%s", pt_gen);
                if (pt_syn[0]) {
                    snprintf(g_store.series[pt_sidx].synopsis, sizeof(g_store.series[pt_sidx].synopsis), "%s", pt_syn);
                    g_syn_auto_t = 0.0f;
                }
            }

            const SentrySeries *s = &g_store.series[g_det_series];
            if (g_syn_modal_open) {
                if (in.pressed & P_CIRCLE) {
                    g_syn_modal_open = 0;
                } else if (in.pressed & P_UP) {
                    if (g_syn_scroll > 0) g_syn_scroll--;
                } else if (in.pressed & P_DOWN) {
                    if (g_syn_scroll + 13 < g_syn_total_lines) g_syn_scroll++;
                }
            } else if (in.pressed & P_TRIANGLE) {
                if (s->synopsis[0] != '\0') {
                    g_syn_scroll     = 0;
                    g_syn_modal_open = 1;
                } else {
                    show_toast(tr(STR_NO_SYNOPSIS));
                }
            } else if (in.pressed & P_CIRCLE) {
                g_screen = SCR_MAIN;
                rebuild_shelf_list();
                rebuild_history();
            } else if (in.pressed & P_SQUARE) {
                sentry_series_toggle_hidden(&g_store, g_det_series);
                show_toast(g_store.series[g_det_series].is_hidden ? tr(STR_TOAST_HIDDEN) : tr(STR_TOAST_UNHIDDEN));
                rebuild_shelf_list();
                rebuild_history();
            } else if (g_det_focus == 0) {
                uint32_t edge = in.held & ~in.prev;
                if (edge & P_RIGHT) {
                    if (g_det_action == 1 || g_det_action == 3) g_det_action++;
                    else g_det_focus = 1;
                } else if (edge & P_LEFT) {
                    if (g_det_action == 2 || g_det_action == 4) g_det_action--;
                } else if (edge & P_DOWN) {
                    if (g_det_action == 0) g_det_action = 1;
                    else if (g_det_action <= 2) g_det_action += 2;
                } else if (edge & P_UP) {
                    if (g_det_action >= 3) g_det_action -= 2;
                    else if (g_det_action >= 1) g_det_action = 0;
                } else if (in.pressed & P_CROSS) {
                    if (g_det_action == 0) {
                        int ch = sentry_series_get_resume_chapter(s);
                        open_chapter_in_reader(g_det_series, ch, NULL, NULL, SCR_DETAIL);
                    } else if (g_det_action == 1) {
                        sentry_series_set_status(&g_store, g_det_series, STATUS_PLAN);
                        show_toast("Status: Vou Ler");
                    } else if (g_det_action == 2) {
                        sentry_series_set_status(&g_store, g_det_series, STATUS_READING);
                        show_toast("Status: Lendo");
                    } else if (g_det_action == 3) {
                        int m = sentry_series_toggle_done(&g_store, g_det_series);
                        show_toast(m ? "Obra marcada 100% como Lida!" : "Obra desmarcada");
                    } else if (g_det_action == 4) {
                        sentry_series_toggle_favorite(&g_store, g_det_series);
                        show_toast(g_store.series[g_det_series].is_favorite ? "Favoritada" : "Removida dos Favoritos");
                    }
                }
            } else {
                if (in.pressed & P_LEFT) g_det_focus = 0;
                if (in.pressed & P_UP)   { if (g_det_chap_sel > 0) g_det_chap_sel--; }
                if (in.pressed & P_DOWN) { if (g_det_chap_sel + 1 < s->chapter_count) g_det_chap_sel++; }
                if (g_det_chap_sel < g_det_chap_top) g_det_chap_top = g_det_chap_sel;
                if (g_det_chap_sel >= g_det_chap_top + 8) g_det_chap_top = g_det_chap_sel - 7;
                if (in.pressed & P_CROSS) {
                    open_chapter_in_reader(g_det_series, g_det_chap_sel, NULL, NULL, SCR_DETAIL);
                }
            }

            renderer_begin_frame(SENTRY_CLEAR_OLED_BLACK);
            ui_gfx_draw_oled_ambient_bg(g_anim_time);
            draw_detail_screen();
            draw_exit_modal();
            draw_achievement_popup();
            draw_toast_overlay();
            renderer_end_frame();
            sentry_cover_process_one_pending(&g_store);
        } else {
            /* SCR_READER com Barra Interativa de Menu de Leitura */
            RendererStatus rs;
            renderer_get_status(&rs);

            if (g_rd_music_open) {
                /* Modal Flutuante de Playlist MP3 dentro do Leitor */
                int tcount = sentry_audio_get_track_count();
                if (in.pressed & (P_CIRCLE | P_START)) {
                    g_rd_music_open = 0;
                    if (in.pressed & P_START) g_rd_hud_open = 0;
                } else if (in.pressed & P_UP) {
                    if (g_rd_music_sel > 0) g_rd_music_sel--;
                } else if (in.pressed & P_DOWN) {
                    if (g_rd_music_sel + 1 < tcount) g_rd_music_sel++;
                } else if (in.pressed & (P_LEFT | P_RIGHT)) {
                    int nv = g_store.settings.music_volume + ((in.pressed & P_RIGHT) ? 10 : -10);
                    if (nv < 10)  nv = 10;
                    if (nv > 100) nv = 100;
                    g_store.settings.music_volume = nv;
                    sentry_audio_set_volume(nv);
                    sentry_store_save_json(&g_store);
                    char vm[48];
                    snprintf(vm, sizeof(vm), "Volume MP3: %d%%", nv);
                    show_toast(vm);
                } else if (in.pressed & P_SQUARE) {
                    g_store.settings.music_enabled = !g_store.settings.music_enabled;
                    sentry_audio_set_enabled(g_store.settings.music_enabled);
                    sentry_store_save_json(&g_store);
                    show_toast(g_store.settings.music_enabled ? "Musica MP3 ON" : "Musica MP3 OFF");
                } else if ((in.pressed & P_CROSS) && tcount > 0) {
                    sentry_audio_select_track(g_rd_music_sel);
                    g_store.settings.music_enabled = 1;
                    sentry_store_save_json(&g_store);
                    char mt[128], mmsg[160];
                    sentry_audio_get_track_title(g_rd_music_sel, mt, sizeof(mt));
                    snprintf(mmsg, sizeof(mmsg), "Tocando: %.90s", mt);
                    show_toast(mmsg);
                }
            } else {
                if ((in.pressed & P_START) || (!g_rd_hud_open && (in.pressed & P_CROSS))) {
                    g_rd_hud_open   = !g_rd_hud_open;
                    g_rd_menu_focus = 0;
                    if (!g_rd_hud_open) {
                        g_rd_drawer_open = 0;
                        g_rd_music_open  = 0;
                    } else if (g_rd_chapter >= 0) {
                        g_rd_drawer_sel = g_rd_chapter;
                    }
                    /* Consome o X neste frame para nao ativar o botao 0 no mesmo toque */
                    in.pressed &= ~P_CROSS;
                } else if (!g_rd_hud_open && (in.pressed & P_SELECT)) {
                    if (sentry_audio_get_track_count() > 0) {
                        if (!g_store.settings.music_enabled) {
                            g_store.settings.music_enabled = 1;
                            sentry_audio_set_enabled(1);
                        } else {
                            sentry_audio_next_track();
                        }
                        char mt[128], mmsg[160];
                        sentry_audio_get_current_title(mt, sizeof(mt));
                        snprintf(mmsg, sizeof(mmsg), "MP3: %.80s", mt[0] ? mt : "Proxima faixa");
                        show_toast(mmsg);
                    }
                } else if (in.pressed & P_CIRCLE) {
                    if (g_rd_drawer_open) {
                        g_rd_drawer_open = 0;
                        g_rd_menu_focus  = 0;
                    } else if (g_rd_hud_open) {
                        g_rd_hud_open = 0;
                    } else {
                        close_reader_and_save();
                        continue;
                    }
                } else if (in.pressed & P_SELECT) {
                    renderer_cycle_read_mode();
                    renderer_get_status(&rs);
                    if (g_rd_series >= 0 && g_rd_series < g_store.series_count) {
                        g_store.series[g_rd_series].has_custom_read_mode = 1;
                        g_store.series[g_rd_series].custom_read_mode     = rs.read_mode;
                        sentry_store_save_json(&g_store);
                    }
                    static const char *mnames[4] = { "Ocidental", "Manga", "Pagina Dupla 16:9", "Webtoon" };
                    char msg[80];
                    snprintf(msg, sizeof(msg), "Modo da obra: %s (salvo!)", mnames[rs.read_mode % 4]);
                    show_toast(msg);
                } else if (in.pressed & P_TRIANGLE) {
                    renderer_cycle_rotation();
                    renderer_get_status(&rs);
                    char rmsg[48];
                    snprintf(rmsg, sizeof(rmsg), "Rotacao: %d", rs.rotation);
                    show_toast(rmsg);
                } else if (in.pressed & P_SQUARE) {
                    renderer_toggle_fit_mode();
                    renderer_get_status(&rs);
                    show_toast((rs.fit_mode == FIT_MODE_WIDTH) ? "Ajuste: Largura da TV" : "Ajuste: Altura da TV");
                } else if (in.pressed & (P_L3 | P_R3)) {
                    renderer_reset_camera();
                }

                if (g_rd_hud_open) {
                    /* L1 / R1 pula paginas mesmo com o Menu de Leitura aberto! */
                    if (in.pressed & P_R1) renderer_step_page(1);
                    if (in.pressed & P_L1) renderer_step_page(-1);

                    if (g_rd_menu_focus == 0) {
                        if (in.pressed & P_LEFT)  g_rd_bar_btn = (g_rd_bar_btn + 5) % 6;
                        if (in.pressed & P_RIGHT) g_rd_bar_btn = (g_rd_bar_btn + 1) % 6;
                        if ((in.pressed & P_UP) && g_rd_drawer_open) g_rd_menu_focus = 1;
                        if (in.pressed & P_CROSS) {
                            if (g_rd_bar_btn == 0) {
                                renderer_cycle_read_mode();
                                renderer_get_status(&rs);
                                if (g_rd_series >= 0 && g_rd_series < g_store.series_count) {
                                    g_store.series[g_rd_series].has_custom_read_mode = 1;
                                    g_store.series[g_rd_series].custom_read_mode     = rs.read_mode;
                                    sentry_store_save_json(&g_store);
                                }
                                static const char *mnames[4] = { "Ocidental", "Manga", "Pagina Dupla 16:9", "Webtoon" };
                                char msg[80];
                                snprintf(msg, sizeof(msg), "Modo da obra: %s (salvo!)", mnames[rs.read_mode % 4]);
                                show_toast(msg);
                            } else if (g_rd_bar_btn == 1) {
                                renderer_toggle_fit_mode();
                                renderer_get_status(&rs);
                                show_toast((rs.fit_mode == FIT_MODE_WIDTH) ? "Ajuste: Largura da TV" : "Ajuste: Altura da TV");
                            } else if (g_rd_bar_btn == 2) {
                                if (g_rd_series >= 0 && g_rd_chapter >= 0 && g_store.series[g_rd_series].chapters) {
                                    SentryChapter *ch = &g_store.series[g_rd_series].chapters[g_rd_chapter];
                                    ch->is_finished = !ch->is_finished;
                                    if (ch->is_finished) sentry_haptic_trigger_chapter(&g_store.settings);
                                    sentry_recompute_achievements(&g_store, 1);
                                    sentry_store_save_json(&g_store);
                                    show_toast(ch->is_finished ? "Capitulo marcado como Lido!" : "Capitulo desmarcado");
                                }
                            } else if (g_rd_bar_btn == 3) {
                                if (g_rd_series >= 0) {
                                    g_rd_drawer_open = !g_rd_drawer_open;
                                    g_rd_menu_focus  = g_rd_drawer_open ? 1 : 0;
                                } else {
                                    show_toast("Sumario disponivel para obras da Estante");
                                }
                            } else if (g_rd_bar_btn == 4) {
                                g_rd_drawer_open = 0;
                                g_rd_music_open  = 1;
                                int cur = sentry_audio_get_current_index();
                                g_rd_music_sel = (cur >= 0) ? cur : 0;
                                g_rd_music_top = (g_rd_music_sel > 3) ? (g_rd_music_sel - 3) : 0;
                            } else if (g_rd_bar_btn == 5) {
                                renderer_cycle_rotation();
                                renderer_get_status(&rs);
                                char rmsg[48];
                                snprintf(rmsg, sizeof(rmsg), "Rotacao: %d", rs.rotation);
                                show_toast(rmsg);
                            }
                        }
                    } else if (g_rd_drawer_open && g_rd_series >= 0 && g_rd_series < g_store.series_count) {
                        int cc = g_store.series[g_rd_series].chapter_count;
                        if (in.pressed & P_LEFT) g_rd_menu_focus = 0;
                        if (in.pressed & P_UP)   { if (g_rd_drawer_sel > 0) g_rd_drawer_sel--; }
                        if (in.pressed & P_DOWN) { if (g_rd_drawer_sel + 1 < cc) g_rd_drawer_sel++; }
                        if (in.pressed & P_CROSS) {
                            int ts = g_rd_series, tc = g_rd_drawer_sel;
                            ScreenMode ret = g_rd_return;
                            close_reader_and_save();
                            open_chapter_in_reader(ts, tc, NULL, NULL, ret);
                            continue;
                        }
                    }
                } else {
                static float wt_edge_hold = 0.0f;
                static float s_chap_adv_cd = 0.0f;
                static int   s_lx_armed = 1;
                if (s_chap_adv_cd > 0.0f) {
                    s_chap_adv_cd -= dt;
                    if (s_chap_adv_cd < 0.0f) s_chap_adv_cd = 0.0f;
                }
                if (fabsf(in.lx) < 0.25f) s_lx_armed = 1;

                int dir_sign = (rs.read_mode == READ_MODE_MANGA_RTL) ? -1 : 1;
                int step = 0;
                if (in.pressed & (P_R1 | P_RIGHT)) step = dir_sign;
                else if (in.pressed & (P_L1 | P_LEFT)) step = -dir_sign;
                else if (rs.zoom <= 1.05f && s_lx_armed && in.lx > 0.78f) {
                    step = dir_sign;
                    s_lx_armed = 0;
                } else if (rs.zoom <= 1.05f && s_lx_armed && in.lx < -0.78f) {
                    step = -dir_sign;
                    s_lx_armed = 0;
                } else if (rs.current_layout == CBZ_LAYOUT_WEBTOON) {
                    int pushing_down = ((in.held & P_DOWN) || in.ly > 0.45f);
                    int pushing_up   = ((in.held & P_UP)   || in.ly < -0.45f);
                    int at_bottom    = (rs.webtoon_scroll_y >= rs.webtoon_max_scroll_y - 4.0f);
                    int at_top       = (rs.webtoon_scroll_y <= 2.0f);

                    if ((in.pressed & P_DOWN) && at_bottom) {
                        step = 1;
                        wt_edge_hold = 0.0f;
                    } else if ((in.pressed & P_UP) && at_top && rs.current_page > 0U) {
                        step = -1;
                        wt_edge_hold = 0.0f;
                    } else if (pushing_down && at_bottom) {
                        /* Rolagem continua: segurar Baixo no fim da faixa emenda na proxima (ou avanca capitulo)! */
                        float hold_req = (rs.current_page + 1U < rs.total_pages) ? 0.16f : 0.35f;
                        wt_edge_hold += dt;
                        if (wt_edge_hold >= hold_req) {
                            step = 1;
                            wt_edge_hold = 0.0f;
                        }
                    } else if (pushing_up && at_top && rs.current_page > 0U) {
                        wt_edge_hold += dt;
                        if (wt_edge_hold >= 0.22f) {
                            step = -1;
                            wt_edge_hold = 0.0f;
                        }
                    } else {
                        wt_edge_hold = 0.0f;
                    }
                } else {
                    wt_edge_hold = 0.0f;
                }

                if (step != 0) {
                    uint32_t old_p = rs.current_page;
                    renderer_step_page(step);
                    renderer_get_status(&rs);
                    if (rs.current_page != old_p) {
                        int delta = (rs.current_page > old_p) ? (int)(rs.current_page - old_p) : 0;
                        if (g_rd_series >= 0 && g_rd_chapter >= 0) {
                            sentry_record_page_progress(&g_store, g_rd_series, g_rd_chapter,
                                                        rs.current_page, rs.total_pages, delta);
                        } else if (delta > 0) {
                            g_store.stats.total_pages_read += (uint32_t)delta;
                        }
                    } else if (g_store.settings.auto_advance_chapter &&
                               s_chap_adv_cd <= 0.0f &&
                               step > 0 && rs.current_page + 1U >= rs.total_pages &&
                               g_rd_series >= 0 && g_rd_chapter + 1 < g_store.series[g_rd_series].chapter_count) {
                        int ns = g_rd_series, nc = g_rd_chapter + 1;
                        ScreenMode ret = g_rd_return;
                        s_chap_adv_cd = 0.85f;
                        close_reader_and_save();
                        open_chapter_in_reader(ns, nc, NULL, NULL, ret);
                        if (ns >= 0 && ns < g_store.series_count && g_store.series[ns].chapters && nc < g_store.series[ns].chapter_count) {
                            char cmsg[128];
                            snprintf(cmsg, sizeof(cmsg), "%s: %.60s", tr(STR_TOAST_NEXT_CHAP), g_store.series[ns].chapters[nc].title);
                            show_toast(cmsg);
                        }
                        continue;
                    }
                }

                float pan_x = in.lx, pan_y = in.ly;
                float zoom_in = -in.ry + (in.r2_val * 1.15f) - (in.l2_val * 1.15f);
                if (rs.current_layout == CBZ_LAYOUT_WEBTOON) {
                    if (in.held & P_DOWN) pan_y += 1.0f;
                    if (in.held & P_UP)   pan_y -= 1.0f;
                }
                uint32_t pre_cam_page = rs.current_page;
                renderer_update_camera(pan_x, pan_y, zoom_in, dt);
                renderer_get_status(&rs);
                if (rs.current_page != pre_cam_page) {
                    /* Scroll infinito cruzou a emenda para a proxima faixa -> atualiza progresso! */
                    int delta = (rs.current_page > pre_cam_page) ? (int)(rs.current_page - pre_cam_page) : 0;
                    if (g_rd_series >= 0 && g_rd_chapter >= 0) {
                        sentry_record_page_progress(&g_store, g_rd_series, g_rd_chapter,
                                                    rs.current_page, rs.total_pages, delta);
                    } else if (delta > 0) {
                        g_store.stats.total_pages_read += (uint32_t)delta;
                    }
                }
                }
            }

            renderer_begin_frame(SENTRY_CLEAR_READER_BG);
            renderer_draw_current_page();
            renderer_get_status(&rs);
            draw_reader_hud_and_bar(&rs);
            draw_exit_modal();
            draw_achievement_popup();
            draw_toast_overlay();
            renderer_end_frame();
        }
    }

    if (g_open_arch) close_reader_and_save();
    sentry_audio_shutdown();
    sentry_extfs_unmount_all();
    sentry_store_shutdown(&g_store);
    sentry_smb_disconnect();
    sentry_net_shutdown();
    cbz_spu_shutdown();
    ui_gfx_shutdown();
    ui_font_shutdown();
    renderer_shutdown();
    tiny3d_Exit();
    ioPadEnd();
    return 0;
}
