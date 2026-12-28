package com.cover.reader.ui

import android.app.AlertDialog
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Bundle
import android.view.Gravity
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import coil.load
import com.cover.reader.R
import com.cover.reader.data.AchievementItem
import com.cover.reader.data.AvatarManager
import com.cover.reader.data.BookRepository
import com.cover.reader.data.ReadingStatsData
import com.cover.reader.data.ReadingStatsManager
import com.cover.reader.databinding.ActivityReadingStatsBinding
import com.cover.reader.databinding.ItemFavoriteManageBinding
import com.cover.reader.model.ComicBook
import com.cover.reader.model.ComicSeries
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

class StatsActivity : AppCompatActivity() {

    private lateinit var binding: ActivityReadingStatsBinding
    private lateinit var repository: BookRepository

    private var allLibraryBooks: List<ComicBook> = emptyList()
    private var favoriteSeriesList: List<ComicSeries> = emptyList()
    private var currentFavFilter: FavFilter = FavFilter.ALL

    private lateinit var favoritesAdapter: FavoritesAdapter

    enum class FavFilter {
        ALL, READING, PLAN, COMPLETED
    }

    private val imagePickerLauncher = registerForActivityResult(ActivityResultContracts.GetContent()) { uri: Uri? ->
        if (uri != null) {
            lifecycleScope.launch(Dispatchers.IO) {
                val ok = AvatarManager.saveAvatarFromUri(this@StatsActivity, uri)
                withContext(Dispatchers.Main) {
                    if (ok) {
                        updateAvatarUi()
                        Toast.makeText(this@StatsActivity, getString(R.string.avatar_updated), Toast.LENGTH_SHORT).show()
                    } else {
                        Toast.makeText(this@StatsActivity, getString(R.string.avatar_error), Toast.LENGTH_SHORT).show()
                    }
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivityReadingStatsBinding.inflate(layoutInflater)
        setContentView(binding.root)

        repository = BookRepository(this)

        binding.btnBack.setOnClickListener {
            finish()
        }

        binding.btnResetStats.setOnClickListener {
            showResetConfirmationDialog()
        }

        binding.btnChangeAvatar.setOnClickListener {
            onAvatarClick()
        }

        setupTabs()
        setupFavoritesRecycler()
        setupFavoritesFilterButtons()

        updateAvatarUi()
        loadAndDisplayStats()

        if (intent.getStringExtra("extra_tab") == "favorites") {
            switchTab(isStats = false)
        }
    }

    private fun setupTabs() {
        binding.tabBtnStats.setOnClickListener {
            switchTab(isStats = true)
        }

        binding.tabBtnFavs.setOnClickListener {
            switchTab(isStats = false)
        }
    }

    private fun switchTab(isStats: Boolean) {
        if (isStats) {
            binding.containerStatsTab.visibility = View.VISIBLE
            binding.containerFavsTab.visibility = View.GONE

            binding.tabBtnStats.setBackgroundResource(R.drawable.bg_subtab_active)
            binding.tabBtnStats.setTextColor(Color.BLACK)

            binding.tabBtnFavs.setBackgroundColor(Color.TRANSPARENT)
            binding.tabBtnFavs.setTextColor(Color.parseColor("#94A3B8"))
        } else {
            binding.containerStatsTab.visibility = View.GONE
            binding.containerFavsTab.visibility = View.VISIBLE

            binding.tabBtnFavs.setBackgroundResource(R.drawable.bg_subtab_active)
            binding.tabBtnFavs.setTextColor(Color.BLACK)

            binding.tabBtnStats.setBackgroundColor(Color.TRANSPARENT)
            binding.tabBtnStats.setTextColor(Color.parseColor("#94A3B8"))

            loadAndDisplayFavorites()
        }
    }

    private fun setupFavoritesRecycler() {
        favoritesAdapter = FavoritesAdapter(
            onOpenReader = { series ->
                openReaderForSeries(series)
            },
            onChangeStatus = { series ->
                showChangeStatusDialog(series)
            },
            onToggleFavorite = { series ->
                lifecycleScope.launch {
                    repository.toggleSeriesFavorite(series)
                    loadAndDisplayFavorites()
                    Toast.makeText(this@StatsActivity, getString(R.string.fav_updated), Toast.LENGTH_SHORT).show()
                }
            }
        )

        binding.rvFavorites.layoutManager = LinearLayoutManager(this)
        binding.rvFavorites.adapter = favoritesAdapter
    }

    private fun setupFavoritesFilterButtons() {
        binding.filterFavAll.setOnClickListener { selectFavFilter(FavFilter.ALL) }
        binding.filterFavReading.setOnClickListener { selectFavFilter(FavFilter.READING) }
        binding.filterFavPlan.setOnClickListener { selectFavFilter(FavFilter.PLAN) }
        binding.filterFavCompleted.setOnClickListener { selectFavFilter(FavFilter.COMPLETED) }
    }

    private fun selectFavFilter(filter: FavFilter) {
        currentFavFilter = filter
        val buttons = listOf(
            binding.filterFavAll,
            binding.filterFavReading,
            binding.filterFavPlan,
            binding.filterFavCompleted
        )

        val selectedIdx = when (filter) {
            FavFilter.ALL -> 0
            FavFilter.READING -> 1
            FavFilter.PLAN -> 2
            FavFilter.COMPLETED -> 3
        }

        buttons.forEachIndexed { index, tv ->
            if (index == selectedIdx) {
                tv.setBackgroundResource(R.drawable.bg_pill_filter_active)
                tv.setTextColor(Color.BLACK)
            } else {
                tv.setBackgroundResource(R.drawable.bg_pill_filter_inactive)
                tv.setTextColor(Color.parseColor("#94A3B8"))
            }
        }

        applyFavoritesFilter()
    }

    private fun loadAndDisplayFavorites() {
        lifecycleScope.launch {
            allLibraryBooks = repository.getLibraryBooks()
            favoriteSeriesList = buildFavoriteSeries(allLibraryBooks)
            updateFavoritesSummary()
            applyFavoritesFilter()
        }
    }

    private fun buildFavoriteSeries(books: List<ComicBook>): List<ComicSeries> {
        val genericNames = setOf(
            "download", "downloads", "manga", "mangas", "comics", "books", "hq", "livros",
            "storage", "emulated", "0", "sdcard", ""
        )
        val favBooks = books.filter { it.isFavorite }
        val groups = favBooks.groupBy { File(it.filePath).parentFile?.absolutePath ?: "" }
        val result = mutableListOf<ComicSeries>()

        for ((folderPath, bList) in groups) {
            val folderName = File(folderPath).name.ifEmpty { "Biblioteca" }
            if (genericNames.contains(folderName.lowercase())) {
                val byFile = bList.groupBy { it.filePath }
                for ((fPath, fileBooks) in byFile) {
                    val rawTitle = fileBooks.firstOrNull()?.title ?: File(fPath).nameWithoutExtension
                    val s = ComicSeries(fPath, rawTitle, fileBooks.toMutableList())
                    s.recomputeStats()
                    result.add(s)
                }
            } else {
                val s = ComicSeries(folderPath, folderName, bList.toMutableList())
                s.recomputeStats()
                result.add(s)
            }
        }
        val showHidden = com.cover.reader.data.AppPrefs.isShowHiddenContent(this)
        val hiddenIds = if (showHidden) emptySet() else com.cover.reader.data.AppPrefs.getHiddenSeriesIds(this)
        val visibleResult = if (hiddenIds.isEmpty()) result else result.filter { !hiddenIds.contains(it.folderPath) }
        return visibleResult.sortedByDescending { it.latestReadTime }
    }

    private fun updateFavoritesSummary() {
        val count = favoriteSeriesList.size
        binding.txtFavsSummaryCount.text = getString(R.string.fav_marked_count, count)

        val stats = ReadingStatsManager.getStats(this@StatsActivity)
        val totalFavPagesRead = favoriteSeriesList.flatMap { it.books }.sumOf { b ->
            if (b.isFinished) b.totalPages.coerceAtLeast(0) else b.currentPage.coerceAtLeast(0)
        }

        val favTimeMs = if (stats.totalPagesRead > 0 && stats.totalReadingTimeMs > 0) {
            val ratio = totalFavPagesRead.toDouble() / stats.totalPagesRead.toDouble()
            (stats.totalReadingTimeMs * ratio.coerceAtMost(1.0)).toLong()
        } else {
            val secPerPage = if (stats.secondsPerPage in 10..300) stats.secondsPerPage else 45
            totalFavPagesRead * secPerPage * 1000L
        }

        val hours = (favTimeMs / (1000 * 60 * 60)).coerceAtLeast(0)
        val mins = ((favTimeMs / (1000 * 60)) % 60).coerceAtLeast(0)
        binding.txtFavsSummaryTime.text = "${hours}h ${mins}m"

        val avgProgress = if (count > 0) {
            favoriteSeriesList.sumOf { it.progressPercentage } / count
        } else {
            0
        }
        binding.pbFavsSummary.progress = avgProgress
    }

    private fun applyFavoritesFilter() {
        val filtered = when (currentFavFilter) {
            FavFilter.ALL -> favoriteSeriesList
            FavFilter.READING -> favoriteSeriesList.filter { it.favoriteReadingState == "READING" }
            FavFilter.PLAN -> favoriteSeriesList.filter { it.favoriteReadingState == "PLAN" }
            FavFilter.COMPLETED -> favoriteSeriesList.filter { it.favoriteReadingState == "COMPLETED" }
        }

        favoritesAdapter.submitList(filtered)
        if (filtered.isEmpty()) {
            binding.viewEmptyFavs.visibility = View.VISIBLE
            binding.rvFavorites.visibility = View.GONE
        } else {
            binding.viewEmptyFavs.visibility = View.GONE
            binding.rvFavorites.visibility = View.VISIBLE
        }
    }

    private fun showChangeStatusDialog(series: ComicSeries) {
        val options = listOf(
            getString(R.string.pill_reading),
            getString(R.string.pill_plan),
            getString(R.string.btn_quick_completed)
        )
        val codes = listOf("READING", "PLAN", "COMPLETED")

        SentryDialog.showOptions(
            context = this,
            title = getString(R.string.fav_status_dialog_title),
            icon = "⭐",
            message = series.title,
            options = options
        ) { which ->
            val chosenCode = codes[which]
            lifecycleScope.launch {
                repository.setSeriesFavoriteState(series, chosenCode)
                loadAndDisplayFavorites()
                Toast.makeText(this@StatsActivity, getString(R.string.fav_status_updated), Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun openReaderForSeries(series: ComicSeries) {
        val target = series.latestReadBook ?: series.books.firstOrNull() ?: return
        val intent = Intent(this, ReaderActivity::class.java).apply {
            putExtra(ReaderActivity.EXTRA_BOOK, target)
            putExtra(ReaderActivity.EXTRA_SERIES, series)
        }
        startActivity(intent)
    }

    private fun updateAvatarUi() {
        AvatarManager.loadAvatar(binding.imgAvatarProfile, R.drawable.ic_avatar_profile, isLarge = true)
    }

    private fun onAvatarClick() {
        if (AvatarManager.hasCustomAvatar(this)) {
            SentryDialog.showOptions(
                context = this,
                title = getString(R.string.avatar_title),
                icon = "👤",
                message = getString(R.string.avatar_msg),
                options = listOf(getString(R.string.avatar_pick), getString(R.string.avatar_remove))
            ) { which ->
                when (which) {
                    0 -> imagePickerLauncher.launch("image/*")
                    1 -> {
                        AvatarManager.removeAvatar(this)
                        updateAvatarUi()
                        Toast.makeText(this, getString(R.string.avatar_removed), Toast.LENGTH_SHORT).show()
                    }
                }
            }
        } else {
            imagePickerLauncher.launch("image/*")
        }
    }

    private fun loadAndDisplayStats() {
        lifecycleScope.launch {
            val books = repository.getLibraryBooks()
            val stats = ReadingStatsManager.getStats(this@StatsActivity, books)
            renderStats(stats)
        }
    }

    private fun renderStats(stats: ReadingStatsData) {
        binding.txtProfileTitle.text = stats.readerProfileTitle
        binding.txtProfileSubtitle.text = stats.readerProfileSubtitle

        // Tempo
        val totalMinutes = stats.totalReadingTimeMs / (1000 * 60)
        val hours = totalMinutes / 60
        val mins = totalMinutes % 60
        binding.txtTotalTime.text = "${hours}h ${mins}m"

        val avgMinutes = stats.avgDailyReadingTimeMs / (1000 * 60)
        binding.txtAvgDailyTime.text = getString(R.string.stats_avg_daily, avgMinutes)

        // Páginas
        binding.txtTotalPages.text = String.format("%,d", stats.totalPagesRead)
        binding.txtSpeedPerPage.text = if (stats.secondsPerPage > 0) getString(R.string.stats_speed_sec, stats.secondsPerPage) else getString(R.string.stats_speed_starting)

        // Concluídos
        binding.txtFinishedChapters.text = getString(R.string.stats_finished_chapters, stats.totalChaptersFinished)
        binding.txtFinishedBooks.text = getString(R.string.stats_finished_books, stats.totalBooksFinished)

        // Sequência
        binding.txtStreakDays.text = getString(R.string.stats_streak_days, stats.currentStreakDays)
        binding.txtBestStreak.text = getString(R.string.stats_best_streak, stats.bestStreakDays)

        // Bateria em Leitura
        binding.txtBatterySpent.text = getString(R.string.stats_battery_desc)
        binding.txtBatterySaved.text = "~${stats.batterySpentMah} mAh"

        // Dia mais ativo
        binding.txtTopDayOfWeek.text = stats.topDayOfWeek

        // 12 Conquistas
        renderAchievements(stats.achievements)

        val targetAchievementId = intent.getStringExtra("extra_achievement_id")
        if (!targetAchievementId.isNullOrEmpty()) {
            intent.removeExtra("extra_achievement_id")
            stats.achievements.find { it.id == targetAchievementId }?.let { item ->
                showAchievementDetailDialog(item)
            }
        }

        // Mapa de calor (Heatmap 30 dias)
        renderHeatmap(stats.heatmapDays)

        // Gêneros
        renderGenres(stats.topGenres)
    }

    private fun renderAchievements(achievements: List<AchievementItem>) {
        val container = binding.containerAchievementsGrid
        container.removeAllViews()

        val unlockedCount = achievements.count { it.isUnlocked }
        binding.txtAchievementsUnlockedCount.text = getString(R.string.stats_unlocked_count, unlockedCount, achievements.size)

        val density = resources.displayMetrics.density
        val marginPx = (2 * density).toInt()

        // Agrupa em linhas de 4 conquistas (3 linhas x 4 colunas = 12)
        val chunked = achievements.chunked(4)
        for (rowItems in chunked) {
            val rowLayout = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = (4 * density).toInt()
                }
            }

            for (item in rowItems) {
                val cardView = LinearLayout(this).apply {
                    orientation = LinearLayout.VERTICAL
                    gravity = Gravity.CENTER
                    layoutParams = LinearLayout.LayoutParams(
                        0,
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        1f
                    ).apply {
                        setMargins(marginPx, marginPx, marginPx, marginPx)
                    }
                    setPadding((4 * density).toInt(), (6 * density).toInt(), (4 * density).toInt(), (6 * density).toInt())
                    setBackgroundResource(
                        if (item.isUnlocked) R.drawable.bg_badge_achievement_unlocked
                        else R.drawable.bg_badge_achievement_locked
                    )
                    alpha = if (item.isUnlocked) 1.0f else 0.45f
                    isClickable = true
                    isFocusable = true
                    setOnClickListener {
                        showAchievementDetailDialog(item)
                    }
                }

                val iconTv = TextView(this).apply {
                    text = item.icon
                    textSize = 18f
                    gravity = Gravity.CENTER
                }

                val titleTv = TextView(this).apply {
                    text = item.title
                    textSize = 8.5f
                    typeface = Typeface.DEFAULT_BOLD
                    setTextColor(if (item.isUnlocked) Color.WHITE else Color.parseColor("#64748B"))
                    gravity = Gravity.CENTER
                    maxLines = 1
                    ellipsize = android.text.TextUtils.TruncateAt.END
                    setPadding(0, (2 * density).toInt(), 0, 0)
                }

                cardView.addView(iconTv)
                cardView.addView(titleTv)
                rowLayout.addView(cardView)
            }

            container.addView(rowLayout)
        }
    }

    private fun showAchievementDetailDialog(item: AchievementItem) {
        val dialogBinding = com.cover.reader.databinding.DialogAchievementDetailBinding.inflate(layoutInflater)

        dialogBinding.txtDialogIcon.text = item.icon
        dialogBinding.txtDialogTitle.text = item.title
        dialogBinding.txtDialogDesc.text = item.description
        dialogBinding.txtDialogProgress.text = item.progressText

        if (item.isUnlocked) {
            dialogBinding.txtDialogStatus.text = getString(R.string.ach_status_unlocked)
            dialogBinding.txtDialogStatus.setTextColor(Color.parseColor("#10B981"))
            dialogBinding.txtDialogStatus.setBackgroundResource(R.drawable.bg_badge)
        } else {
            dialogBinding.txtDialogStatus.text = getString(R.string.ach_status_locked)
            dialogBinding.txtDialogStatus.setTextColor(Color.parseColor("#94A3B8"))
            dialogBinding.txtDialogStatus.setBackgroundResource(R.drawable.bg_chip_unselected)
        }

        val dialog = AlertDialog.Builder(this)
            .setView(dialogBinding.root)
            .create()

        dialogBinding.btnCloseDialogX.setOnClickListener {
            dialog.dismiss()
        }
        dialogBinding.btnDialogDismiss.setOnClickListener {
            dialog.dismiss()
        }

        dialog.show()
        dialog.window?.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(Color.TRANSPARENT))
    }

    private fun renderHeatmap(heatmapDays: List<Pair<String, Int>>) {
        val container = binding.containerHeatmap
        container.removeAllViews()

        val activeCount = heatmapDays.count { it.second > 0 }
        binding.txtHeatmapActiveDays.text = getString(R.string.stats_heatmap_active, activeCount)

        val density = resources.displayMetrics.density
        val sizePx = (15 * density).toInt()
        val marginPx = (1.5f * density).toInt()

        val colors = arrayOf(
            Color.parseColor("#161F2E"), // 0: sem leitura
            Color.parseColor("#3300E5FF"), // 1: pouca
            Color.parseColor("#8000E5FF"), // 2: média
            ContextCompat.getColor(this, R.color.cyan_accent) // 3: pico
        )

        // 3 linhas de 10 dias
        val chunked = heatmapDays.chunked(10)
        for (row in chunked) {
            val rowLayout = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = marginPx
                }
            }

            for (day in row) {
                val square = View(this).apply {
                    layoutParams = LinearLayout.LayoutParams(sizePx, sizePx).apply {
                        setMargins(marginPx, marginPx, marginPx, marginPx)
                    }
                    val colorIndex = day.second.coerceIn(0, 3)
                    setBackgroundColor(colors[colorIndex])
                    setOnClickListener {
                        Toast.makeText(this@StatsActivity, "${day.first}: ${if (day.second > 0) getString(R.string.stats_heatmap_day_active) else getString(R.string.stats_heatmap_day_empty)}", Toast.LENGTH_SHORT).show()
                    }
                }
                rowLayout.addView(square)
            }
            container.addView(rowLayout)
        }
    }

    private fun renderGenres(topGenres: List<Pair<String, Int>>) {
        val container = binding.containerGenres
        while (container.childCount > 1) {
            container.removeViewAt(1)
        }

        if (topGenres.isEmpty()) {
            val emptyTv = TextView(this).apply {
                text = getString(R.string.stats_no_genres)
                setTextColor(Color.parseColor("#64748B"))
                textSize = 11f
                setPadding(0, 16, 0, 8)
            }
            container.addView(emptyTv)
            return
        }

        val totalScore = topGenres.sumOf { it.second }.coerceAtLeast(1)
        val colors = arrayOf("#00E5FF", "#10B981", "#A855F7", "#F59E0B")

        topGenres.forEachIndexed { index, pair ->
            val genreName = pair.first
            val count = pair.second
            val percent = ((count.toFloat() / totalScore.toFloat()) * 100).toInt().coerceIn(5, 100)
            val barColor = Color.parseColor(colors[index % colors.size])

            val itemLayout = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = 18
                }
            }

            val headerRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }

            val titleTv = TextView(this).apply {
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
                text = "${index + 1}. $genreName"
                setTextColor(Color.parseColor("#F8FAFC"))
                textSize = 12f
                typeface = Typeface.DEFAULT_BOLD
            }

            val percentTv = TextView(this).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
                text = "$percent% ($count)"
                setTextColor(barColor)
                textSize = 11.5f
                typeface = Typeface.DEFAULT_BOLD
            }

            headerRow.addView(titleTv)
            headerRow.addView(percentTv)

            val barBg = LinearLayout(this).apply {
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    8
                ).apply {
                    topMargin = 8
                }
                setBackgroundColor(Color.parseColor("#161F2E"))
            }

            val barFill = View(this).apply {
                layoutParams = LinearLayout.LayoutParams(
                    0,
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    percent.toFloat()
                )
                setBackgroundColor(barColor)
            }

            val barEmpty = View(this).apply {
                layoutParams = LinearLayout.LayoutParams(
                    0,
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    (100 - percent).toFloat()
                )
            }

            barBg.addView(barFill)
            barBg.addView(barEmpty)

            itemLayout.addView(headerRow)
            itemLayout.addView(barBg)
            container.addView(itemLayout)
        }
    }

    private fun showResetConfirmationDialog() {
        SentryDialog.showConfirmation(
            context = this,
            title = getString(R.string.stats_reset_title),
            message = getString(R.string.stats_reset_msg),
            icon = "⚠️",
            positiveText = getString(R.string.stats_reset_confirm),
            negativeText = getString(R.string.btn_cancel),
            isDestructive = true
        ) {
            ReadingStatsManager.resetStats(this)
            loadAndDisplayStats()
            Toast.makeText(this@StatsActivity, getString(R.string.stats_reset_done), Toast.LENGTH_SHORT).show()
        }
    }

    // Adapter Interno para a Lista de Favoritos
    private class FavoritesAdapter(
        private val onOpenReader: (ComicSeries) -> Unit,
        private val onChangeStatus: (ComicSeries) -> Unit,
        private val onToggleFavorite: (ComicSeries) -> Unit
    ) : RecyclerView.Adapter<FavoritesAdapter.FavViewHolder>() {

        private var items: List<ComicSeries> = emptyList()

        fun submitList(newItems: List<ComicSeries>) {
            items = newItems
            notifyDataSetChanged()
        }

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): FavViewHolder {
            val binding = ItemFavoriteManageBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )
            return FavViewHolder(binding)
        }

        override fun onBindViewHolder(holder: FavViewHolder, position: Int) {
            holder.bind(items[position])
        }

        override fun getItemCount(): Int = items.size

        inner class FavViewHolder(private val binding: ItemFavoriteManageBinding) :
            RecyclerView.ViewHolder(binding.root) {

            fun bind(series: ComicSeries) {
                val isHidden = com.cover.reader.data.AppPrefs.isSeriesHidden(itemView.context, series.folderPath)
                binding.txtFavTitle.text = if (isHidden) "🙈 ${series.title}" else series.title

                // Capa
                val cover = series.coverPath
                if (!cover.isNullOrEmpty() && File(cover).exists()) {
                    binding.imgFavCover.load(File(cover)) {
                        crossfade(true)
                    }
                } else {
                    val fallback = CoverGenerator.generateStylishCover(series.title, series.format)
                    binding.imgFavCover.setImageBitmap(fallback)
                }

                // Status Badge e Subtitle
                val state = series.favoriteReadingState
                val ctx = itemView.context
                when (state) {
                    "PLAN" -> {
                        binding.txtFavReadingStateBadge.text = ctx.getString(R.string.fav_badge_plan)
                        binding.txtFavReadingStateBadge.setTextColor(Color.parseColor("#F59E0B"))
                        binding.txtFavSubtitle.text = ctx.getString(R.string.fav_sub_plan, series.count)
                        binding.pbFavProgress.progress = 0
                        binding.btnActionRead.text = ctx.getString(R.string.fav_btn_start)
                        binding.btnChangeStatus.text = ctx.getString(R.string.fav_btn_status_plan)
                    }
                    "COMPLETED" -> {
                        binding.txtFavReadingStateBadge.text = ctx.getString(R.string.fav_badge_completed)
                        binding.txtFavReadingStateBadge.setTextColor(Color.parseColor("#10B981"))
                        binding.txtFavSubtitle.text = ctx.getString(R.string.fav_sub_completed, series.count)
                        binding.pbFavProgress.progress = 100
                        binding.btnActionRead.text = ctx.getString(R.string.fav_btn_reread)
                        binding.btnChangeStatus.text = ctx.getString(R.string.fav_btn_status_completed)
                    }
                    else -> {
                        // "READING"
                        binding.txtFavReadingStateBadge.text = ctx.getString(R.string.fav_badge_reading)
                        binding.txtFavReadingStateBadge.setTextColor(ContextCompat.getColor(ctx, R.color.cyan_accent))
                        val percent = series.progressPercentage
                        binding.txtFavSubtitle.text = ctx.getString(R.string.fav_sub_reading, percent, series.totalReadCount, series.count)
                        binding.pbFavProgress.progress = percent
                        binding.btnActionRead.text = ctx.getString(R.string.fav_btn_continue)
                        binding.btnChangeStatus.text = ctx.getString(R.string.fav_btn_status_reading)
                    }
                }

                binding.btnToggleFav.setOnClickListener {
                    onToggleFavorite(series)
                }

                binding.btnChangeStatus.setOnClickListener {
                    onChangeStatus(series)
                }

                binding.btnActionRead.setOnClickListener {
                    onOpenReader(series)
                }

                itemView.setOnClickListener {
                    onOpenReader(series)
                }
            }
        }
    }
}
