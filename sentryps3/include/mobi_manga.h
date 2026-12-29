/* mobi_manga - indice das paginas (imagens) de um MOBI/AZW3 sem DRM.
 * So guarda offset/tamanho de cada pagina; quem chama le os bytes quando precisar.
 * C99 puro, funciona em big-endian (PS3) e little-endian. */
#ifndef MOBI_MANGA_H
#define MOBI_MANGA_H
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MM_OK = 0,
    MM_ERR_FORMAT,   /* nao e MOBI/AZW3 valido          */
    MM_ERR_DRM,      /* arquivo criptografado           */
    MM_ERR_MEMORY,
    MM_ERR_NOPAGES,  /* nenhuma imagem (livro de texto) */
    MM_ERR_READ
} mm_result;

/* Le n bytes a partir de off; devolve quantos leu. */
typedef size_t (*mm_read_fn)(void *opaque, uint64_t off, void *buf, size_t n);

typedef struct {
    uint32_t offset;
    uint32_t size;
} mm_page;

typedef struct {
    mm_page *pages;
    int      count;
    int      cover;   /* indice da capa em pages[], ou -1 */
    int      ordered; /* 0 = nao achou a ordem no texto; usa a do arquivo */
} mm_book;

mm_result mm_index(mm_book *b, mm_read_fn fn, void *opaque, uint64_t file_size);
void      mm_free(mm_book *b);
#endif
