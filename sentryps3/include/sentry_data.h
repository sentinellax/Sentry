#ifndef SENTRY_DATA_H
#define SENTRY_DATA_H

#include <stddef.h>
#include <stdint.h>
#include "cbz_loader.h"
#include "renderer.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SENTRY_MAX_SERIES           256
#define SENTRY_MAX_CHAPTERS_PER_SER 256
#define SENTRY_MAX_SCAN_DIRS        8
#define SENTRY_ACHIEVEMENT_COUNT    16
#define SENTRY_COVER_CACHE_SLOTS    64
#define SENTRY_PATH_MAX             512

typedef enum SentryFormat {
    FMT_CBZ  = 0,
    FMT_IMG  = 1,
    FMT_CBR  = 2,   /* Arquitetura modular preparada */
    FMT_PDF  = 3,
    FMT_EPUB = 4,
    FMT_MOBI = 5,
    FMT_SENT = 6
} SentryFormat;

typedef enum ReadingStatus {
    STATUS_PLAN    = 0, /* Vou Ler (Ambar #F59E0B) */
    STATUS_READING = 1, /* Lendo (Ciano #06B6D4) */
    STATUS_DONE    = 2  /* Concluido / Lido (Esmeralda #10B981) */
} ReadingStatus;

typedef enum ShelfPill {
    PILL_ALL     = 0,   /* [ Todos ] */
    PILL_READING = 1,   /* [ Lendo ] */
    PILL_PLAN    = 2,   /* [ Vou Ler ] */
    PILL_DONE    = 3,   /* [ Concluidos ] */
    PILL_FAV     = 4,   /* [ * Fav ] */
    PILL_COUNT   = 5
} ShelfPill;

typedef enum SortMode {
    SORT_BY_NAME = 0,
    SORT_BY_DATE = 1
} SortMode;

typedef struct SentryChapter {
    char         title[160];
    char         path[SENTRY_PATH_MAX];
    SentryFormat format;
    uint32_t     current_page;
    uint32_t     total_pages;
    int          is_finished;
    uint64_t     last_read_ts;      /* Unix timestamp em segundos */
    int          cover_failed;      /* Evita retentar miniatura corrompida todo frame */
} SentryChapter;

typedef struct SentrySeries {
    char           id[SENTRY_PATH_MAX]; /* Chave unica (caminho da pasta/arquivo ou sw://<id>) */
    char           title[160];
    char           cover_path[SENTRY_PATH_MAX];
    SentryFormat   format;
    ReadingStatus  status;
    int            manual_status;       /* 1 se o usuario definiu Vou Ler/Lendo manualmente */
    int            is_favorite;
    int            is_hidden;
    uint64_t       last_read_ts;
    SentryChapter *chapters;
    int            chapter_count;
    int            chapters_read;
    int            cover_failed;        /* Evita retentar capa corrompida todo frame */
    int            is_remote;           /* 1 se sincronizada do servidor SENTRYweb (Pi 3) */
    int            remote_chapters_loaded;
    char           remote_id[64];       /* ID da serie no SENTRYweb */
    int            has_custom_read_mode;/* 1 se esta obra tem modo de leitura proprio salvo */
    ReadMode       custom_read_mode;    /* Modo salvo individualmente para esta obra */
    int            progress_percent;    /* 0..100 (SENTRYweb ou calculado localmente) */
    char           next_chapter_title[128]; /* Titulo do proximo/atual capitulo (SENTRYweb) */
    int            in_prog_percent;     /* 0..100 do capitulo em andamento */
    int            in_prog_remaining;   /* Paginas restantes no capitulo em andamento */
    char           author[96];          /* Autor (SENTRYweb ou online) */
    char           genres[128];         /* Generos separados por virgula */
    char           synopsis[1024];      /* Sinopse limpa (SENTRYweb, cache ou online) */
    int            synopsis_tried;      /* Evita refazer busca online repetida */
} SentrySeries;

typedef struct SentryAchievement {
    const char *id;
    const char *tag;            /* Sigla/icone visual */
    const char *title;
    const char *description;
    char        progress_text[96];
    int         unlocked;
} SentryAchievement;

typedef struct SentryStats {
    uint64_t total_time_ms;
    uint32_t total_pages_read;
    uint32_t total_chapters_finished;
    uint32_t current_streak_days;
    uint32_t best_streak_days;
    uint32_t active_days_count;
    uint32_t slot_morning;
    uint32_t slot_afternoon;
    uint32_t slot_night;
    char     last_read_date[16]; /* YYYY-MM-DD */
    uint32_t formats_read_mask;  /* Bitmask de SentryFormat lidos */
    uint32_t notified_mask;      /* Bitmask das 16 conquistas ja notificadas */
    int      silent_init_done;   /* Evita re-pipocar conquistas antigas */
} SentryStats;

typedef struct SentrySettings {
    int      haptic_enabled;
    int      ach_popup_enabled;
    int      auto_crop_enabled;
    int      auto_advance_chapter; /* 1=ON por padrao, avanca para o proximo capitulo na ultima pagina */
    int      dimmer_percent;     /* 0 .. 75 */
    int      language;           /* SentryLang: 0=pt, 1=en, 2=es, 3=it, 4=fr, 5=de */
    int      music_enabled;      /* 0=OFF por padrao, 1=toca MP3 em segundo plano */
    int      music_volume;       /* 10..100 (padrao 60%) */
    char     music_dir[SENTRY_PATH_MAX]; /* Pasta customizada de MP3 (opcional) */
    int      ntfs_enabled;       /* 0=OFF por padrao, 1=monta USB NTFS/exFAT */
    int      show_hidden_enabled;/* 0=OFF por padrao, 1=exibe obras marcadas como ocultas */
    int      chapter_individual_covers; /* 1=ON por padrao, capa real por capitulo no indice */
    int      spu_dxt1_enabled;          /* 0=OFF por padrao, comprime CBZ/WebP para DXT1 em tempo real */
    ReadMode default_read_mode;
    SortMode pill_sort[PILL_COUNT];
    char     scan_dirs[SENTRY_MAX_SCAN_DIRS][SENTRY_PATH_MAX];
    int      scan_dir_count;
    int      sentryweb_enabled;
    uint8_t  sentryweb_ip[4];    /* Ex: 192.168.0.100 (Raspberry Pi 3 / PC) */
    uint16_t sentryweb_port;     /* Ex: 8080 */
    char     sentryweb_user_id[64];   /* Perfil ativo SENTRYweb (ex: "default") */
    char     sentryweb_user_name[64]; /* Nome amigavel do perfil ativo */
    char     sentryweb_user_pin[32];  /* PIN do perfil ativo (se houver) */
    int      smb_enabled;        /* 0 = desligado por padrao (zero custo no boot) */
    uint8_t  smb_ip[4];          /* Ex: 192.168.0.100 (NAS / Windows) */
    char     smb_share[64];      /* Ex: "MANGAS" */
    char     smb_subdir[128];    /* Subpasta opcional no share */
    char     smb_user[64];       /* Vazio = guest */
    char     smb_pass[64];       /* Senha opcional */
} SentrySettings;

typedef struct AchievementPopup {
    int   active;
    int   ach_index;
    float timer;                 /* Segundos restantes (ex: 4.5s) */
    float anim_progress;         /* 0.0 -> 1.0 slide-in/out */
} AchievementPopup;

typedef struct CoverTexHandle {
    int      valid;
    uint32_t rsx_offset;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
} CoverTexHandle;

typedef struct SentryStore {
    SentrySeries      series[SENTRY_MAX_SERIES];
    int               series_count;
    SentryStats       stats;
    SentrySettings    settings;
    SentryAchievement achievements[SENTRY_ACHIEVEMENT_COUNT];
    AchievementPopup  popup;
    int               popup_queue[SENTRY_ACHIEVEMENT_COUNT];
    int               popup_queue_count;
    /* Espelho de estatisticas e conquistas sincronizadas do SENTRYweb (/api/stats) */
    int               sw_stats_valid;
    uint64_t          sw_total_time_ms;
    uint32_t          sw_total_pages_read;
    uint32_t          sw_total_chapters_finished;
    uint32_t          sw_current_streak_days;
    uint32_t          sw_best_streak_days;
    char              sw_profile_title[96];
    int               sw_ach_unlocked[SENTRY_ACHIEVEMENT_COUNT];
    char              sw_ach_progress[SENTRY_ACHIEVEMENT_COUNT][96];
} SentryStore;

/* Inicializacao, Scan e Persistencia JSON */
void sentry_store_init(SentryStore *st);
void sentry_store_shutdown(SentryStore *st);
void sentry_store_load_json(SentryStore *st);
void sentry_store_save_json(const SentryStore *st);
void sentry_store_scan_library(SentryStore *st);
void sentry_store_add_scan_dir(SentryStore *st, const char *dir_path);
typedef struct SentrySwUser {
    char id[64];
    char name[64];
    int  has_pin;
    int  is_admin;
} SentrySwUser;

int  sentry_sw_fetch_users(SentrySwUser *out_users, int max_users);
int  sentry_sw_verify_user(const char *user_id, const char *pin);

int  sentry_store_sync_sentryweb(SentryStore *st);
int  sentry_store_sync_smb(SentryStore *st);
int  sentry_store_ensure_remote_chapters(SentryStore *st, int series_idx);
int  sentry_store_ensure_synopsis(SentryStore *st, int series_idx);

/* Operacoes de Ciclo de Leitura (1:1 SENTRYdroid) */
void sentry_series_set_status(SentryStore *st, int series_idx, ReadingStatus new_status);
int  sentry_series_toggle_done(SentryStore *st, int series_idx); /* Retorna 1=marcou tudo, 0=desmarcou */
void sentry_series_toggle_favorite(SentryStore *st, int series_idx);
void sentry_series_toggle_hidden(SentryStore *st, int series_idx);
int  sentry_store_count_hidden(const SentryStore *st);
int  sentry_series_get_resume_chapter(const SentrySeries *s);
int  sentry_series_get_progress_percent(const SentrySeries *s);

/* Registro de leitura, Estatisticas e 16 Conquistas */
void sentry_record_session(SentryStore *st, uint64_t duration_ms);
void sentry_record_page_progress(
    SentryStore *st,
    int          series_idx,
    int          chapter_idx,
    uint32_t     current_page,
    uint32_t     total_pages,
    int          pages_turned_delta
);
void sentry_recompute_achievements(SentryStore *st, int allow_popup);
void sentry_update_popup(SentryStore *st, float dt);

/* Cache de Capas na VRAM (LRU) + Cache Persistente em Disco (USRDIR/cache/) */
CoverTexHandle sentry_cover_get_or_queue(SentryStore *st, int series_idx);
CoverTexHandle sentry_cover_get_or_queue_path(const char *path, int *failed_flag);
void           sentry_cover_process_one_pending(SentryStore *st);
void           sentry_cover_clear_cache(void);
int            sentry_cover_clear_disk_cache(SentryStore *st);

/* Resposta Tatil DualShock 3 (ioPadSetActDirect) */
void sentry_haptic_trigger_chapter(const SentrySettings *cfg);
void sentry_haptic_trigger_series_done(const SentrySettings *cfg);
void sentry_haptic_trigger_achievement(const SentrySettings *cfg);
void sentry_haptic_update(float dt);
void sentry_haptic_stop_all(void);

/* Helpers de formato e cor */
const char *sentry_format_name(SentryFormat fmt);
uint32_t    sentry_format_color(SentryFormat fmt);
const char *sentry_status_name(ReadingStatus st);
uint32_t    sentry_status_color(ReadingStatus st);
const char *sentry_reader_profile_title(const SentryStore *st);

#ifdef __cplusplus
}
#endif

#endif /* SENTRY_DATA_H */
