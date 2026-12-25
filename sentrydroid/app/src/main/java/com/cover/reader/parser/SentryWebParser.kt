package com.cover.reader.parser

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import com.cover.reader.data.SentryWebClient

/**
 * Parser de streaming HTTP página-a-página para capítulos remotos do SENTRYweb (CBZ, CBR, IMG).
 * Mantém um pequeno cache de bytes em memória para viradas de página suaves sem sobrecarregar RAM.
 */
class SentryWebParser(
    private val appContext: Context,
    private val chapterId: String,
    private val pageCount: Int
) : IBookParser {

    // Cache de bytes comprimidos (até ~16 MB) para re-leitura instantânea ao voltar páginas
    private val bytesCache = object : LruCache<Int, ByteArray>(16 * 1024 * 1024) {
        override fun sizeOf(key: Int, value: ByteArray): Int = value.size
    }

    override fun getTotalPages(): Int = pageCount

    override fun getPageBitmap(pageIndex: Int): Bitmap? {
        if (pageIndex < 0 || pageIndex >= pageCount) return null
        val bytes = bytesCache.get(pageIndex)
            ?: SentryWebClient.downloadPageBytesSync(appContext, chapterId, pageIndex)?.also {
                if (it.size <= 16 * 1024 * 1024) {
                    bytesCache.put(pageIndex, it)
                }
            }
            ?: return null

        // Decodifica em 100% da resolução original (idêntico a CbzParser/CbrParser) para nitidez máxima
        // mesmo em páginas HD ou tiras verticais longas de Webtoon/Manhwa.
        return try {
            ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size)
        } catch (oom: OutOfMemoryError) {
            decodeWithSafeBounds(bytes, reqWidth = 1440, reqHeight = 2560)
        } catch (t: Throwable) {
            t.printStackTrace()
            null
        }
    }

    override fun extractCover(): Bitmap? {
        if (pageCount <= 0) return null
        val bytes = bytesCache.get(0)
            ?: SentryWebClient.downloadPageBytesSync(appContext, chapterId, 0)
            ?: return null
        return decodeWithSafeBounds(bytes, reqWidth = 400, reqHeight = 600)
    }

    private fun decodeWithSafeBounds(bytes: ByteArray, reqWidth: Int, reqHeight: Int): Bitmap? {
        return try {
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, bounds)

            var inSampleSize = 1
            if (bounds.outHeight > reqHeight || bounds.outWidth > reqWidth) {
                val halfHeight = bounds.outHeight / 2
                val halfWidth = bounds.outWidth / 2
                while ((halfHeight / inSampleSize) >= reqHeight && (halfWidth / inSampleSize) >= reqWidth) {
                    inSampleSize *= 2
                }
            }

            val opts = BitmapFactory.Options().apply {
                this.inSampleSize = inSampleSize
                inPreferredConfig = Bitmap.Config.ARGB_8888
            }
            ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, opts)
        } catch (t: Throwable) {
            t.printStackTrace()
            null
        }
    }

    override fun close() {
        bytesCache.evictAll()
    }
}
