package com.cover.reader.parser

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Build
import org.aomedia.avif.android.AvifDecoder
import java.io.File
import java.nio.ByteBuffer

/**
 * Utilitário universal de decodificação de imagens com suporte híbrido transparente a AVIF.
 * Em Android 12+ (API 31+): utiliza decodificação nativa do framework/hardware.
 * Em Android 10/11 (como Pocophone F1): decodifica JPG/PNG/WebP via framework e AVIF via libavif JNI embutida.
 */
object ImageDecoderCompat {

    /**
     * Decodifica um array de bytes em Bitmap, suportando AVIF em qualquer versão do Android.
     */
    fun decodeByteArray(
        bytes: ByteArray,
        offset: Int = 0,
        length: Int = bytes.size,
        options: BitmapFactory.Options? = null
    ): Bitmap? {
        if (bytes.isEmpty() || length <= 0 || offset < 0 || offset + length > bytes.size) {
            return null
        }

        val isBoundsOnly = options?.inJustDecodeBounds == true

        // 1. Tenta decodificação padrão via BitmapFactory primeiro
        // (Caminho ultra-rápido nativo para JPG, PNG, WebP em todos os Androids e AVIF no Android 12+)
        if (!isBoundsOnly) {
            val bmp = try {
                BitmapFactory.decodeByteArray(bytes, offset, length, options)
            } catch (t: Throwable) {
                null
            }
            if (bmp != null) {
                return bmp
            }
        } else {
            try {
                BitmapFactory.decodeByteArray(bytes, offset, length, options)
                if (options != null && options.outWidth > 0 && options.outHeight > 0) {
                    return null
                }
            } catch (t: Throwable) {
                // Falhou no nativo, prossegue para checar AVIF
            }
        }

        // 2. Se BitmapFactory retornou null (ex: arquivo AVIF no Android 10/11), utiliza libavif
        return try {
            val directBuffer = ByteBuffer.allocateDirect(length)
            directBuffer.put(bytes, offset, length)
            directBuffer.rewind()

            if (AvifDecoder.isAvifImage(directBuffer)) {
                directBuffer.rewind()
                val info = AvifDecoder.Info()
                if (AvifDecoder.getInfo(directBuffer, length, info)) {
                    if (isBoundsOnly && options != null) {
                        options.outWidth = info.width
                        options.outHeight = info.height
                        return null
                    }

                    directBuffer.rewind()
                    val sampleSize = (options?.inSampleSize ?: 1).coerceAtLeast(1)
                    val fullBmp = Bitmap.createBitmap(info.width, info.height, Bitmap.Config.ARGB_8888)
                    if (AvifDecoder.decode(directBuffer, length, fullBmp, 0)) {
                        if (sampleSize > 1) {
                            val targetW = (info.width / sampleSize).coerceAtLeast(1)
                            val targetH = (info.height / sampleSize).coerceAtLeast(1)
                            val scaled = Bitmap.createScaledBitmap(fullBmp, targetW, targetH, true)
                            fullBmp.recycle()
                            return scaled
                        }
                        return fullBmp
                    } else {
                        fullBmp.recycle()
                    }
                }
            }
            null
        } catch (t: Throwable) {
            t.printStackTrace()
            null
        }
    }

    /**
     * Decodifica um arquivo de imagem local do armazenamento, suportando AVIF em qualquer versão do Android.
     */
    fun decodeFile(filePath: String, options: BitmapFactory.Options? = null): Bitmap? {
        val file = File(filePath)
        if (!file.exists() || !file.isFile) return null

        val isBoundsOnly = options?.inJustDecodeBounds == true

        // Tenta decodificação padrão via arquivo primeiro
        if (!isBoundsOnly) {
            val bmp = try {
                BitmapFactory.decodeFile(filePath, options)
            } catch (t: Throwable) {
                null
            }
            if (bmp != null) return bmp
        } else {
            try {
                BitmapFactory.decodeFile(filePath, options)
                if (options != null && options.outWidth > 0 && options.outHeight > 0) {
                    return null
                }
            } catch (t: Throwable) {
                // Fallback
            }
        }

        // Fallback: lê bytes do arquivo e passa pelo decodificador híbrido
        return try {
            val bytes = file.readBytes()
            decodeByteArray(bytes, 0, bytes.size, options)
        } catch (t: Throwable) {
            t.printStackTrace()
            null
        }
    }
}
