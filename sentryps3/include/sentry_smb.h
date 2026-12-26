#ifndef SENTRY_SMB_H
#define SENTRY_SMB_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SentrySmbEntry {
    char     name[192];
    int      is_dir;
    uint64_t size_bytes;
} SentrySmbEntry;

/* Configura servidor SMBv2/v3 (NAS / Windows / Samba) */
void sentry_smb_configure(
    const uint8_t ip[4],
    const char   *share,
    const char   *subdir,
    const char   *user,
    const char   *pass
);

int         sentry_smb_connect(void);
void        sentry_smb_disconnect(void);
int         sentry_smb_is_connected(void);
const char *sentry_smb_last_error(void);

/* Lista entradas de um diretorio relativo ao share SMB (caller libera *out_entries com free) */
int sentry_smb_list_dir(const char *rel_path, SentrySmbEntry **out_entries, int *out_count);
int sentry_smb_stat(const char *rel_path, int *out_is_dir, uint64_t *out_size);

/* Streaming 64-bit por seek direto para miniz / IMG sem baixar arquivo inteiro */
void  *sentry_smb_file_open(const char *rel_path, uint64_t *out_size);
void   sentry_smb_file_close(void *fh);
size_t sentry_smb_file_pread(void *fh, uint64_t offset, void *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* SENTRY_SMB_H */
