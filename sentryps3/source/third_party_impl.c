/* ============================================================================
 * third_party_impl.c
 *
 * Unidade de traducao isolada que instancia as implementacoes de:
 *   1. miniz (leitura de Central Directory ZIP + Inflate em memoria)
 *   2. stb_image (decodificacao JPG/PNG/BMP/GIF em memoria)
 *
 * Isolar as implementacoes aqui acelera a recompilacao incremental do projeto
 * e centraliza todas as macros de compatibilidade Big-Endian do PS3 (Cell PPU).
 * ============================================================================ */

#include "cbz_config.h"

/* ----------------------------------------------------------------------------
 * 1. Configuracao e Implementacao do miniz (Big-Endian Safe, Zero STDIO)
 * ---------------------------------------------------------------------------- */
#ifndef MINIZ_LITTLE_ENDIAN
    #if CBZ_IS_BIG_ENDIAN
        #define MINIZ_LITTLE_ENDIAN 0
    #else
        #define MINIZ_LITTLE_ENDIAN 1
    #endif
#endif

#ifndef MINIZ_USE_UNALIGNED_LOADS_AND_STORES
    #define MINIZ_USE_UNALIGNED_LOADS_AND_STORES 0
#endif

#ifndef MINIZ_NO_STDIO
    #define MINIZ_NO_STDIO
#endif

#ifndef MINIZ_NO_TIME
    #define MINIZ_NO_TIME
#endif

#ifndef MINIZ_NO_DEFLATE_APIS
    #define MINIZ_NO_DEFLATE_APIS
#endif

#ifndef MINIZ_NO_ZLIB_APIS
    #define MINIZ_NO_ZLIB_APIS
#endif

/* Inclui diretamente a implementacao amalgamada do miniz */
#include "miniz.c"

/* ----------------------------------------------------------------------------
 * 2. Configuracao e Implementacao do stb_image (Somente decodificacao em RAM)
 * ---------------------------------------------------------------------------- */
#ifndef STBI_NO_STDIO
    #define STBI_NO_STDIO
#endif

#ifndef STBI_NO_SIMD
    #define STBI_NO_SIMD
#endif

#ifndef STBI_ONLY_JPEG
    #define STBI_ONLY_JPEG
#endif
#ifndef STBI_ONLY_PNG
    #define STBI_ONLY_PNG
#endif
#ifndef STBI_ONLY_BMP
    #define STBI_ONLY_BMP
#endif
#ifndef STBI_ONLY_GIF
    #define STBI_ONLY_GIF
#endif

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

/* ----------------------------------------------------------------------------
 * 3. Implementacao do dr_mp3 (Player MP3 de fundo leve para PS3)
 * ---------------------------------------------------------------------------- */
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
