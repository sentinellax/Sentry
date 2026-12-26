#ifndef SENTRY_EXTFS_H
#define SENTRY_EXTFS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SentryExtFsEntry {
    char     name[200];
    int      is_dir;
    uint64_t size_bytes;
} SentryExtFsEntry;

typedef struct SentryExtFsFile SentryExtFsFile;

/* Monta todas as particoes USB NTFS, ext2/3/4 e exFAT (somente leitura) */
int  sentry_extfs_mount_all(void);
void sentry_extfs_unmount_all(void);

/* Consulta volumes montados (ex: "ntfs0:", "exfat0:") */
int         sentry_extfs_get_mount_count(void);
const char *sentry_extfs_get_mount_root(int idx);

/* Verifica se o caminho pertence ao driver NTFS/exFAT ("ntfsX:/...", "exfatX:/...", "extX:/...") */
int sentry_extfs_is_path(const char *path);

/* Operacoes de diretorio e arquivo (thread-safe) */
int              sentry_extfs_list_dir(const char *path, SentryExtFsEntry **out_entries, int *out_count);
int              sentry_extfs_stat(const char *path, int *out_is_dir, uint64_t *out_size);
SentryExtFsFile *sentry_extfs_open(const char *path, uint64_t *out_size);
size_t           sentry_extfs_pread(SentryExtFsFile *f, uint64_t offset, void *buf, size_t nbytes);
void             sentry_extfs_close(SentryExtFsFile *f);

#ifdef __cplusplus
}
#endif

#endif /* SENTRY_EXTFS_H */
