package com.cover.reader.ui

import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.view.View
import android.widget.EditText
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.LinearLayoutManager
import coil.load
import com.cover.reader.R
import com.cover.reader.data.AppPrefs
import com.cover.reader.data.BookRepository
import com.cover.reader.data.HapticManager
import com.cover.reader.data.MetadataService
import com.cover.reader.data.ReadingStatsManager
import com.cover.reader.data.SentryWebClient
import com.cover.reader.databinding.ActivitySeriesDetailBinding
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import com.cover.reader.model.ComicSeries
import com.cover.reader.ui.AchievementPopupHelper
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

class SeriesDetailActivity : AppCompatActivity() {

    companion object {
        const val EXTRA_SERIES = "extra_comic_series"
    }

    private lateinit var binding: ActivitySeriesDetailBinding
    private lateinit var repository: BookRepository
    private lateinit var metadataService: MetadataService
    private var series: ComicSeries? = null
    private lateinit var adapter: ChapterAdapter

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivitySeriesDetailBinding.inflate(layoutInflater)
        setContentView(binding.root)

        repository = BookRepository(this)
        metadataService = MetadataService(this)

        series = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getSerializableExtra(EXTRA_SERIES, ComicSeries::class.java)
        } else {
            @Suppress("DEPRECATION")
            intent.getSerializableExtra(EXTRA_SERIES) as? ComicSeries
        }

        if (series == null || series!!.books.isEmpty()) {
            finish()
            return
        }

        // Sort chapters naturally: CAP01, CAP02, CAP02.1, CAP02.2, CAP03...
        series!!.sortChapters()

        setupViews()
        updateTaskDescription()
    }

    private fun updateTaskDescription() {
        try {
            val icon = android.graphics.BitmapFactory.decodeResource(resources, R.mipmap.ic_launcher)
            @Suppress("DEPRECATION")
            val td = android.app.ActivityManager.TaskDescription(
                getString(R.string.app_name),
                icon,
                androidx.core.content.ContextCompat.getColor(this, R.color.oled_black)
            )
            setTaskDescription(td)
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    override fun onResume() {
        super.onResume()
        refreshProgress()
    }

    private fun refreshProgress() {
        val s = series ?: return
        if (s.isRemote) {
            val sid = s.remoteSeriesId ?: return
            lifecycleScope.launch {
                val fetched = SentryWebClient.fetchSeriesDetail(this@SeriesDetailActivity, sid)
                if (fetched != null && fetched.books.isNotEmpty()) {
                    s.books.clear()
                    s.books.addAll(fetched.books)
                    s.remoteChaptersLoaded = true
                    s.remoteTotalChapters = fetched.books.size
                    s.remoteCompletedChapters = fetched.books.count { it.isFinishedComputed }
                    if (!fetched.remoteSynopsis.isNullOrEmpty()) s.remoteSynopsis = fetched.remoteSynopsis
                    if (!fetched.remoteAuthor.isNullOrEmpty()) s.remoteAuthor = fetched.remoteAuthor
                    if (!fetched.remoteGenres.isNullOrEmpty()) s.remoteGenres = fetched.remoteGenres
                    s.recomputeStats()
                    adapter.notifyDataSetChanged()
                    updateSeriesHeader()
                }
            }
            return
        }

        lifecycleScope.launch {
            val all = repository.getLibraryBooks()
            val mapById = all.associateBy { it.id }
            val mapByPath = all.associateBy { it.filePath }
            series?.books?.forEach { b ->
                val updated = mapById[b.id] ?: (if (b.subfolder == null) mapByPath[b.filePath] else null)
                if (updated != null) {
                    b.currentPage = updated.currentPage
                    b.totalPages = updated.totalPages
                    b.lastReadTime = updated.lastReadTime
                    b.isFinished = updated.isFinished
                    if (updated.coverPath != null) b.coverPath = updated.coverPath
                }
            }
            series?.recomputeStats()
            adapter.notifyDataSetChanged()
            updateSeriesHeader()
        }
    }

    private fun setupViews() {
        val s = series ?: return

        binding.btnBack.setOnClickListener {
            finish()
        }

        binding.txtSeriesTitle.text = s.title
        binding.txtSeriesHeroName.text = s.title
        binding.txtSeriesBadge.text = if (s.isRemote) "${s.format.displayName} • SENTRYweb LAN" else s.format.displayName

        val badgeColor = when (s.format) {
            BookFormat.CBR -> ContextCompat.getColor(this, R.color.badge_cbr)
            BookFormat.CBZ -> ContextCompat.getColor(this, R.color.badge_cbz)
            BookFormat.PDF -> ContextCompat.getColor(this, R.color.badge_pdf)
            BookFormat.EPUB -> ContextCompat.getColor(this, R.color.badge_epub)
            BookFormat.MOBI -> ContextCompat.getColor(this, R.color.badge_mobi)
            BookFormat.IMG -> ContextCompat.getColor(this, R.color.badge_img)
        }
        binding.txtSeriesBadge.setTextColor(badgeColor)

        updateSeriesHeader()

        // Hero Cover (local File ou URL HTTP do SENTRYweb)
        val firstCover = s.coverPath
        val isHttp = !firstCover.isNullOrEmpty() && (firstCover.startsWith("http://") || firstCover.startsWith("https://"))
        if (isHttp) {
            val fallback = CoverGenerator.generateStylishCover(s.title, s.format)
            val placeholderDrawable = android.graphics.drawable.BitmapDrawable(resources, fallback)
            binding.imgSeriesHeroCover.load(firstCover) {
                crossfade(true)
                placeholder(placeholderDrawable)
                error(placeholderDrawable)
            }
        } else if (firstCover != null && File(firstCover).exists()) {
            binding.imgSeriesHeroCover.load(File(firstCover)) {
                crossfade(true)
            }
        } else {
            val fallback = CoverGenerator.generateStylishCover(s.title, s.format)
            binding.imgSeriesHeroCover.setImageBitmap(fallback)
        }

        // RecyclerView Chapters List
        binding.rvChapters.layoutManager = LinearLayoutManager(this)
        adapter = ChapterAdapter(
            chapters = s.books,
            onChapterClick = { clickedChapter ->
                openReader(clickedChapter)
            },
            onChapterLongClick = { clickedChapter ->
                showChapterOptionsDialog(clickedChapter)
            }
        )
        binding.rvChapters.adapter = adapter

        // Resume reading button
        binding.btnResumeSeries.setOnClickListener {
            val inProgress = s.latestReadBook
            val target = if (inProgress != null && inProgress.currentPage > 0 && !inProgress.isFinished) {
                inProgress
            } else {
                s.books.firstOrNull { !it.isFinished } ?: s.latestReadBook ?: s.books.firstOrNull()
            } ?: return@setOnClickListener
            openReader(target)
        }

        // Reading status 1-tap buttons
        binding.btnDetailPlan.setOnClickListener {
            lifecycleScope.launch {
                if (s.isRemote) {
                    s.books.forEach { it.favoriteReadingState = "PLAN" }
                    s.remoteSeriesId?.let { SentryWebClient.patchSeries(this@SeriesDetailActivity, it, readingStateDroid = "PLAN") }
                } else {
                    repository.setSeriesFavoriteState(s, "PLAN")
                }
                s.recomputeStats()
                adapter.notifyDataSetChanged()
                updateSeriesHeader()
                Toast.makeText(this@SeriesDetailActivity, getString(R.string.toast_added_plan), Toast.LENGTH_SHORT).show()
            }
        }
        binding.btnDetailReading.setOnClickListener {
            lifecycleScope.launch {
                if (s.isRemote) {
                    s.books.forEach { it.favoriteReadingState = "READING" }
                    s.remoteSeriesId?.let { SentryWebClient.patchSeries(this@SeriesDetailActivity, it, readingStateDroid = "READING") }
                } else {
                    repository.setSeriesFavoriteState(s, "READING")
                }
                s.recomputeStats()
                adapter.notifyDataSetChanged()
                updateSeriesHeader()
                Toast.makeText(this@SeriesDetailActivity, getString(R.string.toast_marked_reading), Toast.LENGTH_SHORT).show()
            }
        }
        binding.btnDetailCompleted.setOnClickListener {
            lifecycleScope.launch {
                val isCurrentlyCompleted = s.isAllFinished || s.favoriteReadingState == "COMPLETED"
                if (isCurrentlyCompleted) {
                    if (s.isRemote) {
                        s.books.forEach { b ->
                            b.favoriteReadingState = "PLAN"
                            b.isFinished = false
                            b.currentPage = 0
                        }
                        s.remoteSeriesId?.let { SentryWebClient.patchSeries(this@SeriesDetailActivity, it, action = "unmark_all_read") }
                    } else {
                        repository.setSeriesFavoriteState(s, "PLAN")
                        for (b in s.books) {
                            b.isFinished = false
                            b.currentPage = 0
                            repository.updateProgress(b, 0, b.totalPages, false)
                        }
                    }
                    s.recomputeStats()
                    adapter.notifyDataSetChanged()
                    updateSeriesHeader()
                    Toast.makeText(this@SeriesDetailActivity, getString(R.string.toast_all_unmarked), Toast.LENGTH_SHORT).show()
                } else {
                    if (s.isRemote) {
                        s.books.forEach { b ->
                            b.favoriteReadingState = "COMPLETED"
                            b.isFinished = true
                            b.currentPage = b.totalPages
                        }
                        s.remoteSeriesId?.let { SentryWebClient.patchSeries(this@SeriesDetailActivity, it, action = "mark_all_read") }
                    } else {
                        repository.setSeriesFavoriteState(s, "COMPLETED")
                        for (b in s.books) {
                            b.isFinished = true
                            val targetPage = b.totalPages
                            b.currentPage = targetPage
                            repository.updateProgress(b, targetPage, b.totalPages, true)
                        }
                    }
                    s.recomputeStats()
                    adapter.notifyDataSetChanged()
                    updateSeriesHeader()
                    HapticManager.vibrateSeriesFinished(this@SeriesDetailActivity)
                    Toast.makeText(this@SeriesDetailActivity, getString(R.string.toast_all_marked_read), Toast.LENGTH_SHORT).show()
                    val books = repository.getLibraryBooks()
                    val newlyUnlocked = ReadingStatsManager.checkNewlyUnlockedAchievements(this@SeriesDetailActivity, books)
                    for (item in newlyUnlocked) {
                        AchievementPopupHelper.show(this@SeriesDetailActivity, item)
                    }
                }
            }
        }
        binding.btnDetailFav.setOnClickListener {
            lifecycleScope.launch {
                val nowFav = if (s.isRemote) {
                    val target = !s.isFavorite
                    s.books.forEach { it.isFavorite = target }
                    s.remoteSeriesId?.let { SentryWebClient.patchSeries(this@SeriesDetailActivity, it, isFavorite = target) }
                    target
                } else {
                    repository.toggleSeriesFavorite(s)
                }
                val msg = if (nowFav) getString(R.string.toast_fav_added, s.title) else getString(R.string.toast_fav_removed, s.title)
                Toast.makeText(this@SeriesDetailActivity, msg, Toast.LENGTH_SHORT).show()
                s.recomputeStats()
                adapter.notifyDataSetChanged()
                updateSeriesHeader()
            }
        }

        setupSynopsis(s)
        if (!s.isRemote) {
            ensureChaptersPageCount(s)
        }
    }

    private fun ensureChaptersPageCount(series: ComicSeries) {
        lifecycleScope.launch(Dispatchers.IO) {
            var updatedAny = false
            val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
            val useIndividualCovers = prefs.getBoolean("pref_individual_chapter_covers", true)
            for (chapter in series.books) {
                if (chapter.totalPages <= 0) {
                    try {
                        val p = com.cover.reader.parser.BookParserFactory.createParser(
                            File(chapter.filePath),
                            chapter.format,
                            chapter.subfolder
                        )
                        p?.use {
                            val count = it.getTotalPages()
                            if (count > 0) {
                                chapter.totalPages = count
                                repository.updateProgress(chapter, chapter.currentPage, count, chapter.isFinished)
                                updatedAny = true
                            }
                        }
                    } catch (t: Throwable) {
                        t.printStackTrace()
                    }
                }

                val targetSub = if (useIndividualCovers) chapter.subfolder else null
                val targetId = if (useIndividualCovers) {
                    chapter.id
                } else {
                    chapter.filePath.replace(Regex("[^a-zA-Z0-9_-]"), "_")
                }

                val isMissingCover = chapter.coverPath == null || !File(chapter.coverPath!!).exists()
                val isWrongCoverType = if (!useIndividualCovers && chapter.subfolder != null) {
                    chapter.coverPath?.contains(chapter.subfolder!!.replace(Regex("[^a-zA-Z0-9_-]"), "_")) == true
                } else false

                if (isMissingCover || isWrongCoverType) {
                    try {
                        val cover = repository.extractAndCacheCover(File(chapter.filePath), chapter.format, targetId, targetSub)
                        if (cover != null) {
                            chapter.coverPath = cover
                            repository.updateProgress(chapter, chapter.currentPage, chapter.totalPages, chapter.isFinished)
                            updatedAny = true
                        }
                    } catch (t: Throwable) {
                        t.printStackTrace()
                    }
                }
            }
            if (updatedAny) {
                withContext(Dispatchers.Main) {
                    adapter.notifyDataSetChanged()
                    updateSeriesHeader()
                }
            }
        }
    }

    private var isSynopsisExpanded = false

    private fun setupSynopsis(series: ComicSeries) {
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        val onlineEnabled = prefs.getBoolean("pref_online_synopsis", true)
        if (!onlineEnabled) {
            binding.cardSynopsis.visibility = View.GONE
            return
        }

        binding.cardSynopsis.visibility = View.VISIBLE
        binding.btnEditSearchQuery.setOnClickListener {
            showEditSearchDialog(series)
        }

        loadSynopsis(series.title)
    }

    private fun loadSynopsis(rawTitle: String, customQuery: String? = null) {
        binding.progressSynopsis.visibility = View.VISIBLE
        binding.btnToggleSynopsis.visibility = View.GONE
        binding.txtSynopsisBody.text = getString(R.string.detail_fetching_synopsis)

        lifecycleScope.launch {
            val metadata = metadataService.getMetadata(rawTitle, customQuery, forceRefresh = (customQuery != null))
            binding.progressSynopsis.visibility = View.GONE

            if (metadata != null && metadata.synopsis.isNotBlank()) {
                binding.txtSynopsisBody.text = metadata.synopsis
                binding.txtSynopsisBody.maxLines = 3
                isSynopsisExpanded = false
                binding.btnToggleSynopsis.visibility = View.VISIBLE
                binding.btnToggleSynopsis.text = getString(R.string.detail_see_more)

                binding.btnToggleSynopsis.setOnClickListener {
                    isSynopsisExpanded = !isSynopsisExpanded
                    if (isSynopsisExpanded) {
                        binding.txtSynopsisBody.maxLines = Integer.MAX_VALUE
                        binding.btnToggleSynopsis.text = getString(R.string.detail_see_less)
                    } else {
                        binding.txtSynopsisBody.maxLines = 3
                        binding.btnToggleSynopsis.text = getString(R.string.detail_see_more)
                    }
                }

                // Gêneros e Status
                val metaDetails = StringBuilder()
                if (metadata.genres.isNotEmpty()) {
                    metaDetails.append(metadata.genres.take(5).joinToString(" • "))
                }
                if (!metadata.status.isNullOrBlank()) {
                    if (metaDetails.isNotEmpty()) metaDetails.append(" | ")
                    metaDetails.append(metadata.status)
                }
                if (metaDetails.isNotEmpty()) {
                    binding.txtSynopsisGenres.text = metaDetails.toString()
                    binding.txtSynopsisGenres.visibility = View.VISIBLE
                } else {
                    binding.txtSynopsisGenres.visibility = View.GONE
                }

                binding.txtSynopsisSource.text = getString(R.string.detail_source, metadata.source)
                binding.txtSynopsisSource.visibility = View.VISIBLE
            } else {
                val searchTarget = customQuery ?: metadataService.cleanTitle(rawTitle)
                binding.txtSynopsisBody.text = getString(R.string.detail_synopsis_not_found, searchTarget)
                binding.txtSynopsisGenres.visibility = View.GONE
                binding.txtSynopsisSource.visibility = View.GONE
                binding.btnToggleSynopsis.visibility = View.GONE
            }
        }
    }

    private fun showEditSearchDialog(series: ComicSeries) {
        val currentClean = metadataService.cleanTitle(series.title)
        SentryDialog.showInput(
            context = this,
            title = getString(R.string.detail_search_meta_title),
            message = getString(R.string.detail_search_meta_msg),
            icon = "🔍",
            hint = getString(R.string.detail_search_meta_hint),
            currentText = currentClean,
            positiveText = getString(R.string.btn_search)
        ) { query ->
            if (query.isNotBlank()) {
                loadSynopsis(series.title, customQuery = query)
            }
        }
    }

    private fun showChapterOptionsDialog(chapter: ComicBook) {
        val actionText = if (chapter.isFinished) getString(R.string.opt_mark_unread) else getString(R.string.opt_mark_read)
        val title = if (chapter.title.isNotBlank()) chapter.title else (if (chapter.file.isDirectory) chapter.file.name else chapter.file.nameWithoutExtension)
        val currentIndex = series?.books?.indexOf(chapter) ?: -1
        val options = mutableListOf(actionText, getString(R.string.opt_read_this_chapter))
        if (!chapter.isFinished && currentIndex > 0) {
            options.add(getString(R.string.opt_mark_prev_read))
        }

        val statusInfo = if (chapter.isFinished) getString(R.string.status_read_check) else getString(R.string.status_unread)
        val message = if (currentIndex >= 0 && (series?.count ?: 0) > 0) {
            getString(R.string.chapter_of_series, currentIndex + 1, series?.count ?: 0, statusInfo)
        } else {
            statusInfo
        }

        SentryDialog.showOptions(
            context = this,
            title = title,
            icon = "📖",
            message = message,
            options = options
        ) { which ->
            when (which) {
                0 -> {
                    lifecycleScope.launch {
                        val newFinished = if (chapter.isRemote) {
                            val targetDone = !chapter.isFinished
                            val targetPage = if (targetDone) (if (chapter.totalPages > 0) chapter.totalPages else 1) else 0
                            chapter.remoteChapterId?.let { chId ->
                                SentryWebClient.syncChapterProgress(this@SeriesDetailActivity, chId, targetPage, chapter.totalPages, isCompleted = targetDone)
                            }
                            targetDone
                        } else {
                            repository.toggleFinished(chapter)
                        }
                        chapter.isFinished = newFinished
                        if (newFinished) {
                            chapter.currentPage = if (chapter.totalPages > 0) chapter.totalPages else 1
                            Toast.makeText(this@SeriesDetailActivity, getString(R.string.reader_marked_read), Toast.LENGTH_SHORT).show()
                        } else {
                            chapter.currentPage = 0
                            Toast.makeText(this@SeriesDetailActivity, getString(R.string.reader_marked_unread), Toast.LENGTH_SHORT).show()
                        }
                        series?.recomputeStats()
                        adapter.notifyDataSetChanged()
                        updateSeriesHeader()
                    }
                }
                1 -> {
                    openReader(chapter)
                }
                2 -> {
                    lifecycleScope.launch {
                        series?.let { s ->
                            for (i in 0..currentIndex) {
                                val b = s.books[i]
                                if (!b.isFinished) {
                                    val tp = if (b.totalPages > 0) b.totalPages else 1
                                    if (b.isRemote) {
                                        b.remoteChapterId?.let { chId ->
                                            SentryWebClient.syncChapterProgress(this@SeriesDetailActivity, chId, tp, b.totalPages, isCompleted = true)
                                        }
                                    } else {
                                        repository.updateProgress(b, tp, b.totalPages, forceFinished = true)
                                    }
                                    b.isFinished = true
                                    b.currentPage = tp
                                }
                            }
                            s.recomputeStats()
                            adapter.notifyDataSetChanged()
                            updateSeriesHeader()
                            Toast.makeText(this@SeriesDetailActivity, getString(R.string.toast_prev_marked_read), Toast.LENGTH_SHORT).show()
                        }
                    }
                }
            }
        }
    }

    private fun updateSeriesHeader() {
        val s = series ?: return
        val total = s.count
        val read = s.totalReadCount
        binding.txtSeriesStats.text = getString(R.string.info_read_badge, read, total, s.progressPercentage)

        val inProgress = s.latestReadBook
        if (inProgress != null && inProgress.currentPage > 0 && !inProgress.isFinished) {
            val title = if (inProgress.title.isNotBlank()) inProgress.title else (if (inProgress.file.isDirectory) inProgress.file.name else inProgress.file.nameWithoutExtension)
            binding.btnResumeSeries.text = getString(R.string.btn_continue_from, title)
        } else {
            val firstUnread = s.books.firstOrNull { !it.isFinished } ?: s.books.firstOrNull()
            if (firstUnread != null) {
                val title = if (firstUnread.title.isNotBlank()) firstUnread.title else (if (firstUnread.file.isDirectory) firstUnread.file.name else firstUnread.file.nameWithoutExtension)
                binding.btnResumeSeries.text = getString(R.string.btn_read_chapter, title)
            } else {
                binding.btnResumeSeries.text = getString(R.string.btn_no_chapters)
            }
        }

        val state = s.favoriteReadingState
        // Plan
        if (state == "PLAN") {
            binding.btnDetailPlan.setBackgroundResource(R.drawable.bg_chip_fav_selected)
            binding.btnDetailPlan.setTextColor(Color.parseColor("#F59E0B"))
            binding.btnDetailPlan.setTypeface(null, android.graphics.Typeface.BOLD)
        } else {
            binding.btnDetailPlan.setBackgroundResource(R.drawable.bg_reader_btn)
            binding.btnDetailPlan.setTextColor(Color.parseColor("#94A3B8"))
            binding.btnDetailPlan.setTypeface(null, android.graphics.Typeface.NORMAL)
        }
        // Reading
        if (state == "READING") {
            binding.btnDetailReading.setBackgroundResource(R.drawable.bg_chip_selected)
            binding.btnDetailReading.setTextColor(ContextCompat.getColor(this, R.color.cyan_accent))
            binding.btnDetailReading.setTypeface(null, android.graphics.Typeface.BOLD)
        } else {
            binding.btnDetailReading.setBackgroundResource(R.drawable.bg_reader_btn)
            binding.btnDetailReading.setTextColor(Color.parseColor("#94A3B8"))
            binding.btnDetailReading.setTypeface(null, android.graphics.Typeface.NORMAL)
        }
        // Completed
        if (state == "COMPLETED") {
            binding.btnDetailCompleted.setBackgroundResource(R.drawable.bg_chip_completed_selected)
            binding.btnDetailCompleted.setTextColor(Color.parseColor("#10B981"))
            binding.btnDetailCompleted.setTypeface(null, android.graphics.Typeface.BOLD)
        } else {
            binding.btnDetailCompleted.setBackgroundResource(R.drawable.bg_reader_btn)
            binding.btnDetailCompleted.setTextColor(Color.parseColor("#94A3B8"))
            binding.btnDetailCompleted.setTypeface(null, android.graphics.Typeface.NORMAL)
        }
        // Fav
        if (s.isFavorite) {
            binding.btnDetailFav.setBackgroundResource(R.drawable.bg_chip_fav_selected)
            binding.btnDetailFav.text = "⭐"
            binding.btnDetailFav.setTextColor(Color.parseColor("#FBBF24"))
        } else {
            binding.btnDetailFav.setBackgroundResource(R.drawable.bg_reader_btn)
            binding.btnDetailFav.text = "☆"
            binding.btnDetailFav.setTextColor(Color.parseColor("#64748B"))
        }
    }

    private fun openReader(book: ComicBook) {
        val intent = Intent(this, ReaderActivity::class.java).apply {
            putExtra(ReaderActivity.EXTRA_BOOK, book)
            putExtra(ReaderActivity.EXTRA_SERIES, series)
        }
        startActivity(intent)
    }
}
