package com.cover.reader.ui

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.text.Editable
import android.text.TextWatcher
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.core.widget.NestedScrollView
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.GridLayoutManager
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.viewpager2.widget.ViewPager2
import coil.load
import kotlinx.coroutines.isActive
import com.cover.reader.R
import com.cover.reader.data.AppPrefs
import com.cover.reader.data.AvatarManager
import com.cover.reader.data.BookRepository
import com.cover.reader.data.ReadingStatsManager
import com.cover.reader.data.HapticManager
import com.cover.reader.data.SentryWebClient
import com.cover.reader.ui.AchievementPopupHelper
import com.cover.reader.databinding.ActivityMainBinding
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import com.cover.reader.model.ComicSeries
import android.graphics.drawable.BitmapDrawable
import android.text.format.Formatter
import android.animation.ValueAnimator
import android.graphics.Color
import android.text.Spannable
import android.text.SpannableString
import android.text.style.ForegroundColorSpan
import android.text.style.ImageSpan
import android.text.style.RelativeSizeSpan
import android.view.animation.LinearInterpolator
import android.widget.Button
import android.widget.ImageView
import android.widget.TextView
import com.cover.reader.data.MetadataService
import com.cover.reader.parser.BookParserFactory
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

class MainActivity : AppCompatActivity() {

    private lateinit var binding: ActivityMainBinding
    private lateinit var repository: BookRepository
    private lateinit var comicAdapter: ComicAdapter
    private lateinit var continueReadingAdapter: ContinueReadingAdapter

    private val manageFoldersLauncher = registerForActivityResult(androidx.activity.result.contract.ActivityResultContracts.StartActivityForResult()) { result ->
        if (result.resultCode == android.app.Activity.RESULT_OK) {
            val selectedPath = result.data?.getStringExtra("selected_folder")
            if (selectedPath != null) {
                selectedFolderFilter = java.io.File(selectedPath)
                switchTab(CurrentTab.SHELF)
                applyCurrentFilters()
                android.widget.Toast.makeText(this, getString(R.string.toast_filtered_by, selectedFolderFilter?.name ?: ""), android.widget.Toast.LENGTH_SHORT).show()
            }
            loadLibrary()
        }
    }

    // Cached in memory for 0ms lag
    private var allBooks: List<ComicBook> = emptyList()
    private var localSeries: List<ComicSeries> = emptyList()
    private var remoteSeries: List<ComicSeries> = emptyList()
    private var remoteInProgressBooks: List<ComicBook> = emptyList()
    private var remoteFilesCount: Int = 0
    private var allSeries: List<ComicSeries> = emptyList()
    private var cachedFoldersList: List<FolderItem> = emptyList()
    private var currentFilter: FilterType = FilterType.ALL
    private var selectedFormatFilter: BookFormat? = null
    private var searchQuery: String = ""
    private var selectedFolderFilter: File? = null

    private fun getSortPrefKeyForCurrentFilter(): String {
        return "pref_sort_filter_${currentFilter.name.lowercase()}"
    }

    private fun isSortByDateForCurrentFilter(): Boolean {
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        // Padrão inteligente: READING é por Data (true), os demais são por Nome (false / A-Z)
        val defaultByDate = when (currentFilter) {
            FilterType.READING -> true
            else -> false
        }
        return prefs.getBoolean(getSortPrefKeyForCurrentFilter(), defaultByDate)
    }

    private fun setSortByDateForCurrentFilter(byDate: Boolean) {
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        prefs.edit().putBoolean(getSortPrefKeyForCurrentFilter(), byDate).apply()
        updateSortButtonUi()
        applyCurrentFilters()
    }

    private fun updateSortButtonUi() {
        if (activeTab == CurrentTab.SHELF) {
            binding.btnSortDate.visibility = View.VISIBLE
            binding.stickyBtnSortDate.visibility = View.VISIBLE
            val byDate = isSortByDateForCurrentFilter()
            val text = if (byDate) getString(R.string.sort_by_date) else getString(R.string.sort_by_name)
            binding.btnSortDate.text = text
            binding.stickyBtnSortDate.text = text
        } else {
            // Histórico é sempre cronológico (linha do tempo pura), oculta o botão
            binding.btnSortDate.visibility = View.GONE
            binding.stickyBtnSortDate.visibility = View.GONE
        }
    }

    private var coverExtractionJob: Job? = null
    private var isLibraryLoading = false
    private var hasLoadedInitialLibrary = false

    enum class FilterType {
        ALL, READING, PLAN, COMPLETED, FAVORITE
    }

    enum class CurrentTab {
        SHELF, HISTORY, SETTINGS
    }
    private var activeTab: CurrentTab = CurrentTab.SHELF

    private val carouselHandler = Handler(Looper.getMainLooper())
    private val carouselRunnable = object : Runnable {
        override fun run() {
            val count = continueReadingAdapter.itemCount
            if (count > 1 && binding.vpContinueReading.isShown) {
                val next = (binding.vpContinueReading.currentItem + 1) % count
                binding.vpContinueReading.setCurrentItem(next, true)
            }
            carouselHandler.postDelayed(this, 4500)
        }
    }

    private fun startCarouselAutoScroll() {
        carouselHandler.removeCallbacks(carouselRunnable)
        if (continueReadingAdapter.itemCount > 1) {
            carouselHandler.postDelayed(carouselRunnable, 4500)
        }
    }

    private fun stopCarouselAutoScroll() {
        carouselHandler.removeCallbacks(carouselRunnable)
    }

    // Storage permission launcher (Android 10 and older)
    private val permissionLauncher = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { permissions ->
        val granted = permissions[Manifest.permission.READ_EXTERNAL_STORAGE] == true ||
                permissions[Manifest.permission.WRITE_EXTERNAL_STORAGE] == true
        if (granted) {
            Toast.makeText(this, getString(R.string.toast_perm_granted), Toast.LENGTH_SHORT).show()
            checkInitialLibrarySetup()
        } else {
            Toast.makeText(this, getString(R.string.toast_perm_needed), Toast.LENGTH_LONG).show()
        }
    }

    // All files access launcher (Android 11, 12, 13, 14, 15)
    private val allFilesAccessLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        if (hasStoragePermission()) {
            Toast.makeText(this, getString(R.string.toast_access_granted), Toast.LENGTH_SHORT).show()
            checkInitialLibrarySetup()
        } else {
            Toast.makeText(this, getString(R.string.toast_perm_android11), Toast.LENGTH_LONG).show()
        }
    }

    // SAF folder picker launcher
    private val folderPickerLauncher = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        uri?.let { handleSelectedFolder(it) }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)

        repository = BookRepository(this)

        setupRecyclerViews()
        setupListeners()
        setupBottomNav()
        binding.txtHeaderBadgeVersion.text = "v${com.cover.reader.BuildConfig.VERSION_NAME}"
        binding.txtAppVersion.text = getString(R.string.header_version_offline, com.cover.reader.BuildConfig.VERSION_NAME)
        updateTaskDescription()
        checkAndRequestPermissions()

        when (intent.getStringExtra("extra_tab")) {
            "settings" -> switchTab(CurrentTab.SETTINGS)
            "history" -> switchTab(CurrentTab.HISTORY)
        }
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        setIntent(intent)
        when (intent?.getStringExtra("extra_tab")) {
            "settings" -> switchTab(CurrentTab.SETTINGS)
            "history" -> switchTab(CurrentTab.HISTORY)
        }
        val openSeriesName = intent?.getStringExtra("extra_open_series")
        if (openSeriesName != null) {
            val target = allSeries.firstOrNull { it.title.contains(openSeriesName, ignoreCase = true) }
            if (target != null) {
                openSeriesDetail(target)
            }
        }
        val showInfoSeriesName = intent?.getStringExtra("extra_show_info")
        if (showInfoSeriesName != null) {
            val target = allSeries.firstOrNull { it.title.contains(showInfoSeriesName, ignoreCase = true) }
            if (target != null) {
                showSeriesInfoDialog(target)
            }
        }
    }

    private var isSyncingSettings = false

    private fun syncSettingsSwitchesFromPrefs() {
        val prefs = AppPrefs.prefs(this)
        isSyncingSettings = true
        binding.switchSystemBrightness.isChecked = AppPrefs.useSystemBrightness(this)
        binding.switchHapticFeedback.isChecked = AppPrefs.isHapticEnabled(this)
        binding.switchAchievementPopup.isChecked = AppPrefs.isAchievementPopupEnabled(this)
        binding.switchMangaDefault.isChecked = prefs.getBoolean("pref_default_manga_mode", false)
        binding.switchCropDefault.isChecked = prefs.getBoolean("pref_auto_crop_margins", true)
        binding.switchAutoNextChapter.isChecked = AppPrefs.isAutoNextChapterEnabled(this)
        binding.switchCbzSubfolders.isChecked = AppPrefs.isCbzSubfoldersEnabled(this)
        binding.switchIndividualChapterCovers.isChecked = AppPrefs.isIndividualChapterCoversEnabled(this)
        binding.switchSentryWeb.isChecked = AppPrefs.isSentryWebEnabled(this)
        binding.switchShowHidden.isChecked = AppPrefs.isShowHiddenContent(this)
        isSyncingSettings = false
        updateSentryWebStatusUi()
        updateHiddenContentUi()
        updateLanguageUi()
    }

    private fun updateLanguageUi() {
        val locales = androidx.appcompat.app.AppCompatDelegate.getApplicationLocales()
        val tag = if (locales.isEmpty) "" else locales[0]?.language.orEmpty().lowercase()
        val label = when (tag) {
            "pt" -> "🇧🇷 Português"
            "en" -> "🇺🇸 English"
            "es" -> "🇪🇸 Español"
            "it" -> "🇮🇹 Italiano"
            "fr" -> "🇫🇷 Français"
            "de" -> "🇩🇪 Deutsch"
            "tr" -> "🇹🇷 Türkçe"
            "ru" -> "🇷🇺 Русский"
            "ko" -> "🇰🇷 한국어"
            "ja" -> "🇯🇵 日本語"
            else -> getString(R.string.opt_language_auto)
        }
        binding.txtAppLanguageValue.text = label
    }

    private fun showLanguagePickerDialog() {
        val tags = listOf("", "pt", "en", "es", "it", "fr", "de", "tr", "ru", "ko", "ja")
        val options = listOf(
            "🌐 ${getString(R.string.opt_language_auto)}",
            "🇧🇷 Português",
            "🇺🇸 English",
            "🇪🇸 Español",
            "🇮🇹 Italiano",
            "🇫🇷 Français",
            "🇩🇪 Deutsch",
            "🇹🇷 Türkçe",
            "🇷🇺 Русский",
            "🇰🇷 한국어",
            "🇯🇵 日本語"
        )
        SentryDialog.showOptions(
            context = this,
            title = getString(R.string.opt_language_dialog_title),
            icon = "🌐",
            options = options
        ) { which ->
            val chosenTag = tags[which]
            val localeList = if (chosenTag.isEmpty()) {
                androidx.core.os.LocaleListCompat.getEmptyLocaleList()
            } else {
                androidx.core.os.LocaleListCompat.forLanguageTags(chosenTag)
            }
            androidx.appcompat.app.AppCompatDelegate.setApplicationLocales(localeList)
        }
    }

    private fun updateHiddenContentUi() {
        val count = AppPrefs.getHiddenSeriesCount(this)
        binding.txtShowHiddenDesc.text = if (count == 1) {
            getString(R.string.opt_show_hidden_desc_one)
        } else {
            getString(R.string.opt_show_hidden_desc_many, count)
        }
    }

    private fun updateSentryWebStatusUi() {
        val host = AppPrefs.getSentryWebHost(this)
        val port = AppPrefs.getSentryWebPort(this)
        val enabled = AppPrefs.isSentryWebEnabled(this)
        val statusText = when {
            !enabled -> getString(R.string.sentryweb_status_disabled, host, port)
            SentryWebClient.isLastFetchOnline -> {
                val ver = SentryWebClient.lastServerVersion ?: "1.0"
                getString(R.string.sentryweb_status_online, host, port, ver, SentryWebClient.lastRemoteSeriesCount)
            }
            else -> getString(R.string.sentryweb_status_waiting, host, port)
        }
        binding.txtSentryWebStatus.text = statusText
        binding.txtSentryWebStatus.setTextColor(
            if (enabled && SentryWebClient.isLastFetchOnline) Color.parseColor("#10B981")
            else ContextCompat.getColor(this, R.color.text_secondary)
        )
    }

    private fun showConfigureSentryWebDialog() {
        SentryDialog.showServerConfig(
            context = this,
            currentHost = AppPrefs.getSentryWebHost(this),
            currentPort = AppPrefs.getSentryWebPort(this)
        ) { newHost, newPort ->
            AppPrefs.setSentryWebHost(this, newHost)
            AppPrefs.setSentryWebPort(this, newPort)
            AppPrefs.setSentryWebEnabled(this, true)
            syncSettingsSwitchesFromPrefs()
            Toast.makeText(
                this,
                "Conectando a ${AppPrefs.getSentryWebHost(this)}:${AppPrefs.getSentryWebPort(this)}...",
                Toast.LENGTH_SHORT
            ).show()
            refreshRemoteLibraryAsync(showResultToast = true)
        }
    }

    private fun rebuildMergedSeriesList() {
        allSeries = if (remoteSeries.isEmpty()) {
            localSeries
        } else {
            localSeries + remoteSeries
        }
    }

    private fun refreshRemoteLibraryAsync(showResultToast: Boolean = false) {
        if (!AppPrefs.isSentryWebEnabled(this)) {
            val hadRemote = remoteSeries.isNotEmpty() || remoteInProgressBooks.isNotEmpty()
            remoteSeries = emptyList()
            remoteInProgressBooks = emptyList()
            remoteFilesCount = 0
            rebuildMergedSeriesList()
            updateSentryWebStatusUi()
            if (hadRemote) {
                applyCurrentFilters()
                updateContinueReadingBanner()
            }
            return
        }

        lifecycleScope.launch {
            val result = SentryWebClient.fetchLibrary(this@MainActivity)
            if (result != null) {
                remoteSeries = result.series
                remoteInProgressBooks = result.inProgressBooks
                remoteFilesCount = result.totalFiles
                if (showResultToast) {
                    Toast.makeText(
                        this@MainActivity,
                        getString(R.string.sw_toast_connected, result.totalSeries),
                        Toast.LENGTH_SHORT
                    ).show()
                }
            } else {
                remoteSeries = emptyList()
                remoteInProgressBooks = emptyList()
                remoteFilesCount = 0
                if (showResultToast) {
                    Toast.makeText(
                        this@MainActivity,
                        getString(R.string.sw_toast_not_found, AppPrefs.getSentryWebHost(this@MainActivity), AppPrefs.getSentryWebPort(this@MainActivity)),
                        Toast.LENGTH_LONG
                    ).show()
                }
            }
            rebuildMergedSeriesList()
            updateSentryWebStatusUi()
            applyCurrentFilters()
            updateContinueReadingBanner()
        }
    }

    override fun onResume() {
        super.onResume()
        AvatarManager.loadAvatar(binding.btnProfileStats, R.drawable.ic_avatar_profile, isLarge = false)
        syncSettingsSwitchesFromPrefs()
        if (hasStoragePermission()) {
            val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
            if (prefs.getBoolean("pref_library_initialized", false) && hasLoadedInitialLibrary) {
                loadLibrary(silent = true)
            }
            if (hasLoadedInitialLibrary) {
                lifecycleScope.launch {
                    val newlyUnlocked = ReadingStatsManager.checkNewlyUnlockedAchievements(this@MainActivity, allBooks)
                    for (item in newlyUnlocked) {
                        AchievementPopupHelper.show(this@MainActivity, item)
                    }
                }
            }
        }
        startCarouselAutoScroll()
    }

    override fun onPause() {
        super.onPause()
        stopCarouselAutoScroll()
    }

    override fun onDestroy() {
        super.onDestroy()
        stopCarouselAutoScroll()
    }

    private fun hasStoragePermission(): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            ContextCompat.checkSelfPermission(this, Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
        }
    }

    private fun checkAndRequestPermissions() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (!Environment.isExternalStorageManager()) {
                SentryDialog.showConfirmation(
                    context = this,
                    title = getString(R.string.dialog_files_access_title),
                    message = getString(R.string.dialog_files_access_msg),
                    icon = "📂",
                    positiveText = getString(R.string.btn_grant_access),
                    negativeText = getString(R.string.btn_not_now)
                ) {
                    try {
                        val intent = Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION).apply {
                            data = Uri.parse("package:$packageName")
                        }
                        allFilesAccessLauncher.launch(intent)
                    } catch (e: Exception) {
                        val intent = Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)
                        allFilesAccessLauncher.launch(intent)
                    }
                }
            } else {
                checkInitialLibrarySetup()
            }
        } else {
            if (!hasStoragePermission()) {
                permissionLauncher.launch(
                    arrayOf(
                        Manifest.permission.READ_EXTERNAL_STORAGE,
                        Manifest.permission.WRITE_EXTERNAL_STORAGE
                    )
                )
            } else {
                checkInitialLibrarySetup()
            }
        }
    }

    private fun checkInitialLibrarySetup() {
        lifecycleScope.launch {
            val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
            val isInitialized = prefs.getBoolean("pref_library_initialized", false)
            val saved = withContext(Dispatchers.IO) { repository.loadSavedMetadata() }

            if (!isInitialized && saved.isEmpty()) {
                showInitialSourceDialog()
            } else {
                if (saved.isNotEmpty() && !isInitialized) {
                    prefs.edit().putBoolean("pref_library_initialized", true).apply()
                }
                hasLoadedInitialLibrary = true
                loadLibrary()
            }
        }
    }

    private fun showInitialSourceDialog() {
        val dialogView = layoutInflater.inflate(R.layout.dialog_welcome_source, null)
        val dialog = AlertDialog.Builder(this)
            .setView(dialogView)
            .setCancelable(false)
            .create()

        dialog.window?.setBackgroundDrawableResource(android.R.color.transparent)

        val cardPickFolder = dialogView.findViewById<View>(R.id.cardPickFolder)
        val cardScanAll = dialogView.findViewById<View>(R.id.cardScanAll)
        val btnDecideLater = dialogView.findViewById<View>(R.id.btnDecideLater)

        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)

        cardPickFolder.setOnClickListener {
            prefs.edit().putBoolean("pref_library_initialized", true).apply()
            dialog.dismiss()
            folderPickerLauncher.launch(null)
        }

        cardScanAll.setOnClickListener {
            prefs.edit().putBoolean("pref_library_initialized", true).apply()
            dialog.dismiss()
            Toast.makeText(this@MainActivity, getString(R.string.toast_scanning_all), Toast.LENGTH_SHORT).show()
            binding.loadingIndicator.visibility = View.VISIBLE
            lifecycleScope.launch {
                allBooks = repository.scanAllStorage()
                buildSeriesAndFoldersCache()
                binding.loadingIndicator.visibility = View.GONE
                applyCurrentFilters()
                updateContinueReadingBanner()
                startBackgroundCoverExtraction()
                Toast.makeText(this@MainActivity, getString(R.string.toast_scan_done, allBooks.size), Toast.LENGTH_SHORT).show()
            }
        }

        btnDecideLater.setOnClickListener {
            prefs.edit().putBoolean("pref_library_initialized", true).apply()
            dialog.dismiss()
            loadLibrary()
        }

        dialog.show()
    }

    private fun setupRecyclerViews() {
        // Continue Reading ViewPager2 Carousel
        continueReadingAdapter = ContinueReadingAdapter(emptyList()) { book ->
            openReader(book)
        }
        binding.vpContinueReading.adapter = continueReadingAdapter
        binding.vpContinueReading.registerOnPageChangeCallback(object : ViewPager2.OnPageChangeCallback() {
            override fun onPageSelected(position: Int) {
                super.onPageSelected(position)
                val total = continueReadingAdapter.itemCount
                if (total > 1) {
                    binding.txtContinueReadingCounter.text = getString(R.string.carousel_counter, position + 1, total)
                } else {
                    binding.txtContinueReadingCounter.text = ""
                }
            }
        })

        // Shelf Books Grid: 3 columns
        val spanCount = if (resources.configuration.screenWidthDp >= 600) 4 else 3
        binding.rvBooks.layoutManager = GridLayoutManager(this, spanCount)
        binding.rvBooks.setHasFixedSize(true)
        binding.rvBooks.setItemViewCacheSize(25)
        comicAdapter = ComicAdapter(emptyList(), { series ->
            openSeriesDetail(series)
        }, { series ->
            showSeriesInfoDialog(series)
        }, { series ->
            toggleFavorite(series)
        })
        comicAdapter.setHasStableIds(false)
        binding.rvBooks.adapter = comicAdapter

        // Scroll listener para Header Fixo de Pastas & Séries
        binding.viewShelfContainer.setOnScrollChangeListener(
            NestedScrollView.OnScrollChangeListener { _, _, scrollY, _, _ ->
                if (activeTab == CurrentTab.SHELF) {
                    val triggerY = binding.headerPastasSeries.top
                    if (scrollY > 0 && scrollY >= triggerY) {
                        if (binding.stickyHeaderPastasSeries.visibility != View.VISIBLE) {
                            binding.stickyHeaderPastasSeries.visibility = View.VISIBLE
                        }
                    } else {
                        if (binding.stickyHeaderPastasSeries.visibility != View.GONE) {
                            binding.stickyHeaderPastasSeries.visibility = View.GONE
                        }
                    }
                } else {
                    binding.stickyHeaderPastasSeries.visibility = View.GONE
                }
            }
        )

        // Cliques no Header Fixo sincronizados com o Header padrão
        binding.stickyBtnFormatFilter.setOnClickListener {
            showFormatFilterDialog()
        }
        binding.stickyBtnSortDate.setOnClickListener {
            val current = isSortByDateForCurrentFilter()
            setSortByDateForCurrentFilter(!current)
        }

        // Manage Folders Button
        binding.btnManageFolders.setOnClickListener {
            manageFoldersLauncher.launch(Intent(this, ManageFoldersActivity::class.java))
        }

        // Open Reading Stats Button (Settings)
        binding.btnOpenStats.setOnClickListener {
            startActivity(Intent(this, StatsActivity::class.java))
        }

        binding.btnClearFolderFilter.setOnClickListener {
            selectedFolderFilter = null
            applyCurrentFilters()
        }
    }

    private fun showRemoveFolderDialog(folder: File) {
        SentryDialog.showConfirmation(
            context = this,
            title = getString(R.string.dialog_remove_folder_title),
            message = getString(R.string.dialog_remove_folder_msg, folder.name),
            icon = "📁",
            positiveText = getString(R.string.btn_remove),
            negativeText = getString(R.string.btn_cancel),
            isDestructive = true
        ) {
            lifecycleScope.launch {
                repository.removeFolder(folder)
                loadLibrary()
                Toast.makeText(this@MainActivity, getString(R.string.toast_folder_removed), Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun setupListeners() {
        // Profile & Stats Avatar Button
        binding.btnProfileStats.setOnClickListener {
            startActivity(Intent(this, StatsActivity::class.java))
        }

        // Toggle Search Bar
        binding.btnToggleSearch.setOnClickListener {
            val visible = binding.searchContainer.visibility == View.VISIBLE
            binding.searchContainer.visibility = if (visible) View.GONE else View.VISIBLE
            if (!visible) {
                binding.edtSearch.requestFocus()
            } else {
                binding.edtSearch.setText("")
            }
        }


        binding.btnEmptyScan.setOnClickListener {
            if (!hasStoragePermission()) {
                checkAndRequestPermissions()
            } else {
                folderPickerLauncher.launch(null)
            }
        }

        // Sort toggle (com persistência independente por pílula/aba)
        updateSortButtonUi()
        binding.btnSortDate.setOnClickListener {
            val current = isSortByDateForCurrentFilter()
            setSortByDateForCurrentFilter(!current)
        }

        // Search text watcher
        binding.edtSearch.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {
                searchQuery = s?.toString()?.trim() ?: ""
                applyCurrentFilters()
            }
            override fun afterTextChanged(s: Editable?) {}
        })

        // Reading Status Chips
        binding.chipAll.setOnClickListener {
            selectedFolderFilter = null
            selectFilter(FilterType.ALL)
        }
        binding.chipReading.setOnClickListener { selectFilter(FilterType.READING) }
        binding.chipPlan.setOnClickListener { selectFilter(FilterType.PLAN) }
        binding.chipCompleted.setOnClickListener { selectFilter(FilterType.COMPLETED) }
        binding.chipFav.setOnClickListener { selectFilter(FilterType.FAVORITE) }

        // Format Filter Button
        binding.btnFormatFilter.setOnClickListener {
            showFormatFilterDialog()
        }

        // Settings Switches
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        binding.switchMangaDefault.isChecked = prefs.getBoolean("pref_default_manga_mode", false)
        binding.switchMangaDefault.setOnCheckedChangeListener { _, isChecked ->
            prefs.edit().putBoolean("pref_default_manga_mode", isChecked).apply()
        }

        binding.switchCropDefault.isChecked = prefs.getBoolean("pref_auto_crop_margins", true)
        binding.switchCropDefault.setOnCheckedChangeListener { _, isChecked ->
            prefs.edit().putBoolean("pref_auto_crop_margins", isChecked).apply()
        }

        binding.switchAutoNextChapter.isChecked = AppPrefs.isAutoNextChapterEnabled(this)
        binding.switchAutoNextChapter.setOnCheckedChangeListener { _, isChecked ->
            if (isSyncingSettings) return@setOnCheckedChangeListener
            AppPrefs.setAutoNextChapterEnabled(this, isChecked)
            Toast.makeText(
                this,
                if (isChecked) getString(R.string.toast_auto_next_on) else getString(R.string.toast_auto_next_off),
                Toast.LENGTH_SHORT
            ).show()
        }

        binding.switchSystemBrightness.isChecked = prefs.getBoolean("pref_reader_use_system_brightness", true)
        binding.switchSystemBrightness.setOnCheckedChangeListener { _, isChecked ->
            if (isSyncingSettings) return@setOnCheckedChangeListener
            prefs.edit().putBoolean("pref_reader_use_system_brightness", isChecked).apply()
            val msg = if (isChecked) getString(R.string.toast_sys_bright_on) else getString(R.string.toast_sys_bright_off)
            Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
        }

        binding.switchHapticFeedback.isChecked = prefs.getBoolean("pref_haptic_feedback", true)
        binding.switchHapticFeedback.setOnCheckedChangeListener { _, isChecked ->
            if (isSyncingSettings) return@setOnCheckedChangeListener
            prefs.edit().putBoolean("pref_haptic_feedback", isChecked).apply()
            if (isChecked) HapticManager.vibrateChapterFinished(this)
            val msg = if (isChecked) getString(R.string.toast_haptic_on) else getString(R.string.toast_haptic_off)
            Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
        }

        binding.switchAchievementPopup.isChecked = prefs.getBoolean("pref_achievement_popup", true)
        binding.switchAchievementPopup.setOnCheckedChangeListener { _, isChecked ->
            if (isSyncingSettings) return@setOnCheckedChangeListener
            prefs.edit().putBoolean("pref_achievement_popup", isChecked).apply()
            val msg = if (isChecked) getString(R.string.toast_ach_popup_on) else getString(R.string.toast_ach_popup_off)
            Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
        }

        binding.rowAppLanguage.setOnClickListener {
            showLanguagePickerDialog()
        }

        binding.switchCbzSubfolders.isChecked = prefs.getBoolean("pref_cbz_subfolder_chapters", true)
        binding.switchCbzSubfolders.setOnCheckedChangeListener { _, isChecked ->
            prefs.edit().putBoolean("pref_cbz_subfolder_chapters", isChecked).apply()
            lifecycleScope.launch {
                buildSeriesAndFoldersCache()
                applyCurrentFilters()
            }
            Toast.makeText(this, if (isChecked) getString(R.string.toast_subfolders_on) else getString(R.string.toast_subfolders_off), Toast.LENGTH_SHORT).show()
        }

        binding.switchIndividualChapterCovers.isChecked = prefs.getBoolean("pref_individual_chapter_covers", true)
        binding.switchIndividualChapterCovers.setOnCheckedChangeListener { _, isChecked ->
            prefs.edit().putBoolean("pref_individual_chapter_covers", isChecked).apply()
            lifecycleScope.launch {
                buildSeriesAndFoldersCache()
                applyCurrentFilters()
                updateContinueReadingBanner()
                startBackgroundCoverExtraction()
            }
            Toast.makeText(this, if (isChecked) getString(R.string.toast_indiv_covers_on) else getString(R.string.toast_indiv_covers_off), Toast.LENGTH_SHORT).show()
        }

        binding.switchOnlineSynopsis.isChecked = prefs.getBoolean("pref_online_synopsis", true)
        binding.switchOnlineSynopsis.setOnCheckedChangeListener { _, isChecked ->
            prefs.edit().putBoolean("pref_online_synopsis", isChecked).apply()
            Toast.makeText(this, if (isChecked) getString(R.string.toast_synopsis_on) else getString(R.string.toast_synopsis_off), Toast.LENGTH_SHORT).show()
        }

        // Exibir Obras Ocultas (Manual)
        binding.switchShowHidden.isChecked = AppPrefs.isShowHiddenContent(this)
        updateHiddenContentUi()
        binding.switchShowHidden.setOnCheckedChangeListener { _, isChecked ->
            if (isSyncingSettings) return@setOnCheckedChangeListener
            AppPrefs.setShowHiddenContent(this, isChecked)
            applyCurrentFilters()
            updateContinueReadingBanner()
            Toast.makeText(
                this,
                if (isChecked) getString(R.string.toast_hidden_shown) else getString(R.string.toast_hidden_hidden),
                Toast.LENGTH_SHORT
            ).show()
        }

        // Servidor SENTRYweb (Pi 3 / LAN)
        binding.switchSentryWeb.isChecked = AppPrefs.isSentryWebEnabled(this)
        updateSentryWebStatusUi()
        binding.switchSentryWeb.setOnCheckedChangeListener { _, isChecked ->
            if (isSyncingSettings) return@setOnCheckedChangeListener
            AppPrefs.setSentryWebEnabled(this, isChecked)
            updateSentryWebStatusUi()
            if (isChecked) {
                Toast.makeText(this, getString(R.string.toast_sw_fetching), Toast.LENGTH_SHORT).show()
                refreshRemoteLibraryAsync(showResultToast = true)
            } else {
                refreshRemoteLibraryAsync(showResultToast = false)
                Toast.makeText(this, getString(R.string.toast_sw_disabled), Toast.LENGTH_SHORT).show()
            }
        }

        binding.btnConfigureSentryWeb.setOnClickListener {
            showConfigureSentryWebDialog()
        }

        binding.btnTestSentryWeb.setOnClickListener {
            val host = AppPrefs.getSentryWebHost(this)
            val port = AppPrefs.getSentryWebPort(this)
            Toast.makeText(this, getString(R.string.toast_testing_host, host, port), Toast.LENGTH_SHORT).show()
            lifecycleScope.launch {
                val res = SentryWebClient.testConnection(this@MainActivity, host, port)
                updateSentryWebStatusUi()
                Toast.makeText(this@MainActivity, if (res.ok) "🟢 ${res.message}" else "🔴 ${res.message}", Toast.LENGTH_LONG).show()
                if (res.ok && AppPrefs.isSentryWebEnabled(this@MainActivity)) {
                    refreshRemoteLibraryAsync(showResultToast = false)
                }
            }
        }

        // Settings Buttons
        binding.btnClearCache.setOnClickListener {
            lifecycleScope.launch {
                repository.clearCoverCache()
                loadLibrary()
                Toast.makeText(this@MainActivity, getString(R.string.toast_cache_cleared), Toast.LENGTH_SHORT).show()
            }
        }

        binding.btnResetAppData.setOnClickListener {
            SentryDialog.showConfirmation(
                context = this,
                title = getString(R.string.dialog_reset_app_title),
                message = getString(R.string.dialog_reset_app_msg),
                icon = "⚠️",
                positiveText = getString(R.string.dialog_reset_app_btn),
                negativeText = getString(R.string.btn_cancel),
                isDestructive = true
            ) {
                performFullAppReset()
            }
        }
    }

    private fun performFullAppReset() {
        try {
            // 1. Limpar todos os SharedPreferences em disco e em memória
            val sharedPrefsDir = File(applicationInfo.dataDir, "shared_prefs")
            if (sharedPrefsDir.exists()) {
                sharedPrefsDir.listFiles()?.forEach { file ->
                    val prefName = file.nameWithoutExtension
                    getSharedPreferences(prefName, Context.MODE_PRIVATE).edit().clear().commit()
                    file.delete()
                }
            }
            getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE).edit().clear().commit()
            getSharedPreferences("coverdroid_reading_stats", Context.MODE_PRIVATE).edit().clear().commit()

            // 2. Limpar cache em memória do repositório
            BookRepository.clearMemoryCache()

            // 3. Limpar cacheDir
            cacheDir.deleteRecursively()

            // 4. Limpar filesDir (library_metadata.json, ignored_folders.json, synopsis_cache, avatar.png)
            filesDir.listFiles()?.forEach { file ->
                file.deleteRecursively()
            }

            // 5. Reiniciar o app de forma limpa
            Toast.makeText(this, getString(R.string.toast_reset_done), Toast.LENGTH_SHORT).show()
            val launchIntent = packageManager.getLaunchIntentForPackage(packageName)
            if (launchIntent != null) {
                launchIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TASK)
                startActivity(launchIntent)
            }
            finishAffinity()
            Runtime.getRuntime().exit(0)
        } catch (e: Exception) {
            e.printStackTrace()
            Toast.makeText(this, getString(R.string.toast_reset_error, e.message ?: ""), Toast.LENGTH_LONG).show()
        }
    }

    private fun setupBottomNav() {
        binding.navShelf.setOnClickListener {
            if (activeTab != CurrentTab.SHELF) {
                switchTab(CurrentTab.SHELF)
            }
        }
        binding.navHistory.setOnClickListener {
            if (activeTab != CurrentTab.HISTORY) {
                switchTab(CurrentTab.HISTORY)
            }
        }
        binding.navSettings.setOnClickListener {
            if (activeTab != CurrentTab.SETTINGS) {
                switchTab(CurrentTab.SETTINGS)
            }
        }
    }

    private fun switchTab(tab: CurrentTab) {
        if (activeTab == tab && tab != CurrentTab.SHELF) return
        activeTab = tab

        val cyan = ContextCompat.getColor(this, R.color.cyan_accent)
        val muted = ContextCompat.getColor(this, R.color.text_secondary)

        binding.navShelf.setTextColor(if (tab == CurrentTab.SHELF) cyan else muted)
        binding.navHistory.setTextColor(if (tab == CurrentTab.HISTORY) cyan else muted)
        binding.navSettings.setTextColor(if (tab == CurrentTab.SETTINGS) cyan else muted)

        binding.navShelf.setTypeface(null, if (tab == CurrentTab.SHELF) android.graphics.Typeface.BOLD else android.graphics.Typeface.NORMAL)
        binding.navHistory.setTypeface(null, if (tab == CurrentTab.HISTORY) android.graphics.Typeface.BOLD else android.graphics.Typeface.NORMAL)
        binding.navSettings.setTypeface(null, if (tab == CurrentTab.SETTINGS) android.graphics.Typeface.BOLD else android.graphics.Typeface.NORMAL)

        val isShelfOrHistory = tab == CurrentTab.SHELF || tab == CurrentTab.HISTORY
        binding.filterChipsContainer.visibility = if (tab == CurrentTab.SHELF) View.VISIBLE else View.GONE
        binding.viewShelfContainer.visibility = if (isShelfOrHistory) View.VISIBLE else View.GONE
        binding.viewSettingsContainer.visibility = if (tab == CurrentTab.SETTINGS) View.VISIBLE else View.GONE
        if (tab != CurrentTab.SHELF) {
            binding.stickyHeaderPastasSeries.visibility = View.GONE
        }
        updateSortButtonUi()

        if (tab == CurrentTab.SETTINGS) {
            binding.txtFoldersSummary.text = getString(R.string.settings_folders_summary, cachedFoldersList.size)
            syncSettingsSwitchesFromPrefs()
            stopCarouselAutoScroll()
        } else if (isShelfOrHistory) {
            applyCurrentFilters()
            updateContinueReadingBanner()
        }
    }

    private fun selectFilter(filter: FilterType) {
        if (currentFilter == filter) return
        currentFilter = filter
        val chips = listOf(binding.chipAll, binding.chipReading, binding.chipPlan, binding.chipCompleted, binding.chipFav)
        val selectedIndex = when (filter) {
            FilterType.ALL -> 0
            FilterType.READING -> 1
            FilterType.PLAN -> 2
            FilterType.COMPLETED -> 3
            FilterType.FAVORITE -> 4
        }

        chips.forEachIndexed { index, view ->
            if (index == selectedIndex) {
                if (filter == FilterType.FAVORITE) {
                    view.setBackgroundResource(R.drawable.bg_chip_fav_selected)
                    view.setTextColor(android.graphics.Color.parseColor("#F59E0B"))
                } else {
                    view.setBackgroundResource(R.drawable.bg_chip_selected)
                    view.setTextColor(ContextCompat.getColor(this, R.color.cyan_accent))
                }
            } else {
                view.setBackgroundResource(R.drawable.bg_chip_unselected)
                view.setTextColor(ContextCompat.getColor(this, R.color.text_secondary))
            }
        }

        updateSortButtonUi()
        applyCurrentFilters()
    }

    private fun showFormatFilterDialog() {
        val formats = listOf(
            getString(R.string.format_all_option),
            "📦 CBZ (.cbz)",
            "📦 CBR (.cbr)",
            "📄 PDF (.pdf)",
            "📚 EPUB (.epub)",
            "📙 MOBI (.mobi)",
            getString(R.string.format_img_option)
        )
        val formatValues = listOf(
            null,
            BookFormat.CBZ,
            BookFormat.CBR,
            BookFormat.PDF,
            BookFormat.EPUB,
            BookFormat.MOBI,
            BookFormat.IMG
        )
        SentryDialog.showOptions(
            context = this,
            title = getString(R.string.dialog_format_title),
            options = formats,
            icon = "📁",
            message = getString(R.string.dialog_format_msg)
        ) { index ->
            selectedFormatFilter = formatValues.getOrNull(index)
            updateFormatFilterButtonUi()
            applyCurrentFilters()
        }
    }

    private fun updateFormatFilterButtonUi() {
        val label = if (selectedFormatFilter == null) {
            getString(R.string.format_all_btn)
        } else {
            getString(R.string.format_specific_btn, selectedFormatFilter?.displayName ?: "")
        }
        val color = if (selectedFormatFilter == null) {
            Color.parseColor("#94A3B8")
        } else {
            ContextCompat.getColor(this, R.color.cyan_accent)
        }
        binding.btnFormatFilter.text = label
        binding.btnFormatFilter.setTextColor(color)
        binding.stickyBtnFormatFilter.text = label
        binding.stickyBtnFormatFilter.setTextColor(color)
    }

    private fun loadLibrary(silent: Boolean = false) {
        if (isLibraryLoading) return
        isLibraryLoading = true

        val shouldShowSpinner = !silent && allBooks.isEmpty()
        if (shouldShowSpinner) {
            binding.loadingIndicator.visibility = View.VISIBLE
        }

        lifecycleScope.launch {
            try {
                if (silent && allBooks.isNotEmpty()) {
                    // Fast path on resume: refresh metadata and detect newly scanned/removed books
                    val updatedList = withContext(Dispatchers.IO) {
                        val saved = repository.loadSavedMetadata()
                        val existingIds = allBooks.map { it.id }.toSet()
                        val hasCountOrIdChange = saved.size != allBooks.size || saved.any { !existingIds.contains(it.id) }
                        if (hasCountOrIdChange) {
                            repository.getLibraryBooks()
                        } else {
                            val map = saved.associateBy { it.id }
                            for (b in allBooks) {
                                map[b.id]?.let {
                                    b.currentPage = it.currentPage
                                    b.totalPages = it.totalPages
                                    b.isFinished = it.isFinished
                                    b.lastReadTime = it.lastReadTime
                                    b.isFavorite = it.isFavorite
                                    b.favoriteReadingState = it.favoriteReadingState
                                }
                            }
                            null
                        }
                    }
                    if (updatedList != null) {
                        allBooks = updatedList
                        startBackgroundCoverExtraction()
                    }
                    buildSeriesAndFoldersCache()
                } else {
                    allBooks = repository.getLibraryBooks()
                    buildSeriesAndFoldersCache()
                }
            } finally {
                binding.loadingIndicator.visibility = View.GONE
                isLibraryLoading = false
            }

            applyCurrentFilters()
            updateContinueReadingBanner()
            refreshRemoteLibraryAsync(showResultToast = false)
            val openSeriesName = intent.getStringExtra("extra_open_series")
            if (openSeriesName != null) {
                intent.removeExtra("extra_open_series")
                val target = allSeries.firstOrNull { it.title.contains(openSeriesName, ignoreCase = true) }
                if (target != null) {
                    openSeriesDetail(target)
                }
            }
            val showInfoSeriesName = intent.getStringExtra("extra_show_info")
            if (showInfoSeriesName != null) {
                intent.removeExtra("extra_show_info")
                val target = allSeries.firstOrNull { it.title.contains(showInfoSeriesName, ignoreCase = true) }
                if (target != null) {
                    showSeriesInfoDialog(target)
                }
            }
            if (!silent) {
                startBackgroundCoverExtraction()
                // Fast background check of Download/manga so newly copied folders and files appear automatically
                launch(Dispatchers.IO) {
                    try {
                        val rootDir = Environment.getExternalStorageDirectory()
                        val mangaDir = File(rootDir, "Download/manga")
                        if (mangaDir.exists() && mangaDir.isDirectory) {
                            val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
                            val lastMtime = prefs.getLong("pref_last_manga_mtime", 0L)
                            val currentMtime = mangaDir.lastModified()
                            val currentCount = mangaDir.listFiles()?.size ?: 0
                            val lastCount = prefs.getInt("pref_last_manga_count", -1)
                            if (currentMtime != lastMtime || currentCount != lastCount) {
                                val prevSize = allBooks.size
                                val updated = repository.scanDirectory(mangaDir)
                                prefs.edit()
                                    .putLong("pref_last_manga_mtime", currentMtime)
                                    .putInt("pref_last_manga_count", currentCount)
                                    .apply()
                                if (updated.size != prevSize) {
                                    withContext(Dispatchers.Main) {
                                        allBooks = updated
                                        buildSeriesAndFoldersCache()
                                        applyCurrentFilters()
                                        updateContinueReadingBanner()
                                        startBackgroundCoverExtraction()
                                    }
                                }
                            }
                        }
                    } catch (t: Throwable) {
                        t.printStackTrace()
                    }
                }
            }
        }
    }

    private suspend fun buildSeriesAndFoldersCache() = withContext(Dispatchers.IO) {
        android.util.Log.d("SENTRYdroid", "buildSeriesAndFoldersCache started with allBooks count = ${allBooks.size}")
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        val allowSubfolders = prefs.getBoolean("pref_cbz_subfolder_chapters", true)

        val genericNames = setOf(
            "download", "downloads", "manga", "mangas", "comics", "books", "hq", "livros",
            "storage", "emulated", "0", "sdcard", ""
        )

        val groups = allBooks.groupBy { File(it.filePath).parentFile?.absolutePath ?: "" }
        val seriesList = mutableListOf<ComicSeries>()
        val savedDiskList = repository.loadSavedMetadata()
        val savedMetadataMap = (allBooks + savedDiskList).associateBy { it.id }

        for ((folderPath, books) in groups) {
            val folderName = File(folderPath).name.ifEmpty { "Biblioteca" }
            val isGeneric = genericNames.contains(folderName.lowercase())
            val expandedBooks = mutableListOf<ComicBook>()
            val subfolderBooks = books.filter { it.subfolder != null }
            val physicalBooks = books.filter { it.subfolder == null }.distinctBy { it.filePath }
            val expandedFilePaths = mutableSetOf<String>()

            for (book in physicalBooks) {
                if (allowSubfolders && (book.format == BookFormat.CBZ || book.format == BookFormat.CBR || book.format == BookFormat.EPUB)) {
                    val internal = try {
                        com.cover.reader.parser.BookParserFactory.getInternalChapters(book.file, book.format)
                    } catch (t: Throwable) {
                        android.util.Log.e("SENTRYdroid", "Erro ao extrair subcapítulos de ${book.filePath}", t)
                        emptyList()
                    }
                    if (internal.size > 1) {
                        expandedFilePaths.add(book.filePath)
                        val useIndividualCovers = prefs.getBoolean("pref_individual_chapter_covers", true)
                        val parentCover = if (!book.coverPath.isNullOrEmpty() && File(book.coverPath!!).exists()) {
                            book.coverPath
                        } else {
                            savedMetadataMap[book.id]?.coverPath
                        }
                        for (ch in internal) {
                            val subFolderId = ch.folderName
                            val subId = "${book.filePath}#$subFolderId"
                            val saved = savedMetadataMap[subId] ?: savedDiskList.firstOrNull { it.filePath == book.filePath && it.subfolder == subFolderId }
                            val isDone = saved?.isFinished ?: false
                            val savedPage = saved?.currentPage ?: 0
                            val initialCover = if (useIndividualCovers) {
                                saved?.coverPath
                            } else {
                                parentCover ?: saved?.coverPath
                            }
                            val subBook = ComicBook(
                                id = subId,
                                title = ch.name,
                                filePath = book.filePath,
                                format = book.format,
                                coverPath = initialCover,
                                totalPages = ch.pageCount,
                                currentPage = if (savedPage > 0) savedPage else (if (isDone) ch.pageCount else 0),
                                lastReadTime = saved?.lastReadTime ?: 0L,
                                isFinished = isDone,
                                fileSize = book.fileSize,
                                isFavorite = saved?.isFavorite ?: book.isFavorite,
                                favoriteReadingState = saved?.favoriteReadingState ?: book.favoriteReadingState,
                                startPage = 0,
                                subfolder = subFolderId
                            )
                            expandedBooks.add(subBook)
                        }
                        continue
                    }
                }
                expandedBooks.add(book)
            }

            for (sub in subfolderBooks) {
                if (!expandedFilePaths.contains(sub.filePath)) {
                    expandedBooks.add(sub)
                }
            }

            if (expandedBooks.isNotEmpty()) {
                if (isGeneric) {
                    for (singleBook in expandedBooks) {
                        val itemSeries = ComicSeries(
                            folderPath = singleBook.filePath,
                            title = singleBook.title,
                            books = mutableListOf(singleBook)
                        )
                        itemSeries.sortChapters()
                        seriesList.add(itemSeries)
                    }
                } else {
                    val series = ComicSeries(folderPath, folderName, expandedBooks)
                    series.sortChapters()
                    seriesList.add(series)
                }
            }
        }
        localSeries = seriesList
        rebuildMergedSeriesList()
        android.util.Log.d("SENTRYdroid", "Total allSeries created: ${allSeries.size} (local=${localSeries.size}, remote=${remoteSeries.size})")

        cachedFoldersList = allBooks.filter { File(it.filePath).exists() }
            .groupBy { File(it.filePath).parentFile }
            .filterKeys { it != null }
            .map { FolderItem(it.key!!, it.value.size) }
            .sortedByDescending { it.count }
        android.util.Log.d("SENTRYdroid", "Total cachedFoldersList: ${cachedFoldersList.size}")

        withContext(Dispatchers.Main) {
            binding.txtFoldersSummary.text = getString(R.string.settings_folders_summary, cachedFoldersList.size)
        }
    }

    private fun startBackgroundCoverExtraction() {
        coverExtractionJob?.cancel()
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        coverExtractionJob = lifecycleScope.launch(Dispatchers.IO) {
            var extractedAny = false
            val booksToSave = mutableListOf<ComicBook>()
            for (series in allSeries) {
                for (book in series.books) {
                    var needsUpdate = false
                    if (book.totalPages <= 0) {
                        try {
                            val p = BookParserFactory.createParser(File(book.filePath), book.format, book.subfolder)
                            p?.use {
                                val count = it.getTotalPages()
                                if (count > 0) {
                                    book.totalPages = count
                                    needsUpdate = true
                                }
                            }
                        } catch (t: Throwable) {
                            t.printStackTrace()
                        }
                    }
                    val useIndividualCovers = prefs.getBoolean("pref_individual_chapter_covers", true)
                    val targetSubfolder = if (useIndividualCovers) book.subfolder else null
                    val targetId = if (useIndividualCovers) {
                        book.id
                    } else {
                        book.filePath.replace(Regex("[^a-zA-Z0-9_-]"), "_")
                    }

                    val isMissingCover = book.coverPath == null || !File(book.coverPath!!).exists()
                    val isWrongCoverType = if (!useIndividualCovers && book.subfolder != null) {
                        book.coverPath?.contains(book.subfolder!!.replace(Regex("[^a-zA-Z0-9_-]"), "_")) == true
                    } else false

                    if (isMissingCover || isWrongCoverType) {
                        try {
                            val coverPath = repository.extractAndCacheCover(File(book.filePath), book.format, targetId, targetSubfolder)
                            if (coverPath != null) {
                                book.coverPath = coverPath
                                extractedAny = true
                                needsUpdate = true
                            }
                        } catch (t: Throwable) {
                            t.printStackTrace()
                        }
                    }
                    if (needsUpdate) {
                        booksToSave.add(book)
                    }
                }
            }
            if (booksToSave.isNotEmpty()) {
                repository.batchUpdateBooks(booksToSave)
            }
            // Update UI only once after batch extraction finishes to prevent UI stutter!
            if (extractedAny) {
                withContext(Dispatchers.Main) {
                    comicAdapter.notifyDataSetChanged()
                    updateContinueReadingBanner()
                }
            }
        }
    }

    private fun applyCurrentFilters() {
        android.util.Log.d("SENTRYdroid", "applyCurrentFilters: activeTab = $activeTab, selectedFolderFilter = ${selectedFolderFilter?.absolutePath}, allSeries count = ${allSeries.size}")
        val showHidden = AppPrefs.isShowHiddenContent(this)
        val hiddenIds = if (showHidden) emptySet() else AppPrefs.getHiddenSeriesIds(this)
        var filteredSeries = if (hiddenIds.isEmpty()) allSeries else allSeries.filter { !hiddenIds.contains(it.folderPath) }

        if (activeTab == CurrentTab.HISTORY) {
            filteredSeries = filteredSeries.filter { it.hasReadHistory }
                .sortedByDescending { it.latestReadTime }
            binding.txtItemCount.text = getString(R.string.history_count, filteredSeries.size)
        } else {
            // Folder filter (supports root folder and all recursive subfolders)
            if (selectedFolderFilter != null) {
                val filterPath = selectedFolderFilter!!.absolutePath
                filteredSeries = filteredSeries.filter {
                    it.folderPath == filterPath ||
                            it.folderPath.startsWith("$filterPath/") ||
                            File(it.folderPath).parentFile?.absolutePath == filterPath
                }
                binding.bannerActiveFolder.visibility = View.VISIBLE
                binding.txtActiveFolder.text = getString(R.string.filtering_by_folder, selectedFolderFilter!!.name)
            } else {
                binding.bannerActiveFolder.visibility = View.GONE
            }

            // Reading status filter
            filteredSeries = when (currentFilter) {
                FilterType.ALL -> filteredSeries
                FilterType.READING -> filteredSeries.filter {
                    it.favoriteReadingState == "READING" || it.hasInProgress || it.progressPercentage in 1..99
                }
                FilterType.PLAN -> filteredSeries.filter {
                    it.favoriteReadingState == "PLAN" && !it.hasInProgress && !it.isAllFinished
                }
                FilterType.COMPLETED -> filteredSeries.filter {
                    it.favoriteReadingState == "COMPLETED" || it.isAllFinished
                }
                FilterType.FAVORITE -> filteredSeries.filter { it.isFavorite }
            }

            // Format filter (CBZ, CBR, PDF, EPUB, IMG)
            if (selectedFormatFilter != null) {
                filteredSeries = filteredSeries.filter { it.format == selectedFormatFilter }
            }

            // Sort order based on active filter pill
            val byDate = isSortByDateForCurrentFilter()
            filteredSeries = if (byDate) {
                filteredSeries.sortedByDescending { it.latestReadTime }
            } else {
                filteredSeries.sortedBy { it.title }
            }

            val filterLabel = when (currentFilter) {
                FilterType.FAVORITE -> getString(R.string.tag_fav)
                FilterType.READING -> getString(R.string.tag_reading)
                FilterType.PLAN -> getString(R.string.tag_plan)
                FilterType.COMPLETED -> getString(R.string.tag_completed)
                FilterType.ALL -> ""
            }
            val formatLabel = if (selectedFormatFilter != null) " • ${selectedFormatFilter?.displayName}" else ""
            val lanSuffix = if (remoteSeries.isNotEmpty()) " • LAN" else ""
            val totalFilesDisplay = allBooks.size + remoteFilesCount
            binding.txtItemCount.text = getString(R.string.shelf_count, totalFilesDisplay, filteredSeries.size, "$filterLabel$formatLabel$lanSuffix")
        }

        // Search query filter
        if (searchQuery.isNotEmpty()) {
            filteredSeries = filteredSeries.filter {
                it.title.contains(searchQuery, ignoreCase = true) ||
                        it.books.any { b -> b.title.contains(searchQuery, ignoreCase = true) }
            }
        }

        comicAdapter.updateData(filteredSeries)

        if (filteredSeries.isEmpty()) {
            binding.viewEmpty.visibility = View.VISIBLE
            binding.rvBooks.visibility = View.GONE
        } else {
            binding.viewEmpty.visibility = View.GONE
            binding.rvBooks.visibility = View.VISIBLE
        }
    }

    private fun toggleFavorite(series: ComicSeries) {
        lifecycleScope.launch {
            val isFav = if (series.isRemote) {
                val target = !series.isFavorite
                series.books.forEach { it.isFavorite = target }
                series.remoteSeriesId?.let { SentryWebClient.patchSeries(this@MainActivity, it, isFavorite = target) }
                target
            } else {
                repository.toggleSeriesFavorite(series)
            }
            val msg = if (isFav) getString(R.string.toast_fav_added, series.title) else getString(R.string.toast_fav_removed, series.title)
            Toast.makeText(this@MainActivity, msg, Toast.LENGTH_SHORT).show()
            applyCurrentFilters()
        }
    }

    private fun updateContinueReadingBanner() {
        if (activeTab != CurrentTab.SHELF) {
            binding.headerContinueReading.visibility = View.GONE
            binding.vpContinueReading.visibility = View.GONE
            stopCarouselAutoScroll()
            return
        }

        // Exatamente 1 capítulo por obra (máximo 4 obras distintas no carrossel)
        val showHidden = AppPrefs.isShowHiddenContent(this)
        val hiddenIds = if (showHidden) emptySet() else AppPrefs.getHiddenSeriesIds(this)
        val candidatePerSeries = mutableListOf<ComicBook>()

        for (series in localSeries) {
            if (series.books.isEmpty() || series.isAllFinished) continue
            if (hiddenIds.contains(series.folderPath)) continue

            // 1. Prioriza o capítulo da obra que está atualmente em andamento (pág > 0)
            val currentInProgress = series.books
                .filter { File(it.filePath).exists() && !it.isFinishedComputed && it.currentPage > 0 }
                .maxByOrNull { it.lastReadTime }

            if (currentInProgress != null) {
                candidatePerSeries.add(currentInProgress)
            } else if (series.totalReadCount > 0 || series.latestReadTime > 0) {
                // 2. Se o último lido foi finalizado, sugere o próximo capítulo não lido da série
                val nextChapter = series.books.firstOrNull { File(it.filePath).exists() && !it.isFinishedComputed }
                if (nextChapter != null) {
                    if (nextChapter.lastReadTime == 0L) {
                        nextChapter.lastReadTime = series.latestReadTime
                    }
                    candidatePerSeries.add(nextChapter)
                }
            }
        }

        // Inclui obras em andamento vindas do servidor SENTRYweb (LAN)
        candidatePerSeries.addAll(
            if (hiddenIds.isEmpty()) remoteInProgressBooks
            else remoteInProgressBooks.filter { b ->
                val remoteKey = b.remoteSeriesId?.let { "sentryweb://$it" }
                remoteKey == null || !hiddenIds.contains(remoteKey)
            }
        )

        val inProgressBooks = candidatePerSeries
            .filter { it.isRemote || File(it.filePath).exists() }
            .distinctBy { if (it.isRemote) (it.remoteSeriesId ?: it.filePath) else (File(it.filePath).parentFile?.absolutePath ?: it.filePath) }
            .sortedByDescending { it.lastReadTime }
            .take(4)

        if (inProgressBooks.isNotEmpty()) {
            binding.headerContinueReading.visibility = View.VISIBLE
            binding.vpContinueReading.visibility = View.VISIBLE
            continueReadingAdapter.updateData(inProgressBooks)
            val total = inProgressBooks.size
            val currentPos = binding.vpContinueReading.currentItem.coerceIn(0, total - 1)
            binding.txtContinueReadingCounter.text = if (total > 1) getString(R.string.carousel_counter, currentPos + 1, total) else ""
            startCarouselAutoScroll()
        } else {
            binding.headerContinueReading.visibility = View.GONE
            binding.vpContinueReading.visibility = View.GONE
            stopCarouselAutoScroll()
        }
    }

    private fun handleSelectedFolder(treeUri: Uri) {
        android.util.Log.d("SENTRYdroid", "handleSelectedFolder called with treeUri: $treeUri")
        try {
            contentResolver.takePersistableUriPermission(
                treeUri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION
            )
        } catch (e: Exception) {
            android.util.Log.e("SENTRYdroid", "Failed takePersistableUriPermission", e)
        }

        selectedFolderFilter = null

        Toast.makeText(this, getString(R.string.toast_scan_selected), Toast.LENGTH_SHORT).show()
        binding.loadingIndicator.visibility = View.VISIBLE

        lifecycleScope.launch(Dispatchers.IO) {
            val resolvedPath = repository.resolveTreeUriToPath(treeUri)
            android.util.Log.d("SENTRYdroid", "resolvedPath = $resolvedPath")

            var scannedDirFile: File? = null
            if (resolvedPath != null && File(resolvedPath).exists()) {
                scannedDirFile = File(resolvedPath)
            } else {
                val doc = DocumentFile.fromTreeUri(this@MainActivity, treeUri)
                android.util.Log.d("SENTRYdroid", "DocumentFile doc = ${doc?.name}, isDir = ${doc?.isDirectory}")
                if (doc != null && doc.name != null) {
                    val downloadFallback = File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), doc.name!!)
                    val rootFallback = File(Environment.getExternalStorageDirectory(), doc.name!!)
                    if (downloadFallback.exists()) {
                        scannedDirFile = downloadFallback
                    } else if (rootFallback.exists()) {
                        scannedDirFile = rootFallback
                    }
                }
            }

            android.util.Log.d("SENTRYdroid", "Final scannedDirFile: ${scannedDirFile?.absolutePath}")

            if (scannedDirFile != null && scannedDirFile.exists()) {
                val books = repository.scanDirectory(scannedDirFile)
                android.util.Log.d("SENTRYdroid", "scanDirectory returned ${books.size} books")
            } else {
                android.util.Log.e("SENTRYdroid", "Could not resolve selected folder path for URI: $treeUri")
                withContext(Dispatchers.Main) {
                    Toast.makeText(this@MainActivity, getString(R.string.toast_folder_access_err), Toast.LENGTH_SHORT).show()
                }
            }

            withContext(Dispatchers.Main) {
                allBooks = repository.getLibraryBooks()
                buildSeriesAndFoldersCache()
                applyCurrentFilters()
                switchTab(CurrentTab.SHELF)
                Toast.makeText(this@MainActivity, getString(R.string.toast_scan_done, allBooks.size), Toast.LENGTH_SHORT).show()
            }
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

    private fun openReader(book: ComicBook) {
        val parentDir = File(book.filePath).parentFile?.absolutePath
        val matchedSeries = allSeries.find { it.folderPath == parentDir }
        val intent = Intent(this, ReaderActivity::class.java).apply {
            putExtra(ReaderActivity.EXTRA_BOOK, book)
            if (matchedSeries != null) {
                putExtra(ReaderActivity.EXTRA_SERIES, matchedSeries)
            }
        }
        startActivity(intent)
    }

    private fun openSeriesDetail(series: ComicSeries) {
        if (series.books.isEmpty()) {
            Toast.makeText(this, getString(R.string.toast_no_valid_files), Toast.LENGTH_SHORT).show()
            return
        }
        val intent = Intent(this, SeriesDetailActivity::class.java).apply {
            putExtra(SeriesDetailActivity.EXTRA_SERIES, series)
        }
        startActivity(intent)
    }

    private fun showSeriesInfoDialog(series: ComicSeries) {
        if (series.books.isEmpty()) {
            Toast.makeText(this, getString(R.string.toast_no_valid_files), Toast.LENGTH_SHORT).show()
            return
        }
        val prefs = getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        val metadataService = MetadataService(this)

        val dialogView = layoutInflater.inflate(R.layout.dialog_series_info, null)
        val dialog = AlertDialog.Builder(this)
            .setView(dialogView)
            .create()

        dialog.window?.setBackgroundDrawableResource(android.R.color.transparent)

        val imgCover = dialogView.findViewById<ImageView>(R.id.imgInfoCover)
        val txtBadgeFormat = dialogView.findViewById<TextView>(R.id.txtInfoBadgeFormat)
        val txtTitle = dialogView.findViewById<TextView>(R.id.txtInfoTitle)
        val txtAuthorYear = dialogView.findViewById<TextView>(R.id.txtInfoAuthorYear)
        val txtStatus = dialogView.findViewById<TextView>(R.id.txtInfoStatus)
        val txtReadingBadge = dialogView.findViewById<TextView>(R.id.txtInfoReadingBadge)
        val btnQuickPlan = dialogView.findViewById<TextView>(R.id.btnQuickPlan)
        val btnQuickReading = dialogView.findViewById<TextView>(R.id.btnQuickReading)
        val btnQuickCompleted = dialogView.findViewById<TextView>(R.id.btnQuickCompleted)
        val btnQuickFav = dialogView.findViewById<TextView>(R.id.btnQuickFav)
        val txtGenres = dialogView.findViewById<TextView>(R.id.txtInfoGenres)
        val txtSynopsis = dialogView.findViewById<TextView>(R.id.txtInfoSynopsis)
        val txtDiskSize = dialogView.findViewById<TextView>(R.id.txtInfoDiskSize)
        val txtTotalPages = dialogView.findViewById<TextView>(R.id.txtInfoTotalPages)
        val txtChapters = dialogView.findViewById<TextView>(R.id.txtInfoChapters)
        val txtLastRead = dialogView.findViewById<TextView>(R.id.txtInfoLastRead)
        val txtFolderPath = dialogView.findViewById<TextView>(R.id.txtInfoFolderPath)
        val btnRead = dialogView.findViewById<Button>(R.id.btnInfoRead)
        val btnRescan = dialogView.findViewById<Button>(R.id.btnInfoRescan)
        val btnHide = dialogView.findViewById<Button>(R.id.btnInfoHide)
        val btnClose = dialogView.findViewById<View>(R.id.btnInfoClose)
        val scrollSynopsis = dialogView.findViewById<androidx.core.widget.NestedScrollView>(R.id.scrollSynopsis)
        val lblGenres = dialogView.findViewById<View>(R.id.lblInfoGenres)
        val lblSynopsis = dialogView.findViewById<View>(R.id.lblInfoSynopsis)
        val dividerOnline = dialogView.findViewById<View>(R.id.dividerInfoOnline)
        val dividerStorage = dialogView.findViewById<View>(R.id.dividerInfoStorage)

        txtTitle.text = series.title
        txtTitle.isSelected = true
        txtBadgeFormat.text = series.format.displayName

        val badgeColor = when (series.format) {
            BookFormat.CBR -> ContextCompat.getColor(this, R.color.badge_cbr)
            BookFormat.CBZ -> ContextCompat.getColor(this, R.color.badge_cbz)
            BookFormat.PDF -> ContextCompat.getColor(this, R.color.badge_pdf)
            BookFormat.EPUB -> ContextCompat.getColor(this, R.color.badge_epub)
            BookFormat.MOBI -> ContextCompat.getColor(this, R.color.badge_mobi)
            BookFormat.IMG -> ContextCompat.getColor(this, R.color.badge_img)
        }
        txtBadgeFormat.setTextColor(badgeColor)

        var synopsisScrollJob: kotlinx.coroutines.Job? = null
        fun startSynopsisAutoScroll() {
            scrollSynopsis.post {
                val density = resources.displayMetrics.density
                val maxSynopsisHeight = (80 * density).toInt()
                if (txtSynopsis.height > maxSynopsisHeight) {
                    scrollSynopsis.layoutParams.height = maxSynopsisHeight
                    scrollSynopsis.requestLayout()
                    val maxScroll = (txtSynopsis.height - maxSynopsisHeight + (24 * density).toInt()).coerceAtLeast(0)
                    if (maxScroll > 0) {
                        synopsisScrollJob?.cancel()
                        synopsisScrollJob = lifecycleScope.launch {
                            val speedPxPerMs = (20f * density) / 1000f // 20 dp por segundo constante
                            val scrollDuration = (maxScroll / speedPxPerMs).toLong().coerceAtLeast(1000L)
                            while (isActive) {
                                scrollSynopsis.scrollTo(0, 0)
                                kotlinx.coroutines.delay(2500) // Pausa no topo
                                val startTime = System.currentTimeMillis()
                                while (isActive) {
                                    val elapsed = System.currentTimeMillis() - startTime
                                    val progress = (elapsed.toFloat() / scrollDuration).coerceIn(0f, 1f)
                                    val currentScroll = (progress * maxScroll).toInt()
                                    scrollSynopsis.scrollTo(0, currentScroll)
                                    if (progress >= 1f) break
                                    kotlinx.coroutines.delay(16)
                                }
                                kotlinx.coroutines.delay(3500) // Pausa no final para ler tudo
                            }
                        }
                    }
                } else {
                    scrollSynopsis.layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT
                    scrollSynopsis.requestLayout()
                }
            }
        }
        dialog.setOnDismissListener { synopsisScrollJob?.cancel() }

        val fallbackCover = CoverGenerator.generateStylishCover(series.title, series.format)
        val cover = series.coverPath
        val isHttpCover = !cover.isNullOrEmpty() && (cover.startsWith("http://") || cover.startsWith("https://"))
        if (isHttpCover) {
            imgCover.load(cover) {
                crossfade(true)
                placeholder(BitmapDrawable(resources, fallbackCover))
                error(BitmapDrawable(resources, fallbackCover))
            }
        } else if (!cover.isNullOrEmpty() && File(cover).exists()) {
            imgCover.load(File(cover)) {
                crossfade(true)
                placeholder(BitmapDrawable(resources, fallbackCover))
                error(BitmapDrawable(resources, fallbackCover))
            }
        } else {
            imgCover.setImageBitmap(fallbackCover)
        }

        if (series.isRemote) {
            txtDiskSize.text = "SENTRYweb LAN"
            txtFolderPath.text = AppPrefs.getSentryWebBaseUrl(this)
        } else {
            val physicalFiles = series.books.map { File(it.filePath) }.distinctBy { it.absolutePath }
            val totalBytes = physicalFiles.sumOf { if (it.exists()) (if (it.isDirectory) ComicBook.computeFolderSize(it) else it.length()) else 0L }
            txtDiskSize.text = Formatter.formatFileSize(this, totalBytes)
        }

        val totalPages = series.books.sumOf { it.totalPages }
        txtTotalPages.text = when {
            totalPages > 0 -> getString(R.string.info_pages_count, totalPages)
            series.isRemote -> getString(R.string.info_streaming_lan)
            else -> getString(R.string.info_calculating)
        }
        txtChapters.text = getString(R.string.info_chapters_count, series.count)
        txtFolderPath.text = if (series.isRemote) "🌐 ${AppPrefs.getSentryWebBaseUrl(this)}" else series.folderPath

        val readCount = series.totalReadCount
        val percent = series.progressPercentage
        txtReadingBadge.text = getString(R.string.info_read_badge, readCount, series.count, percent)

        fun updateDialogStatusRow() {
            val state = series.favoriteReadingState
            if (state == "PLAN") {
                btnQuickPlan.setBackgroundResource(R.drawable.bg_chip_fav_selected)
                btnQuickPlan.setTextColor(Color.parseColor("#F59E0B"))
                btnQuickPlan.setTypeface(null, android.graphics.Typeface.BOLD)
            } else {
                btnQuickPlan.setBackgroundResource(R.drawable.bg_reader_btn)
                btnQuickPlan.setTextColor(Color.parseColor("#94A3B8"))
                btnQuickPlan.setTypeface(null, android.graphics.Typeface.NORMAL)
            }
            if (state == "READING") {
                btnQuickReading.setBackgroundResource(R.drawable.bg_chip_selected)
                btnQuickReading.setTextColor(ContextCompat.getColor(this@MainActivity, R.color.cyan_accent))
                btnQuickReading.setTypeface(null, android.graphics.Typeface.BOLD)
            } else {
                btnQuickReading.setBackgroundResource(R.drawable.bg_reader_btn)
                btnQuickReading.setTextColor(Color.parseColor("#94A3B8"))
                btnQuickReading.setTypeface(null, android.graphics.Typeface.NORMAL)
            }
            if (state == "COMPLETED") {
                btnQuickCompleted.setBackgroundResource(R.drawable.bg_chip_completed_selected)
                btnQuickCompleted.setTextColor(Color.parseColor("#10B981"))
                btnQuickCompleted.setTypeface(null, android.graphics.Typeface.BOLD)
            } else {
                btnQuickCompleted.setBackgroundResource(R.drawable.bg_reader_btn)
                btnQuickCompleted.setTextColor(Color.parseColor("#94A3B8"))
                btnQuickCompleted.setTypeface(null, android.graphics.Typeface.NORMAL)
            }
            if (series.isFavorite) {
                btnQuickFav.setBackgroundResource(R.drawable.bg_chip_fav_selected)
                btnQuickFav.text = "⭐"
                btnQuickFav.setTextColor(Color.parseColor("#FBBF24"))
            } else {
                btnQuickFav.setBackgroundResource(R.drawable.bg_reader_btn)
                btnQuickFav.text = "☆"
                btnQuickFav.setTextColor(Color.parseColor("#64748B"))
            }
        }
        updateDialogStatusRow()

        btnQuickPlan.setOnClickListener {
            lifecycleScope.launch {
                if (series.isRemote) {
                    series.books.forEach { it.favoriteReadingState = "PLAN" }
                    series.remoteSeriesId?.let { SentryWebClient.patchSeries(this@MainActivity, it, readingStateDroid = "PLAN") }
                } else {
                    repository.setSeriesFavoriteState(series, "PLAN")
                }
                series.recomputeStats()
                txtReadingBadge.text = "${series.totalReadCount} de ${series.count} lidos (${series.progressPercentage}%)"
                updateDialogStatusRow()
                applyCurrentFilters()
                Toast.makeText(this@MainActivity, getString(R.string.toast_added_plan), Toast.LENGTH_SHORT).show()
            }
        }
        btnQuickReading.setOnClickListener {
            lifecycleScope.launch {
                if (series.isRemote) {
                    series.books.forEach { it.favoriteReadingState = "READING" }
                    series.remoteSeriesId?.let { SentryWebClient.patchSeries(this@MainActivity, it, readingStateDroid = "READING") }
                } else {
                    repository.setSeriesFavoriteState(series, "READING")
                }
                series.recomputeStats()
                txtReadingBadge.text = "${series.totalReadCount} de ${series.count} lidos (${series.progressPercentage}%)"
                updateDialogStatusRow()
                applyCurrentFilters()
                Toast.makeText(this@MainActivity, getString(R.string.toast_marked_reading), Toast.LENGTH_SHORT).show()
            }
        }
        btnQuickCompleted.setOnClickListener {
            lifecycleScope.launch {
                val isCurrentlyCompleted = series.isAllFinished || series.favoriteReadingState == "COMPLETED"
                if (isCurrentlyCompleted) {
                    if (series.isRemote) {
                        series.remoteCompletedChapters = 0
                        series.remoteProgressPercent = 0
                        series.books.forEach { b ->
                            b.favoriteReadingState = "PLAN"
                            b.isFinished = false
                            b.currentPage = 0
                        }
                        series.remoteSeriesId?.let { SentryWebClient.patchSeries(this@MainActivity, it, action = "unmark_all_read") }
                    } else {
                        repository.setSeriesFavoriteState(series, "PLAN")
                        for (b in series.books) {
                            b.isFinished = false
                            b.currentPage = 0
                            repository.updateProgress(b, 0, b.totalPages, false)
                        }
                    }
                    series.recomputeStats()
                    txtReadingBadge.text = "${series.totalReadCount} de ${series.count} lidos (${series.progressPercentage}%)"
                    updateDialogStatusRow()
                    applyCurrentFilters()
                    Toast.makeText(this@MainActivity, getString(R.string.toast_all_unmarked), Toast.LENGTH_SHORT).show()
                } else {
                    if (series.isRemote) {
                        series.remoteCompletedChapters = series.count
                        series.remoteProgressPercent = 100
                        series.books.forEach { b ->
                            b.favoriteReadingState = "COMPLETED"
                            b.isFinished = true
                            b.currentPage = b.totalPages
                        }
                        series.remoteSeriesId?.let { SentryWebClient.patchSeries(this@MainActivity, it, action = "mark_all_read") }
                    } else {
                        repository.setSeriesFavoriteState(series, "COMPLETED")
                        for (b in series.books) {
                            b.isFinished = true
                            val targetPage = b.totalPages
                            b.currentPage = targetPage
                            repository.updateProgress(b, targetPage, b.totalPages, true)
                        }
                    }
                    series.recomputeStats()
                    txtReadingBadge.text = "${series.totalReadCount} de ${series.count} lidos (${series.progressPercentage}%)"
                    updateDialogStatusRow()
                    applyCurrentFilters()
                    HapticManager.vibrateSeriesFinished(this@MainActivity)
                    Toast.makeText(this@MainActivity, getString(R.string.toast_all_marked_read), Toast.LENGTH_SHORT).show()
                    val newlyUnlocked = ReadingStatsManager.checkNewlyUnlockedAchievements(this@MainActivity, allBooks)
                    for (item in newlyUnlocked) {
                        AchievementPopupHelper.show(this@MainActivity, item)
                    }
                }
            }
        }
        btnQuickFav.setOnClickListener {
            lifecycleScope.launch {
                val nowFav = if (series.isRemote) {
                    val target = !series.isFavorite
                    series.books.forEach { it.isFavorite = target }
                    series.remoteSeriesId?.let { SentryWebClient.patchSeries(this@MainActivity, it, isFavorite = target) }
                    target
                } else {
                    repository.toggleSeriesFavorite(series)
                }
                val msg = if (nowFav) getString(R.string.toast_fav_added, series.title) else getString(R.string.toast_fav_removed, series.title)
                Toast.makeText(this@MainActivity, msg, Toast.LENGTH_SHORT).show()
                updateDialogStatusRow()
                applyCurrentFilters()
            }
        }

        val lastReadBook = series.books.filter { it.lastReadTime > 0 }.maxByOrNull { it.lastReadTime }
        if (lastReadBook != null) {
            val pageInfo = if (lastReadBook.totalPages > 0) "${lastReadBook.currentPage}/${lastReadBook.totalPages}" else "${lastReadBook.currentPage}"
            txtLastRead.text = getString(R.string.info_last_read_page, lastReadBook.title, pageInfo)
        } else {
            txtLastRead.text = getString(R.string.info_not_started)
        }

        val onlineEnabled = prefs.getBoolean("pref_online_synopsis", true)
        if (!onlineEnabled) {
            txtAuthorYear.text = getString(R.string.info_local_file_info)
            txtStatus.visibility = View.GONE
            lblGenres?.visibility = View.GONE
            txtGenres.visibility = View.GONE
            lblSynopsis?.visibility = View.GONE
            scrollSynopsis.visibility = View.GONE
            dividerOnline?.visibility = View.GONE
            dividerStorage?.visibility = View.GONE
            btnRescan.visibility = View.GONE
        } else {
            txtAuthorYear.text = getString(R.string.info_querying_online)
            txtStatus.visibility = View.GONE
            txtGenres.text = getString(R.string.info_loading_genres)
            txtSynopsis.text = getString(R.string.detail_fetching_synopsis)

            lifecycleScope.launch {
                try {
                    val meta = metadataService.getMetadata(series.title)
                    if (meta != null) {
                        val authorText = if (!meta.author.isNullOrBlank()) "✍️ ${meta.author}" else ""
                        val yearText = if (!meta.year.isNullOrBlank()) "📅 ${meta.year}" else ""
                        val authorYear = listOf(authorText, yearText).filter { it.isNotBlank() }.joinToString(" • ")
                        txtAuthorYear.text = authorYear.ifEmpty { getString(R.string.info_online_available) }

                        if (!meta.status.isNullOrBlank()) {
                            txtStatus.text = meta.status
                            txtStatus.visibility = View.VISIBLE
                        } else {
                            txtStatus.visibility = View.GONE
                        }

                        if (meta.genres.isNotEmpty()) {
                            txtGenres.text = meta.genres.joinToString(" • ")
                            txtGenres.isSelected = true
                        } else {
                            txtGenres.text = getString(R.string.info_not_informed)
                        }

                        if (meta.synopsis.isNotBlank()) {
                            txtSynopsis.text = meta.synopsis
                            startSynopsisAutoScroll()
                        } else {
                            txtSynopsis.text = getString(R.string.info_synopsis_unavailable)
                        }
                    } else {
                        txtAuthorYear.text = getString(R.string.info_author_unknown)
                        txtStatus.visibility = View.GONE
                        txtGenres.text = getString(R.string.info_genres_unknown)
                        txtSynopsis.text = getString(R.string.info_synopsis_not_found)
                    }
                } catch (t: Throwable) {
                    txtAuthorYear.text = getString(R.string.info_local_file_info)
                    txtStatus.visibility = View.GONE
                    txtGenres.text = "-"
                    txtSynopsis.text = getString(R.string.info_no_connection_synopsis)
                }
            }
        }

        val nextUnreadBook = series.books.firstOrNull { !it.isFinished }
        val target = if (lastReadBook != null && !lastReadBook.isFinished) {
            lastReadBook
        } else {
            nextUnreadBook ?: lastReadBook ?: series.books.firstOrNull()
        }

        btnRead.text = when {
            lastReadBook != null && !lastReadBook.isFinished -> {
                val pageText = if (lastReadBook.totalPages > 0) " (${lastReadBook.currentPage}/${lastReadBook.totalPages})" else ""
                getString(R.string.info_btn_continue, "${lastReadBook.title}$pageText")
            }
            nextUnreadBook != null -> getString(R.string.info_btn_continue, nextUnreadBook.title)
            lastReadBook != null -> getString(R.string.info_btn_reread, lastReadBook.title)
            else -> getString(R.string.info_btn_read_now)
        }
        btnRead.setOnClickListener {
            dialog.dismiss()
            if (target != null) {
                val seriesIntent = Intent(this@MainActivity, SeriesDetailActivity::class.java).apply {
                    putExtra(SeriesDetailActivity.EXTRA_SERIES, series)
                }
                val readerIntent = Intent(this@MainActivity, ReaderActivity::class.java).apply {
                    putExtra(ReaderActivity.EXTRA_BOOK, target)
                    putExtra(ReaderActivity.EXTRA_SERIES, series)
                }
                startActivities(arrayOf(seriesIntent, readerIntent))
            } else {
                Toast.makeText(this@MainActivity, getString(R.string.toast_no_chapters_avail), Toast.LENGTH_SHORT).show()
            }
        }

        btnRescan.setOnClickListener {
            dialog.dismiss()
            Toast.makeText(this@MainActivity, getString(R.string.toast_rescanning_series, series.title), Toast.LENGTH_SHORT).show()
            lifecycleScope.launch {
                val folderFile = File(series.folderPath)
                if (folderFile.exists()) {
                    repository.scanDirectory(folderFile)
                    allBooks = repository.getLibraryBooks()
                    buildSeriesAndFoldersCache()
                    applyCurrentFilters()
                    metadataService.getMetadata(series.title, forceRefresh = true)
                    Toast.makeText(this@MainActivity, getString(R.string.toast_series_updated), Toast.LENGTH_SHORT).show()
                }
            }
        }

        fun updateHideButtonUi() {
            val isHidden = AppPrefs.isSeriesHidden(this@MainActivity, series.folderPath)
            btnHide.text = if (isHidden) getString(R.string.info_btn_show) else getString(R.string.info_btn_hide)
            btnHide.setTextColor(
                if (isHidden) ContextCompat.getColor(this@MainActivity, R.color.cyan_accent)
                else ContextCompat.getColor(this@MainActivity, R.color.text_primary)
            )
        }
        updateHideButtonUi()
        btnHide.setOnClickListener {
            val nowHidden = AppPrefs.toggleSeriesHidden(this@MainActivity, series.folderPath)
            updateHiddenContentUi()
            applyCurrentFilters()
            updateContinueReadingBanner()
            if (nowHidden) {
                Toast.makeText(this@MainActivity, getString(R.string.toast_series_hidden, series.title), Toast.LENGTH_SHORT).show()
                if (!AppPrefs.isShowHiddenContent(this@MainActivity)) {
                    dialog.dismiss()
                } else {
                    updateHideButtonUi()
                }
            } else {
                Toast.makeText(this@MainActivity, getString(R.string.toast_series_visible, series.title), Toast.LENGTH_SHORT).show()
                updateHideButtonUi()
            }
        }

        btnClose.setOnClickListener { dialog.dismiss() }

        dialog.show()
    }
}
