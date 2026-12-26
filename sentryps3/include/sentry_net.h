#ifndef SENTRY_NET_H
#define SENTRY_NET_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Inicializa/encerra pilha de rede do PS3 (SYSMODULE_NET + netInitialize) */
int  sentry_net_init(void);
void sentry_net_shutdown(void);
int  sentry_net_is_ready(void);

/* Configura IPv4 e Porta do servidor SENTRYweb (ex: 192.168.0.100:8080) */
void sentry_net_set_server(const uint8_t ip[4], uint16_t port);
void sentry_net_get_server(uint8_t out_ip[4], uint16_t *out_port);

/* Configura perfil de usuario SENTRYweb (X-Sentry-User e X-Sentry-User-Pin) */
void sentry_net_set_user(const char *user_id, const char *pin);
void sentry_net_get_user(char *out_user_id, size_t uid_sz, char *out_pin, size_t pin_sz);

/* HTTP GET em memoria alinhada a 128 bytes (pronta para SPU jpgdec/pngdec).
 * Retorna 0 em HTTP 200 OK; negativo em erro/timeout. Caller libera *out_buf com free(). */
int sentry_net_http_get(
    const char *path,
    uint8_t   **out_buf,
    size_t     *out_size,
    size_t      max_bytes,
    int         timeout_ms
);

/* HTTP POST JSON leve (ex: sincronizar progresso de capitulo no SENTRYweb).
 * Retorna 0 em HTTP 2xx; negativo em erro/timeout. */
int sentry_net_http_post_json(
    const char *path,
    const char *json_body,
    int         timeout_ms
);

/* HTTP POST JSON com leitura do corpo da resposta (ex: /api/users/verify).
 * Retorna 0 em HTTP 2xx; negativo em erro/HTTP >= 300. Caller libera *out_buf com free(). */
int sentry_net_http_post_json_resp(
    const char *path,
    const char *json_body,
    uint8_t   **out_buf,
    size_t     *out_size,
    int         timeout_ms
);

#ifdef __cplusplus
}
#endif

#endif /* SENTRY_NET_H */
