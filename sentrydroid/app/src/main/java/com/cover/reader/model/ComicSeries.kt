package com.cover.reader.model

import java.io.Serializable

data class ComicSeries(
    val folderPath: String,
    val title: String,
    val books: MutableList<ComicBook>,
    var remoteTotalChapters: Int = 0,
    var remoteCompletedChapters: Int = 0,
    var remoteProgressPercent: Int = -1,
    var remoteChaptersLoaded: Boolean = false,
    var remoteSynopsis: String? = null,
    var remoteAuthor: String? = null,
    var remoteGenres: List<String>? = null
) : Serializable {

    val isRemote: Boolean
        get() = folderPath.startsWith("sentryweb://") || books.any { it.isRemote }

    val remoteSeriesId: String?
        get() = if (folderPath.startsWith("sentryweb://")) {
            folderPath.removePrefix("sentryweb://").ifEmpty { null }
        } else {
            books.firstOrNull()?.remoteSeriesId
        }

    val count: Int
        get() = if (isRemote && !remoteChaptersLoaded && remoteTotalChapters > 0) remoteTotalChapters else books.size

    val coverPath: String?
        get() = books.firstOrNull { it.coverPath != null }?.coverPath ?: books.firstOrNull()?.coverPath

    val format: BookFormat
        get() = books.firstOrNull()?.format ?: BookFormat.CBZ

    val isSingleBook: Boolean
        get() = books.size == 1

    val singleBook: ComicBook?
        get() = books.firstOrNull()

    val isFavorite: Boolean
        get() = books.any { it.isFavorite }

    val favoriteReadingState: String
        get() {
            val explicit = books.firstOrNull { !it.favoriteReadingState.isNullOrEmpty() }?.favoriteReadingState
            if (!explicit.isNullOrEmpty()) return explicit
            return when {
                isAllFinished -> "COMPLETED"
                hasInProgress || progressPercentage > 0 -> "READING"
                else -> "PLAN"
            }
        }

    val readingState: String
        get() = favoriteReadingState

    // Pre-computed cached values for 0ms sorting and binding
    var totalReadCount: Int = 0
        private set
    var progressPercentage: Int = 0
        private set
    var isAllFinished: Boolean = false
        private set
    var hasInProgress: Boolean = false
        private set
    var hasReadHistory: Boolean = false
        private set
    var latestReadTime: Long = 0L
        private set
    var latestReadBook: ComicBook? = null
        private set

    init {
        recomputeStats()
    }

    fun recomputeStats() {
        if (isRemote && !remoteChaptersLoaded && remoteTotalChapters > 0) {
            totalReadCount = remoteCompletedChapters.coerceIn(0, remoteTotalChapters)
            isAllFinished = totalReadCount >= remoteTotalChapters
            progressPercentage = if (isAllFinished) {
                100
            } else if (remoteProgressPercent >= 0) {
                remoteProgressPercent.coerceIn(0, 100)
            } else {
                ((totalReadCount.toFloat() / remoteTotalChapters.toFloat()) * 100f).toInt().coerceIn(0, 100)
            }
            hasInProgress = !isAllFinished && (progressPercentage > 0 || totalReadCount > 0)
            hasReadHistory = progressPercentage > 0 || totalReadCount > 0 || (books.firstOrNull()?.lastReadTime ?: 0L) > 0L
            latestReadBook = books.filter { it.lastReadTime > 0 }.maxByOrNull { it.lastReadTime } ?: books.firstOrNull()
            latestReadTime = latestReadBook?.lastReadTime ?: 0L
            return
        }

        if (books.isEmpty()) {
            totalReadCount = 0
            isAllFinished = false
            progressPercentage = 0
            hasInProgress = false
            hasReadHistory = false
            latestReadBook = null
            latestReadTime = 0L
            return
        }

        totalReadCount = books.count { it.isFinishedComputed }
        isAllFinished = totalReadCount == books.size

        if (isAllFinished) {
            progressPercentage = 100
        } else if (books.size == 1) {
            val single = books.firstOrNull()
            progressPercentage = if (single != null && single.currentPage > 0) {
                if (single.progressPercentage == 0) 1 else single.progressPercentage
            } else {
                0
            }
        } else {
            var totalChapterProgress = 0f
            var anyPageRead = false
            for (b in books) {
                when {
                    b.isFinishedComputed -> {
                        totalChapterProgress += 1.0f
                        anyPageRead = true
                    }
                    b.totalPages > 0 && b.currentPage > 0 -> {
                        totalChapterProgress += (b.currentPage.toFloat() / b.totalPages.toFloat()).coerceIn(0f, 1f)
                        anyPageRead = true
                    }
                    b.currentPage > 0 -> {
                        totalChapterProgress += 0.05f
                        anyPageRead = true
                    }
                }
            }
            if (!anyPageRead) {
                progressPercentage = 0
            } else {
                val rawPercent = (totalChapterProgress / books.size.toFloat()) * 100f
                progressPercentage = when {
                    rawPercent <= 0f -> 0
                    rawPercent < 1f -> 1
                    else -> rawPercent.toInt().coerceIn(1, 100)
                }
            }
        }

        hasInProgress = if (books.size == 1) {
            val single = books.firstOrNull()
            single != null && !single.isFinishedComputed && single.currentPage > 0
        } else {
            !isAllFinished && (totalReadCount > 0 || books.any { it.isFinishedComputed || it.currentPage > 0 })
        }
        hasReadHistory = totalReadCount > 0 || books.any { it.isFinishedComputed || it.currentPage > 0 }

        latestReadBook = books.filter { it.lastReadTime > 0 }.maxByOrNull { it.lastReadTime } ?: books.firstOrNull()
        latestReadTime = latestReadBook?.lastReadTime ?: 0L
    }

    fun sortChapters() {
        if (books.isEmpty()) return
        books.sortWith(Comparator { b1, b2 ->
            val n1 = if (b1.isRemote || b1.subfolder != null) b1.title else b1.file.name
            val n2 = if (b2.isRemote || b2.subfolder != null) b2.title else b2.file.name
            NaturalOrderComparator.compare(n1, n2)
        })
        recomputeStats()
    }
}