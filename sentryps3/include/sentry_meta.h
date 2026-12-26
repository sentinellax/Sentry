#ifndef SENTRY_META_H
#define SENTRY_META_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Remove tags HTML (<br>, <i>, etc.) e normaliza quebras de linha/espacos.
 */
void sentry_meta_sanitize_text(const char *src, char *dst, size_t dst_sz);

/**
 * Busca sinopse/autor/generos (cache HD -> mbedTLS HTTPS online se local/USB)
 * e traduz para target_lang em thread PPU background (NUNCA trava a UI!).
 * Retorna 1 se HIT imediato do cache em disco, 0 se iniciou thread background, <0 se erro/ocupado.
 */
int sentry_meta_request_ptbr_async(
    int         series_idx,
    const char *series_title,
    const char *raw_synopsis,
    const char *target_lang,
    char       *out_author,
    size_t      author_sz,
    char       *out_genres,
    size_t      genres_sz,
    char       *out_cached_syn,
    size_t      out_sz
);

/**
 * Verifica (sem bloquear) se o worker background terminou.
 * Retorna 1 se ha resultado pronto, 0 caso contrario.
 */
int sentry_meta_poll_ptbr_result(
    int    *out_series_idx,
    char   *out_author,
    size_t  author_sz,
    char   *out_genres,
    size_t  genres_sz,
    char   *out_syn,
    size_t  syn_sz
);

/**
 * Retorna 1 se ha uma busca/traducao em andamento no background.
 */
int sentry_meta_is_busy(void);

#ifdef __cplusplus
}
#endif

#endif /* SENTRY_META_H */
