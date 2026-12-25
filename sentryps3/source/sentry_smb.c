/* ============================================================================
 * sentry_smb.c - Cliente SMBv2/v3 Nativo para PS3 via libsmb2 (NAS / Windows)
 *                Thread-safe (sysMutex) com leitura por seek para streaming CBZ
 * ============================================================================ */

#include "sentry_smb.h"
#include "cbz_config.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if CBZ_PLATFORM_PS3
    #include <ppu-lv2.h>
    #include <sys/mutex.h>
    #include <smb2/smb2.h>
    #include <smb2/libsmb2.h>
#endif

static uint8_t g_smb_ip[4]     = { 192, 168, 0, 100 };
static char    g_smb_share[64] = "MANGAS";
static char    g_smb_sub[128]  = "";
static char    g_smb_user[64]  = "";
static char    g_smb_pass[64]  = "";
static char    g_smb_err[128]  = "";

#if CBZ_PLATFORM_PS3
static struct smb2_context *g_smb_ctx   = NULL;
static sys_mutex_t          g_smb_mutex;
static int                  g_smb_mtx_ok = 0;

static void ensure_smb_mutex(void) {
    if (g_smb_mtx_ok) return;
    sys_mutex_attr_t attr;
    sysMutexAttrInitialize(attr);
    if (sysMutexCreate(&g_smb_mutex, &attr) == 0) {
        g_smb_mtx_ok = 1;
    }
}

static void smb_lock(void) {
    ensure_smb_mutex();
    if (g_smb_mtx_ok) sysMutexLock(g_smb_mutex, 0);
}

static void smb_unlock(void) {
    if (g_smb_mtx_ok) sysMutexUnlock(g_smb_mutex);
}

static const char *normalize_rel_path(const char *p) {
    if (!p) return "";
    while (*p == '/' || *p == '\\') ++p;
    return p;
}

void sentry_smb_configure(
    const uint8_t ip[4],
    const char   *share,
    const char   *subdir,
    const char   *user,
    const char   *pass
) {
    smb_lock();
    if (ip) {
        g_smb_ip[0] = ip[0];
        g_smb_ip[1] = ip[1];
        g_smb_ip[2] = ip[2];
        g_smb_ip[3] = ip[3];
    }
    snprintf(g_smb_share, sizeof(g_smb_share), "%s", (share && share[0]) ? share : "MANGAS");
    snprintf(g_smb_sub,   sizeof(g_smb_sub),   "%s", subdir ? subdir : "");
    snprintf(g_smb_user,  sizeof(g_smb_user),  "%s", user ? user : "");
    snprintf(g_smb_pass,  sizeof(g_smb_pass),  "%s", pass ? pass : "");
    smb_unlock();
}

void sentry_smb_disconnect(void) {
    smb_lock();
    if (g_smb_ctx) {
        smb2_disconnect_share(g_smb_ctx);
        smb2_destroy_context(g_smb_ctx);
        g_smb_ctx = NULL;
    }
    smb_unlock();
}

int sentry_smb_connect(void) {
    smb_lock();
    if (g_smb_ctx) {
        smb2_disconnect_share(g_smb_ctx);
        smb2_destroy_context(g_smb_ctx);
        g_smb_ctx = NULL;
    }

    struct smb2_context *ctx = smb2_init_context();
    if (!ctx) {
        snprintf(g_smb_err, sizeof(g_smb_err), "Falha ao inicializar contexto libsmb2");
        smb_unlock();
        return -1;
    }

    smb2_set_timeout(ctx, 4);
    smb2_set_security_mode(ctx, SMB2_NEGOTIATE_SIGNING_ENABLED);

    const char *usr = (g_smb_user[0] != '\0') ? g_smb_user : "guest";
    smb2_set_user(ctx, usr);
    if (g_smb_pass[0] != '\0') {
        smb2_set_password(ctx, g_smb_pass);
    }

    char server[32];
    snprintf(server, sizeof(server), "%u.%u.%u.%u",
             g_smb_ip[0], g_smb_ip[1], g_smb_ip[2], g_smb_ip[3]);

    int rc = smb2_connect_share(ctx, server, g_smb_share, usr);
    if (rc != 0) {
        const char *e = smb2_get_error(ctx);
        snprintf(g_smb_err, sizeof(g_smb_err), "%.120s", e ? e : "Falha ao conectar share SMB");
        smb2_destroy_context(ctx);
        smb_unlock();
        return -2;
    }

    g_smb_ctx    = ctx;
    g_smb_err[0] = '\0';
    smb_unlock();
    return 0;
}

int sentry_smb_is_connected(void) {
    return (g_smb_ctx != NULL);
}

const char *sentry_smb_last_error(void) {
    return g_smb_err;
}

int sentry_smb_list_dir(const char *rel_path, SentrySmbEntry **out_entries, int *out_count) {
    if (out_entries) *out_entries = NULL;
    if (out_count)   *out_count   = 0;
    if (!out_entries || !out_count) return -1;

    smb_lock();
    if (!g_smb_ctx) {
        smb_unlock();
        return -2;
    }

    const char *rp = normalize_rel_path(rel_path);
    struct smb2dir *dir = smb2_opendir(g_smb_ctx, rp);
    if (!dir) {
        smb_unlock();
        return -3;
    }

    int cap = 64;
    int cnt = 0;
    SentrySmbEntry *arr = (SentrySmbEntry *)calloc((size_t)cap, sizeof(SentrySmbEntry));
    if (!arr) {
        smb2_closedir(g_smb_ctx, dir);
        smb_unlock();
        return -4;
    }

    struct smb2dirent *ent = NULL;
    while ((ent = smb2_readdir(g_smb_ctx, dir)) != NULL) {
        if (!ent->name || ent->name[0] == '\0' ||
            strcmp(ent->name, ".") == 0 || strcmp(ent->name, "..") == 0) {
            continue;
        }
        if (cnt >= cap) {
            int ncap = cap * 2;
            if (ncap > 2048) break;
            SentrySmbEntry *na = (SentrySmbEntry *)realloc(arr, (size_t)ncap * sizeof(SentrySmbEntry));
            if (!na) break;
            arr = na;
            cap = ncap;
        }
        snprintf(arr[cnt].name, sizeof(arr[cnt].name), "%.190s", ent->name);
        arr[cnt].is_dir     = (ent->st.smb2_type == SMB2_TYPE_DIRECTORY) ? 1 : 0;
        arr[cnt].size_bytes = ent->st.smb2_size;
        cnt++;
    }

    smb2_closedir(g_smb_ctx, dir);
    smb_unlock();

    *out_entries = arr;
    *out_count   = cnt;
    return 0;
}

int sentry_smb_stat(const char *rel_path, int *out_is_dir, uint64_t *out_size) {
    if (out_is_dir) *out_is_dir = 0;
    if (out_size)   *out_size   = 0ULL;

    smb_lock();
    if (!g_smb_ctx) {
        smb_unlock();
        return -1;
    }
    struct smb2_stat_64 st;
    memset(&st, 0, sizeof(st));
    int rc = smb2_stat(g_smb_ctx, normalize_rel_path(rel_path), &st);
    smb_unlock();
    if (rc != 0) return -2;

    if (out_is_dir) *out_is_dir = (st.smb2_type == SMB2_TYPE_DIRECTORY) ? 1 : 0;
    if (out_size)   *out_size   = st.smb2_size;
    return 0;
}

void *sentry_smb_file_open(const char *rel_path, uint64_t *out_size) {
    if (out_size) *out_size = 0ULL;

    smb_lock();
    if (!g_smb_ctx) {
        smb_unlock();
        return NULL;
    }
    struct smb2fh *fh = smb2_open(g_smb_ctx, normalize_rel_path(rel_path), O_RDONLY);
    if (!fh) {
        smb_unlock();
        return NULL;
    }
    struct smb2_stat_64 st;
    memset(&st, 0, sizeof(st));
    if (smb2_fstat(g_smb_ctx, fh, &st) != 0) {
        smb2_close(g_smb_ctx, fh);
        smb_unlock();
        return NULL;
    }
    if (out_size) *out_size = st.smb2_size;
    smb_unlock();
    return (void *)fh;
}

void sentry_smb_file_close(void *fh) {
    if (!fh) return;
    smb_lock();
    if (g_smb_ctx) {
        smb2_close(g_smb_ctx, (struct smb2fh *)fh);
    }
    smb_unlock();
}

size_t sentry_smb_file_pread(void *fh, uint64_t offset, void *buf, size_t len) {
    if (!fh || !buf || len == 0U) return 0U;
    smb_lock();
    if (!g_smb_ctx) {
        smb_unlock();
        return 0U;
    }

    uint8_t *dst = (uint8_t *)buf;
    size_t done  = 0U;
    while (done < len) {
        size_t chunk = len - done;
        if (chunk > 65536U) chunk = 65536U;
        int n = smb2_pread(g_smb_ctx, (struct smb2fh *)fh, dst + done, (uint32_t)chunk, offset + (uint64_t)done);
        if (n <= 0) break;
        done += (size_t)n;
    }
    smb_unlock();
    return done;
}
#else
void sentry_smb_configure(const uint8_t ip[4], const char *share, const char *subdir, const char *user, const char *pass) {
    (void)ip; (void)share; (void)subdir; (void)user; (void)pass;
}
int         sentry_smb_connect(void) { return -1; }
void        sentry_smb_disconnect(void) {}
int         sentry_smb_is_connected(void) { return 0; }
const char *sentry_smb_last_error(void) { return "SMB indisponivel"; }
int         sentry_smb_list_dir(const char *rel_path, SentrySmbEntry **out_entries, int *out_count) {
    (void)rel_path; if (out_entries) *out_entries = NULL; if (out_count) *out_count = 0; return -1;
}
int         sentry_smb_stat(const char *rel_path, int *out_is_dir, uint64_t *out_size) {
    (void)rel_path; (void)out_is_dir; (void)out_size; return -1;
}
void       *sentry_smb_file_open(const char *rel_path, uint64_t *out_size) {
    (void)rel_path; (void)out_size; return NULL;
}
void        sentry_smb_file_close(void *fh) { (void)fh; }
size_t      sentry_smb_file_pread(void *fh, uint64_t offset, void *buf, size_t len) {
    (void)fh; (void)offset; (void)buf; (void)len; return 0U;
}
#endif
