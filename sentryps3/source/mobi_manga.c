#include "mobi_manga.h"
#include <stdlib.h>
#include <string.h>

static uint32_t be16(const unsigned char *p) { return ((uint32_t)p[0] << 8) | p[1]; }
static uint32_t be32(const unsigned char *p) { return (be16(p) << 16) | be16(p + 2); }

typedef struct { mm_read_fn fn; void *opaque; } mm_io;

static int read_at(const mm_io *io, uint64_t off, void *buf, size_t n)
{
    return io->fn(io->opaque, off, buf, n) == n;
}

static int is_image(const unsigned char *m, uint32_t n)
{
    if (n < 8) return 0;
    if (m[0] == 0xFF && m[1] == 0xD8 && m[2] == 0xFF) return 1;   /* JPEG */
    if (!memcmp(m, "\x89PNG\r\n\x1a\n", 8)) return 1;
    if (!memcmp(m, "GIF87a", 6) || !memcmp(m, "GIF89a", 6)) return 1;
    if (n >= 12 && !memcmp(m, "RIFF", 4) && !memcmp(m + 8, "WEBP", 4)) return 1;
    if (m[0] == 'B' && m[1] == 'M' && m[6] == 0 && m[7] == 0) return 1; /* BMP */
    return 0;
}

/* Le os indices de capa (201) e miniatura (202) no bloco EXTH do registro 0. */
static void parse_exth(const unsigned char *r0, uint32_t len,
                       uint32_t *cover, uint32_t *thumb)
{
    uint32_t hlen, pos, n, i;
    if (len < 132 || !(be32(r0 + 128) & 0x40)) return;
    hlen = be32(r0 + 20);
    if (hlen > len - 16) return;
    pos = 16 + hlen;
    if (len - pos < 12 || memcmp(r0 + pos, "EXTH", 4)) return;
    n = be32(r0 + pos + 8);
    pos += 12;
    for (i = 0; i < n && len - pos >= 8; i++) {
        uint32_t tag = be32(r0 + pos), sz = be32(r0 + pos + 4);
        if (sz < 8 || sz > len - pos) break;
        if (sz >= 12 && tag == 201) *cover = be32(r0 + pos + 8);
        if (sz >= 12 && tag == 202) *thumb = be32(r0 + pos + 8);
        pos += sz;
    }
}

/* ---- ordem de leitura: segue as referencias de imagem no texto ---- */

/* Descompressao PalmDoc (LZ77). Devolve os bytes escritos em out. */
static size_t palmdoc(const unsigned char *in, size_t n, unsigned char *out, size_t max)
{
    size_t i = 0, o = 0;
    while (i < n && o < max) {
        unsigned c = in[i++];
        if (c >= 1 && c <= 8) {
            while (c-- && i < n && o < max) out[o++] = in[i++];
        } else if (c < 0x80) {
            out[o++] = (unsigned char)c;
        } else if (c >= 0xC0) {
            out[o++] = ' ';
            if (o < max) out[o++] = (unsigned char)(c ^ 0x80);
        } else if (i < n) {
            unsigned v = (c << 8) | in[i++];
            unsigned dist = (v >> 3) & 0x7FF, len = (v & 7) + 3;
            if (!dist || dist > o) break;
            while (len-- && o < max) { out[o] = out[o - dist]; o++; }
        }
    }
    return o;
}

/* Remove os dados extras que ficam no fim de cada registro de texto. */
static size_t text_len(const unsigned char *d, size_t n, unsigned flags)
{
    unsigned f;
    for (f = flags >> 1; f; f >>= 1) {
        size_t i, v = 0;
        if (!(f & 1)) continue;
        for (i = n > 4 ? n - 4 : 0; i < n; i++) {
            if (d[i] & 0x80) v = 0;
            v = (v << 7) | (d[i] & 0x7F);
        }
        if (v > n) return 0;
        n -= v;
    }
    if ((flags & 1) && n) {
        size_t v = (size_t)(d[n - 1] & 3) + 1;
        n = v > n ? 0 : n - v;
    }
    return n;
}

/* KF7: recindex="00001"   KF8: kindle:embed:0001 (base 32). Base 1. */
static void scan(const unsigned char *t, size_t n, size_t from, size_t to,
                 int *order, int *count, unsigned char *seen, int total)
{
    size_t i;
    for (i = from; i < to; i++) {
        uint32_t v = 0;
        size_t j, digits = 0;
        unsigned base;
        if (i + 9 <= n && !memcmp(t + i, "recindex=", 9)) {
            j = i + 9; base = 10;
            if (j < n && (t[j] == '"' || t[j] == '\'')) j++;
        } else if (i + 13 <= n && !memcmp(t + i, "kindle:embed:", 13)) {
            j = i + 13; base = 32;
        } else continue;
        for (; j < n && digits < 6; j++, digits++) {
            unsigned c = t[j], x;
            if (c >= '0' && c <= '9') x = c - '0';
            else if (c >= 'A' && c <= 'V') x = c - 'A' + 10;
            else break;
            if (x >= base) break;
            v = v * base + x;
        }
        if (!digits || !v || v > (uint32_t)total || seen[v - 1]) continue;
        seen[v - 1] = 1;
        order[(*count)++] = (int)(v - 1);
    }
}

#define TXT_MAX 16384
#define KEEP    32

/* Preenche order[] com indices relativos ao primeiro registro de imagem. */
static int find_order(const mm_io *io, const unsigned char *table, uint32_t nrec,
                      const unsigned char *r0, uint32_t r0len, uint32_t fsize,
                      int *order, unsigned char *seen, int total)
{
    unsigned comp = be16(r0), ntext = be16(r0 + 8), flags = 0, i;
    unsigned char *raw, *win;
    size_t have = 0;
    int count = 0;
    int aborted = 0;

    if ((comp != 1 && comp != 2) || ntext >= nrec) return 0; /* HUFF: nao tratado */
    if (r0len >= 244 && be32(r0 + 20) >= 228) flags = be16(r0 + 242);
    raw = malloc(TXT_MAX);
    win = malloc(KEEP + TXT_MAX);
    if (raw && win) {
        for (i = 1; i <= ntext; i++) {
            uint32_t off = be32(table + i * 8);
            uint32_t next = (i + 1 < nrec) ? be32(table + (i + 1) * 8) : fsize;
            size_t n, out, len, stop;
            if (next > fsize || next <= off || next - off > TXT_MAX) {
                aborted = 1;
                break;
            }
            if (!read_at(io, off, raw, next - off)) {
                aborted = 1;
                break;
            }
            n = text_len(raw, next - off, flags);
            if (comp == 2) out = palmdoc(raw, n, win + have, TXT_MAX);
            else { memcpy(win + have, raw, n); out = n; }
            len = have + out;
            /* os ultimos KEEP bytes esperam o proximo registro */
            stop = (i == ntext) ? len : (len > KEEP ? len - KEEP : 0);
            scan(win, len, 0, stop, order, &count, seen, total);
            have = len - stop;
            memmove(win, win + stop, have);
        }
    }
    free(raw);
    free(win);
    return aborted ? 0 : count;
}

mm_result mm_index(mm_book *b, mm_read_fn fn, void *opaque, uint64_t file_size)
{
    unsigned char hdr[78], *table = NULL, *r0 = NULL, magic[12];
    uint32_t nrec, i, r0off, r0len, first, fsize;
    uint32_t cover = 0xFFFFFFFFu, thumb = 0xFFFFFFFFu;
    mm_io io;
    mm_result res = MM_ERR_FORMAT;
    mm_page *all = NULL;
    int *order = NULL, total, norder, k;
    unsigned char *seen = NULL;

    memset(b, 0, sizeof(*b));
    b->cover = -1;
    io.fn = fn;
    io.opaque = opaque;
    if (file_size > 0xFFFFFFFFu) goto fail; /* PalmDB usa offsets de 32 bits */
    fsize = (uint32_t)file_size;
    if (!read_at(&io, 0, hdr, sizeof(hdr))) goto fail;
    if (memcmp(hdr + 60, "BOOKMOBI", 8)) goto fail;
    nrec = be16(hdr + 76);
    if (nrec < 2) goto fail;

    table = malloc((size_t)nrec * 8);
    if (!table) { res = MM_ERR_MEMORY; goto fail; }
    if (!read_at(&io, 78, table, (size_t)nrec * 8)) goto fail;

    r0off = be32(table);
    if (be32(table + 8) <= r0off || be32(table + 8) > fsize) goto fail;
    r0len = be32(table + 8) - r0off;
    if (r0len < 132 || r0len > (1u << 20)) goto fail;
    r0 = malloc(r0len);
    if (!r0) { res = MM_ERR_MEMORY; goto fail; }
    if (!read_at(&io, r0off, r0, r0len)) goto fail;
    if (memcmp(r0 + 16, "MOBI", 4)) goto fail;
    if (be16(r0 + 12) != 0) { res = MM_ERR_DRM; goto fail; }

    first = be32(r0 + 108);              /* primeiro registro de imagem */
    if (first == 0 || first >= nrec) { res = MM_ERR_NOPAGES; goto fail; }
    parse_exth(r0, r0len, &cover, &thumb);

    total = (int)(nrec - first);
    b->pages = malloc((size_t)total * sizeof(mm_page));
    all = calloc((size_t)total, sizeof(mm_page));
    order = malloc((size_t)total * sizeof(int));
    seen = calloc((size_t)total, 1);
    if (!b->pages || !all || !order || !seen) { res = MM_ERR_MEMORY; goto fail; }

    /* all[k].size != 0 somente quando o registro k e uma imagem */
    for (i = first; i < nrec; i++) {
        uint32_t off = be32(table + i * 8);
        uint32_t next = (i + 1 < nrec) ? be32(table + (i + 1) * 8) : fsize;
        uint32_t rlen;
        size_t mread;
        if (next > fsize || next <= off || next - off < 8) continue;
        rlen = next - off;
        mread = rlen < sizeof(magic) ? rlen : sizeof(magic);
        if (!read_at(&io, off, magic, mread)) goto fail;
        if (!is_image(magic, (uint32_t)mread)) continue;
        all[i - first].offset = off;
        all[i - first].size = rlen;
    }

    norder = find_order(&io, table, nrec, r0, r0len, fsize, order, seen, total);
    b->ordered = norder > 0;

    /* capa que o texto nao cita entra como primeira pagina */
    if (b->ordered && cover < (uint32_t)total && !seen[cover] && all[cover].size) {
        b->cover = 0;
        b->pages[b->count++] = all[cover];
    }
    for (k = 0; k < (b->ordered ? norder : total); k++) {
        int idx = b->ordered ? order[k] : k;
        if (!all[idx].size) continue;
        if (!b->ordered && (uint32_t)idx == thumb && thumb != cover) continue;
        if ((uint32_t)idx == cover) b->cover = b->count;
        b->pages[b->count++] = all[idx];
    }
    if (b->count == 0) { res = MM_ERR_NOPAGES; goto fail; }

    free(all);
    free(order);
    free(seen);
    free(table);
    free(r0);
    return MM_OK;
fail:
    free(all);
    free(order);
    free(seen);
    free(table);
    free(r0);
    mm_free(b);
    return res;
}

void mm_free(mm_book *b)
{
    free(b->pages);
    memset(b, 0, sizeof(*b));
    b->cover = -1;
}
