#ifndef SENTRY_AUDIO_H
#define SENTRY_AUDIO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Inicializa o subsistema de audio do PS3 (libaudio 48kHz stereo) e escaneia
 * arquivos .mp3 em /dev_hdd0/MUSIC, USRDIR/music e /dev_usb000/MUSIC.
 */
int  sentry_audio_init(void);
void sentry_audio_shutdown(void);

/* Escaneia novamente as pastas de musica (.mp3) e permite pasta customizada */
void sentry_audio_set_custom_dir(const char *dir_path);
int  sentry_audio_rescan(void);

/* Liga/desliga reproducao em segundo plano */
void sentry_audio_set_enabled(int enabled);
int  sentry_audio_is_enabled(void);

/* Volume de 10 a 100% */
void sentry_audio_set_volume(int vol_percent);
int  sentry_audio_get_volume(void);

/* Pula para a proxima faixa ou seleciona uma faixa especifica da lista */
void sentry_audio_next_track(void);
void sentry_audio_select_track(int index);

/* Informacoes da playlist e faixa atual */
int  sentry_audio_get_track_count(void);
int  sentry_audio_get_current_index(void);
void sentry_audio_get_track_title(int index, char *out, size_t out_sz);
void sentry_audio_get_current_title(char *out, size_t out_sz);

#ifdef __cplusplus
}
#endif

#endif /* SENTRY_AUDIO_H */
