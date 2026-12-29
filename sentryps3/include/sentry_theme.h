#ifndef SENTRY_THEME_H
#define SENTRY_THEME_H

#include <stdint.h>

#ifndef SENTRY_VERSION_STR
#define SENTRY_VERSION_STR          "v1.0.0"
#endif

/* ============================================================================
 * Paleta OLED 1:1 do SENTRYdroid (CoverDroid/res/values/colors.xml)
 *
 * Convencao Tiny3D:
 *   - tiny3d_Clear()       usa 0xAARRGGBB
 *   - tiny3d_VertexColor() usa 0xRRGGBBAA
 *   - SetFontColor()       usa 0xRRGGBBAA
 * ============================================================================ */

/* Clear color (0xAARRGGBB) */
#define SENTRY_CLEAR_OLED_BLACK     0xFF040509U
#define SENTRY_CLEAR_READER_BG      0xFF050608U

/* Superficies OLED Navy Premium (0xRRGGBBAA) */
#define COL_OLED_BLACK              0x040509FFU  /* #040509 */
#define COL_OLED_SURFACE            0x0B0F19FFU  /* #0B0F19 */
#define COL_OLED_CARD               0x101522FFU  /* #101522 */
#define COL_OLED_CARD_ELEVATED      0x162033FFU  /* #162033 */
#define COL_OLED_BORDER             0x1E293BFFU  /* #1E293B */
#define COL_OLED_BORDER_LIGHT       0x2A3950FFU  /* #2A3950 */
#define COL_PROGRESS_TRACK          0x1E293BFFU  /* #1E293B */
#define COL_OVERLAY_SCRIM           0x04060CD2U  /* #04060C ~82% */

/* Acentos Neon SENTRY (Ciano + Roxo do icone oficial) */
#define COL_CYAN_ACCENT             0x00E5FFFFU  /* #00E5FF */
#define COL_CYAN_DARK               0x00B4D8FFU  /* #00B4D8 */
#define COL_CYAN_GLOW               0x00E5FF42U  /* #4200E5FF */
#define COL_PURPLE_ACCENT           0xA855F7FFU  /* #A855F7 */

/* Texto */
#define COL_TEXT_PRIMARY            0xF8FAFCFFU  /* #F8FAFC */
#define COL_TEXT_SECONDARY          0x94A3B8FFU  /* #94A3B8 */
#define COL_TEXT_MUTED              0x475569FFU  /* #475569 */

/* Status Semanticos */
#define COL_STATUS_DONE             0x10B981FFU  /* #10B981 Concluido / Lido */
#define COL_STATUS_DONE_BG          0x10B98130U
#define COL_STATUS_READING          0x06B6D4FFU  /* #06B6D4 Lendo */
#define COL_STATUS_READING_BG       0x06B6D430U
#define COL_STATUS_PLAN             0xF59E0BFFU  /* #F59E0B Vou Ler / Favorito */
#define COL_STATUS_PLAN_BG          0xF59E0B30U
#define COL_STATUS_ERROR            0xF43F5EFFU  /* #F43F5E Erro */

/* Badges de Formato */
#define COL_BADGE_CBZ               0x06B6D4FFU  /* #06B6D4 */
#define COL_BADGE_CBR               0xA855F7FFU  /* #A855F7 */
#define COL_BADGE_PDF               0xF43F5EFFU  /* #F43F5E */
#define COL_BADGE_EPUB              0x10B981FFU  /* #10B981 */
#define COL_BADGE_IMG               0xEAB308FFU  /* #EAB308 */
#define COL_BADGE_MOBI              0xF97316FFU  /* #F97316 */
#define COL_BADGE_SENT              0x00E5FFFFU  /* #00E5FF */

/* Camadas Z explicitas (no Tiny3D 2D: Z menor fica NA FRENTE de Z maior!) */
#define Z_BG                        100.0f
#define Z_CARD                      80.0f
#define Z_CARD_BORDER               75.0f
#define Z_COVER                     70.0f
#define Z_BADGE                     60.0f
#define Z_TEXT                      50.0f
#define Z_HEADER_BG                 40.0f
#define Z_HEADER_TEXT               35.0f
#define Z_MODAL_SCRIM               25.0f
#define Z_MODAL_BG                  20.0f
#define Z_MODAL_BORDER              18.0f
#define Z_MODAL_TEXT                15.0f
#define Z_TOAST_BG                  8.0f
#define Z_TOAST_BORDER              6.0f
#define Z_TOAST_TEXT                4.0f

#endif /* SENTRY_THEME_H */
