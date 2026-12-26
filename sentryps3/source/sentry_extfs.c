/* ============================================================================
 * sentry_extfs.c - Driver Unificado USB NTFS + exFAT + ext2/3/4 (Somente Leitura)
 *                  Usa libntfs_ext.a (Estwald/Aldostools) + libfatfs.a (FatFS exFAT)
 * ============================================================================ */

#include "sentry_extfs.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <sys/mutex.h>

#include "ntfs.h"
#include "ff.h"
#include "fflib.h"

#define EXTFS_MAX_MOUNTS 16

typedef struct ExtFsMountInfo {
    char root[32];  /* Ex: "ntfs0:" ou "exfat0:" */
    int  is_exfat;
    int  fat_idx;
} ExtFsMountInfo;

struct SentryExtFsFile {
    int  is_exfat;
    int  ntfs_fd;
    FIL  fat_fp;
};

static ntfs_md       *g_ntfs_mounts   = NULL;
static int            g_ntfs_count    = 0;
static FATFS          g_fatfs[8];
static int            g_fat_mounted[8];
static int            g_fat_inited    = 0;
static ExtFsMountInfo g_mounts[EXTFS_MAX_MOUNTS];
static int            g_mount_count   = 0;
static int            g_is_mounted    = 0;
static sys_mutex_t    g_extfs_mtx;
static int            g_extfs_mtx_ok  = 0;

static void ensure_mtx(void) {
    if (g_extfs_mtx_ok) return;
    sys_mutex_attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.attr_protocol  = SYS_MUTEX_PROTOCOL_FIFO;
    attr.attr_recursive = SYS_MUTEX_ATTR_NOT_RECURSIVE;
    attr.attr_pshared   = SYS_MUTEX_ATTR_NOT_PSHARED;
    if (sysMutexCreate(&g_extfs_mtx, &attr) == 0) g_extfs_mtx_ok = 1;
}

static int parse_exfat_path(const char *path, char *out_ff, size_t out_sz) {
    if (!path || strncmp(path, "exfat", 5) != 0) return 0;
    if (path[5] < '0' || path[5] > '7' || path[6] != ':') return 0;
    int idx = path[5] - '0';
    const char *rest = path + 7;
    if (*rest == '\0') snprintf(out_ff, out_sz, "%d:/", idx);
    else               snprintf(out_ff, out_sz, "%d:%s", idx, rest);
    return 1;
}

int sentry_extfs_is_path(const char *path) {
    if (!path) return 0;
    if (strncmp(path, "ntfs", 4) == 0 && path[4] >= '0' && path[4] <= '9' && path[5] == ':') return 1;
    if (strncmp(path, "ext",  3) == 0 && path[3] >= '0' && path[3] <= '9' && path[4] == ':') return 1;
    if (strncmp(path, "exfat", 5) == 0 && path[5] >= '0' && path[5] <= '7' && path[6] == ':') return 1;
    return 0;
}

int sentry_extfs_mount_all(void) {
    ensure_mtx();
    if (g_extfs_mtx_ok) sysMutexLock(g_extfs_mtx, 0);

    if (g_is_mounted) {
        int c = g_mount_count;
        if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
        return c;
    }

    g_mount_count = 0;

    /* 1. Monta particoes NTFS e ext2/3/4 (somente leitura) */
    g_ntfs_mounts = NULL;
    g_ntfs_count = ntfsMountAll(&g_ntfs_mounts, NTFS_DEFAULT | NTFS_RECOVER | NTFS_READ_ONLY);
    if (g_ntfs_count > 0 && g_ntfs_mounts) {
        for (int i = 0; i < g_ntfs_count && g_mount_count < EXTFS_MAX_MOUNTS; ++i) {
            snprintf(g_mounts[g_mount_count].root, sizeof(g_mounts[g_mount_count].root),
                     "%s:", g_ntfs_mounts[i].name);
            g_mounts[g_mount_count].is_exfat = 0;
            g_mounts[g_mount_count].fat_idx  = -1;
            g_mount_count++;
        }
    }

    /* 2. Monta particoes exFAT / FAT via libfatfs (USB 0..7) */
    if (!g_fat_inited) {
        fflib_init();
        g_fat_inited = 1;
    }
    for (int i = 0; i < 8 && g_mount_count < EXTFS_MAX_MOUNTS; ++i) {
        g_fat_mounted[i] = 0;
        u64 dev_id = 0x010300000000000AULL + (u64)i;
        if (fflib_attach(i, dev_id, 1) == 0) {
            char drv[8];
            snprintf(drv, sizeof(drv), "%d:", i);
            if (f_mount(&g_fatfs[i], drv, 1) == FR_OK) {
                g_fat_mounted[i] = 1;
                snprintf(g_mounts[g_mount_count].root, sizeof(g_mounts[g_mount_count].root),
                         "exfat%d:", i);
                g_mounts[g_mount_count].is_exfat = 1;
                g_mounts[g_mount_count].fat_idx  = i;
                g_mount_count++;
            } else {
                fflib_detach(i);
            }
        }
    }

    g_is_mounted = 1;
    int total = g_mount_count;
    if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
    return total;
}

void sentry_extfs_unmount_all(void) {
    ensure_mtx();
    if (g_extfs_mtx_ok) sysMutexLock(g_extfs_mtx, 0);

    if (g_is_mounted) {
        if (g_ntfs_mounts && g_ntfs_count > 0) {
            for (int i = 0; i < g_ntfs_count; ++i) {
                ntfsUnmount(g_ntfs_mounts[i].name, true);
            }
            free(g_ntfs_mounts);
            g_ntfs_mounts = NULL;
            g_ntfs_count  = 0;
        }
        for (int i = 0; i < 8; ++i) {
            if (g_fat_mounted[i]) {
                char drv[8];
                snprintf(drv, sizeof(drv), "%d:", i);
                f_mount(NULL, drv, 0);
                fflib_detach(i);
                g_fat_mounted[i] = 0;
            }
        }
        g_mount_count = 0;
        g_is_mounted  = 0;
    }

    if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
}

int sentry_extfs_get_mount_count(void) {
    return g_mount_count;
}

const char *sentry_extfs_get_mount_root(int idx) {
    if (idx < 0 || idx >= g_mount_count) return NULL;
    return g_mounts[idx].root;
}

int sentry_extfs_list_dir(const char *path, SentryExtFsEntry **out_entries, int *out_count) {
    if (!path || !out_entries || !out_count) return -1;
    *out_entries = NULL;
    *out_count   = 0;
    if (!g_is_mounted) return -2;

    ensure_mtx();
    if (g_extfs_mtx_ok) sysMutexLock(g_extfs_mtx, 0);

    int cap = 64, cnt = 0;
    SentryExtFsEntry *arr = (SentryExtFsEntry *)calloc((size_t)cap, sizeof(SentryExtFsEntry));
    if (!arr) {
        if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
        return -3;
    }

    char ffpath[512];
    if (parse_exfat_path(path, ffpath, sizeof(ffpath))) {
        FDIR dir;
        if (f_opendir(&dir, ffpath) == FR_OK) {
            FILINFO fno;
            for (;;) {
                memset(&fno, 0, sizeof(fno));
                if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == '\0') break;
                if (fno.fname[0] == '.') continue;
                if (cnt >= cap) {
                    cap *= 2;
                    SentryExtFsEntry *na = (SentryExtFsEntry *)realloc(arr, (size_t)cap * sizeof(SentryExtFsEntry));
                    if (!na) break;
                    arr = na;
                }
                snprintf(arr[cnt].name, sizeof(arr[cnt].name), "%.195s", fno.fname);
                arr[cnt].is_dir     = (fno.fattrib & AM_DIR) ? 1 : 0;
                arr[cnt].size_bytes = (uint64_t)fno.fsize;
                cnt++;
            }
            f_closedir(&dir);
        }
    } else {
        DIR_ITER *dir = ps3ntfs_diropen(path);
        if (dir) {
            char fname[512];
            struct stat st;
            while (ps3ntfs_dirnext(dir, fname, &st) == 0) {
                if (fname[0] == '.') continue;
                if (cnt >= cap) {
                    cap *= 2;
                    SentryExtFsEntry *na = (SentryExtFsEntry *)realloc(arr, (size_t)cap * sizeof(SentryExtFsEntry));
                    if (!na) break;
                    arr = na;
                }
                snprintf(arr[cnt].name, sizeof(arr[cnt].name), "%.195s", fname);
                arr[cnt].is_dir     = S_ISDIR(st.st_mode) ? 1 : 0;
                arr[cnt].size_bytes = (uint64_t)st.st_size;
                cnt++;
            }
            ps3ntfs_dirclose(dir);
        }
    }

    if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
    *out_entries = arr;
    *out_count   = cnt;
    return 0;
}

int sentry_extfs_stat(const char *path, int *out_is_dir, uint64_t *out_size) {
    if (!path || !g_is_mounted) return -1;
    if (out_is_dir) *out_is_dir = 0;
    if (out_size)   *out_size   = 0ULL;

    ensure_mtx();
    if (g_extfs_mtx_ok) sysMutexLock(g_extfs_mtx, 0);

    int ok = -2;
    char ffpath[512];
    if (parse_exfat_path(path, ffpath, sizeof(ffpath))) {
        /* Raiz do volume exfat0:/ */
        size_t fl = strlen(ffpath);
        if (fl <= 3U && ffpath[1] == ':') {
            if (out_is_dir) *out_is_dir = 1;
            ok = 0;
        } else {
            FILINFO fno;
            memset(&fno, 0, sizeof(fno));
            if (f_stat(ffpath, &fno) == FR_OK) {
                if (out_is_dir) *out_is_dir = (fno.fattrib & AM_DIR) ? 1 : 0;
                if (out_size)   *out_size   = (uint64_t)fno.fsize;
                ok = 0;
            }
        }
    } else {
        struct stat st;
        memset(&st, 0, sizeof(st));
        if (ps3ntfs_stat(path, &st) == 0) {
            if (out_is_dir) *out_is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
            if (out_size)   *out_size   = (uint64_t)st.st_size;
            ok = 0;
        }
    }

    if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
    return ok;
}

SentryExtFsFile *sentry_extfs_open(const char *path, uint64_t *out_size) {
    if (!path || !g_is_mounted) return NULL;
    if (out_size) *out_size = 0ULL;

    SentryExtFsFile *f = (SentryExtFsFile *)calloc(1U, sizeof(SentryExtFsFile));
    if (!f) return NULL;
    f->ntfs_fd = -1;

    ensure_mtx();
    if (g_extfs_mtx_ok) sysMutexLock(g_extfs_mtx, 0);

    char ffpath[512];
    if (parse_exfat_path(path, ffpath, sizeof(ffpath))) {
        if (f_open(&f->fat_fp, ffpath, FA_READ) == FR_OK) {
            f->is_exfat = 1;
            if (out_size) *out_size = (uint64_t)f_size(&f->fat_fp);
            if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
            return f;
        }
    } else {
        int fd = ps3ntfs_open(path, O_RDONLY, 0);
        if (fd >= 0) {
            f->is_exfat = 0;
            f->ntfs_fd  = fd;
            struct stat st;
            memset(&st, 0, sizeof(st));
            if (ps3ntfs_stat(path, &st) == 0 && out_size) {
                *out_size = (uint64_t)st.st_size;
            }
            if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
            return f;
        }
    }

    if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
    free(f);
    return NULL;
}

size_t sentry_extfs_pread(SentryExtFsFile *f, uint64_t offset, void *buf, size_t nbytes) {
    if (!f || !buf || nbytes == 0U || !g_is_mounted) return 0U;

    ensure_mtx();
    if (g_extfs_mtx_ok) sysMutexLock(g_extfs_mtx, 0);

    size_t got = 0U;
    if (f->is_exfat) {
        if (f_lseek(&f->fat_fp, (FSIZE_t)offset) == FR_OK) {
            UINT br = 0U;
            if (f_read(&f->fat_fp, buf, (UINT)nbytes, &br) == FR_OK) {
                got = (size_t)br;
            }
        }
    } else if (f->ntfs_fd >= 0) {
        if (ps3ntfs_seek64(f->ntfs_fd, (s64)offset, SEEK_SET) >= 0) {
            s32 r = ps3ntfs_read(f->ntfs_fd, (char *)buf, (int)nbytes);
            if (r > 0) got = (size_t)r;
        }
    }

    if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
    return got;
}

void sentry_extfs_close(SentryExtFsFile *f) {
    if (!f) return;
    ensure_mtx();
    if (g_extfs_mtx_ok) sysMutexLock(g_extfs_mtx, 0);

    if (f->is_exfat) {
        f_close(&f->fat_fp);
    } else if (f->ntfs_fd >= 0) {
        ps3ntfs_close(f->ntfs_fd);
    }

    if (g_extfs_mtx_ok) sysMutexUnlock(g_extfs_mtx);
    free(f);
}
