package com.cover.reader.model

import java.io.File
import java.io.Serializable

data class ComicBook(
    val id: String,
    var title: String,
    val filePath: String,
    val format: BookFormat,
    var coverPath: String? = null,
    var totalPages: Int = 0,
    var currentPage: Int = 0,
    var lastReadTime: Long = 0,
    var isFavorite: Boolean = false,
    var isFinished: Boolean = false,
    var fileSize: Long = 0,
    var startPage: Int = 0,
    val subfolder: String? = null,
    var favoriteReadingState: String? = null
) : Serializable {

    val file: File
        get() = File(filePath)

    val isRemote: Boolean
        get() = filePath.startsWith("sentryweb://")

    val remoteSeriesId: String?
        get() = if (isRemote) filePath.removePrefix("sentryweb://").substringBefore("/").ifEmpty { null } else null

    val remoteChapterId: String?
        get() = if (isRemote) filePath.removePrefix("sentryweb://").substringAfter("/", "").ifEmpty { null } else null

    val progressPercentage: Int
        get() {
            if (isFinished) return 100
            if (totalPages <= 0 || currentPage <= 0) return 0
            val raw = (currentPage.toFloat() / totalPages.toFloat()) * 100f
            return if (raw > 0f && raw < 1f) 1 else raw.toInt().coerceIn(0, 100)
        }

    val isFinishedComputed: Boolean
        get() = isFinished || (totalPages > 0 && currentPage >= totalPages)

    val formattedFileSize: String
        get() {
            if (isRemote) {
                if (fileSize <= 0L) return "SENTRYweb LAN"
            }
            var size = fileSize
            if (!isRemote && format == BookFormat.IMG && (size <= 4096L || size == 0L)) {
                val target = if (!subfolder.isNullOrEmpty()) File(file, subfolder) else file
                val computed = computeFolderSize(target)
                if (computed > 0) {
                    fileSize = computed
                    size = computed
                }
            }
            val mb = size.toDouble() / (1024 * 1024)
            return if (mb >= 1.0) String.format("%.1f MB", mb) else String.format("%.0f KB", size.toDouble() / 1024)
        }

    companion object {
        fun computeFolderSize(dir: File): Long {
            if (!dir.exists()) return 0L
            if (!dir.isDirectory) return dir.length()
            val children = dir.listFiles() ?: return 0L
            var sum = 0L
            for (f in children) {
                if (f.isFile) {
                    if (com.cover.reader.parser.ImageFolderParser.isImageFile(f.name)) {
                        sum += f.length()
                    }
                } else if (f.isDirectory) {
                    sum += computeFolderSize(f)
                }
            }
            return sum
        }
    }
}
