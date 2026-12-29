package com.cover.reader.data

import android.content.Context
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import com.cover.reader.model.ComicSeries
import com.cover.reader.parser.IBookParser
import com.cover.reader.parser.PdfParser
import com.cover.reader.parser.SentryWebParser
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.File
import java.io.FileOutputStream
import java.io.InputStreamReader
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale
import java.util.zip.GZIPInputStream

/**
 * Cliente HTTP leve e isolado para integração com o servidor SENTRYweb (Raspberry Pi 3 / LAN).
 * Compatível 100% com as rotas REST de PI3 SENTRYweb (`api.go`).
 */
object SentryWebClient {

    @Volatile
    var isLastFetchOnline: Boolean = false
        private set

    @Volatile
    var lastServerVersion: String? = null
        private set

    @Volatile
    var lastRemoteSeriesCount: Int = 0
        private set

    @Volatile
    var lastRemoteFilesCount: Int = 0
        private set

    data class RemoteLibraryResult(
        val series: List<ComicSeries>,
        val inProgressBooks: List<ComicBook>,
        val totalFiles: Int,
        val totalSeries: Int,
        val serverVersion: String
    )

    data class ConnectionTestResult(
        val ok: Boolean,
        val message: String,
        val version: String? = null
    )

    data class ChapterManifest(
        val chapterId: String,
        val pageCount: Int,
        val format: BookFormat,
        val rawUrl: String?
    )

    fun parseFormat(raw: String?): BookFormat {
        return when (raw?.uppercase(Locale.ROOT)?.trim()) {
            "CBR", "RAR" -> BookFormat.CBR
            "PDF" -> BookFormat.PDF
            "EPUB" -> BookFormat.EPUB
            "MOBI" -> BookFormat.MOBI
            "IMG" -> BookFormat.IMG
            else -> BookFormat.CBZ
        }
    }

    fun toDroidState(webState: String?): String? {
        return when (webState?.lowercase(Locale.ROOT)?.trim()) {
            "plan" -> "PLAN"
            "reading" -> "READING"
            "completed" -> "COMPLETED"
            else -> null
        }
    }

    fun toWebState(droidState: String?): String {
        return when (droidState?.uppercase(Locale.ROOT)?.trim()) {
            "READING" -> "reading"
            "COMPLETED" -> "completed"
            else -> "plan"
        }
    }

    fun buildCoverUrl(baseUrl: String, coverHash: String?): String? {
        val h = coverHash?.trim() ?: return null
        if (h.isEmpty()) return null
        return "$baseUrl/api/covers/$h"
    }

    fun makeRemoteBookPath(seriesId: String, chapterId: String): String =
        "sentryweb://$seriesId/$chapterId"

    fun makeRemoteSeriesPath(seriesId: String): String =
        "sentryweb://$seriesId"

    /**
     * Testa a conectividade com um host/porta específico antes de salvar.
     */
    suspend fun testConnection(context: Context, host: String, port: Int): ConnectionTestResult = withContext(Dispatchers.IO) {
        val cleanHost = host.trim().removePrefix("http://").removePrefix("https://").substringBefore("/").substringBefore(":")
        if (cleanHost.isEmpty()) {
            return@withContext ConnectionTestResult(false, context.getString(com.cover.reader.R.string.sw_enter_ip))
        }
        val baseUrl = "http://$cleanHost:$port"
        try {
            val json = httpGetString("$baseUrl/api/library", connectTimeoutMs = 2200, readTimeoutMs = 3000)
                ?: return@withContext ConnectionTestResult(false, context.getString(com.cover.reader.R.string.sw_no_response, cleanHost, port))
            val obj = JSONObject(json)
            val version = obj.optString("version", "1.0")
            val totalSeries = obj.optInt("total_series", 0)
            val totalFiles = obj.optInt("total_files", 0)
            isLastFetchOnline = true
            lastServerVersion = version
            lastRemoteSeriesCount = totalSeries
            lastRemoteFilesCount = totalFiles
            ConnectionTestResult(
                ok = true,
                message = context.getString(com.cover.reader.R.string.sw_connected, version, totalSeries, totalFiles),
                version = version
            )
        } catch (e: Exception) {
            isLastFetchOnline = false
            ConnectionTestResult(false, context.getString(com.cover.reader.R.string.sw_connect_failed, cleanHost, port, e.javaClass.simpleName))
        }
    }

    /**
     * Carrega toda a estante do servidor SENTRYweb em 1 única requisição HTTP rápida.
     * Retorna null silenciosamente se o servidor estiver desligado ou fora da rede local.
     */
    suspend fun fetchLibrary(context: Context): RemoteLibraryResult? = withContext(Dispatchers.IO) {
        if (!AppPrefs.isSentryWebEnabled(context)) {
            isLastFetchOnline = false
            lastRemoteSeriesCount = 0
            lastRemoteFilesCount = 0
            return@withContext null
        }

        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        try {
            val body = httpGetString("$baseUrl/api/library", connectTimeoutMs = 2000, readTimeoutMs = 3500)
                ?: run {
                    isLastFetchOnline = false
                    return@withContext null
                }

            val root = JSONObject(body)
            val version = root.optString("version", "1.0")
            val totalFiles = root.optInt("total_files", 0)
            val totalSeries = root.optInt("total_series", 0)

            val seriesList = mutableListOf<ComicSeries>()
            val seriesArr = root.optJSONArray("series") ?: JSONArray()
            for (i in 0 until seriesArr.length()) {
                val sObj = seriesArr.optJSONObject(i) ?: continue
                val sid = sObj.optString("id", "")
                if (sid.isEmpty()) continue
                val title = sObj.optString("title", "Sem título")
                val coverHash = sObj.optString("cover_hash", "")
                val coverUrl = buildCoverUrl(baseUrl, coverHash)
                val isFav = sObj.optBoolean("is_favorite", false)
                val state = toDroidState(sObj.optString("reading_state", ""))
                val format = parseFormat(sObj.optString("format", "CBZ"))
                val totalCh = sObj.optInt("total_chapters", 1).coerceAtLeast(1)
                val completedCh = sObj.optInt("completed_chapters", 0)
                val pct = sObj.optInt("progress_percent", 0)
                val lastReadAt = sObj.optLong("last_read_at", 0L)
                val nextChId = sObj.optString("next_chapter_id", "")
                val nextChTitle = sObj.optString("next_chapter_title", title)
                val author = sObj.optString("author", "").ifEmpty { null }
                val synopsis = sObj.optString("synopsis", "").ifEmpty { null }
                val genresArr = sObj.optJSONArray("genres")
                val genres = if (genresArr != null && genresArr.length() > 0) {
                    (0 until genresArr.length()).mapNotNull { idx -> genresArr.optString(idx).ifEmpty { null } }
                } else null

                val placeholderBook = ComicBook(
                    id = "sw_$nextChId",
                    title = nextChTitle.ifEmpty { title },
                    filePath = makeRemoteBookPath(sid, nextChId),
                    format = format,
                    coverPath = coverUrl,
                    totalPages = 0,
                    currentPage = if (pct > 0 && completedCh == 0) 1 else 0,
                    lastReadTime = lastReadAt,
                    isFavorite = isFav,
                    isFinished = completedCh >= totalCh && totalCh > 0,
                    fileSize = 0L,
                    favoriteReadingState = state
                )

                val comicSeries = ComicSeries(
                    folderPath = makeRemoteSeriesPath(sid),
                    title = title,
                    books = mutableListOf(placeholderBook),
                    remoteTotalChapters = totalCh,
                    remoteCompletedChapters = completedCh,
                    remoteProgressPercent = pct,
                    remoteChaptersLoaded = false,
                    remoteSynopsis = synopsis,
                    remoteAuthor = author,
                    remoteGenres = genres
                )
                comicSeries.recomputeStats()
                seriesList.add(comicSeries)
            }

            val inProgressList = mutableListOf<ComicBook>()
            val progArr = root.optJSONArray("in_progress") ?: JSONArray()
            for (i in 0 until progArr.length()) {
                val pObj = progArr.optJSONObject(i) ?: continue
                val sid = pObj.optString("series_id", "")
                val chId = pObj.optString("chapter_id", "")
                if (sid.isEmpty() || chId.isEmpty()) continue
                val chTitle = pObj.optString("chapter_title", "")
                val serTitle = pObj.optString("series_title", "")
                val displayTitle = if (chTitle.isNotEmpty() && !chTitle.equals(serTitle, ignoreCase = true)) {
                    "$serTitle • $chTitle"
                } else {
                    chTitle.ifEmpty { serTitle }
                }
                val coverUrl = buildCoverUrl(baseUrl, pObj.optString("cover_hash", ""))
                val format = parseFormat(pObj.optString("format", "CBZ"))
                val curPage = pObj.optInt("current_page", 1)
                val pageCount = pObj.optInt("page_count", 0)
                val lastReadAt = pObj.optLong("last_read_at", 0L)

                inProgressList.add(
                    ComicBook(
                        id = "sw_$chId",
                        title = displayTitle,
                        filePath = makeRemoteBookPath(sid, chId),
                        format = format,
                        coverPath = coverUrl,
                        totalPages = pageCount,
                        currentPage = curPage,
                        lastReadTime = lastReadAt,
                        isFavorite = false,
                        isFinished = false,
                        fileSize = 0L,
                        favoriteReadingState = "READING"
                    )
                )
            }

            isLastFetchOnline = true
            lastServerVersion = version
            lastRemoteSeriesCount = totalSeries
            lastRemoteFilesCount = totalFiles

            RemoteLibraryResult(
                series = seriesList,
                inProgressBooks = inProgressList,
                totalFiles = totalFiles,
                totalSeries = totalSeries,
                serverVersion = version
            )
        } catch (e: Exception) {
            android.util.Log.d("SENTRYweb", "Servidor LAN inacessível: ${e.message}")
            isLastFetchOnline = false
            null
        }
    }

    /**
     * Busca os detalhes completos e todos os capítulos de uma série remota.
     */
    suspend fun fetchSeriesDetail(context: Context, seriesId: String): ComicSeries? = withContext(Dispatchers.IO) {
        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        try {
            val body = httpGetString("$baseUrl/api/series/$seriesId", connectTimeoutMs = 2500, readTimeoutMs = 5000)
                ?: return@withContext null
            val root = JSONObject(body)
            val sObj = root.optJSONObject("series") ?: return@withContext null
            val chArr = root.optJSONArray("chapters") ?: JSONArray()

            val title = sObj.optString("title", "Sem título")
            val seriesCoverUrl = buildCoverUrl(baseUrl, sObj.optString("cover_hash", ""))
            val isFav = sObj.optBoolean("is_favorite", false)
            val state = toDroidState(sObj.optString("reading_state", ""))
            val synopsis = sObj.optString("synopsis", "").ifEmpty { null }
            val author = sObj.optString("author", "").ifEmpty { null }
            val genresArr = sObj.optJSONArray("genres")
            val genres = if (genresArr != null && genresArr.length() > 0) {
                (0 until genresArr.length()).mapNotNull { idx -> genresArr.optString(idx).ifEmpty { null } }
            } else null

            val books = mutableListOf<ComicBook>()
            for (i in 0 until chArr.length()) {
                val c = chArr.optJSONObject(i) ?: continue
                val chId = c.optString("id", "")
                if (chId.isEmpty()) continue
                val chTitle = c.optString("title", "Capítulo ${i + 1}")
                val fmt = parseFormat(c.optString("format", "CBZ"))
                val chCover = buildCoverUrl(baseUrl, c.optString("cover_hash", "")) ?: seriesCoverUrl
                val pageCount = c.optInt("page_count", 0)
                val curPage = c.optInt("current_page", 0)
                val isDone = c.optBoolean("is_completed", false)
                val lastRead = c.optLong("last_read_at", 0L)
                val fileSize = c.optLong("file_size", 0L)

                books.add(
                    ComicBook(
                        id = "sw_$chId",
                        title = chTitle,
                        filePath = makeRemoteBookPath(seriesId, chId),
                        format = fmt,
                        coverPath = chCover,
                        totalPages = pageCount,
                        currentPage = curPage,
                        lastReadTime = lastRead,
                        isFavorite = isFav,
                        isFinished = isDone,
                        fileSize = fileSize,
                        favoriteReadingState = state
                    )
                )
            }

            val series = ComicSeries(
                folderPath = makeRemoteSeriesPath(seriesId),
                title = title,
                books = books,
                remoteTotalChapters = books.size,
                remoteCompletedChapters = books.count { it.isFinishedComputed },
                remoteProgressPercent = -1,
                remoteChaptersLoaded = true,
                remoteSynopsis = synopsis,
                remoteAuthor = author,
                remoteGenres = genres
            )
            series.recomputeStats()
            series
        } catch (e: Exception) {
            android.util.Log.e("SENTRYweb", "Erro ao carregar detalhes de $seriesId: ${e.message}")
            null
        }
    }

    /**
     * Busca o manifesto do capítulo (page_count real + formato + raw_url).
     */
    fun fetchChapterManifestSync(context: Context, chapterId: String): ChapterManifest? {
        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        return try {
            val body = httpGetString("$baseUrl/api/chapters/$chapterId/manifest", connectTimeoutMs = 3000, readTimeoutMs = 8000)
                ?: return null
            val obj = JSONObject(body)
            val pageCount = obj.optInt("page_count", 0)
            val format = parseFormat(obj.optString("format", "CBZ"))
            val rawUrl = obj.optString("raw_url", "").ifEmpty { null }
            ChapterManifest(chapterId, pageCount, format, rawUrl)
        } catch (e: Exception) {
            android.util.Log.e("SENTRYweb", "Erro manifesto $chapterId: ${e.message}")
            null
        }
    }

    /**
     * Baixa os bytes de uma página (CBZ/CBR/IMG) via streaming do servidor SENTRYweb.
     */
    fun downloadPageBytesSync(context: Context, chapterId: String, pageIndex: Int): ByteArray? {
        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        val urlStr = "$baseUrl/api/chapters/$chapterId/page/$pageIndex"
        return try {
            val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 3500
                readTimeout = 12000
                useCaches = true
            }
            try {
                if (conn.responseCode != HttpURLConnection.HTTP_OK) return null
                conn.inputStream.use { it.readBytes() }
            } finally {
                conn.disconnect()
            }
        } catch (e: Exception) {
            android.util.Log.e("SENTRYweb", "Erro página $pageIndex de $chapterId: ${e.message}")
            null
        }
    }

    /**
     * Cria o IBookParser adequado para um capítulo remoto do SENTRYweb:
     * - CBZ / CBR / IMG -> SentryWebParser (streaming página a página)
     * - PDF -> baixa para cache local (reutilizável) e abre com PdfParser nativo
     */
    fun createRemoteParser(context: Context, book: ComicBook): IBookParser? {
        val chId = book.remoteChapterId ?: return null
        val manifest = fetchChapterManifestSync(context, chId) ?: return null

        return when (manifest.format) {
            BookFormat.CBZ, BookFormat.CBR, BookFormat.IMG -> {
                if (manifest.pageCount <= 0) null
                else SentryWebParser(context.applicationContext, chId, manifest.pageCount)
            }
            BookFormat.PDF -> {
                val cachedPdf = downloadRawPdfToCacheSync(context, chId) ?: return null
                PdfParser(cachedPdf)
            }
            BookFormat.EPUB, BookFormat.MOBI -> {
                // O SENTRYweb serve EPUB/MOBI via assets HTML/CSS (para browser); ainda não expõe /raw.
                null
            }
        }
    }

    private fun downloadRawPdfToCacheSync(context: Context, chapterId: String): File? {
        val cacheDir = File(context.cacheDir, "sentryweb_pdf").apply { if (!exists()) mkdirs() }
        val target = File(cacheDir, "${chapterId.replace(Regex("[^a-zA-Z0-9_-]"), "_")}.pdf")
        if (target.exists() && target.length() > 1024L) {
            return target
        }

        // Mantém no máximo 5 PDFs remotos em cache para poupar espaço no celular
        cacheDir.listFiles()?.sortedBy { it.lastModified() }?.let { files ->
            if (files.size >= 5) {
                files.take(files.size - 4).forEach { it.delete() }
            }
        }

        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        val urlStr = "$baseUrl/api/chapters/$chapterId/raw"
        return try {
            val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 4000
                readTimeout = 30000
            }
            try {
                if (conn.responseCode != HttpURLConnection.HTTP_OK) return null
                val tmp = File(cacheDir, "${target.name}.tmp")
                conn.inputStream.use { input ->
                    FileOutputStream(tmp).use { out ->
                        input.copyTo(out)
                    }
                }
                if (tmp.exists() && tmp.length() > 0L) {
                    tmp.renameTo(target)
                    target
                } else {
                    tmp.delete()
                    null
                }
            } finally {
                conn.disconnect()
            }
        } catch (e: Exception) {
            android.util.Log.e("SENTRYweb", "Erro ao baixar PDF remoto $chapterId: ${e.message}")
            null
        }
    }

    /**
     * Sincroniza progresso de leitura de volta para o SENTRYweb (POST /api/chapters/:id/progress).
     */
    suspend fun syncChapterProgress(
        context: Context,
        chapterId: String,
        currentPage: Int,
        pageCount: Int,
        isCompleted: Boolean? = null,
        deltaSec: Int = 0,
        deltaPages: Int = 0
    ): Boolean = withContext(Dispatchers.IO) {
        if (!AppPrefs.isSentryWebEnabled(context)) return@withContext false
        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        val payload = JSONObject().apply {
            put("current_page", currentPage)
            if (pageCount > 0) put("page_count", pageCount)
            if (isCompleted != null) put("is_completed", isCompleted)
            if (deltaSec > 0) put("delta_sec", deltaSec)
            if (deltaPages > 0) put("delta_pages", deltaPages)
        }
        httpSendJson("POST", "$baseUrl/api/chapters/$chapterId/progress", payload.toString())
    }

    /**
     * Sincroniza favorito, status ou marcar/desmarcar todos os capítulos com o SENTRYweb (PATCH /api/series/:id).
     */
    suspend fun patchSeries(
        context: Context,
        seriesId: String,
        isFavorite: Boolean? = null,
        readingStateDroid: String? = null,
        action: String? = null
    ): Boolean = withContext(Dispatchers.IO) {
        if (!AppPrefs.isSentryWebEnabled(context)) return@withContext false
        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        val payload = JSONObject().apply {
            if (isFavorite != null) put("is_favorite", isFavorite)
            if (readingStateDroid != null) put("reading_state", toWebState(readingStateDroid))
            if (action != null) put("action", action)
        }
        httpSendJson("PATCH", "$baseUrl/api/series/$seriesId", payload.toString())
    }

    /**
     * Solicita re-scan de metadados da série no servidor SENTRYweb.
     */
    suspend fun rescanSeriesMetadata(context: Context, seriesId: String): Boolean = withContext(Dispatchers.IO) {
        if (!AppPrefs.isSentryWebEnabled(context)) return@withContext false
        val baseUrl = AppPrefs.getSentryWebBaseUrl(context)
        val payload = JSONObject().apply {
            put("force_refresh", true)
        }
        httpSendJson("POST", "$baseUrl/api/series/$seriesId/metadata", payload.toString(), readTimeoutMs = 12000)
    }

    // --- Helpers HTTP internos ---

    private fun httpGetString(urlStr: String, connectTimeoutMs: Int, readTimeoutMs: Int): String? {
        val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = connectTimeoutMs
            readTimeout = readTimeoutMs
            setRequestProperty("Accept", "application/json")
            setRequestProperty("Accept-Encoding", "gzip")
        }
        return try {
            if (conn.responseCode !in 200..299) return null
            val rawStream = conn.inputStream
            val stream = if ("gzip".equals(conn.contentEncoding, ignoreCase = true)) {
                GZIPInputStream(rawStream)
            } else {
                rawStream
            }
            BufferedReader(InputStreamReader(stream, Charsets.UTF_8)).use { it.readText() }
        } finally {
            conn.disconnect()
        }
    }

    private fun httpSendJson(
        method: String,
        urlStr: String,
        jsonBody: String,
        connectTimeoutMs: Int = 2500,
        readTimeoutMs: Int = 5000
    ): Boolean {
        return try {
            val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                requestMethod = method
                connectTimeout = connectTimeoutMs
                readTimeout = readTimeoutMs
                doOutput = true
                setRequestProperty("Content-Type", "application/json; charset=utf-8")
                setRequestProperty("Accept", "application/json")
            }
            try {
                OutputStreamWriter(conn.outputStream, Charsets.UTF_8).use { writer ->
                    writer.write(jsonBody)
                    writer.flush()
                }
                conn.responseCode in 200..299
            } finally {
                conn.disconnect()
            }
        } catch (e: Exception) {
            android.util.Log.e("SENTRYweb", "Erro $method $urlStr: ${e.message}")
            false
        }
    }
}
