package com.cover.reader.ui

import android.content.Context
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.Button
import android.widget.FrameLayout
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.core.view.GravityCompat
import androidx.drawerlayout.widget.DrawerLayout
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.GridLayoutManager
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import androidx.viewpager2.widget.ViewPager2
import com.cover.reader.R
import com.cover.reader.data.AppPrefs
import com.cover.reader.data.BookRepository
import com.cover.reader.data.ReadingStatsManager
import com.cover.reader.data.HapticManager
import com.cover.reader.data.SentryWebClient
import com.cover.reader.ui.AchievementPopupHelper
import com.cover.reader.databinding.ActivityReaderBinding
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import com.cover.reader.model.ComicSeries
import com.cover.reader.model.NaturalOrderComparator
import com.cover.reader.parser.BookParserFactory
import com.cover.reader.parser.EpubParser
import com.cover.reader.parser.IBookParser
import com.cover.reader.parser.MobiParser
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import kotlin.math.max
import kotlin.math.min

class ReaderActivity : AppCompatActivity() {

    companion object {
        const val EXTRA_BOOK = "extra_comic_book"
        const val EXTRA_SERIES = "extra_comic_series"
        private const val PREFS_NAME = "reader_preferences"
        private const val KEY_WEBTOON_MODE = "key_webtoon_mode"
        private const val KEY_MANGA_MODE = "key_manga_mode"
        private const val AUTO_HIDE_DELAY_MS = 3500L
    }

    private lateinit var binding: ActivityReaderBinding
    private lateinit var repository: BookRepository
    private var comicBook: ComicBook? = null
    private var currentSeries: ComicSeries? = null
    private var parser: IBookParser? = null
    private var pagerAdapter: ReaderPagerAdapter? = null
    private var webtoonAdapter: WebtoonAdapter? = null
    private var drawerChaptersAdapter: ReaderChapterAdapter? = null
    private var drawerPagesAdapter: ReaderPagesAdapter? = null
    private var currentSeriesChapters: List<ComicBook> = emptyList()

    private var isWebtoonMode: Boolean = false
    private var isMangaMode: Boolean = false
    private var isCropEnabled: Boolean = false
    private var isHudVisible: Boolean = true
    private var currentPageIndex: Int = 0
    private var useSystemBrightness: Boolean = true
    private var currentBrightness: Float = 0.65f

    private var sessionStartTimeMs: Long = 0L
    private var lastRecordedPageIndex: Int = -1
    private var maxWebtoonPosSeen: Int = -1

    private val handler = Handler(Looper.getMainLooper())
    private val hideHudRunnable = Runnable { hideHudWithAnimation() }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivityReaderBinding.inflate(layoutInflater)
        setContentView(binding.root)

        enableImmersiveMode()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            window.decorView.isForceDarkAllowed = false
            binding.readerRoot.isForceDarkAllowed = false
            binding.viewPager.isForceDarkAllowed = false
            binding.rvWebtoon.isForceDarkAllowed = false
        }
        repository = BookRepository(this)

        comicBook = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getSerializableExtra(EXTRA_BOOK, ComicBook::class.java)
        } else {
            @Suppress("DEPRECATION")
            intent.getSerializableExtra(EXTRA_BOOK) as? ComicBook
        }

        currentSeries = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getSerializableExtra(EXTRA_SERIES, ComicSeries::class.java)
        } else {
            @Suppress("DEPRECATION")
            intent.getSerializableExtra(EXTRA_SERIES) as? ComicSeries
        }

        if (comicBook == null) {
            val filePath = intent.getStringExtra("extra_file_path") ?: intent.data?.path
            if (filePath != null) {
                val f = File(filePath)
                val format = BookFormat.fromFile(f)
                if (f.exists() && format != null) {
                    comicBook = ComicBook(
                        id = repository.generateFileId(f),
                        title = if (f.isDirectory) f.name else f.nameWithoutExtension,
                        filePath = f.absolutePath,
                        format = format,
                        coverPath = null,
                        totalPages = 0,
                        currentPage = 0,
                        lastReadTime = System.currentTimeMillis(),
                        isFinished = false,
                        fileSize = if (f.isDirectory) ComicBook.computeFolderSize(f) else f.length()
                    )
                }
            }
        }

        if (comicBook == null) {
            val dataUri = intent.data
            if (dataUri != null && dataUri.scheme == "content") {
                binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_LOCKED_CLOSED)
                lifecycleScope.launch {
                    val resolved = withContext(Dispatchers.IO) { resolveExternalUriToBook(dataUri) }
                    if (resolved != null) {
                        comicBook = resolved
                        startReaderSession()
                    } else {
                        Toast.makeText(this@ReaderActivity, getString(R.string.reader_error_load), Toast.LENGTH_SHORT).show()
                        finish()
                    }
                }
                return
            }

            Toast.makeText(this, getString(R.string.reader_error_load), Toast.LENGTH_SHORT).show()
            finish()
            return
        }

        binding.drawerLayout.setDrawerLockMode(DrawerLayout.LOCK_MODE_LOCKED_CLOSED)
        startReaderSession()
    }

    private fun startReaderSession() {
        restoreSeriesPreferences()
        setupViews()
        setupDrawer()
        loadBook()
        scheduleAutoHide()
        updateTaskDescription()
    }

    private fun resolveExternalUriToBook(uri: android.net.Uri): ComicBook? {
        return try {
            var displayName: String? = null
            contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val idx = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) displayName = cursor.getString(idx)
                }
            }
            val fallbackName = uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':')
            val rawName = (displayName ?: fallbackName ?: "external_comic.cbz")
                .replace(Regex("[\\\\/:*?\"<>|]"), "_")

            val extDir = File(cacheDir, "external_open").apply { mkdirs() }
            extDir.listFiles()?.forEach { old -> runCatching { old.delete() } }

            val targetFile = File(extDir, rawName)
            contentResolver.openInputStream(uri)?.use { input ->
                targetFile.outputStream().use { output ->
                    input.copyTo(output, bufferSize = 64 * 1024)
                }
            } ?: return null

            val format = BookFormat.fromFile(targetFile) ?: BookFormat.CBZ
            val internal = if (format == BookFormat.CBZ || format == BookFormat.CBR || format == BookFormat.EPUB) {
                runCatching { BookParserFactory.getInternalChapters(targetFile, format) }.getOrDefault(emptyList())
            } else {
                emptyList()
            }
            if (internal.size > 1) {
                val firstCh = internal.first()
                ComicBook(
                    id = "${targetFile.absolutePath}#${firstCh.folderName}",
                    title = firstCh.name,
                    filePath = targetFile.absolutePath,
                    format = format,
                    coverPath = null,
                    totalPages = firstCh.pageCount,
                    currentPage = 0,
                    lastReadTime = System.currentTimeMillis(),
                    isFinished = false,
                    fileSize = targetFile.length(),
                    subfolder = firstCh.folderName
                )
            } else {
                ComicBook(
                    id = repository.generateFileId(targetFile),
                    title = targetFile.nameWithoutExtension,
                    filePath = targetFile.absolutePath,
                    format = format,
                    coverPath = null,
                    totalPages = 0,
                    currentPage = 0,
                    lastReadTime = System.currentTimeMillis(),
                    isFinished = false,
                    fileSize = targetFile.length()
                )
            }
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun restoreSeriesPreferences() {
        val prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE)
        val seriesKeyHash = getSeriesKey().hashCode()
        val webtoonKey = "webtoon_mode_$seriesKeyHash"
        val mangaKey = "manga_mode_$seriesKeyHash"

        isWebtoonMode = if (prefs.contains(webtoonKey)) {
            prefs.getBoolean(webtoonKey, false)
        } else {
            prefs.getBoolean(KEY_WEBTOON_MODE, false)
        }

        isMangaMode = if (prefs.contains(mangaKey)) {
            prefs.getBoolean(mangaKey, false)
        } else {
            prefs.getBoolean(KEY_MANGA_MODE, false)
        }
    }

    private fun updateTaskDescription() {
        try {
            val icon = android.graphics.BitmapFactory.decodeResource(resources, R.mipmap.ic_launcher)
            @Suppress("DEPRECATION")
            val td = android.app.ActivityManager.TaskDescription(
                getString(R.string.app_name),
                icon,
                ContextCompat.getColor(this, R.color.oled_black)
            )
            setTaskDescription(td)
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    private fun enableImmersiveMode() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.insetsController?.let {
                it.hide(WindowInsets.Type.statusBars() or WindowInsets.Type.navigationBars())
                it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        } else {
            @Suppress("DEPRECATION")
            window.decorView.systemUiVisibility = (
                    View.SYSTEM_UI_FLAG_FULLSCREEN
                            or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            or View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                            or View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                            or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                    )
        }
    }

    private fun setupViews() {
        val book = comicBook ?: return

        // 1. Linha 1: Nome da Obra + Capítulo com Sidescroller Marquee Automático
        val seriesName = currentSeries?.title
            ?: File(book.filePath).parentFile?.name?.takeIf { it != "external_open" }
            ?: ""
        val displayTitle = if (seriesName.isNotBlank() && !book.title.startsWith(seriesName, ignoreCase = true)) {
            "$seriesName • ${book.title}"
        } else {
            book.title
        }
        binding.txtReaderTitle.text = displayTitle
        binding.txtReaderTitle.isSelected = true

        // Formato Badge
        binding.txtReaderFormatBadge.text = book.format.displayName
        val badgeColor = when (book.format) {
            BookFormat.CBR -> ContextCompat.getColor(this, R.color.badge_cbr)
            BookFormat.CBZ -> ContextCompat.getColor(this, R.color.badge_cbz)
            BookFormat.PDF -> ContextCompat.getColor(this, R.color.badge_pdf)
            BookFormat.EPUB -> ContextCompat.getColor(this, R.color.badge_epub)
            BookFormat.MOBI -> ContextCompat.getColor(this, R.color.badge_mobi)
            BookFormat.IMG -> ContextCompat.getColor(this, R.color.badge_img)
        }
        binding.txtReaderFormatBadge.setTextColor(badgeColor)

        // 2. Linha 2: Botão Voltar
        binding.btnBack.setOnClickListener {
            finish()
        }

        // Modo Leitura (Paginado / Webtoon)
        updateReadingModeUi()
        binding.btnReaderMode.setOnClickListener {
            isWebtoonMode = !isWebtoonMode

            val prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE)
            val webtoonKey = "webtoon_mode_${getSeriesKey().hashCode()}"
            prefs.edit()
                .putBoolean(webtoonKey, isWebtoonMode)
                .putBoolean(KEY_WEBTOON_MODE, isWebtoonMode)
                .apply()

            updateReadingModeUi()

            if (isWebtoonMode) {
                binding.rvWebtoon.resetZoom()
                binding.viewPager.visibility = View.GONE
                binding.rvWebtoon.visibility = View.VISIBLE
                val lm = binding.rvWebtoon.layoutManager as? LinearLayoutManager
                lm?.scrollToPositionWithOffset(currentPageIndex, 0)
                Toast.makeText(this, getString(R.string.reader_webtoon_on), Toast.LENGTH_SHORT).show()
            } else {
                binding.rvWebtoon.resetZoom()
                binding.rvWebtoon.visibility = View.GONE
                binding.viewPager.visibility = View.VISIBLE
                binding.viewPager.setCurrentItem(currentPageIndex, false)
                Toast.makeText(this, getString(R.string.reader_paged_on), Toast.LENGTH_SHORT).show()
            }
            updatePageIndicator(currentPageIndex)
            scheduleAutoHide()
        }

        // Sentido Mangá (RTL / LTR)
        binding.btnMangaMode.setOnClickListener {
            if (isWebtoonMode) return@setOnClickListener
            isMangaMode = !isMangaMode
            val prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE)
            val mangaKey = "manga_mode_${getSeriesKey().hashCode()}"
            prefs.edit()
                .putBoolean(mangaKey, isMangaMode)
                .putBoolean(KEY_MANGA_MODE, isMangaMode)
                .apply()
            updateMangaModeUi()
            Toast.makeText(
                this,
                if (isMangaMode) getString(R.string.reader_manga_rtl) else getString(R.string.reader_western_ltr),
                Toast.LENGTH_SHORT
            ).show()
            scheduleAutoHide()
        }
        updateMangaModeUi()

        // Botão inteligente: Crop para mangás/quadrinhos e Fonte para livros de texto EPUB
        setupCropOrFontButton()

        // Carregar e aplicar configurações de brilho (Sistema vs Manual)
        val globalPrefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        useSystemBrightness = globalPrefs.getBoolean("pref_reader_use_system_brightness", true)
        currentBrightness = globalPrefs.getFloat("pref_reader_manual_brightness", 0.65f)
        applyBrightnessConfig()

        // Botão de Brilho: Abre/Fecha Modal Flutuante
        binding.btnBrightnessToggle.setOnClickListener {
            val isModalVisible = binding.cardBrightnessModal.visibility == View.VISIBLE
            if (isModalVisible) {
                binding.cardBrightnessModal.visibility = View.GONE
            } else {
                binding.cardBrightnessModal.visibility = View.VISIBLE
                updateBrightnessModalUi()
                handler.removeCallbacks(hideHudRunnable)
            }
        }

        // Slider de Brilho no Modal Flutuante
        binding.brightnessSlider.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
                if (fromUser && !useSystemBrightness) {
                    currentBrightness = max(0.05f, progress / 100f)
                    val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
                    prefs.edit().putFloat("pref_reader_manual_brightness", currentBrightness).apply()
                    applyBrightnessConfig()
                    updateBrightnessModalUi()
                }
            }
            override fun onStartTrackingTouch(seekBar: SeekBar?) {
                handler.removeCallbacks(hideHudRunnable)
            }
            override fun onStopTrackingTouch(seekBar: SeekBar?) {
                scheduleAutoHide()
            }
        })

        // Sumário (Abre a Gaveta de Capítulos)
        binding.btnToc.setOnClickListener {
            binding.cardBrightnessModal.visibility = View.GONE
            loadSeriesChaptersForDrawer()
            binding.drawerLayout.openDrawer(GravityCompat.START)
            handler.removeCallbacks(hideHudRunnable)
        }

        binding.btnDrawerClose.setOnClickListener {
            binding.drawerLayout.closeDrawer(GravityCompat.START)
        }

        // Mark as Read Toggle
        updateMarkReadButton()
        binding.btnMarkRead.setOnClickListener {
            val isNowFinished = !book.isFinished
            book.isFinished = isNowFinished
            if (isNowFinished) {
                if (book.totalPages > 0) book.currentPage = book.totalPages
                ReadingStatsManager.recordChapterFinished(this@ReaderActivity)
                notifyChapterOrSeriesFinished()
            } else {
                book.currentPage = 0
            }
            updateMarkReadButton()

            // Sincroniza em memória na série e nos capítulos do índice
            currentSeries?.books?.find { it.id == book.id || (book.subfolder != null && it.filePath == book.filePath && it.subfolder == book.subfolder) }?.let {
                it.currentPage = book.currentPage
                it.totalPages = book.totalPages
                it.isFinished = book.isFinished
            }
            currentSeriesChapters.find { it.id == book.id || (book.subfolder != null && it.filePath == book.filePath && it.subfolder == book.subfolder) }?.let {
                it.currentPage = book.currentPage
                it.totalPages = book.totalPages
                it.isFinished = book.isFinished
            }

            lifecycleScope.launch {
                if (book.isRemote) {
                    book.remoteChapterId?.let { chId ->
                        SentryWebClient.syncChapterProgress(
                            context = this@ReaderActivity,
                            chapterId = chId,
                            currentPage = book.currentPage,
                            pageCount = book.totalPages,
                            isCompleted = isNowFinished
                        )
                    }
                } else if (!isExternalTempBook(book)) {
                    repository.updateProgress(
                        book = book,
                        page = book.currentPage,
                        total = book.totalPages,
                        forceFinished = isNowFinished
                    )
                }
                loadSeriesChaptersForDrawer()
            }
            Toast.makeText(this, if (isNowFinished) getString(R.string.reader_marked_read) else getString(R.string.reader_marked_unread), Toast.LENGTH_SHORT).show()
            scheduleAutoHide()
        }

        // Page Scrubber / Seekbar
        binding.pageSeekBar.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) {
                if (fromUser) {
                    android.util.Log.d("DEBUG_CLICK", "SeekBar arrastada pelo usuario para pagina: $progress")
                    currentPageIndex = progress
                    if (isWebtoonMode) {
                        (binding.rvWebtoon.layoutManager as? LinearLayoutManager)?.scrollToPositionWithOffset(progress, 0)
                    } else {
                        binding.viewPager.setCurrentItem(progress, false)
                    }
                    updatePageIndicator(progress)
                }
            }
            override fun onStartTrackingTouch(seekBar: SeekBar?) {
                android.util.Log.d("DEBUG_CLICK", "SeekBar: TOQUE INICIADO no thumb/trilha")
                handler.removeCallbacks(hideHudRunnable)
            }
            override fun onStopTrackingTouch(seekBar: SeekBar?) {
                android.util.Log.d("DEBUG_CLICK", "SeekBar: TOQUE FINALIZADO")
                scheduleAutoHide()
            }
        })

        // Navegação de Capítulos na Barra Inferior
        binding.btnPrevChapter.setOnClickListener {
            android.util.Log.d("DEBUG_CLICK", ">>> CLIQUE NO BOTAO btnPrevChapter <<<")
            navigateChapter(isNext = false)
        }
        binding.btnNextChapter.setOnClickListener {
            android.util.Log.d("DEBUG_CLICK", ">>> CLIQUE NO BOTAO btnNextChapter <<<")
            navigateChapter(isNext = true)
        }
    }

    private fun setupDrawer() {
        val book = comicBook ?: return

        // 1. Aba de Capítulos (Lista)
        val rvChapters = binding.rvDrawerChapters
        rvChapters.layoutManager = LinearLayoutManager(this)

        drawerChaptersAdapter = ReaderChapterAdapter(emptyList(), book.id) { selectedBook ->
            binding.drawerLayout.closeDrawer(GravityCompat.START)

            // Se for um capítulo interno do mesmo livro EPUB literatura em volume único (TOC interno de páginas):
            val isSameBookInternalToc = selectedBook.filePath == comicBook?.filePath &&
                    selectedBook.subfolder == null && comicBook?.subfolder == null &&
                    selectedBook.id.contains("#ch_")

            if (isSameBookInternalToc) {
                val targetPage = selectedBook.startPage.coerceIn(0, (parser?.getTotalPages() ?: 1) - 1)
                currentPageIndex = targetPage
                if (isWebtoonMode) {
                    (binding.rvWebtoon.layoutManager as? LinearLayoutManager)?.scrollToPositionWithOffset(targetPage, 0)
                } else {
                    binding.viewPager.setCurrentItem(targetPage, false)
                }
                updatePageIndicator(targetPage)
                saveReadingProgress(targetPage + 1, parser?.getTotalPages() ?: 1)
                drawerChaptersAdapter?.updateCurrentId(selectedBook.id)
                updateChapterNavButtons()
                Toast.makeText(this, selectedBook.title, Toast.LENGTH_SHORT).show()
                return@ReaderChapterAdapter
            }

            if (selectedBook.id == comicBook?.id) return@ReaderChapterAdapter

            // Salva progresso do capítulo atual antes de trocar
            val total = parser?.getTotalPages() ?: comicBook?.totalPages ?: 0
            saveReadingProgress(currentPageIndex + 1, total)

            try { parser?.close() } catch (e: Exception) { e.printStackTrace() }

            // Troca para o novo capítulo
            comicBook = selectedBook
            currentPageIndex = 0
            lastRecordedPageIndex = -1
            maxWebtoonPosSeen = -1

            Toast.makeText(this, getString(R.string.reader_loading_chapter, selectedBook.title), Toast.LENGTH_SHORT).show()
            restoreSeriesPreferences()
            setupViews()
            loadBook()
            loadSeriesChaptersForDrawer()
        }
        rvChapters.adapter = drawerChaptersAdapter

        // 2. Aba de Páginas Rápidas (Grade 4 Colunas)
        val rvPages = binding.rvDrawerPagesGrid
        rvPages.layoutManager = GridLayoutManager(this, 4)

        drawerPagesAdapter = ReaderPagesAdapter(book.totalPages, currentPageIndex + 1) { pageIdx ->
            binding.drawerLayout.closeDrawer(GravityCompat.START)
            currentPageIndex = pageIdx
            if (isWebtoonMode) {
                (binding.rvWebtoon.layoutManager as? LinearLayoutManager)?.scrollToPositionWithOffset(pageIdx, 0)
            } else {
                binding.viewPager.setCurrentItem(pageIdx, false)
            }
            updatePageIndicator(pageIdx)
            saveReadingProgress(pageIdx + 1, book.totalPages)
            Toast.makeText(this, getString(R.string.reader_page_number, pageIdx + 1), Toast.LENGTH_SHORT).show()
        }
        rvPages.adapter = drawerPagesAdapter

        // 3. Alternância de Abas na Gaveta
        binding.btnTabChapters.setOnClickListener {
            val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
            val muted = ContextCompat.getColor(this, R.color.text_secondary)

            binding.btnTabChapters.setBackgroundResource(R.drawable.bg_reader_btn_active)
            binding.btnTabChapters.setTextColor(cyan)
            binding.btnTabPages.setBackgroundResource(R.drawable.bg_reader_btn)
            binding.btnTabPages.setTextColor(muted)

            binding.rvDrawerChapters.visibility = View.VISIBLE
            binding.rvDrawerPagesGrid.visibility = View.GONE
        }

        binding.btnTabPages.setOnClickListener {
            val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
            val muted = ContextCompat.getColor(this, R.color.text_secondary)

            binding.btnTabPages.setBackgroundResource(R.drawable.bg_reader_btn_active)
            binding.btnTabPages.setTextColor(cyan)
            binding.btnTabChapters.setBackgroundResource(R.drawable.bg_reader_btn)
            binding.btnTabChapters.setTextColor(muted)

            binding.rvDrawerChapters.visibility = View.GONE
            binding.rvDrawerPagesGrid.visibility = View.VISIBLE

            val total = parser?.getTotalPages() ?: comicBook?.totalPages ?: 0
            drawerPagesAdapter?.updateData(total, currentPageIndex + 1)
        }

        loadSeriesChaptersForDrawer()
    }

    private fun findCurrentChapterIndex(list: List<ComicBook>, current: ComicBook): Int {
        if (list.isEmpty()) return -1

        var idx = list.indexOfFirst { it.id == current.id }
        if (idx != -1) return idx

        if (current.subfolder != null) {
            idx = list.indexOfFirst { it.filePath == current.filePath && it.subfolder == current.subfolder }
            if (idx != -1) return idx
        }

        // Se a lista for de capítulos com startPage (ex: livro EPUB literatura em volume único)
        if (list.any { it.startPage > 0 || it.id.contains("#ch_") }) {
            val tocIdx = list.indexOfLast { it.startPage <= currentPageIndex }
            if (tocIdx != -1) return tocIdx
        }

        idx = list.indexOfFirst { it.filePath == current.filePath && it.title == current.title }
        if (idx != -1) return idx

        idx = list.indexOfFirst { it.title.equals(current.title, ignoreCase = true) }
        return idx
    }

    private fun loadSeriesChaptersForDrawer() {
        val currentBook = comicBook ?: return

        lifecycleScope.launch(Dispatchers.IO) {
            val epubParser = parser as? com.cover.reader.parser.EpubParser
            val isMangaOrComic = epubParser?.isComicOrManga == true
            val epubToc = if (isMangaOrComic) emptyList() else (epubParser?.getTableOfContents() ?: emptyList())

            val chapters: MutableList<ComicBook> = if (currentBook.format == BookFormat.EPUB && currentBook.subfolder == null && !isMangaOrComic && epubToc.isNotEmpty()) {
                val list = mutableListOf<ComicBook>()
                for (item in epubToc) {
                    val chId = "${currentBook.filePath}#ch_${item.pageIndex}"
                    list.add(
                        ComicBook(
                            id = chId,
                            title = item.title,
                            filePath = currentBook.filePath,
                            format = BookFormat.EPUB,
                            coverPath = currentBook.coverPath,
                            totalPages = item.totalPages,
                            currentPage = 0,
                            lastReadTime = 0L,
                            isFinished = false,
                            fileSize = currentBook.fileSize,
                            startPage = item.pageIndex,
                            subfolder = null
                        )
                    )
                }
                list
            } else if (currentBook.isRemote) {
                if (currentSeries != null && currentSeries!!.remoteChaptersLoaded && currentSeries!!.books.isNotEmpty()) {
                    currentSeries!!.books.toMutableList()
                } else {
                    val sid = currentBook.remoteSeriesId
                    val fetched = if (sid != null) SentryWebClient.fetchSeriesDetail(this@ReaderActivity, sid) else null
                    if (fetched != null && fetched.books.isNotEmpty()) {
                        currentSeries = fetched
                        fetched.books.toMutableList()
                    } else {
                        currentSeries?.books?.toMutableList() ?: mutableListOf(currentBook)
                    }
                }
            } else if (currentSeries != null && currentSeries!!.books.isNotEmpty()) {
                currentSeries!!.books.toMutableList()
            } else if (isExternalTempBook(currentBook)) {
                val internal = if (currentBook.format == BookFormat.CBZ || currentBook.format == BookFormat.CBR || currentBook.format == BookFormat.EPUB) {
                    runCatching { BookParserFactory.getInternalChapters(currentBook.file, currentBook.format) }.getOrDefault(emptyList())
                } else {
                    emptyList()
                }
                if (internal.size > 1) {
                    internal.map { ch ->
                        val subFolderId = ch.folderName
                        ComicBook(
                            id = "${currentBook.filePath}#$subFolderId",
                            title = ch.name,
                            filePath = currentBook.filePath,
                            format = currentBook.format,
                            coverPath = currentBook.coverPath,
                            totalPages = ch.pageCount,
                            currentPage = 0,
                            lastReadTime = 0L,
                            isFinished = false,
                            fileSize = currentBook.fileSize,
                            startPage = 0,
                            subfolder = subFolderId
                        )
                    }.toMutableList()
                } else {
                    mutableListOf(currentBook)
                }
            } else {
                val allBooks = repository.getLibraryBooks()
                val currentParent = File(currentBook.filePath).parentFile?.absolutePath ?: ""
                val folderBooks = allBooks.filter {
                    val p = File(it.filePath).parentFile?.absolutePath ?: ""
                    p == currentParent
                }
                val expanded = mutableListOf<ComicBook>()
                for (b in folderBooks) {
                    if (b.subfolder == null && (b.format == BookFormat.CBZ || b.format == BookFormat.CBR || b.format == BookFormat.EPUB)) {
                        val internal = try {
                            com.cover.reader.parser.BookParserFactory.getInternalChapters(b.file, b.format)
                        } catch (t: Throwable) {
                            emptyList()
                        }
                        if (internal.size > 1) {
                            for (ch in internal) {
                                val subFolderId = ch.folderName
                                val subId = "${b.filePath}#$subFolderId"
                                expanded.add(
                                    ComicBook(
                                        id = subId,
                                        title = ch.name,
                                        filePath = b.filePath,
                                        format = b.format,
                                        coverPath = b.coverPath,
                                        totalPages = ch.pageCount,
                                        currentPage = 0,
                                        lastReadTime = 0L,
                                        isFinished = false,
                                        fileSize = b.fileSize,
                                        startPage = 0,
                                        subfolder = subFolderId
                                    )
                                )
                            }
                            continue
                        }
                    }
                    expanded.add(b)
                }
                expanded
            }

            val isEpubTocMode = (currentBook.format == BookFormat.EPUB && currentBook.subfolder == null && epubToc.isNotEmpty())

            // Sincronização em tempo real do status de leitura de cada capítulo e subpasta (somente obras locais)
            if (!currentBook.isRemote) {
                try {
                    val allBooks = repository.getLibraryBooks()
                    val mapById = allBooks.associateBy { it.id }
                    val mapByPath = allBooks.associateBy { it.filePath }
                    chapters.forEach { b ->
                        val updated = mapById[b.id] ?: (if (b.subfolder == null) mapByPath[b.filePath] else null)
                        if (updated != null) {
                            b.currentPage = updated.currentPage
                            b.totalPages = updated.totalPages
                            b.isFinished = updated.isFinished
                            b.lastReadTime = updated.lastReadTime
                        }
                    }
                } catch (e: Exception) {
                    e.printStackTrace()
                }
            }

            // Sincroniza com o capítulo atual em memória
            chapters.find { it.id == currentBook.id || (currentBook.subfolder != null && it.filePath == currentBook.filePath && it.subfolder == currentBook.subfolder) }?.let {
                it.currentPage = currentBook.currentPage
                it.totalPages = currentBook.totalPages
                it.isFinished = currentBook.isFinished
            }

            // Ordenação Natural de Capítulos (somente se não for EPUB TOC, que já segue a ordem do livro)
            if (!isEpubTocMode) {
                chapters.sortWith(Comparator { b1, b2 ->
                    val n1 = if (b1.isRemote || b1.subfolder != null) b1.title else b1.file.name
                    val n2 = if (b2.isRemote || b2.subfolder != null) b2.title else b2.file.name
                    NaturalOrderComparator.compare(n1, n2)
                })
            }

            currentSeriesChapters = chapters
            val parentName = File(currentBook.filePath).parentFile?.name?.takeIf { it != "external_open" }
            val seriesName = if (isEpubTocMode) currentBook.title else (currentSeries?.title ?: if (currentBook.isRemote) currentBook.title else parentName ?: currentBook.file.nameWithoutExtension)

            withContext(Dispatchers.Main) {
                binding.txtDrawerSeriesTitle.text = getString(R.string.reader_drawer_series_title, seriesName, chapters.size)
                binding.btnTabChapters.text = if (isEpubTocMode) getString(R.string.reader_tab_index_count, chapters.size) else getString(R.string.reader_tab_chapters_count, chapters.size)

                val activeId = if (isEpubTocMode) {
                    chapters.lastOrNull { it.startPage <= currentPageIndex }?.id ?: currentBook.id
                } else {
                    currentBook.id
                }
                drawerChaptersAdapter?.updateData(chapters, activeId)
                updateChapterNavButtons()
            }
        }
    }

    private fun updateChapterNavButtons() {
        val book = comicBook ?: return
        val list = currentSeriesChapters
        val currIdx = findCurrentChapterIndex(list, book)

        if (currIdx > 0) {
            binding.btnPrevChapter.visibility = View.VISIBLE
            binding.txtPrevChapterName.text = getString(R.string.reader_prev)
        } else {
            binding.btnPrevChapter.visibility = View.INVISIBLE
        }

        if (currIdx >= 0 && currIdx < list.size - 1) {
            binding.btnNextChapter.visibility = View.VISIBLE
            binding.txtNextChapterName.text = getString(R.string.reader_next)
        } else {
            binding.btnNextChapter.visibility = View.INVISIBLE
        }
    }

    private fun navigateChapter(isNext: Boolean) {
        val book = comicBook ?: run {
            android.util.Log.e("DEBUG_CLICK", "navigateChapter abortado: comicBook é nulo!")
            return
        }
        val list = currentSeriesChapters
        val currIdx = findCurrentChapterIndex(list, book)
        android.util.Log.d("DEBUG_CLICK", "navigateChapter: isNext=$isNext, currIdx=$currIdx, totalCapitulos=${list.size}, livroAtual=${book.title} (sub=${book.subfolder})")
        if (currIdx == -1) {
            android.util.Log.e("DEBUG_CLICK", "navigateChapter: Falha ao encontrar índice do livro atual na lista de ${list.size} capítulos!")
            return
        }

        val targetIdx = if (isNext) currIdx + 1 else currIdx - 1
        if (targetIdx in list.indices) {
            val targetBook = list[targetIdx]

            // Se for navegação entre capítulos internos do mesmo livro EPUB literatura em volume único (TOC interno de páginas):
            val isSameBookInternalToc = targetBook.filePath == book.filePath &&
                    targetBook.subfolder == null && book.subfolder == null &&
                    targetBook.id.contains("#ch_")
            if (isSameBookInternalToc) {
                val targetPage = targetBook.startPage.coerceIn(0, (parser?.getTotalPages() ?: 1) - 1)
                currentPageIndex = targetPage
                if (isWebtoonMode) {
                    (binding.rvWebtoon.layoutManager as? LinearLayoutManager)?.scrollToPositionWithOffset(targetPage, 0)
                } else {
                    binding.viewPager.setCurrentItem(targetPage, false)
                }
                updatePageIndicator(targetPage)
                saveReadingProgress(targetPage + 1, parser?.getTotalPages() ?: 1)
                drawerChaptersAdapter?.updateCurrentId(targetBook.id)
                updateChapterNavButtons()
                Toast.makeText(this, targetBook.title, Toast.LENGTH_SHORT).show()
                return
            }

            android.util.Log.d("DEBUG_CLICK", "navigateChapter: Navegando para targetIdx=$targetIdx -> '${targetBook.title}' (sub=${targetBook.subfolder})")
            val total = parser?.getTotalPages() ?: book.totalPages
            saveReadingProgress(currentPageIndex + 1, total)

            try { parser?.close() } catch (e: Exception) { e.printStackTrace() }

            comicBook = targetBook
            currentPageIndex = 0
            lastRecordedPageIndex = -1
            maxWebtoonPosSeen = -1

            Toast.makeText(this, getString(R.string.reader_loading_chapter, targetBook.title), Toast.LENGTH_SHORT).show()
            restoreSeriesPreferences()
            setupViews()
            loadBook()
            loadSeriesChaptersForDrawer()
        } else {
            android.util.Log.w("DEBUG_CLICK", "navigateChapter: targetIdx=$targetIdx fora dos limites (0 até ${list.size - 1})")
        }
    }

    private fun applyBrightnessConfig() {
        val lp = window.attributes
        if (useSystemBrightness) {
            lp.screenBrightness = WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE
        } else {
            lp.screenBrightness = max(0.05f, currentBrightness)
        }
        window.attributes = lp
    }

    private fun updateBrightnessModalUi() {
        if (useSystemBrightness) {
            binding.badgeSystemBrightness.visibility = View.VISIBLE
            binding.brightnessSlider.isEnabled = false
            binding.brightnessSlider.alpha = 0.35f
            binding.txtBrightnessVal.text = getString(R.string.reader_brightness_system_val)
            binding.txtBrightnessVal.setTextColor(Color.parseColor("#94A3B8"))
        } else {
            binding.badgeSystemBrightness.visibility = View.GONE
            binding.brightnessSlider.isEnabled = true
            binding.brightnessSlider.alpha = 1.0f
            val percent = (currentBrightness * 100).toInt()
            binding.brightnessSlider.progress = percent
            binding.txtBrightnessVal.text = "$percent%"
            binding.txtBrightnessVal.setTextColor(ContextCompat.getColor(this, R.color.cyan_accent))
        }
    }

    private fun updateReadingModeUi() {
        val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
        val muted = ContextCompat.getColor(this, R.color.text_secondary)

        if (isWebtoonMode) {
            binding.iconReaderMode.setColorFilter(cyan)
            binding.txtReaderModeLabel.text = getString(R.string.reader_mode_web)
            binding.txtReaderModeLabel.setTextColor(cyan)
            binding.btnReaderMode.setBackgroundResource(R.drawable.bg_reader_btn_active)

            binding.btnMangaMode.alpha = 0.35f
            binding.btnMangaMode.isEnabled = false
        } else {
            binding.iconReaderMode.setColorFilter(muted)
            binding.txtReaderModeLabel.text = getString(R.string.reader_mode_pag)
            binding.txtReaderModeLabel.setTextColor(muted)
            binding.btnReaderMode.setBackgroundResource(R.drawable.bg_reader_btn)

            binding.btnMangaMode.alpha = 1.0f
            binding.btnMangaMode.isEnabled = true
        }
    }

    private fun updateMangaModeUi() {
        val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
        val muted = ContextCompat.getColor(this, R.color.text_secondary)

        binding.iconMangaMode.setColorFilter(if (isMangaMode) cyan else muted)
        binding.txtMangaModeLabel.text = if (isMangaMode) getString(R.string.reader_rtl) else getString(R.string.reader_ltr)
        binding.txtMangaModeLabel.setTextColor(if (isMangaMode) cyan else muted)
        binding.btnMangaMode.setBackgroundResource(if (isMangaMode) R.drawable.bg_reader_btn_active else R.drawable.bg_reader_btn)

        val targetDir = if (isMangaMode) View.LAYOUT_DIRECTION_RTL else View.LAYOUT_DIRECTION_LTR
        binding.viewPager.layoutDirection = targetDir
        val innerRv = binding.viewPager.getChildAt(0)
        innerRv?.layoutDirection = targetDir
    }

    private fun updateCropMarginsUi() {
        if (comicBook?.format == BookFormat.EPUB) return
        val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
        val muted = ContextCompat.getColor(this, R.color.text_secondary)

        binding.iconCropMargins.setColorFilter(if (isCropEnabled) cyan else muted)
        binding.txtCropMarginsLabel.setTextColor(if (isCropEnabled) cyan else muted)
        binding.btnCropMargins.setBackgroundResource(if (isCropEnabled) R.drawable.bg_reader_btn_active else R.drawable.bg_reader_btn)
    }

    private data class EpubThemeColors(val bg: Int, val text: Int, val divider: Int, val secondary: Int)

    private fun getEpubThemeColors(theme: String): EpubThemeColors {
        return when (theme.lowercase()) {
            "sepia" -> EpubThemeColors(
                Color.parseColor("#F4ECD8"),
                Color.parseColor("#433020"),
                Color.parseColor("#D8CBB0"),
                Color.parseColor("#7C6650")
            )
            "charcoal" -> EpubThemeColors(
                Color.parseColor("#1E293B"),
                Color.parseColor("#E2E8F0"),
                Color.parseColor("#334155"),
                Color.parseColor("#94A3B8")
            )
            "light" -> EpubThemeColors(
                Color.parseColor("#FFFFFF"),
                Color.parseColor("#0F172A"),
                Color.parseColor("#E2E8F0"),
                Color.parseColor("#64748B")
            )
            else -> EpubThemeColors(
                Color.parseColor("#000000"),
                Color.parseColor("#F8FAFC"),
                Color.parseColor("#1E293B"),
                Color.parseColor("#64748B")
            )
        }
    }

    private fun snapEpubFontSize(raw: Float): Float {
        val steps = floatArrayOf(24f, 27f, 30f, 33f, 36f, 39f, 42f, 45f, 48f)
        return steps.minByOrNull { kotlin.math.abs(it - raw) } ?: 33f
    }

    private fun formatEpubFontPercent(size: Float): String {
        val percent = when (snapEpubFontSize(size).toInt()) {
            24 -> 70
            27 -> 80
            30 -> 90
            33 -> 100
            36 -> 110
            39 -> 120
            42 -> 130
            45 -> 140
            48 -> 150
            else -> 100
        }
        return "$percent%"
    }

    private fun applyEpubStyle(size: Float, family: String, theme: String) {
        val cleanSize = snapEpubFontSize(size)
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        prefs.edit()
            .putFloat("epub_font_size", cleanSize)
            .putString("epub_font_family", family)
            .putString("epub_theme", theme)
            .apply()

        val colors = getEpubThemeColors(theme)
        binding.readerRoot.setBackgroundColor(colors.bg)
        binding.viewPager.setBackgroundColor(colors.bg)
        binding.rvWebtoon.setBackgroundColor(colors.bg)
        pagerAdapter?.themeBgColor = colors.bg
        webtoonAdapter?.themeBgColor = colors.bg

        val epubP = parser as? EpubParser
        val mobiP = parser as? MobiParser
        if (epubP != null || mobiP != null) {
            val newTotal = if (epubP != null) {
                epubP.applyStyle(cleanSize, family, colors.bg, colors.text, colors.divider, colors.secondary)
                epubP.getTotalPages()
            } else {
                mobiP!!.updateAppearance(cleanSize, family, colors.bg, colors.text, colors.divider, colors.secondary)
                mobiP.getTotalPages()
            }
            comicBook?.totalPages = newTotal
            pagerAdapter?.totalPages = newTotal
            webtoonAdapter?.totalPages = newTotal
            if (currentPageIndex >= newTotal) {
                currentPageIndex = max(0, newTotal - 1)
            }
            binding.pageSeekBar.max = max(0, newTotal - 1)
            binding.pageSeekBar.progress = currentPageIndex
            binding.txtSeekbarCurrent.text = (currentPageIndex + 1).toString()
            binding.txtSeekbarTotal.text = newTotal.toString()
            binding.btnTabPages.text = getString(R.string.reader_tab_pages_count, newTotal)
            updatePageIndicator(currentPageIndex)
            drawerPagesAdapter?.updateData(newTotal, currentPageIndex + 1)

            // Reanexa o adapter para recriar as views imediatamente sem manter bitmaps nulos/antigos
            binding.viewPager.adapter = pagerAdapter
            binding.viewPager.setCurrentItem(currentPageIndex, false)
            webtoonAdapter?.notifyDataSetChanged()
        }
    }

    private fun showEpubSettingsDialog() {
        val dialogView = layoutInflater.inflate(R.layout.dialog_epub_font_settings, null)
        val dialog = androidx.appcompat.app.AlertDialog.Builder(this)
            .setView(dialogView)
            .create()

        dialog.window?.let { window ->
            window.setBackgroundDrawableResource(android.R.color.transparent)
            window.setGravity(Gravity.BOTTOM)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                window.decorView.isForceDarkAllowed = false
            }
            val params = window.attributes
            params.width = WindowManager.LayoutParams.MATCH_PARENT
            params.height = WindowManager.LayoutParams.WRAP_CONTENT
            params.y = (16 * resources.displayMetrics.density).toInt()
            window.attributes = params
        }

        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        var curSize = snapEpubFontSize(prefs.getFloat("epub_font_size", 33f))
        var curFamily = prefs.getString("epub_font_family", "serif") ?: "serif"
        var curTheme = prefs.getString("epub_theme", "oled") ?: "oled"

        val txtSizeDisplay = dialogView.findViewById<TextView>(R.id.txtEpubFontSizeDisplay)
        val btnDecrease = dialogView.findViewById<TextView>(R.id.btnEpubFontDecrease)
        val btnIncrease = dialogView.findViewById<TextView>(R.id.btnEpubFontIncrease)

        val btnSerif = dialogView.findViewById<TextView>(R.id.btnFontFamilySerif)
        val btnSans = dialogView.findViewById<TextView>(R.id.btnFontFamilySans)
        val btnMono = dialogView.findViewById<TextView>(R.id.btnFontFamilyMono)

        val cardOled = dialogView.findViewById<FrameLayout>(R.id.cardThemeOled)
        val cardSepia = dialogView.findViewById<FrameLayout>(R.id.cardThemeSepia)
        val cardCharcoal = dialogView.findViewById<FrameLayout>(R.id.cardThemeCharcoal)
        val cardLight = dialogView.findViewById<FrameLayout>(R.id.cardThemeLight)

        val txtThemeOled = dialogView.findViewById<TextView>(R.id.txtThemeOled)
        val txtThemeSepia = dialogView.findViewById<TextView>(R.id.txtThemeSepia)
        val txtThemeCharcoal = dialogView.findViewById<TextView>(R.id.txtThemeCharcoal)
        val txtThemeLight = dialogView.findViewById<TextView>(R.id.txtThemeLight)

        val btnClose = dialogView.findViewById<View>(R.id.btnEpubSettingsClose)

        fun updateUiState() {
            txtSizeDisplay.text = formatEpubFontPercent(curSize)

            val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
            val muted = ContextCompat.getColor(this, R.color.text_secondary)

            // Family Buttons UI
            btnSerif.setBackgroundResource(if (curFamily == "serif") R.drawable.bg_chip_selected else R.drawable.bg_chip_unselected)
            btnSerif.setTextColor(if (curFamily == "serif") cyan else muted)

            btnSans.setBackgroundResource(if (curFamily == "sans-serif") R.drawable.bg_chip_selected else R.drawable.bg_chip_unselected)
            btnSans.setTextColor(if (curFamily == "sans-serif") cyan else muted)

            btnMono.setBackgroundResource(if (curFamily == "monospace") R.drawable.bg_chip_selected else R.drawable.bg_chip_unselected)
            btnMono.setTextColor(if (curFamily == "monospace") cyan else muted)

            // Theme Cards UI (Stroke highlight + real palette colors)
            val activeBorder = ContextCompat.getColor(this, R.color.cyan_accent)
            val inactiveBorder = Color.parseColor("#475569")
            fun styleThemeCard(card: FrameLayout, textView: TextView, themeKey: String, isActive: Boolean) {
                val drawable = android.graphics.drawable.GradientDrawable().apply {
                    cornerRadius = 8 * resources.displayMetrics.density
                    setStroke(
                        if (isActive) (2.5f * resources.displayMetrics.density).toInt() else (1 * resources.displayMetrics.density).toInt(),
                        if (isActive) activeBorder else inactiveBorder
                    )
                    setColor(when (themeKey) {
                        "sepia" -> Color.parseColor("#F4ECD8")
                        "charcoal" -> Color.parseColor("#1E293B")
                        "light" -> Color.parseColor("#FFFFFF")
                        else -> Color.parseColor("#000000")
                    })
                }
                card.background = drawable

                textView.setTextColor(when (themeKey) {
                    "sepia" -> Color.parseColor("#433020")
                    "charcoal" -> Color.parseColor("#E2E8F0")
                    "light" -> Color.parseColor("#0F172A")
                    else -> Color.parseColor("#FFFFFF")
                })
            }

            styleThemeCard(cardOled, txtThemeOled, "oled", curTheme == "oled")
            styleThemeCard(cardSepia, txtThemeSepia, "sepia", curTheme == "sepia")
            styleThemeCard(cardCharcoal, txtThemeCharcoal, "charcoal", curTheme == "charcoal")
            styleThemeCard(cardLight, txtThemeLight, "light", curTheme == "light")
        }

        updateUiState()

        fun applySettings() {
            applyEpubStyle(curSize, curFamily, curTheme)
            updateUiState()
        }

        btnDecrease.setOnClickListener {
            if (curSize > 24f) {
                curSize = snapEpubFontSize(curSize - 3f)
                applySettings()
            }
        }

        btnIncrease.setOnClickListener {
            if (curSize < 48f) {
                curSize = snapEpubFontSize(curSize + 3f)
                applySettings()
            }
        }

        btnSerif.setOnClickListener {
            curFamily = "serif"
            applySettings()
        }

        btnSans.setOnClickListener {
            curFamily = "sans-serif"
            applySettings()
        }

        btnMono.setOnClickListener {
            curFamily = "monospace"
            applySettings()
        }

        cardOled.setOnClickListener {
            curTheme = "oled"
            applySettings()
        }

        cardSepia.setOnClickListener {
            curTheme = "sepia"
            applySettings()
        }

        cardCharcoal.setOnClickListener {
            curTheme = "charcoal"
            applySettings()
        }

        cardLight.setOnClickListener {
            curTheme = "light"
            applySettings()
        }

        btnClose.setOnClickListener {
            dialog.dismiss()
        }

        dialog.show()
    }

    private fun updateMarkReadButton() {
        val book = comicBook ?: return
        val muted = ContextCompat.getColor(this, R.color.text_secondary)

        if (book.isFinished) {
            val green = Color.parseColor("#10B981")
            binding.iconMarkRead.setColorFilter(green)
            binding.txtMarkReadLabel.setTextColor(green)
            binding.btnMarkRead.setBackgroundResource(R.drawable.bg_reader_btn_active)
        } else {
            binding.iconMarkRead.setColorFilter(muted)
            binding.txtMarkReadLabel.setTextColor(muted)
            binding.btnMarkRead.setBackgroundResource(R.drawable.bg_reader_btn)
        }
    }

    private fun loadBook() {
        val book = comicBook ?: return
        binding.readerLoader.visibility = View.VISIBLE

        lifecycleScope.launch(Dispatchers.IO) {
            val createdParser = if (book.isRemote) {
                SentryWebClient.createRemoteParser(this@ReaderActivity, book)
            } else {
                val file = File(book.filePath)
                BookParserFactory.createParser(file, book.format, book.subfolder)
            }
            if (book.format == BookFormat.EPUB && createdParser is EpubParser) {
                val prefs = AppPrefs.prefs(this@ReaderActivity)
                val curSize = snapEpubFontSize(prefs.getFloat(AppPrefs.KEY_EPUB_FONT_SIZE, 33f))
                val curFamily = prefs.getString(AppPrefs.KEY_EPUB_FONT_FAMILY, "serif") ?: "serif"
                val curTheme = prefs.getString(AppPrefs.KEY_EPUB_THEME, "oled") ?: "oled"
                val colors = getEpubThemeColors(curTheme)
                createdParser.applyStyle(curSize, curFamily, colors.bg, colors.text, colors.divider, colors.secondary)
            } else if (book.format == BookFormat.MOBI && createdParser is MobiParser) {
                val prefs = AppPrefs.prefs(this@ReaderActivity)
                val curSize = snapEpubFontSize(prefs.getFloat(AppPrefs.KEY_EPUB_FONT_SIZE, 33f))
                val curFamily = prefs.getString(AppPrefs.KEY_EPUB_FONT_FAMILY, "serif") ?: "serif"
                val curTheme = prefs.getString(AppPrefs.KEY_EPUB_THEME, "oled") ?: "oled"
                val colors = getEpubThemeColors(curTheme)
                createdParser.updateAppearance(curSize, curFamily, colors.bg, colors.text, colors.divider, colors.secondary)
            }
            parser = createdParser

            withContext(Dispatchers.Main) {
                binding.readerLoader.visibility = View.GONE
                if (createdParser == null || createdParser.getTotalPages() == 0) {
                    val errMsg = if (book.isRemote && book.format == BookFormat.EPUB) {
                        "EPUB do SENTRYweb: abra pelo navegador (${AppPrefs.getSentryWebBaseUrl(this@ReaderActivity)})"
                    } else if (book.isRemote) {
                        "Não foi possível conectar ao servidor SENTRYweb"
                    } else {
                        getString(R.string.reader_error_pages)
                    }
                    Toast.makeText(this@ReaderActivity, errMsg, Toast.LENGTH_LONG).show()
                    finish()
                    return@withContext
                }

                val total = createdParser.getTotalPages()
                book.totalPages = total
                binding.pageSeekBar.max = total - 1
                binding.txtSeekbarTotal.text = total.toString()
                binding.btnTabPages.text = getString(R.string.reader_tab_pages_count, total)

                val epubParser = createdParser as? EpubParser
                val isMangaEpub = (book.format == BookFormat.EPUB && epubParser?.isComicOrManga == true)
                val isTextEpub = (book.format == BookFormat.EPUB && !isMangaEpub) || book.format == BookFormat.MOBI

                var epubBgColor = Color.BLACK
                if (isTextEpub) {
                    val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
                    val curTheme = prefs.getString("epub_theme", "oled") ?: "oled"
                    epubBgColor = getEpubThemeColors(curTheme).bg
                }
                binding.readerRoot.setBackgroundColor(epubBgColor)
                binding.viewPager.setBackgroundColor(epubBgColor)
                binding.rvWebtoon.setBackgroundColor(epubBgColor)

                // 1. Setup Paged ViewPager2
                pagerAdapter = ReaderPagerAdapter(createdParser, total, lifecycleScope) { isLeft, isRight, isCenter ->
                    if (isHudVisible) {
                        hideHudWithAnimation()
                    } else {
                        when {
                            isCenter -> showHudWithAnimation()
                            isLeft -> navigatePage(forward = isMangaMode)
                            isRight -> navigatePage(forward = !isMangaMode)
                        }
                    }
                }
                if (isTextEpub) {
                    pagerAdapter?.themeBgColor = epubBgColor
                } else {
                    pagerAdapter?.themeBgColor = Color.BLACK
                }
                pagerAdapter?.isCropEnabled = isCropEnabled
                binding.viewPager.adapter = pagerAdapter
                updateMangaModeUi()

                val touchSlop = android.view.ViewConfiguration.get(this@ReaderActivity).scaledTouchSlop
                var pagerDownX = 0f
                var pagerDownItem = -1
                var pagerDraggingAtEnd = false

                binding.viewPager.registerOnPageChangeCallback(object : ViewPager2.OnPageChangeCallback() {
                    override fun onPageSelected(position: Int) {
                        super.onPageSelected(position)
                        if (!isWebtoonMode) {
                            if (lastRecordedPageIndex >= 0 && position != lastRecordedPageIndex) {
                                ReadingStatsManager.recordPageTurn(this@ReaderActivity, 1)
                            }
                            lastRecordedPageIndex = position
                            currentPageIndex = position
                            binding.pageSeekBar.progress = position
                            updatePageIndicator(position)
                            saveReadingProgress(position + 1, total)
                        }
                    }

                    override fun onPageScrollStateChanged(state: Int) {
                        super.onPageScrollStateChanged(state)
                        if (state == ViewPager2.SCROLL_STATE_DRAGGING && binding.viewPager.currentItem >= total - 1) {
                            pagerDraggingAtEnd = true
                        } else if (state == ViewPager2.SCROLL_STATE_IDLE) {
                            pagerDraggingAtEnd = false
                        }
                    }
                })

                (binding.viewPager.getChildAt(0) as? RecyclerView)?.addOnItemTouchListener(object : RecyclerView.SimpleOnItemTouchListener() {
                    override fun onInterceptTouchEvent(rv: RecyclerView, e: android.view.MotionEvent): Boolean {
                        when (e.actionMasked) {
                            android.view.MotionEvent.ACTION_DOWN -> {
                                pagerDownX = e.x
                                pagerDownItem = binding.viewPager.currentItem
                            }
                            android.view.MotionEvent.ACTION_UP -> {
                                if (!isWebtoonMode && total > 0 && pagerDownItem >= total - 1 && binding.viewPager.currentItem >= total - 1 && pagerDraggingAtEnd) {
                                    val dx = e.x - pagerDownX
                                    val swipedForward = if (isMangaMode) dx > touchSlop * 2.5f else dx < -touchSlop * 2.5f
                                    if (swipedForward) {
                                        tryAutoAdvanceNextChapter()
                                    }
                                }
                                pagerDraggingAtEnd = false
                            }
                        }
                        return false
                    }
                })

                // 2. Setup Webtoon Continuous Vertical Scroll RecyclerView
                val webtoonLayoutManager = LinearLayoutManager(this@ReaderActivity, LinearLayoutManager.VERTICAL, false)
                binding.rvWebtoon.layoutManager = webtoonLayoutManager
                webtoonAdapter = WebtoonAdapter(createdParser, total, lifecycleScope) {
                    if (isHudVisible) {
                        hideHudWithAnimation()
                    } else {
                        showHudWithAnimation()
                    }
                }
                if (isTextEpub) {
                    webtoonAdapter?.themeBgColor = epubBgColor
                } else {
                    webtoonAdapter?.themeBgColor = Color.BLACK
                }
                webtoonAdapter?.isCropEnabled = isCropEnabled
                binding.rvWebtoon.adapter = webtoonAdapter
                setupCropOrFontButton()
                binding.rvWebtoon.onSingleTap = {
                    if (isHudVisible) {
                        hideHudWithAnimation()
                    } else {
                        showHudWithAnimation()
                    }
                }

                var webtoonAtBottomAtDown = false
                var webtoonDownY = 0f
                binding.rvWebtoon.addOnItemTouchListener(object : RecyclerView.SimpleOnItemTouchListener() {
                    override fun onInterceptTouchEvent(rv: RecyclerView, e: android.view.MotionEvent): Boolean {
                        when (e.actionMasked) {
                            android.view.MotionEvent.ACTION_DOWN -> {
                                webtoonAtBottomAtDown = isWebtoonMode && !rv.canScrollVertically(1)
                                webtoonDownY = e.y
                            }
                            android.view.MotionEvent.ACTION_UP -> {
                                if (isWebtoonMode && webtoonAtBottomAtDown && !rv.canScrollVertically(1)) {
                                    val dy = webtoonDownY - e.y
                                    if (dy > touchSlop * 3f) {
                                        tryAutoAdvanceNextChapter()
                                    }
                                }
                                webtoonAtBottomAtDown = false
                            }
                        }
                        return false
                    }
                })

                binding.rvWebtoon.addOnScrollListener(object : RecyclerView.OnScrollListener() {
                    override fun onScrolled(recyclerView: RecyclerView, dx: Int, dy: Int) {
                        super.onScrolled(recyclerView, dx, dy)
                        if (isWebtoonMode) {
                            val firstPos = webtoonLayoutManager.findFirstVisibleItemPosition()
                            val lastPos = webtoonLayoutManager.findLastVisibleItemPosition()
                            if (lastPos != RecyclerView.NO_POSITION && lastPos > maxWebtoonPosSeen) {
                                if (maxWebtoonPosSeen >= 0) {
                                    val delta = lastPos - maxWebtoonPosSeen
                                    ReadingStatsManager.recordPageTurn(this@ReaderActivity, delta)
                                }
                                maxWebtoonPosSeen = lastPos
                            }
                            if (lastPos != RecyclerView.NO_POSITION && lastPos >= total - 1) {
                                currentPageIndex = total - 1
                                binding.pageSeekBar.progress = total - 1
                                updatePageIndicator(total - 1)
                                saveReadingProgress(total, total)
                            } else if (firstPos != RecyclerView.NO_POSITION && firstPos != currentPageIndex) {
                                currentPageIndex = firstPos
                                binding.pageSeekBar.progress = firstPos
                                updatePageIndicator(firstPos)
                                saveReadingProgress(firstPos + 1, total)
                            }
                        }
                    }
                })

                // Resume to saved page (0-based) or start at beginning (page 0)
                val extraPage = intent.getIntExtra("extra_target_page", -1)
                val targetPage = if (extraPage >= 0) {
                    min(extraPage, total - 1)
                } else if (book.currentPage > 0 && !book.isFinished) {
                    min(book.currentPage - 1, total - 1)
                } else {
                    0
                }
                currentPageIndex = targetPage

                if (isWebtoonMode) {
                    binding.viewPager.visibility = View.GONE
                    binding.rvWebtoon.visibility = View.VISIBLE
                    webtoonLayoutManager.scrollToPositionWithOffset(targetPage, 0)
                } else {
                    binding.viewPager.visibility = View.VISIBLE
                    binding.rvWebtoon.visibility = View.GONE
                    binding.viewPager.setCurrentItem(targetPage, false)
                }

                binding.pageSeekBar.progress = targetPage
                updatePageIndicator(targetPage)
                updateMarkReadButton()
                drawerPagesAdapter?.updateData(total, targetPage + 1)
                loadSeriesChaptersForDrawer()

                if (intent.getBooleanExtra("extra_open_drawer", false)) {
                    binding.drawerLayout.openDrawer(androidx.core.view.GravityCompat.START)
                }
            }
        }
    }

    private fun setupCropOrFontButton() {
        val epubParser = parser as? EpubParser
        val isMangaEpub = (comicBook?.format == BookFormat.EPUB && epubParser?.isComicOrManga == true)
        val isTextEpub = (comicBook?.format == BookFormat.EPUB && !isMangaEpub) || comicBook?.format == BookFormat.MOBI

        if (isTextEpub) {
            binding.iconCropMargins.setImageResource(R.drawable.ic_reader_font)
            binding.txtCropMarginsLabel.text = getString(R.string.reader_font)
            val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
            binding.iconCropMargins.setColorFilter(cyan)
            binding.txtCropMarginsLabel.setTextColor(cyan)
            binding.btnCropMargins.setOnClickListener {
                showEpubSettingsDialog()
                scheduleAutoHide()
            }
        } else {
            binding.iconCropMargins.setImageResource(R.drawable.ic_reader_crop)
            binding.txtCropMarginsLabel.text = getString(R.string.reader_crop)
            binding.iconCropMargins.clearColorFilter()
            binding.btnCropMargins.setOnClickListener {
                isCropEnabled = !isCropEnabled
                pagerAdapter?.isCropEnabled = isCropEnabled
                webtoonAdapter?.isCropEnabled = isCropEnabled
                updateCropMarginsUi()
                Toast.makeText(this, if (isCropEnabled) getString(R.string.reader_crop_on) else getString(R.string.reader_crop_off), Toast.LENGTH_SHORT).show()
                scheduleAutoHide()
            }
            updateCropMarginsUi()
        }
    }

    private var lastAutoAdvanceTime = 0L

    private fun tryAutoAdvanceNextChapter() {
        if (!com.cover.reader.data.AppPrefs.isAutoNextChapterEnabled(this)) return
        val now = System.currentTimeMillis()
        if (now - lastAutoAdvanceTime < 1200L) return
        lastAutoAdvanceTime = now
        navigateChapter(isNext = true)
    }

    private fun navigatePage(forward: Boolean) {
        val current = binding.viewPager.currentItem
        val total = pagerAdapter?.itemCount ?: 0
        if (forward) {
            if (current < total - 1) {
                binding.viewPager.setCurrentItem(current + 1, true)
            } else if (total > 0) {
                tryAutoAdvanceNextChapter()
            }
        } else {
            if (current > 0) binding.viewPager.setCurrentItem(current - 1, true)
        }
        if (isHudVisible) {
            scheduleAutoHide()
        }
    }

    private fun updatePageIndicator(pageIndex: Int) {
        val total = parser?.getTotalPages() ?: 1
        val currentOneBased = min(pageIndex + 1, total)
        val percent = ((currentOneBased.toFloat() / total.toFloat()) * 100).toInt().coerceIn(0, 100)
        binding.txtPageCount.text = "$currentOneBased / $total"
        binding.txtSeekbarCurrent.text = currentOneBased.toString()
        binding.txtScrubberInfo.text = getString(R.string.reader_progress, percent)
        drawerPagesAdapter?.updateData(total, currentOneBased)

        val isEpubInternalTocMode = comicBook?.format == BookFormat.EPUB &&
                comicBook?.subfolder == null &&
                currentSeriesChapters.any { it.startPage > 0 || it.id.contains("#ch_") }

        if (isEpubInternalTocMode) {
            val activeToc = currentSeriesChapters.lastOrNull { it.startPage <= pageIndex }
            if (activeToc != null) {
                drawerChaptersAdapter?.updateCurrentId(activeToc.id)
                updateChapterNavButtons()
            }
        }
    }

    private fun saveReadingProgress(page: Int, total: Int) {
        val book = comicBook ?: return
        book.currentPage = page
        book.totalPages = total
        val isDone = total > 0 && page >= total
        if (isDone && !book.isFinished) {
            book.isFinished = true
            updateMarkReadButton()
            ReadingStatsManager.recordChapterFinished(this@ReaderActivity)
            notifyChapterOrSeriesFinished()
        }

        // Sincroniza imediatamente em memória na série e na lista de capítulos da gaveta
        currentSeries?.books?.find { it.id == book.id || (book.subfolder != null && it.filePath == book.filePath && it.subfolder == book.subfolder) }?.let {
            it.currentPage = page
            it.totalPages = total
            it.isFinished = book.isFinished
        }
        currentSeriesChapters.find { it.id == book.id || (book.subfolder != null && it.filePath == book.filePath && it.subfolder == book.subfolder) }?.let {
            it.currentPage = page
            it.totalPages = total
            it.isFinished = book.isFinished
        }

        lifecycleScope.launch {
            if (book.isRemote) {
                book.remoteChapterId?.let { chId ->
                    SentryWebClient.syncChapterProgress(
                        context = this@ReaderActivity,
                        chapterId = chId,
                        currentPage = page,
                        pageCount = total,
                        isCompleted = if (isDone) true else null,
                        deltaPages = 1
                    )
                }
            } else if (!isExternalTempBook(book)) {
                repository.updateProgress(book, page, total, forceFinished = if (isDone) true else null)
            }
        }
    }

    private fun isExternalTempBook(book: ComicBook): Boolean =
        book.filePath.contains("/external_open/") || book.filePath.contains("\\external_open\\")

    private fun notifyChapterOrSeriesFinished() {
        val seriesBooks = currentSeries?.books ?: emptyList()
        val isAllFinished = seriesBooks.isNotEmpty() && seriesBooks.all { it.isFinished }

        if (isAllFinished) {
            HapticManager.vibrateSeriesFinished(this@ReaderActivity)
        } else {
            HapticManager.vibrateChapterFinished(this@ReaderActivity)
        }

        checkAndNotifyNewAchievements()
    }

    private fun checkAndNotifyNewAchievements() {
        lifecycleScope.launch {
            val books = repository.getLibraryBooks()
            val newlyUnlocked = ReadingStatsManager.checkNewlyUnlockedAchievements(this@ReaderActivity, books)
            for (item in newlyUnlocked) {
                AchievementPopupHelper.show(this@ReaderActivity, item)
            }
        }
    }

    override fun onResume() {
        super.onResume()
        sessionStartTimeMs = System.currentTimeMillis()
        val globalPrefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        useSystemBrightness = globalPrefs.getBoolean("pref_reader_use_system_brightness", true)
        currentBrightness = globalPrefs.getFloat("pref_reader_manual_brightness", 0.65f)
        applyBrightnessConfig()
        updateBrightnessModalUi()
    }

    override fun onPause() {
        super.onPause()
        var sessionDurationSec = 0
        if (sessionStartTimeMs > 0L) {
            val sessionDuration = System.currentTimeMillis() - sessionStartTimeMs
            ReadingStatsManager.recordSession(this, sessionDuration)
            sessionDurationSec = (sessionDuration / 1000L).toInt().coerceAtLeast(0)
            sessionStartTimeMs = 0L
        }
        val book = comicBook ?: return
        val total = parser?.getTotalPages() ?: book.totalPages
        val page = currentPageIndex + 1
        if (total > 0 && page >= total) {
            book.isFinished = true
        }
        lifecycleScope.launch {
            if (book.isRemote) {
                book.remoteChapterId?.let { chId ->
                    SentryWebClient.syncChapterProgress(
                        context = this@ReaderActivity,
                        chapterId = chId,
                        currentPage = page,
                        pageCount = total,
                        isCompleted = book.isFinished,
                        deltaSec = sessionDurationSec
                    )
                }
            } else {
                repository.updateProgress(book, page, total, forceFinished = book.isFinished)
            }
        }
    }

    private fun toggleHudWithAnimation() {
        if (isHudVisible) {
            hideHudWithAnimation()
        } else {
            showHudWithAnimation()
        }
    }

    private fun showHudWithAnimation() {
        isHudVisible = true
        binding.hudTop.apply {
            visibility = View.VISIBLE
            alpha = 0f
            animate().alpha(1f).setDuration(220).start()
        }
        binding.hudBottom.apply {
            visibility = View.VISIBLE
            alpha = 0f
            animate().alpha(1f).setDuration(220).start()
        }
        scheduleAutoHide()
    }

    private fun hideHudWithAnimation() {
        isHudVisible = false
        binding.cardBrightnessModal.visibility = View.GONE
        handler.removeCallbacks(hideHudRunnable)
        binding.hudTop.animate().alpha(0f).setDuration(220).withEndAction {
            binding.hudTop.visibility = View.GONE
        }.start()
        binding.hudBottom.animate().alpha(0f).setDuration(220).withEndAction {
            binding.hudBottom.visibility = View.GONE
        }.start()
    }

    private fun scheduleAutoHide() {
        handler.removeCallbacks(hideHudRunnable)
        handler.postDelayed(hideHudRunnable, AUTO_HIDE_DELAY_MS)
    }

    private fun getSeriesKey(): String {
        val book = comicBook ?: return "default"
        return File(book.filePath).parentFile?.absolutePath ?: book.id
    }

    override fun onDestroy() {
        super.onDestroy()
        handler.removeCallbacks(hideHudRunnable)
        parser?.close()
    }
}
