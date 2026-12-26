package com.cover.reader.data

import android.content.Context
import com.cover.reader.model.ComicBook
import com.cover.reader.model.ComicSeries
import com.cover.reader.model.SynopsisMetadata
import com.google.gson.Gson
import java.io.File
import java.text.SimpleDateFormat
import java.util.Calendar
import java.util.Date
import java.util.Locale
import kotlin.math.max

data class AchievementItem(
    val id: String,
    val icon: String,
    val title: String,
    val description: String,
    val progressText: String,
    val isUnlocked: Boolean
)

data class ReadingStatsData(
    val totalReadingTimeMs: Long,
    val totalPagesRead: Int,
    val totalChaptersFinished: Int,
    val totalBooksFinished: Int,
    val currentStreakDays: Int,
    val bestStreakDays: Int,
    val activeDaysCount: Int,
    val avgDailyReadingTimeMs: Long,
    val secondsPerPage: Int,
    val batterySpentMah: Int,
    val batterySavedMah: Int,
    val readerProfileTitle: String,
    val readerProfileSubtitle: String,
    val topDayOfWeek: String,
    val topGenres: List<Pair<String, Int>>,
    val achievements: List<AchievementItem> = emptyList(),
    val heatmapDays: List<Pair<String, Int>> = emptyList()
)

object ReadingStatsManager {
    private const val PREFS_NAME = "coverdroid_reading_stats"

    private const val KEY_TOTAL_TIME_MS = "total_reading_time_ms"
    private const val KEY_TOTAL_PAGES = "total_pages_read"
    private const val KEY_CHAPTERS_FINISHED = "chapters_finished_count"
    private const val KEY_CURRENT_STREAK = "current_streak_days"
    private const val KEY_BEST_STREAK = "best_streak_days"
    private const val KEY_LAST_READ_DATE = "last_read_date" // yyyy-MM-dd
    private const val KEY_ACTIVE_DAYS = "active_days_set"

    // Slots de Horário: Manhã (5-11), Tarde (12-17), Noite/Madrugada (18-4)
    private const val KEY_SLOT_MORNING = "slot_morning_count"
    private const val KEY_SLOT_AFTERNOON = "slot_afternoon_count"
    private const val KEY_SLOT_NIGHT = "slot_night_count"

    // Dias da semana (1..7 do Calendar)
    private const val KEY_DOW_PREFIX = "dow_count_"

    private val dateFormat = SimpleDateFormat("yyyy-MM-dd", Locale.US)

    @Synchronized
    fun recordSession(context: Context, durationMs: Long) {
        if (durationMs < 1000) return // Ignora sessões com menos de 1 segundo

        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val editor = prefs.edit()

        // 1. Tempo total
        val currentTotal = prefs.getLong(KEY_TOTAL_TIME_MS, 0L)
        editor.putLong(KEY_TOTAL_TIME_MS, currentTotal + durationMs)

        // 2. Data atual e Streak
        val now = Date()
        val todayStr = dateFormat.format(now)
        val lastDateStr = prefs.getString(KEY_LAST_READ_DATE, null)

        val activeDays = prefs.getStringSet(KEY_ACTIVE_DAYS, mutableSetOf())?.toMutableSet() ?: mutableSetOf()
        activeDays.add(todayStr)
        editor.putStringSet(KEY_ACTIVE_DAYS, activeDays)

        var streak = prefs.getInt(KEY_CURRENT_STREAK, 0)
        var bestStreak = prefs.getInt(KEY_BEST_STREAK, 0)

        if (lastDateStr == null) {
            streak = 1
        } else if (lastDateStr != todayStr) {
            try {
                val lastDate = dateFormat.parse(lastDateStr)
                if (lastDate != null) {
                    val diffMs = now.time - lastDate.time
                    val diffDays = (diffMs / (1000 * 60 * 60 * 24)).toInt()
                    if (diffDays == 1) {
                        streak += 1
                    } else if (diffDays > 1) {
                        streak = 1
                    }
                }
            } catch (_: Exception) {
                streak = 1
            }
        }
        bestStreak = max(bestStreak, streak)

        editor.putString(KEY_LAST_READ_DATE, todayStr)
        editor.putInt(KEY_CURRENT_STREAK, streak)
        editor.putInt(KEY_BEST_STREAK, bestStreak)

        // 3. Horário do dia (Perfil)
        val cal = Calendar.getInstance()
        val hour = cal.get(Calendar.HOUR_OF_DAY)
        when (hour) {
            in 5..11 -> {
                val m = prefs.getInt(KEY_SLOT_MORNING, 0)
                editor.putInt(KEY_SLOT_MORNING, m + 1)
            }
            in 12..17 -> {
                val a = prefs.getInt(KEY_SLOT_AFTERNOON, 0)
                editor.putInt(KEY_SLOT_AFTERNOON, a + 1)
            }
            else -> {
                val n = prefs.getInt(KEY_SLOT_NIGHT, 0)
                editor.putInt(KEY_SLOT_NIGHT, n + 1)
            }
        }

        // 4. Dia da semana
        val dow = cal.get(Calendar.DAY_OF_WEEK)
        val dowKey = "$KEY_DOW_PREFIX$dow"
        editor.putInt(dowKey, prefs.getInt(dowKey, 0) + 1)

        editor.apply()
    }

    @Synchronized
    fun recordPageTurn(context: Context, count: Int = 1) {
        if (count <= 0) return
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val current = prefs.getInt(KEY_TOTAL_PAGES, 0)
        prefs.edit().putInt(KEY_TOTAL_PAGES, current + count).apply()
    }

    @Synchronized
    fun recordChapterFinished(context: Context) {
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val current = prefs.getInt(KEY_CHAPTERS_FINISHED, 0)
        prefs.edit().putInt(KEY_CHAPTERS_FINISHED, current + 1).apply()
    }

    fun getStats(context: Context, allBooks: List<ComicBook> = emptyList()): ReadingStatsData {
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

        val totalTimeMs = prefs.getLong(KEY_TOTAL_TIME_MS, 0L)
        val totalPages = prefs.getInt(KEY_TOTAL_PAGES, 0)

        // Concluídos a partir dos dados do app
        val booksFinishedCount = allBooks.count { it.isFinished || (it.totalPages > 0 && it.currentPage >= it.totalPages) }
        val trackedFinishedChapters = prefs.getInt(KEY_CHAPTERS_FINISHED, 0)
        val effectiveChaptersFinished = max(trackedFinishedChapters, booksFinishedCount)

        val activeDays = prefs.getStringSet(KEY_ACTIVE_DAYS, emptySet()) ?: emptySet()
        val activeDaysCount = max(1, activeDays.size)

        val avgDailyTimeMs = if (activeDaysCount > 0) totalTimeMs / activeDaysCount else totalTimeMs

        val streak = prefs.getInt(KEY_CURRENT_STREAK, if (totalTimeMs > 0) 1 else 0)
        val bestStreak = max(prefs.getInt(KEY_BEST_STREAK, streak), streak)

        val secondsPerPage = if (totalPages > 0 && totalTimeMs > 0) {
            ((totalTimeMs / 1000) / totalPages).toInt()
        } else {
            0
        }

        // Estimativa de Bateria:
        // Consumo médio do celular com brilho confortável lendo quadrinhos: ~160 mAh por hora
        val readingHours = totalTimeMs.toDouble() / (1000.0 * 60.0 * 60.0)
        val batterySpentMah = (readingHours * 160.0).toInt()
        val batterySavedMah = batterySpentMah // mantido para compatibilidade

        // Perfil de leitura enriquecido (adjetivos por streak, volume e horário)
        val morning = prefs.getInt(KEY_SLOT_MORNING, 0)
        val afternoon = prefs.getInt(KEY_SLOT_AFTERNOON, 0)
        val night = prefs.getInt(KEY_SLOT_NIGHT, 0)
        val weekendReads = prefs.getInt("${KEY_DOW_PREFIX}1", 0) + prefs.getInt("${KEY_DOW_PREFIX}7", 0)
        val totalSessions = morning + afternoon + night

        val (profileTitle, profileSubtitle) = when {
            streak >= 7 -> context.getString(com.cover.reader.R.string.profile_relentless_t) to context.getString(com.cover.reader.R.string.profile_relentless_d)
            streak >= 4 -> context.getString(com.cover.reader.R.string.profile_focused_t) to context.getString(com.cover.reader.R.string.profile_focused_d)
            totalPages >= 1000 -> context.getString(com.cover.reader.R.string.profile_devourer_t) to context.getString(com.cover.reader.R.string.profile_devourer_d)
            effectiveChaptersFinished >= 20 -> context.getString(com.cover.reader.R.string.profile_master_t) to context.getString(com.cover.reader.R.string.profile_master_d)
            totalSessions >= 5 && weekendReads * 2 >= totalSessions -> context.getString(com.cover.reader.R.string.profile_weekend_t) to context.getString(com.cover.reader.R.string.profile_weekend_d)
            night >= morning && night >= afternoon && night > 0 -> context.getString(com.cover.reader.R.string.profile_night_t) to context.getString(com.cover.reader.R.string.profile_night_d)
            afternoon >= morning && afternoon >= night && afternoon > 0 -> context.getString(com.cover.reader.R.string.profile_afternoon_t) to context.getString(com.cover.reader.R.string.profile_afternoon_d)
            morning > 0 -> context.getString(com.cover.reader.R.string.profile_afternoon_t) to context.getString(com.cover.reader.R.string.profile_afternoon_d)
            else -> context.getString(com.cover.reader.R.string.profile_curious_t) to context.getString(com.cover.reader.R.string.profile_curious_d)
        }

        // Dia da semana mais ativo
        val dowNames = arrayOf(
            context.getString(com.cover.reader.R.string.dow_sun),
            context.getString(com.cover.reader.R.string.dow_mon),
            context.getString(com.cover.reader.R.string.dow_tue),
            context.getString(com.cover.reader.R.string.dow_wed),
            context.getString(com.cover.reader.R.string.dow_thu),
            context.getString(com.cover.reader.R.string.dow_fri),
            context.getString(com.cover.reader.R.string.dow_sat)
        )
        var bestDowIndex = 6 // default Sexta
        var maxDowCount = -1
        for (i in 1..7) {
            val c = prefs.getInt("$KEY_DOW_PREFIX$i", 0)
            if (c > maxDowCount) {
                maxDowCount = c
                bestDowIndex = i - 1
            }
        }
        val topDayOfWeek = if (maxDowCount > 0) dowNames[bestDowIndex] else context.getString(com.cover.reader.R.string.dow_varied)

        // Gêneros dos livros
        val topGenres = calculateTopGenres(context, allBooks)

        // 16 Conquistas (agrupadas por OBRA/SÉRIE real para Coleção, Curador e Fiel)
        val allSeries = groupIntoSeries(allBooks)
        val totalSeriesCount = allSeries.size
        val favoriteSeriesCount = allSeries.count { s -> s.books.any { it.isFavorite } }
        val completedSeriesCount = allSeries.count { it.isAllFinished }
        val formatsRead = allBooks.filter { it.currentPage > 0 || it.isFinished }.map { it.format }.distinct()

        val achievements = listOf(
            AchievementItem(
                id = "streak_5",
                icon = "🔥",
                title = context.getString(com.cover.reader.R.string.ach_streak5_t),
                description = context.getString(com.cover.reader.R.string.ach_streak5_d),
                progressText = context.getString(com.cover.reader.R.string.ach_streak5_p, streak),
                isUnlocked = streak >= 5 || bestStreak >= 5
            ),
            AchievementItem(
                id = "pages_1000",
                icon = "📖",
                title = context.getString(com.cover.reader.R.string.ach_pages1000_t),
                description = context.getString(com.cover.reader.R.string.ach_pages1000_d),
                progressText = context.getString(com.cover.reader.R.string.ach_pages1000_p, String.format("%,d", totalPages)),
                isUnlocked = totalPages >= 1000
            ),
            AchievementItem(
                id = "night_owl",
                icon = "🦉",
                title = context.getString(com.cover.reader.R.string.ach_night_t),
                description = context.getString(com.cover.reader.R.string.ach_night_d),
                progressText = context.getString(com.cover.reader.R.string.ach_night_p, night),
                isUnlocked = night > 0
            ),
            AchievementItem(
                id = "morning_owl",
                icon = "🌅",
                title = context.getString(com.cover.reader.R.string.ach_morning_t),
                description = context.getString(com.cover.reader.R.string.ach_morning_d),
                progressText = context.getString(com.cover.reader.R.string.ach_morning_p, morning),
                isUnlocked = morning > 0
            ),
            AchievementItem(
                id = "marathon",
                icon = "⚡",
                title = context.getString(com.cover.reader.R.string.ach_marathon_t),
                description = context.getString(com.cover.reader.R.string.ach_marathon_d),
                progressText = context.getString(com.cover.reader.R.string.ach_marathon_p, effectiveChaptersFinished),
                isUnlocked = effectiveChaptersFinished >= 5
            ),
            AchievementItem(
                id = "collector",
                icon = "📚",
                title = context.getString(com.cover.reader.R.string.ach_collector_t),
                description = context.getString(com.cover.reader.R.string.ach_collector_d),
                progressText = context.getString(com.cover.reader.R.string.ach_collector_p, totalSeriesCount),
                isUnlocked = totalSeriesCount >= 25
            ),
            AchievementItem(
                id = "speed",
                icon = "⏱️",
                title = context.getString(com.cover.reader.R.string.ach_speed_t),
                description = context.getString(com.cover.reader.R.string.ach_speed_d),
                progressText = if (secondsPerPage > 0) context.getString(com.cover.reader.R.string.stats_speed_sec, secondsPerPage) else context.getString(com.cover.reader.R.string.stats_speed_starting),
                isUnlocked = secondsPerPage in 1..45
            ),
            AchievementItem(
                id = "finisher",
                icon = "🎯",
                title = context.getString(com.cover.reader.R.string.ach_finisher_t),
                description = context.getString(com.cover.reader.R.string.ach_finisher_d),
                progressText = context.getString(com.cover.reader.R.string.ach_finisher_p, completedSeriesCount),
                isUnlocked = completedSeriesCount >= 1
            ),
            AchievementItem(
                id = "centurion",
                icon = "👑",
                title = context.getString(com.cover.reader.R.string.ach_centurion_t),
                description = context.getString(com.cover.reader.R.string.ach_centurion_d),
                progressText = context.getString(com.cover.reader.R.string.ach_centurion_p, effectiveChaptersFinished),
                isUnlocked = effectiveChaptersFinished >= 100
            ),
            AchievementItem(
                id = "versatile",
                icon = "📦",
                title = context.getString(com.cover.reader.R.string.ach_versatile_t),
                description = context.getString(com.cover.reader.R.string.ach_versatile_d),
                progressText = context.getString(com.cover.reader.R.string.ach_versatile_p, formatsRead.size),
                isUnlocked = formatsRead.size >= 3
            ),
            AchievementItem(
                id = "focus",
                icon = "🧘",
                title = context.getString(com.cover.reader.R.string.ach_focus_t),
                description = context.getString(com.cover.reader.R.string.ach_focus_d),
                progressText = context.getString(com.cover.reader.R.string.ach_focus_p, (totalTimeMs / (1000 * 60)).toInt()),
                isUnlocked = totalTimeMs >= 45 * 60 * 1000L
            ),
            AchievementItem(
                id = "immersion",
                icon = "💎",
                title = context.getString(com.cover.reader.R.string.ach_immersion_t),
                description = context.getString(com.cover.reader.R.string.ach_immersion_d),
                progressText = context.getString(com.cover.reader.R.string.ach_immersion_p, (totalTimeMs / (1000 * 60 * 60)).toInt()),
                isUnlocked = totalTimeMs >= 10 * 3600 * 1000L
            ),
            AchievementItem(
                id = "curator",
                icon = "⭐",
                title = context.getString(com.cover.reader.R.string.ach_curator_t),
                description = context.getString(com.cover.reader.R.string.ach_curator_d),
                progressText = context.getString(com.cover.reader.R.string.ach_curator_p, favoriteSeriesCount),
                isUnlocked = favoriteSeriesCount >= 5
            ),
            AchievementItem(
                id = "grandmaster",
                icon = "🎓",
                title = context.getString(com.cover.reader.R.string.ach_grandmaster_t),
                description = context.getString(com.cover.reader.R.string.ach_grandmaster_d),
                progressText = context.getString(com.cover.reader.R.string.ach_grandmaster_p, String.format("%,d", totalPages)),
                isUnlocked = totalPages >= 2500
            ),
            AchievementItem(
                id = "legend",
                icon = "🏆",
                title = context.getString(com.cover.reader.R.string.ach_legend_t),
                description = context.getString(com.cover.reader.R.string.ach_legend_d),
                progressText = context.getString(com.cover.reader.R.string.ach_legend_p, bestStreak),
                isUnlocked = bestStreak >= 30 || totalTimeMs >= 24 * 3600 * 1000L
            ),
            AchievementItem(
                id = "sentinel",
                icon = "🛡️",
                title = context.getString(com.cover.reader.R.string.ach_sentinel_t),
                description = context.getString(com.cover.reader.R.string.ach_sentinel_d),
                progressText = context.getString(com.cover.reader.R.string.ach_sentinel_p, String.format("%,d", totalPages), (totalTimeMs / (1000 * 60 * 60)).toInt()),
                isUnlocked = totalPages >= 5000 || totalTimeMs >= 50 * 3600 * 1000L
            )
        )

        // Mapa de calor (últimos 30 dias)
        val heatmapDays = (29 downTo 0).map { daysAgo ->
            val cal = Calendar.getInstance().apply { add(Calendar.DAY_OF_YEAR, -daysAgo) }
            val dateStr = dateFormat.format(cal.time)
            val isActive = activeDays.contains(dateStr)
            val intensity = if (isActive) {
                if (daysAgo == 0) 3 else 2
            } else 0
            Pair(dateStr, intensity)
        }

        return ReadingStatsData(
            totalReadingTimeMs = totalTimeMs,
            totalPagesRead = totalPages,
            totalChaptersFinished = effectiveChaptersFinished,
            totalBooksFinished = booksFinishedCount,
            currentStreakDays = streak,
            bestStreakDays = bestStreak,
            activeDaysCount = activeDaysCount,
            avgDailyReadingTimeMs = avgDailyTimeMs,
            secondsPerPage = secondsPerPage,
            batterySpentMah = batterySpentMah,
            batterySavedMah = batterySavedMah,
            readerProfileTitle = profileTitle,
            readerProfileSubtitle = profileSubtitle,
            topDayOfWeek = topDayOfWeek,
            topGenres = topGenres,
            achievements = achievements,
            heatmapDays = heatmapDays
        )
    }

    private fun calculateTopGenres(context: Context, books: List<ComicBook>): List<Pair<String, Int>> {
        val cacheDir = File(context.filesDir, "synopsis_cache")
        val gson = Gson()
        val genreCounts = mutableMapOf<String, Int>()

        // 1. Tenta ler dos arquivos em cache de sinopses
        if (cacheDir.exists() && cacheDir.isDirectory) {
            val jsonFiles = cacheDir.listFiles { f -> f.extension == "json" } ?: emptyArray()
            for (f in jsonFiles) {
                try {
                    val meta = gson.fromJson(f.readText(), SynopsisMetadata::class.java)
                    if (meta != null && meta.genres.isNotEmpty()) {
                        for (g in meta.genres) {
                            val cleanG = g.trim()
                            if (cleanG.isNotBlank()) {
                                genreCounts[cleanG] = (genreCounts[cleanG] ?: 0) + 1
                            }
                        }
                    }
                } catch (_: Exception) {}
            }
        }

        // 2. Se não houver sinopses suficientes com gêneros, faz fallback inteligente pelos títulos/pastas
        if (genreCounts.isEmpty()) {
            for (b in books) {
                val t = b.title.lowercase(Locale.ROOT)
                val sub = (b.subfolder ?: "").lowercase(Locale.ROOT)
                val combined = "$t $sub"

                when {
                    combined.contains("breaker") || combined.contains("action") || combined.contains("shounen") || combined.contains("solo") -> {
                        genreCounts["Ação / Shounen"] = (genreCounts["Ação / Shounen"] ?: 0) + 1
                    }
                    combined.contains("berserk") || combined.contains("seinen") || combined.contains("dark") || combined.contains("monster") -> {
                        genreCounts["Seinen / Dark"] = (genreCounts["Seinen / Dark"] ?: 0) + 1
                    }
                    combined.contains("love") || combined.contains("romance") || combined.contains("shoujo") -> {
                        genreCounts["Romance"] = (genreCounts["Romance"] ?: 0) + 1
                    }
                    combined.contains("piece") || combined.contains("aventura") || combined.contains("adventure") -> {
                        genreCounts["Aventura / Fantasia"] = (genreCounts["Aventura / Fantasia"] ?: 0) + 1
                    }
                    combined.contains("mystery") || combined.contains("detective") || combined.contains("thriller") -> {
                        genreCounts["Mistério / Suspense"] = (genreCounts["Mistério / Suspense"] ?: 0) + 1
                    }
                    else -> {
                        genreCounts["Mangá / Quadrinho"] = (genreCounts["Mangá / Quadrinho"] ?: 0) + 1
                    }
                }
            }
        }

        return genreCounts.toList().sortedByDescending { it.second }.take(4)
    }

    private const val KEY_NOTIFIED_ACHIEVEMENTS = "pref_notified_achievements"
    private const val KEY_ACHIEVEMENTS_INITIALIZED = "pref_achievements_initialized"

    @Synchronized
    fun resetStats(context: Context) {
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        prefs.edit().clear().apply()
    }

    /**
     * Retorna a lista de conquistas que acabaram de ser desbloqueadas.
     * Na primeira execução do recurso, registra as já existentes para não disparar notificações em massa.
     */
    @Synchronized
    fun checkNewlyUnlockedAchievements(context: Context, allBooks: List<ComicBook> = emptyList()): List<AchievementItem> {
        val stats = getStats(context, allBooks)
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

        val isInitialized = prefs.getBoolean(KEY_ACHIEVEMENTS_INITIALIZED, false)
        val notifiedSet = prefs.getStringSet(KEY_NOTIFIED_ACHIEVEMENTS, emptySet())?.toMutableSet() ?: mutableSetOf()

        val unlocked = stats.achievements.filter { it.isUnlocked }

        val unlockedIds = unlocked.map { it.id }.toSet()

        if (!isInitialized) {
            // Inicialização silenciosa: marca o que já conquistou no passado
            prefs.edit()
                .putBoolean(KEY_ACHIEVEMENTS_INITIALIZED, true)
                .putStringSet(KEY_NOTIFIED_ACHIEVEMENTS, unlockedIds)
                .apply()
            return emptyList()
        }

        // Se alguma conquista baseada na biblioteca voltou a ficar bloqueada (ex: correção de contagem ou remoção),
        // limpa do histórico de notificações para poder pipocar corretamente quando realmente for atingida.
        var setChanged = false
        if (allBooks.isNotEmpty()) {
            val beforeSize = notifiedSet.size
            notifiedSet.retainAll(unlockedIds)
            if (notifiedSet.size != beforeSize) {
                setChanged = true
            }
        }

        val newlyUnlocked = unlocked.filter { !notifiedSet.contains(it.id) }
        if (newlyUnlocked.isNotEmpty()) {
            notifiedSet.addAll(newlyUnlocked.map { it.id })
            setChanged = true
        }
        if (setChanged) {
            prefs.edit().putStringSet(KEY_NOTIFIED_ACHIEVEMENTS, notifiedSet).apply()
        }

        return newlyUnlocked
    }

    /**
     * Agrupa arquivos/capítulos em Obras/Séries reais seguindo exatamente a mesma regra da Estante (MainActivity).
     */
    private fun groupIntoSeries(books: List<ComicBook>): List<ComicSeries> {
        if (books.isEmpty()) return emptyList()
        val genericNames = setOf(
            "download", "downloads", "manga", "mangas", "comics", "books", "hq", "livros",
            "storage", "emulated", "0", "sdcard", ""
        )
        val groups = books.groupBy { File(it.filePath).parentFile?.absolutePath ?: "" }
        val result = mutableListOf<ComicSeries>()

        for ((folderPath, bList) in groups) {
            val folderName = File(folderPath).name.ifEmpty { "Biblioteca" }
            if (genericNames.contains(folderName.lowercase(Locale.ROOT))) {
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
        return result
    }
}
