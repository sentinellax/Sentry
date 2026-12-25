package com.cover.reader.data

import android.content.Context
import android.content.SharedPreferences

/**
 * Centralizador tipado de todas as preferências do SENTRYdroid (coverdroid_prefs).
 * Evita strings hardcoded espalhadas pelas Activities e facilita manutenção futura.
 */
object AppPrefs {

    const val PREFS_NAME = "coverdroid_prefs"

    // Chaves existentes (preservadas 100% para retrocompatibilidade com instalações atuais)
    const val KEY_USE_SYSTEM_BRIGHTNESS = "pref_reader_use_system_brightness"
    const val KEY_MANUAL_BRIGHTNESS = "pref_reader_manual_brightness"
    const val KEY_HAPTIC_FEEDBACK = "pref_haptic_feedback"
    const val KEY_ACHIEVEMENT_POPUP = "pref_achievement_popup"
    const val KEY_CBZ_SUBFOLDERS = "pref_cbz_subfolder_chapters"
    const val KEY_INDIVIDUAL_CHAPTER_COVERS = "pref_individual_chapter_covers"
    const val KEY_ONLINE_SYNOPSIS = "pref_online_synopsis"
    const val KEY_EPUB_FONT_SIZE = "epub_font_size"
    const val KEY_EPUB_FONT_FAMILY = "epub_font_family"
    const val KEY_EPUB_THEME = "epub_theme"

    // Novas chaves: Servidor SENTRYweb (Pi 3 / LAN)
    const val KEY_SENTRYWEB_ENABLED = "pref_sentryweb_enabled"
    const val KEY_SENTRYWEB_HOST = "pref_sentryweb_host"
    const val KEY_SENTRYWEB_PORT = "pref_sentryweb_port"

    // Obras ocultas manualmente (Local + LAN)
    const val KEY_SHOW_HIDDEN_CONTENT = "pref_show_hidden_content"
    const val KEY_HIDDEN_SERIES_IDS = "pref_hidden_series_ids"

    // Avanço automático de capítulo ao terminar o atual
    const val KEY_AUTO_NEXT_CHAPTER = "pref_auto_next_chapter"

    const val DEFAULT_SENTRYWEB_HOST = "192.168.0.100"
    const val DEFAULT_SENTRYWEB_PORT = 8080

    fun prefs(context: Context): SharedPreferences =
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    // --- SENTRYweb (LAN / Raspberry Pi 3) ---

    fun isSentryWebEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_SENTRYWEB_ENABLED, false)

    fun setSentryWebEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_SENTRYWEB_ENABLED, enabled).apply()
    }

    fun getSentryWebHost(context: Context): String =
        prefs(context).getString(KEY_SENTRYWEB_HOST, DEFAULT_SENTRYWEB_HOST)
            ?.trim()
            ?.ifEmpty { DEFAULT_SENTRYWEB_HOST }
            ?: DEFAULT_SENTRYWEB_HOST

    fun setSentryWebHost(context: Context, host: String) {
        val cleaned = host.trim()
            .removePrefix("http://")
            .removePrefix("https://")
            .substringBefore("/")
            .substringBefore(":")
            .ifEmpty { DEFAULT_SENTRYWEB_HOST }
        prefs(context).edit().putString(KEY_SENTRYWEB_HOST, cleaned).apply()
    }

    fun getSentryWebPort(context: Context): Int =
        prefs(context).getInt(KEY_SENTRYWEB_PORT, DEFAULT_SENTRYWEB_PORT).coerceIn(1, 65535)

    fun setSentryWebPort(context: Context, port: Int) {
        prefs(context).edit().putInt(KEY_SENTRYWEB_PORT, port.coerceIn(1, 65535)).apply()
    }

    fun getSentryWebBaseUrl(context: Context): String {
        val host = getSentryWebHost(context)
        val port = getSentryWebPort(context)
        return "http://$host:$port"
    }

    // --- Preferências gerais centralizadas ---

    fun useSystemBrightness(context: Context): Boolean =
        prefs(context).getBoolean(KEY_USE_SYSTEM_BRIGHTNESS, true)

    fun setUseSystemBrightness(context: Context, value: Boolean) {
        prefs(context).edit().putBoolean(KEY_USE_SYSTEM_BRIGHTNESS, value).apply()
    }

    fun getManualBrightness(context: Context): Float =
        prefs(context).getFloat(KEY_MANUAL_BRIGHTNESS, 0.65f)

    fun setManualBrightness(context: Context, value: Float) {
        prefs(context).edit().putFloat(KEY_MANUAL_BRIGHTNESS, value).apply()
    }

    fun isHapticEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_HAPTIC_FEEDBACK, true)

    fun isAchievementPopupEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_ACHIEVEMENT_POPUP, true)

    fun isCbzSubfoldersEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_CBZ_SUBFOLDERS, true)

    fun isIndividualChapterCoversEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_INDIVIDUAL_CHAPTER_COVERS, true)

    fun isOnlineSynopsisEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_ONLINE_SYNOPSIS, true)

    // --- Obras Ocultas (Manual, Local + SENTRYweb LAN) ---

    fun isShowHiddenContent(context: Context): Boolean =
        prefs(context).getBoolean(KEY_SHOW_HIDDEN_CONTENT, false)

    fun setShowHiddenContent(context: Context, show: Boolean) {
        prefs(context).edit().putBoolean(KEY_SHOW_HIDDEN_CONTENT, show).apply()
    }

    fun getHiddenSeriesIds(context: Context): Set<String> =
        prefs(context).getStringSet(KEY_HIDDEN_SERIES_IDS, emptySet())?.toSet() ?: emptySet()

    fun isSeriesHidden(context: Context, seriesId: String): Boolean =
        getHiddenSeriesIds(context).contains(seriesId)

    fun setSeriesHidden(context: Context, seriesId: String, hidden: Boolean) {
        val updated = HashSet(getHiddenSeriesIds(context))
        if (hidden) {
            updated.add(seriesId)
        } else {
            updated.remove(seriesId)
        }
        prefs(context).edit().putStringSet(KEY_HIDDEN_SERIES_IDS, updated).apply()
    }

    fun toggleSeriesHidden(context: Context, seriesId: String): Boolean {
        val nextHidden = !isSeriesHidden(context, seriesId)
        setSeriesHidden(context, seriesId, nextHidden)
        return nextHidden
    }

    fun getHiddenSeriesCount(context: Context): Int =
        getHiddenSeriesIds(context).size

    // --- Avanço Automático de Capítulo ---

    fun isAutoNextChapterEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_AUTO_NEXT_CHAPTER, true)

    fun setAutoNextChapterEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_AUTO_NEXT_CHAPTER, enabled).apply()
    }
}
