/* ============================================================================
 * sentry_net.c - Cliente HTTP/1.0 Nativo Leve para SENTRYweb (Raspberry Pi 3)
 *                usando PSL1GHT BSD Sockets (SYSMODULE_NET + netInitialize)
 * ============================================================================ */

#include "sentry_net.h"
#include "cbz_config.h"

#include <arpa/inet.h>
#include <malloc.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if CBZ_PLATFORM_PS3
    #include <net/net.h>
    #include <sysmodule/sysmodule.h>
#endif

static int      g_net_mod_loaded = 0;
static int      g_net_ready      = 0;
static uint8_t  g_sw_ip[4]       = { 192, 168, 0, 100 };
static uint16_t g_sw_port        = 8080;
static char     g_sw_user_id[64] = "default";
static char     g_sw_user_pin[32]= "";

void sentry_net_set_user(const char *user_id, const char *pin) {
    if (user_id && user_id[0]) {
        snprintf(g_sw_user_id, sizeof(g_sw_user_id), "%s", user_id);
    } else {
        snprintf(g_sw_user_id, sizeof(g_sw_user_id), "default");
    }
    if (pin && pin[0]) {
        snprintf(g_sw_user_pin, sizeof(g_sw_user_pin), "%s", pin);
    } else {
        g_sw_user_pin[0] = '\0';
    }
}

void sentry_net_get_user(char *out_user_id, size_t uid_sz, char *out_pin, size_t pin_sz) {
    if (out_user_id && uid_sz > 0U) snprintf(out_user_id, uid_sz, "%s", g_sw_user_id);
    if (out_pin && pin_sz > 0U)     snprintf(out_pin, pin_sz, "%s", g_sw_user_pin);
}

static void append_user_headers(char *buf, size_t buf_sz) {
    if (g_sw_user_id[0]) {
        size_t len = strlen(buf);
        snprintf(buf + len, buf_sz - len, "X-Sentry-User: %s\r\n", g_sw_user_id);
    }
    if (g_sw_user_pin[0]) {
        size_t len = strlen(buf);
        snprintf(buf + len, buf_sz - len, "X-Sentry-User-Pin: %s\r\n", g_sw_user_pin);
    }
}

int sentry_net_init(void) {
    if (g_net_ready) return 0;
#if CBZ_PLATFORM_PS3
    if (!g_net_mod_loaded) {
        if (sysModuleLoad(SYSMODULE_NET) != 0) return -1;
        g_net_mod_loaded = 1;
    }
    if (netInitialize() != 0) {
        return -2;
    }
    g_net_ready = 1;
    return 0;
#else
    g_net_ready = 1;
    return 0;
#endif
}

void sentry_net_shutdown(void) {
#if CBZ_PLATFORM_PS3
    if (g_net_ready) {
        netDeinitialize();
        g_net_ready = 0;
    }
    if (g_net_mod_loaded) {
        sysModuleUnload(SYSMODULE_NET);
        g_net_mod_loaded = 0;
    }
#else
    g_net_ready = 0;
#endif
}

int sentry_net_is_ready(void) {
    return g_net_ready;
}

void sentry_net_set_server(const uint8_t ip[4], uint16_t port) {
    if (ip) {
        g_sw_ip[0] = ip[0];
        g_sw_ip[1] = ip[1];
        g_sw_ip[2] = ip[2];
        g_sw_ip[3] = ip[3];
    }
    if (port > 0U) {
        g_sw_port = port;
    }
}

void sentry_net_get_server(uint8_t out_ip[4], uint16_t *out_port) {
    if (out_ip) {
        out_ip[0] = g_sw_ip[0];
        out_ip[1] = g_sw_ip[1];
        out_ip[2] = g_sw_ip[2];
        out_ip[3] = g_sw_ip[3];
    }
    if (out_port) *out_port = g_sw_port;
}

#if CBZ_PLATFORM_PS3
static s32 connect_with_timeout(int timeout_ms) {
    s32 sock = netSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) return -1;

    struct timeval tv;
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    netSetSockOpt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    netSetSockOpt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    /* Modo nao-bloqueante para aplicar timeout no connect() */
    s32 nb = 1;
    netSetSockOpt(sock, SOL_SOCKET, SO_NBIO, &nb, sizeof(nb));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_len    = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(g_sw_port);
    uint32_t ip_u32 = ((uint32_t)g_sw_ip[0] << 24) |
                      ((uint32_t)g_sw_ip[1] << 16) |
                      ((uint32_t)g_sw_ip[2] << 8)  |
                      ((uint32_t)g_sw_ip[3]);
    addr.sin_addr.s_addr = htonl(ip_u32);

    s32 rc = netConnect(sock, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0) {
        int err = net_errno;
        if (err != NET_EINPROGRESS && err != NET_EWOULDBLOCK) {
            netClose(sock);
            return -1;
        }
        struct pollfd pfd;
        pfd.fd      = sock;
        pfd.events  = POLLOUT;
        pfd.revents = 0;
        s32 pr = netPoll(&pfd, 1, timeout_ms);
        if (pr <= 0 || (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            netClose(sock);
            return -1;
        }
        s32 so_err = 0;
        socklen_t slen = sizeof(so_err);
        if (netGetSockOpt(sock, SOL_SOCKET, SO_ERROR, &so_err, &slen) != 0 || so_err != 0) {
            netClose(sock);
            return -1;
        }
    }

    /* Volta para bloqueante com SO_RCVTIMEO / SO_SNDTIMEO ativos */
    nb = 0;
    netSetSockOpt(sock, SOL_SOCKET, SO_NBIO, &nb, sizeof(nb));
    return sock;
}

static int send_all(s32 sock, const uint8_t *data, size_t len) {
    size_t sent = 0U;
    while (sent < len) {
        ssize_t n = netSend(sock, data + sent, len - sent, 0);
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int parse_http_status(const char *hdr, size_t hdr_len) {
    if (!hdr || hdr_len < 12U) return 0;
    const char *sp = (const char *)memchr(hdr, ' ', hdr_len);
    if (!sp || (size_t)(sp - hdr) + 4U > hdr_len) return 0;
    return atoi(sp + 1);
}

int sentry_net_http_get(
    const char *path,
    uint8_t   **out_buf,
    size_t     *out_size,
    size_t      max_bytes,
    int         timeout_ms
) {
    if (out_buf)  *out_buf  = NULL;
    if (out_size) *out_size = 0U;
    if (!g_net_ready || !path || !out_buf || !out_size) return -1;
    if (max_bytes == 0U) max_bytes = 24U * 1024U * 1024U;
    if (timeout_ms <= 0) timeout_ms = 3000;

    s32 sock = connect_with_timeout(timeout_ms);
    if (sock < 0) return -2;

    char req[1024];
    int req_len = snprintf(
        req, sizeof(req),
        "GET %s HTTP/1.0\r\n"
        "Host: %u.%u.%u.%u:%u\r\n"
        "User-Agent: SENTRYps3/1.6\r\n",
        path,
        g_sw_ip[0], g_sw_ip[1], g_sw_ip[2], g_sw_ip[3], (unsigned)g_sw_port
    );
    if (req_len <= 0 || req_len >= (int)sizeof(req)) {
        netClose(sock);
        return -3;
    }
    append_user_headers(req, sizeof(req));
    {
        size_t cur = strlen(req);
        if (cur + 22U >= sizeof(req)) { netClose(sock); return -3; }
        snprintf(req + cur, sizeof(req) - cur, "Connection: close\r\n\r\n");
        req_len = (int)strlen(req);
    }
    if (req_len <= 0 || req_len >= (int)sizeof(req) ||
        send_all(sock, (const uint8_t *)req, (size_t)req_len) != 0) {
        netClose(sock);
        return -3;
    }

    size_t cap  = 64U * 1024U;
    size_t used = 0U;
    uint8_t *raw = (uint8_t *)malloc(cap);
    if (!raw) {
        netClose(sock);
        return -4;
    }

    size_t hard_cap = max_bytes + 16384U;
    for (;;) {
        if (used + 16384U > cap) {
            size_t new_cap = cap * 2U;
            if (new_cap > hard_cap) new_cap = hard_cap;
            if (new_cap <= cap) {
                free(raw);
                netClose(sock);
                return -5;
            }
            uint8_t *nb = (uint8_t *)realloc(raw, new_cap);
            if (!nb) {
                free(raw);
                netClose(sock);
                return -4;
            }
            raw = nb;
            cap = new_cap;
        }
        ssize_t got = netRecv(sock, raw + used, cap - used, 0);
        if (got < 0) {
            free(raw);
            netClose(sock);
            return -6;
        }
        if (got == 0) break;
        used += (size_t)got;
    }
    netClose(sock);

    /* Encontra fim dos cabecalhos HTTP (\r\n\r\n) */
    size_t body_ofs = 0U;
    for (size_t i = 0U; i + 3U < used; ++i) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            body_ofs = i + 4U;
            break;
        }
    }
    if (body_ofs == 0U) {
        free(raw);
        return -7;
    }

    int status = parse_http_status((const char *)raw, body_ofs);
    if (status < 200 || status >= 300) {
        free(raw);
        return -100 - status;
    }

    size_t body_len = used - body_ofs;
    if (body_len > max_bytes) {
        free(raw);
        return -5;
    }

    /* Aloca bloco final alinhado a 128B (+1 byte NUL para seguranca de strings JSON) */
    size_t aligned_sz = cbz_align_up(body_len + 1U, CBZ_RSX_ADDR_ALIGN);
    uint8_t *body = (uint8_t *)memalign(CBZ_RSX_ADDR_ALIGN, aligned_sz);
    if (!body) {
        free(raw);
        return -4;
    }
    if (body_len > 0U) memcpy(body, raw + body_ofs, body_len);
    body[body_len] = '\0';
    free(raw);

    *out_buf  = body;
    *out_size = body_len;
    return 0;
}

int sentry_net_http_post_json_resp(
    const char *path,
    const char *json_body,
    uint8_t   **out_buf,
    size_t     *out_size,
    int         timeout_ms
) {
    if (out_buf)  *out_buf  = NULL;
    if (out_size) *out_size = 0U;
    if (!g_net_ready || !path || !json_body) return -1;
    if (timeout_ms <= 0) timeout_ms = 2500;

    s32 sock = connect_with_timeout(timeout_ms);
    if (sock < 0) return -2;

    size_t blen = strlen(json_body);
    char hdr[1024];
    int hlen = snprintf(
        hdr, sizeof(hdr),
        "POST %s HTTP/1.0\r\n"
        "Host: %u.%u.%u.%u:%u\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %u\r\n",
        path,
        g_sw_ip[0], g_sw_ip[1], g_sw_ip[2], g_sw_ip[3], (unsigned)g_sw_port,
        (unsigned)blen
    );
    if (hlen <= 0 || hlen >= (int)sizeof(hdr)) { netClose(sock); return -3; }
    append_user_headers(hdr, sizeof(hdr));
    {
        size_t cur = strlen(hdr);
        if (cur + 22U >= sizeof(hdr)) { netClose(sock); return -3; }
        snprintf(hdr + cur, sizeof(hdr) - cur, "Connection: close\r\n\r\n");
        hlen = (int)strlen(hdr);
    }
    if (send_all(sock, (const uint8_t *)hdr, (size_t)hlen) != 0 ||
        (blen > 0U && send_all(sock, (const uint8_t *)json_body, blen) != 0)) {
        netClose(sock);
        return -3;
    }

    char resp[4096];
    size_t used = 0U;
    while (used + 1U < sizeof(resp)) {
        ssize_t got = netRecv(sock, resp + used, sizeof(resp) - 1U - used, 0);
        if (got <= 0) break;
        used += (size_t)got;
    }
    netClose(sock);
    if (used == 0U) return -4;
    resp[used] = '\0';

    size_t body_ofs = 0U;
    for (size_t i = 0U; i + 3U < used; ++i) {
        if (resp[i] == '\r' && resp[i + 1] == '\n' && resp[i + 2] == '\r' && resp[i + 3] == '\n') {
            body_ofs = i + 4U;
            break;
        }
    }
    int status = parse_http_status(resp, body_ofs ? body_ofs : used);
    if (out_buf && out_size && body_ofs > 0U && used > body_ofs) {
        size_t bl = used - body_ofs;
        uint8_t *b = (uint8_t *)malloc(bl + 1U);
        if (b) {
            memcpy(b, resp + body_ofs, bl);
            b[bl] = '\0';
            *out_buf  = b;
            *out_size = bl;
        }
    }
    return (status >= 200 && status < 300) ? 0 : (-100 - status);
}

int sentry_net_http_post_json(const char *path, const char *json_body, int timeout_ms) {
    return sentry_net_http_post_json_resp(path, json_body, NULL, NULL, timeout_ms);
}
#else
int sentry_net_http_get(const char *path, uint8_t **out_buf, size_t *out_size, size_t max_bytes, int timeout_ms) {
    (void)path; (void)out_buf; (void)out_size; (void)max_bytes; (void)timeout_ms;
    return -1;
}
int sentry_net_http_post_json_resp(const char *path, const char *json_body, uint8_t **out_buf, size_t *out_size, int timeout_ms) {
    (void)path; (void)json_body; (void)timeout_ms;
    if (out_buf) *out_buf = NULL;
    if (out_size) *out_size = 0U;
    return -1;
}
int sentry_net_http_post_json(const char *path, const char *json_body, int timeout_ms) {
    (void)path; (void)json_body; (void)timeout_ms;
    return -1;
}
#endif
