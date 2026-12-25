/* ============================================================================
 * sentry_meta.c - Tradutor Multi-Idioma Assincrono (Thread PPU + BSD HTTP)
 *                 100% Anti-Congelamento (zero SSL/TLS, timeout rigido 3.5s)
 *                 Cache persistente em /dev_hdd0/game/SNTR00001/USRDIR/cache/
 * ============================================================================ */

#include "sentry_meta.h"
#include "sentry_net.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <net/net.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/mutex.h>
#include <sys/thread.h>

#include <json-c/json.h>

#define SENTRY_SYN_CACHE_DIR "/dev_hdd0/game/SNTR00001/USRDIR/cache"

static uint64_t fnv1a_lower(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    if (!s) return h;
    while (*s) {
        h ^= (uint64_t)(unsigned char)tolower((unsigned char)*s++);
        h *= 1099511628211ULL;
    }
    return h;
}

void sentry_meta_sanitize_text(const char *src, char *dst, size_t dst_sz) {
    if (!dst || dst_sz == 0U) return;
    dst[0] = '\0';
    if (!src) return;

    size_t out = 0U;
    int in_tag = 0;
    int prev_space = 1;
    while (*src && out + 1U < dst_sz) {
        unsigned char c = (unsigned char)*src;
        if (c == '<') {
            if ((src[1] == 'b' || src[1] == 'B') && (src[2] == 'r' || src[2] == 'R')) {
                if (out > 0U && dst[out - 1U] != '\n') {
                    dst[out++] = '\n';
                    prev_space = 1;
                }
            }
            in_tag = 1;
            src++;
            continue;
        }
        if (in_tag) {
            if (c == '>') in_tag = 0;
            src++;
            continue;
        }
        if (c == '&') {
            if (strncmp(src, "&quot;", 6) == 0) { dst[out++] = '"';  src += 6; prev_space = 0; continue; }
            if (strncmp(src, "&#039;", 6) == 0) { dst[out++] = '\''; src += 6; prev_space = 0; continue; }
            if (strncmp(src, "&apos;", 6) == 0) { dst[out++] = '\''; src += 6; prev_space = 0; continue; }
            if (strncmp(src, "&amp;",  5) == 0) { dst[out++] = '&';  src += 5; prev_space = 0; continue; }
            if (strncmp(src, "&lt;",   4) == 0) { dst[out++] = '<';  src += 4; prev_space = 0; continue; }
            if (strncmp(src, "&gt;",   4) == 0) { dst[out++] = '>';  src += 4; prev_space = 0; continue; }
        }
        if ((c & 0xF8U) == 0xF0U) {
            src++;
            for (int k = 0; k < 3 && (((unsigned char)*src) & 0xC0U) == 0x80U; ++k) src++;
            continue;
        }
        if (c == '\r') { src++; continue; }
        if (c == '\n') {
            if (out > 0U && dst[out - 1U] != '\n') {
                dst[out++] = '\n';
                prev_space = 1;
            }
            src++;
            continue;
        }
        if (c == ' ' || c == '\t') {
            if (!prev_space) {
                dst[out++] = ' ';
                prev_space = 1;
            }
            src++;
            continue;
        }
        dst[out++] = (char)c;
        prev_space = 0;
        src++;
    }
    while (out > 0U && (dst[out - 1U] == ' ' || dst[out - 1U] == '\n')) out--;
    dst[out] = '\0';
}

static void clean_manga_title(const char *raw, char *out, size_t out_sz) {
    if (!out || out_sz == 0U) return;
    out[0] = '\0';
    if (!raw) return;

    size_t p = 0U;
    int in_br = 0, in_par = 0, prev_sp = 1;
    for (const char *s = raw; *s && p + 1U < out_sz; ++s) {
        if (*s == '[') { in_br++; continue; }
        if (*s == ']') { if (in_br > 0) in_br--; continue; }
        if (*s == '(') { in_par++; continue; }
        if (*s == ')') { if (in_par > 0) in_par--; continue; }
        if (in_br > 0 || in_par > 0) continue;
        char c = (*s == '_' || *s == '~') ? ' ' : *s;
        if (c == ' ' || c == '\t') {
            if (!prev_sp) { out[p++] = ' '; prev_sp = 1; }
        } else {
            out[p++] = c;
            prev_sp = 0;
        }
    }
    while (p > 0U && out[p - 1U] == ' ') p--;
    out[p] = '\0';
    if (out[0] == '\0') snprintf(out, out_sz, "%s", raw);
}

static void url_encode(const char *src, char *dst, size_t dst_sz) {
    static const char hex[] = "0123456789ABCDEF";
    size_t p = 0U;
    while (*src && p + 4U < dst_sz) {
        unsigned char c = (unsigned char)*src++;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[p++] = (char)c;
        } else {
            dst[p++] = '%';
            dst[p++] = hex[(c >> 4) & 0xFU];
            dst[p++] = hex[c & 0xFU];
        }
    }
    dst[p] = '\0';
}

static int tcp_connect_timeout(const char *host, uint16_t port, int timeout_ms) {
    struct hostent *he = gethostbyname(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) return -1;

    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) return -1;

    struct timeval tv;
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    memcpy(&addr.sin_addr, he->h_addr_list[0], 4);

    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval ctv = tv;
        if (select(fd + 1, NULL, &wfds, NULL, &ctv) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }
    if (fl >= 0) fcntl(fd, F_SETFL, fl);
    return fd;
}

static char *http_get_plain_host(const char *host, uint16_t port, const char *path_query, int timeout_ms) {
    int fd = tcp_connect_timeout(host, port, timeout_ms);
    if (fd < 0) return NULL;

    char *req = (char *)malloc(4096U);
    if (!req) { close(fd); return NULL; }
    int rlen = snprintf(req, 4096U,
                        "GET %s HTTP/1.0\r\n"
                        "Host: %s\r\n"
                        "User-Agent: Mozilla/5.0\r\n"
                        "Connection: close\r\n\r\n",
                        path_query, host);
    if (rlen <= 0 || rlen >= 4096) { free(req); close(fd); return NULL; }

    int sent = 0;
    while (sent < rlen) {
        int n = send(fd, req + sent, (size_t)(rlen - sent), 0);
        if (n <= 0) { free(req); close(fd); return NULL; }
        sent += n;
    }
    free(req);

    size_t cap = 16384U, len = 0U;
    char *buf = (char *)malloc(cap);
    if (!buf) { close(fd); return NULL; }

    for (;;) {
        if (len + 4096U >= cap) {
            if (cap >= 131072U) break;
            size_t ncap = cap * 2U;
            char *nb = (char *)realloc(buf, ncap);
            if (!nb) break;
            buf = nb;
            cap = ncap;
        }
        int n = recv(fd, buf + len, cap - len - 1U, 0);
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    buf[len] = '\0';

    char *body = strstr(buf, "\r\n\r\n");
    if (!body) { free(buf); return NULL; }
    body += 4;
    size_t blen = strlen(body);
    char *out = (char *)malloc(blen + 1U);
    if (out) memcpy(out, body, blen + 1U);
    free(buf);
    return out;
}

static int translate_to_lang(const char *src, const char *target_lang, char *dst, size_t dst_sz) {
    if (!src || !dst || dst_sz < 16U) return -1;
    if (!target_lang || target_lang[0] == '\0') target_lang = "pt";
    dst[0] = '\0';

    char clipped[720];
    snprintf(clipped, sizeof(clipped), "%.700s", src);

    char enc[2400];
    url_encode(clipped, enc, sizeof(enc));

    char path[2600];
    snprintf(path, sizeof(path),
             "/translate_a/single?client=gtx&sl=auto&tl=%.8s&dt=t&q=%s", target_lang, enc);

    char *body = http_get_plain_host("translate.googleapis.com", 80U, path, 3500);
    if (!body) return -2;

    struct json_object *root = json_tokener_parse(body);
    free(body);
    if (!root || !json_object_is_type(root, json_type_array)) {
        if (root) json_object_put(root);
        return -3;
    }

    int ok = -4;
    struct json_object *jsegs = json_object_array_get_idx(root, 0);
    if (jsegs && json_object_is_type(jsegs, json_type_array)) {
        size_t pos = 0U;
        int n = (int)json_object_array_length(jsegs);
        for (int i = 0; i < n; ++i) {
            struct json_object *seg = json_object_array_get_idx(jsegs, i);
            if (!seg || !json_object_is_type(seg, json_type_array)) continue;
            struct json_object *jt = json_object_array_get_idx(seg, 0);
            const char *txt = jt ? json_object_get_string(jt) : NULL;
            if (!txt || !txt[0]) continue;
            int w = snprintf(dst + pos, dst_sz - pos, "%s", txt);
            if (w > 0 && pos + (size_t)w < dst_sz) pos += (size_t)w;
        }
        if (pos > 0U) {
            char clean[1024];
            sentry_meta_sanitize_text(dst, clean, sizeof(clean));
            snprintf(dst, dst_sz, "%s", clean);
            ok = 0;
        }
    }
    json_object_put(root);
    return ok;
}

static sys_mutex_t  g_meta_mtx;
static int          g_meta_mtx_ok     = 0;
static volatile int g_meta_busy       = 0;
static volatile int g_meta_has_res    = 0;
static int          g_meta_job_series = -1;
static char         g_meta_job_lang[12];
static char         g_meta_job_src[1024];
static char         g_meta_job_cache[256];
static int          g_meta_res_series = -1;
static char         g_meta_res_syn[1024];

static void ensure_meta_mutex(void) {
    if (g_meta_mtx_ok) return;
    sys_mutex_attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.attr_protocol  = SYS_MUTEX_PROTOCOL_FIFO;
    attr.attr_recursive = SYS_MUTEX_ATTR_NOT_RECURSIVE;
    attr.attr_pshared   = SYS_MUTEX_ATTR_NOT_PSHARED;
    if (sysMutexCreate(&g_meta_mtx, &attr) == 0) g_meta_mtx_ok = 1;
}

static void meta_worker_entry(void *arg) {
    (void)arg;
    char src_copy[1024], lang_copy[12], cache_copy[256];
    int  sidx = -1;

    if (g_meta_mtx_ok) sysMutexLock(g_meta_mtx, 0);
    sidx = g_meta_job_series;
    snprintf(lang_copy,  sizeof(lang_copy),  "%s", g_meta_job_lang);
    snprintf(src_copy,   sizeof(src_copy),   "%s", g_meta_job_src);
    snprintf(cache_copy, sizeof(cache_copy), "%s", g_meta_job_cache);
    if (g_meta_mtx_ok) sysMutexUnlock(g_meta_mtx);

    char final_syn[1024];
    final_syn[0] = '\0';
    if (src_copy[0] != '\0') {
        if (translate_to_lang(src_copy, lang_copy, final_syn, sizeof(final_syn)) != 0 || final_syn[0] == '\0') {
            snprintf(final_syn, sizeof(final_syn), "%s", src_copy);
        }
    }

    if (final_syn[0] != '\0') {
        struct json_object *jc = json_object_new_object();
        if (jc) {
            json_object_object_add(jc, "synopsis", json_object_new_string(final_syn));
            const char *txt = json_object_to_json_string_ext(jc, JSON_C_TO_STRING_PLAIN);
            FILE *wf = fopen(cache_copy, "wb");
            if (wf && txt) { fwrite(txt, 1U, strlen(txt), wf); fclose(wf); }
            json_object_put(jc);
        }
        if (g_meta_mtx_ok) sysMutexLock(g_meta_mtx, 0);
        g_meta_res_series = sidx;
        snprintf(g_meta_res_syn, sizeof(g_meta_res_syn), "%s", final_syn);
        g_meta_has_res = 1;
        g_meta_busy    = 0;
        if (g_meta_mtx_ok) sysMutexUnlock(g_meta_mtx);
    } else {
        g_meta_busy = 0;
    }
    sysThreadExit(0);
}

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
) {
    (void)out_author; (void)author_sz; (void)out_genres; (void)genres_sz;
    if (!raw_synopsis || raw_synopsis[0] == '\0') return -1;
    if (!target_lang || target_lang[0] == '\0') target_lang = "pt";
    ensure_meta_mutex();
    mkdir(SENTRY_SYN_CACHE_DIR, 0777);

    char key_src[160];
    clean_manga_title(series_title ? series_title : raw_synopsis, key_src, sizeof(key_src));
    char cache_path[256];
    snprintf(cache_path, sizeof(cache_path), "%s/syn2_%.8s_%016llx.json",
             SENTRY_SYN_CACHE_DIR, target_lang, (unsigned long long)fnv1a_lower(key_src));

    FILE *fp = fopen(cache_path, "rb");
    if (fp) {
        fseek(fp, 0, SEEK_END);
        long sz = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (sz > 2 && sz < 16384) {
            char *buf = (char *)malloc((size_t)sz + 1U);
            if (buf) {
                size_t rd = fread(buf, 1U, (size_t)sz, fp);
                buf[rd] = '\0';
                struct json_object *jc = json_tokener_parse(buf);
                free(buf);
                if (jc) {
                    struct json_object *v = NULL;
                    if (out_cached_syn && out_sz > 0U &&
                        json_object_object_get_ex(jc, "synopsis", &v) && json_object_get_string(v))
                        snprintf(out_cached_syn, out_sz, "%s", json_object_get_string(v));
                    json_object_put(jc);
                    fclose(fp);
                    if (out_cached_syn && out_cached_syn[0] != '\0') return 1;
                    return -2;
                }
            }
        }
        fclose(fp);
    }

    if (!sentry_net_is_ready() || g_meta_busy) return -2;

    if (g_meta_mtx_ok) sysMutexLock(g_meta_mtx, 0);
    g_meta_busy       = 1;
    g_meta_job_series = series_idx;
    snprintf(g_meta_job_lang,  sizeof(g_meta_job_lang),  "%.8s", target_lang);
    snprintf(g_meta_job_src,   sizeof(g_meta_job_src),   "%s", raw_synopsis);
    snprintf(g_meta_job_cache, sizeof(g_meta_job_cache), "%s", cache_path);
    if (g_meta_mtx_ok) sysMutexUnlock(g_meta_mtx);

    sys_ppu_thread_t tid;
    if (sysThreadCreate(&tid, meta_worker_entry, NULL, 1800, 64 * 1024, 0, "sentry_meta") != 0) {
        g_meta_busy = 0;
        return -3;
    }
    return 0;
}

int sentry_meta_poll_ptbr_result(
    int    *out_series_idx,
    char   *out_author,
    size_t  author_sz,
    char   *out_genres,
    size_t  genres_sz,
    char   *out_syn,
    size_t  syn_sz
) {
    if (out_author && author_sz > 0U) out_author[0] = '\0';
    if (out_genres && genres_sz > 0U) out_genres[0] = '\0';
    if (!g_meta_has_res) return 0;
    if (g_meta_mtx_ok) sysMutexLock(g_meta_mtx, 0);
    int ready = g_meta_has_res;
    if (ready) {
        if (out_series_idx) *out_series_idx = g_meta_res_series;
        if (out_syn && syn_sz > 0U) snprintf(out_syn, syn_sz, "%s", g_meta_res_syn);
        g_meta_has_res = 0;
    }
    if (g_meta_mtx_ok) sysMutexUnlock(g_meta_mtx);
    return ready;
}

int sentry_meta_is_busy(void) {
    return g_meta_busy ? 1 : 0;
}
