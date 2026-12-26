package com.cover.reader.parser

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import com.cover.reader.model.InternalChapter
import com.cover.reader.model.NaturalOrderComparator
import com.github.junrar.Archive
import com.github.junrar.rarfile.FileHeader
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Locale

class CbrParser(private val file: File, private val subfolder: String? = null) : IBookParser {

    private val lock = Any()
    private var archive: Archive? = null
    private val headers: MutableList<FileHeader> = mutableListOf()
    private val pageBitmapCache = LruCache<Int, Bitmap>(8)

    init {
        synchronized(lock) {
            reloadArchiveInternal()
        }
    }

    override fun getTotalPages(): Int = synchronized(lock) { headers.size }

    override fun getPageBitmap(pageIndex: Int): Bitmap? {
        synchronized(lock) {
            val cached = pageBitmapCache.get(pageIndex)
            if (cached != null && !cached.isRecycled) {
                return cached
            }

            if (pageIndex < 0 || pageIndex >= headers.size) return null
            val header = headers[pageIndex]
            var bitmap = extractHeaderToBitmap(header)

            if (bitmap == null) {
                // Self-healing retry: RAR stream may have gotten desynced, reload archive and retry once
                if (reloadArchiveInternal() && pageIndex < headers.size) {
                    bitmap = extractHeaderToBitmap(headers[pageIndex])
                }
            }

            if (bitmap != null) {
                pageBitmapCache.put(pageIndex, bitmap)
            }
            return bitmap
        }
    }

    private fun extractHeaderToBitmap(header: FileHeader): Bitmap? {
        val arc = archive ?: return null
        return try {
            val out = ByteArrayOutputStream(if (header.unpSize > 0) header.unpSize.toInt() else 1024 * 512)
            arc.extractFile(header, out)
            val bytes = out.toByteArray()
            if (bytes.isNotEmpty()) {
                ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size)
            } else {
                null
            }
        } catch (t: Throwable) {
            t.printStackTrace()
            null
        }
    }

    private fun reloadArchiveInternal(): Boolean {
        return try {
            try {
                archive?.close()
            } catch (ignored: Throwable) {}
            if (!file.exists()) return false
            val arc = Archive(file)
            archive = arc
            headers.clear()
            var header = arc.nextFileHeader()
            val cleanSubfolder = subfolder?.trim()?.trim('/', '\\')
            while (header != null) {
                if (!header.isDirectory && isImageFile(header.fileName)) {
                    val norm = header.fileName.replace('\\', '/')
                    if (cleanSubfolder.isNullOrEmpty()) {
                        headers.add(header)
                    } else {
                        val parts = norm.split('/').filter { it.isNotEmpty() }
                        if (parts.size >= 2 && parts[parts.size - 2].equals(cleanSubfolder, ignoreCase = true)) {
                            headers.add(header)
                        }
                    }
                }
                header = arc.nextFileHeader()
            }
            headers.sortWith(Comparator { o1, o2 -> NaturalOrderComparator.compare(o1.fileName, o2.fileName) })
            true
        } catch (t: Throwable) {
            t.printStackTrace()
            false
        }
    }

    override fun extractCover(): Bitmap? {
        synchronized(lock) {
            return if (headers.isNotEmpty()) getPageBitmap(0) else null
        }
    }

    override fun close() {
        synchronized(lock) {
            try {
                archive?.close()
                archive = null
                pageBitmapCache.evictAll()
            } catch (e: Exception) {
                e.printStackTrace()
            }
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
                val arc = Archive(file)
                val imageHeaders = mutableListOf<FileHeader>()
                var header = arc.nextFileHeader()
                while (header != null) {
                    if (!header.isDirectory && isImageFileStatic(header.fileName)) {
                        imageHeaders.add(header)
                    }
                    header = arc.nextFileHeader()
                }
                imageHeaders.sortWith(Comparator { o1, o2 -> NaturalOrderComparator.compare(o1.fileName, o2.fileName) })

                val folderMap = LinkedHashMap<String, MutableList<Int>>()
                for ((index, h) in imageHeaders.withIndex()) {
                    val clean = h.fileName.replace('\\', '/').trimStart('/')
                    val parts = clean.split('/').filter { it.isNotEmpty() }
                    val folderName = if (parts.size >= 2) parts[parts.size - 2] else ""
                    folderMap.getOrPut(folderName) { mutableListOf() }.add(index)
                }
                arc.close()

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
            } catch (t: Throwable) {
                t.printStackTrace()
                emptyList()
            }
        }
    }
}
