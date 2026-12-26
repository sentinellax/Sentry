package com.cover.reader.parser

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import com.cover.reader.model.NaturalOrderComparator
import java.io.File
import java.util.Locale

class ImageFolderParser(private val dir: File, private val subfolder: String? = null) : IBookParser {

    private val imageFiles: MutableList<File> = mutableListOf()

    init {
        val targetDir = if (!subfolder.isNullOrEmpty()) {
            File(dir, subfolder)
        } else {
            dir
        }

        if (targetDir.exists() && targetDir.isDirectory) {
            val files = targetDir.listFiles() ?: emptyArray()
            for (f in files) {
                if (f.isFile && isImageFile(f.name)) {
                    imageFiles.add(f)
                }
            }
            // Sort naturally so page_2.jpg comes before page_10.jpg
            imageFiles.sortWith(Comparator { o1, o2 ->
                NaturalOrderComparator.compare(o1.name, o2.name)
            })
        }
    }

    override fun getTotalPages(): Int = imageFiles.size

    override fun getPageBitmap(pageIndex: Int): Bitmap? {
        if (pageIndex < 0 || pageIndex >= imageFiles.size) return null
        val file = imageFiles[pageIndex]
        return try {
            // Decodifica em resolução 100% original (evita borrar webtoons/manhwas altos);
            // só reduz se realmente estourar memória (OOM).
            try {
                ImageDecoderCompat.decodeFile(file.absolutePath)
            } catch (oom: OutOfMemoryError) {
                val decodeOptions = BitmapFactory.Options().apply {
                    inSampleSize = 2
                    inPreferredConfig = Bitmap.Config.ARGB_8888
                }
                ImageDecoderCompat.decodeFile(file.absolutePath, decodeOptions)
            }
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    override fun extractCover(): Bitmap? {
        if (imageFiles.isEmpty()) return null
        val file = imageFiles[0]
        return try {
            val options = BitmapFactory.Options().apply {
                inJustDecodeBounds = true
            }
            ImageDecoderCompat.decodeFile(file.absolutePath, options)

            val reqWidth = 400
            val reqHeight = 600
            var inSampleSize = 1
            if (options.outHeight > reqHeight || options.outWidth > reqWidth) {
                val halfHeight = options.outHeight / 2
                val halfWidth = options.outWidth / 2
                while ((halfHeight / inSampleSize) >= reqHeight && (halfWidth / inSampleSize) >= reqWidth) {
                    inSampleSize *= 2
                }
            }

            val decodeOptions = BitmapFactory.Options().apply {
                this.inSampleSize = inSampleSize
            }
            ImageDecoderCompat.decodeFile(file.absolutePath, decodeOptions)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    override fun close() {
        imageFiles.clear()
    }

    companion object {
        fun isImageFile(name: String): Boolean {
            val lower = name.lowercase(Locale.ROOT)
            return lower.endsWith(".jpg") ||
                    lower.endsWith(".jpeg") ||
                    lower.endsWith(".png") ||
                    lower.endsWith(".webp") ||
                    lower.endsWith(".bmp") ||
                    lower.endsWith(".jfif") ||
                    lower.endsWith(".avif") ||
                    lower.endsWith(".gif")
        }
    }
}
