package com.cover.reader.parser

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import com.cover.reader.model.InternalChapter
import com.cover.reader.model.NaturalOrderComparator
import java.io.File
import java.util.Locale
import java.util.zip.ZipEntry
import java.util.zip.ZipFile

class CbzParser(private val file: File, private val subfolder: String? = null) : IBookParser {

    private var zipFile: ZipFile? = null
    private val imageEntries: MutableList<ZipEntry> = mutableListOf()

    init {
        try {
            val zip = ZipFile(file)
            zipFile = zip
            val entries = zip.entries()
            val cleanSubfolder = subfolder?.trim()?.trim('/', '\\')
            while (entries.hasMoreElements()) {
                val entry = entries.nextElement()
                if (!entry.isDirectory && isImageFile(entry.name)) {
                    val norm = entry.name.replace('\\', '/')
                    if (cleanSubfolder.isNullOrEmpty()) {
                        imageEntries.add(entry)
                    } else {
                        val parts = norm.split('/').filter { it.isNotEmpty() }
                        if (parts.size >= 2 && parts[parts.size - 2].equals(cleanSubfolder, ignoreCase = true)) {
                            imageEntries.add(entry)
                        }
                    }
                }
            }
            // Sort naturally so page_02 comes before page_10
            imageEntries.sortWith(Comparator { o1, o2 -> NaturalOrderComparator.compare(o1.name, o2.name) })
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    override fun getTotalPages(): Int = imageEntries.size

    override fun getPageBitmap(pageIndex: Int): Bitmap? {
        if (pageIndex < 0 || pageIndex >= imageEntries.size) return null
        val entry = imageEntries[pageIndex]
        return try {
            val bytes = zipFile?.getInputStream(entry)?.use { it.readBytes() } ?: return null
            ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    override fun extractCover(): Bitmap? {
        if (imageEntries.isEmpty()) return null
        val entry = imageEntries[0]
        return try {
            val bytes = zipFile?.getInputStream(entry)?.use { it.readBytes() } ?: return null

            // Downsample thumbnail for fast loading and low memory
            val options = BitmapFactory.Options().apply {
                inJustDecodeBounds = true
            }
            ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, options)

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
            ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, decodeOptions)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    override fun close() {
        try {
            zipFile?.close()
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    private fun isImageFile(name: String): Boolean {
        return isImageFileStatic(name)
    }

    companion object {
        fun isImageFileStatic(name: String): Boolean {
            val lower = name.lowercase(Locale.ROOT)
            return lower.endsWith(".jpg") || lower.endsWith(".jpeg") ||
                    lower.endsWith(".png") || lower.endsWith(".webp") ||
                    lower.endsWith(".bmp") || lower.endsWith(".jfif") ||
                    lower.endsWith(".avif") || lower.endsWith(".gif")
        }

        fun getInternalChapters(file: File): List<InternalChapter> {
            if (!file.exists()) return emptyList()
            return try {
                val zip = ZipFile(file)
                val imageEntries = mutableListOf<ZipEntry>()
                val entries = zip.entries()
                while (entries.hasMoreElements()) {
                    val entry = entries.nextElement()
                    if (!entry.isDirectory && isImageFileStatic(entry.name)) {
                        imageEntries.add(entry)
                    }
                }
                imageEntries.sortWith(Comparator { o1, o2 -> NaturalOrderComparator.compare(o1.name, o2.name) })

                val folderMap = LinkedHashMap<String, MutableList<Int>>()
                for ((index, entry) in imageEntries.withIndex()) {
                    val clean = entry.name.replace('\\', '/').trimStart('/')
                    val parts = clean.split('/').filter { it.isNotEmpty() }
                    val folderName = if (parts.size >= 2) parts[parts.size - 2] else ""
                    folderMap.getOrPut(folderName) { mutableListOf() }.add(index)
                }
                zip.close()

                if (folderMap.size >= 2 && folderMap.keys.any { it.isNotEmpty() }) {
                    folderMap.map { (folder, pages) ->
                        InternalChapter(
                            name = folder.ifEmpty { "Início" },
                            startPage = pages.first(),
                            pageCount = pages.size
                        )
                    }
                } else {
                    emptyList()
                }
            } catch (e: Exception) {
                e.printStackTrace()
                emptyList()
            }
        }
    }
}
