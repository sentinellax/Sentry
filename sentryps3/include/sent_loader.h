#ifndef SENT_LOADER_H
#define SENT_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include "cbz_loader.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef size_t (*sent_read_fn)(void *opaque, uint64_t off, void *buf, size_t n);

typedef struct SentBook SentBook;

int       sent_probe_magic(sent_read_fn fn, void *opaque);
SentBook *sent_open(sent_read_fn fn, void *opaque, uint64_t file_size, CbzResult *out_err);
void      sent_close(SentBook *book);

uint32_t  sent_get_logical_page_count(const SentBook *book);
int       sent_is_webtoon(const SentBook *book);
int       sent_is_rtl(const SentBook *book);
int       sent_get_cover_jpeg(const SentBook *book, uint64_t *out_off, size_t *out_size);

CbzResult sent_load_logical_page(
    SentBook       *book,
    sent_read_fn    fn,
    void           *opaque,
    uint32_t        logical_page,
    CbzDecodedPage *out_page
);

CbzResult sent_load_cover_thumbnail(
    SentBook      *book,
    sent_read_fn   fn,
    void          *opaque,
    uint32_t       max_w,
    uint32_t       max_h,
    CbzImageSlice *out_slice
);

#ifdef __cplusplus
}
#endif

#endif /* SENT_LOADER_H */
