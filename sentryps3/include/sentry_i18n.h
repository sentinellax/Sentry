#ifndef SENTRY_I18N_H
#define SENTRY_I18N_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum SentryLang {
    LANG_PT    = 0, /* Portugues (BR) */
    LANG_EN    = 1, /* English */
    LANG_ES    = 2, /* Espanol */
    LANG_IT    = 3, /* Italiano */
    LANG_FR    = 4, /* Francais */
    LANG_DE    = 5, /* Deutsch */
    LANG_TR    = 6, /* Turkce */
    LANG_RU    = 7, /* Russkiy */
    LANG_KO    = 8, /* Hangugeo */
    LANG_JA    = 9, /* Nihongo */
    LANG_COUNT = 10
} SentryLang;

typedef enum UiStrId {
    /* Abas principais */
    STR_TAB_SHELF = 0,
    STR_TAB_HISTORY,
    STR_TAB_CENTRAL,
    STR_TAB_EXPLORE,
    STR_TAB_SETTINGS,

    /* Pilulas e Status */
    STR_PILL_ALL,
    STR_PILL_READING,
    STR_PILL_PLAN,
    STR_PILL_DONE,
    STR_PILL_FAV,
    STR_SORT_NAME,
    STR_SORT_DATE,
    STR_STATUS_PLAN,
    STR_STATUS_READING,
    STR_STATUS_DONE,

    /* Estante & Em Andamento */
    STR_IN_PROGRESS,
    STR_QUICK_RESUME,
    STR_EMPTY_TITLE,
    STR_EMPTY_SUB1,
    STR_EMPTY_SUB2,

    /* Detalhes da Obra & Sinopse */
    STR_SYNOPSIS,
    STR_READ_FULL,
    STR_TRANSLATING,
    STR_NO_SYNOPSIS,
    STR_CHAPTERS_AVAIL,
    STR_READ_CAP,
    STR_DONE_BADGE,
    STR_FAVORITE,
    STR_CONFIRM,
    STR_CLOSE,
    STR_BACK,
    STR_OPEN,
    STR_SERIES_MENU,
    STR_FORMAT,
    STR_PILLS,
    STR_SORT,
    STR_RESUME,

    /* Modos de Leitura */
    STR_MODE_WESTERN,
    STR_MODE_MANGA,
    STR_MODE_DOUBLE,
    STR_MODE_WEBTOON,

    /* Historico & Central */
    STR_HIST_HEADER,
    STR_HIST_EMPTY,
    STR_CONQUESTS,

    /* Ajustes */
    STR_SET_HEADER,
    STR_SET_LANG,
    STR_SET_MUSIC,
    STR_SET_NTFS,
    STR_SET_HAPTIC,
    STR_SET_POPUP,
    STR_SET_CROP,
    STR_SET_MODE,
    STR_SET_SENTRYWEB,
    STR_SET_SMB,
    STR_SET_RESCAN,
    STR_SET_CLEARCACHE,

    /* Barra do Leitor & Modal MP3 */
    STR_RD_TOC_TITLE,
    STR_RD_MODE_PREFIX,
    STR_RD_FIT_WIDTH,
    STR_RD_FIT_HEIGHT,
    STR_RD_CH_DONE,
    STR_RD_MARK_DONE,
    STR_RD_TOC_OPEN,
    STR_RD_TOC_CLOSE,
    STR_RD_MUSIC,
    STR_RD_MUSIC_ON,
    STR_RD_MUSIC_TITLE,
    STR_RD_MUSIC_EMPTY1,
    STR_RD_MUSIC_EMPTY2,
    STR_RD_PLAYING,
    STR_RD_MUSIC_LEGEND,
    STR_RD_PAGE_STEP,

    /* Rodapes & Popup de Conquista */
    STR_ACH_UNLOCKED,
    STR_FT_OPEN_CONFIRM,
    STR_FT_FULL_SYN,
    STR_FT_ACT_CHAPS,
    STR_FT_RESUME_CH,
    STR_FT_SWITCH_TAB,
    STR_FT_INSPECT_ACH,
    STR_FT_ADD_SHELF,
    STR_FT_MP3_FOLDER,
    STR_FT_CONFIG_RUN,
    STR_FT_TOGGLE_NET,

    /* Perfis de Leitor */
    STR_PROF_CURIOUS,
    STR_PROF_UNSTOPPABLE,
    STR_PROF_FOCUSED,
    STR_PROF_DEVOURER,
    STR_PROF_MASTER,
    STR_PROF_NIGHT_OWL,
    STR_PROF_AFTERNOON,
    STR_PROF_EARLY_BIRD,

    /* Ocultar Obras Manualmente */
    STR_SET_SHOW_HIDDEN,
    STR_SET_SHOW_HIDDEN_TIP,
    STR_BTN_HIDE,
    STR_BTN_UNHIDE,
    STR_TOAST_HIDDEN,
    STR_TOAST_UNHIDDEN,
    STR_BADGE_HIDDEN,

    /* Avanco Automatico de Capitulo */
    STR_SET_AUTO_ADV,
    STR_SET_AUTO_ADV_TIP,
    STR_TOAST_NEXT_CHAP,

    /* Central, Progresso de Conquistas, Secoes e Saida */
    STR_ACH_UNLOCKED_BADGE,
    STR_KPI_SERIES,
    STR_KPI_PAGES,
    STR_KPI_CHAPS,
    STR_KPI_TIME,
    STR_KPI_STREAK,
    STR_KPI_DAYS,
    STR_ACH_P_STREAK,
    STR_ACH_P_PAGES,
    STR_ACH_P_NIGHT,
    STR_ACH_P_MORN,
    STR_ACH_P_CHAPS,
    STR_ACH_P_SERIES,
    STR_ACH_P_INIT,
    STR_ACH_P_DONE1,
    STR_ACH_P_FMTS,
    STR_ACH_P_MINS,
    STR_ACH_P_HRS,
    STR_ACH_P_FAVS,
    STR_SET_SEC_READ,
    STR_SET_SEC_NET,
    STR_SET_SEC_SYS,
    STR_SET_SW_PROFILE,
    STR_SET_SW_PROFILE_TIP,
    STR_SET_EXIT,
    STR_SET_EXIT_TIP,
    STR_EXIT_TITLE,
    STR_EXIT_SUB,
    STR_EXIT_CANCEL,
    STR_EXIT_CONFIRM,
    STR_PROF_MODAL_TITLE,
    STR_EXP_ROOT,
    STR_EXP_HDD,
    STR_EXP_USB,
    STR_EXP_LAN,
    STR_PAGE_SHORT,
    STR_SET_CHAP_COVERS,
    STR_SET_CHAP_COVERS_TIP,
    STR_SET_SPU_DXT1,
    STR_SET_SPU_DXT1_TIP,

    STR_COUNT
} UiStrId;

void        sentry_i18n_set_lang(SentryLang lang);
SentryLang  sentry_i18n_get_lang(void);
const char *sentry_lang_code(SentryLang lang);
const char *sentry_lang_label(SentryLang lang);
const char *tr(UiStrId id);
const char *sentry_i18n_ach_title(int idx);
const char *sentry_i18n_ach_desc(int idx);

#ifdef __cplusplus
}
#endif

#endif /* SENTRY_I18N_H */
