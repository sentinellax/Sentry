package com.cover.reader.data

import android.content.Context
import com.cover.reader.model.SynopsisMetadata
import com.google.gson.Gson
import com.google.gson.JsonArray
import com.google.gson.JsonElement
import com.google.gson.JsonObject
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.security.MessageDigest
import java.util.Locale

/**
 * Especialista em Metadados de Mídias Asiáticas (Mangá, Manhwa, Manhua e Light Novels).
 *
 * Aplica estritamente três regras essenciais:
 * 1. Separação Estrita por Temporadas/Subtítulos: Trata subtítulos e sequências como registros únicos (ex: The Breaker, The Breaker: New Waves, The Breaker: Eternal Force).
 * 2. Prioridade Crítica para a Mídia Original: Ano e status correspondem ao quadrinho/webtoon original, nunca ao anime ou spin-offs (ex: Solo Leveling = 2018 Concluído).
 * 3. Fallback por ID Único: Injeção direta de ID do AniList, MyAnimeList ou MangaDex ([al:123], [mal:123], [md:uuid]).
 */
class MetadataService(private val context: Context) {

    private val gson = Gson()
    private val cacheDir = File(context.filesDir, "synopsis_cache").apply { mkdirs() }

    fun cleanTitle(rawTitle: String): String {
        var clean = rawTitle
            // Preserva tags de ID como [al:123], [mal:123], [md:uuid] e remove outras tags como [Scan-BR], [Digital]
            .replace(Regex("\\[(?!al:|anilist:|mal:|mal-|md:|mangadex:)[^\\]]*\\]"), " ")
            // Remove anos entre parênteses como (2020) mas preserva subtítulos
            .replace(Regex("\\(\\s*\\d{4}\\s*\\)"), " ")
            .replace(Regex("\\((?!new waves|eternal force|ragnarok)[^\\)]*\\)", RegexOption.IGNORE_CASE), " ")
            .replace('_', ' ')

        // Padroniza separadores de subtítulo para comparação precisa
        clean = clean.replace(Regex("\\s*-\\s*"), " - ")
        clean = clean.replace(Regex("\\s*:\\s*"), ": ")

        // Remove marcadores de volume e capítulo (ex: "Vol 12", "Cap 04", "Chapter 10", "v01", "c02")
        clean = clean.replace(Regex("(?i)\\b(vol|volume|cap|capitulo|chapter|v|c)\\.?\\s*\\d+(\\.\\d+)?\\b"), " ")
        // Remove formatos de arquivo e marcadores comuns
        clean = clean.replace(Regex("(?i)\\b(scan|ptbr|pt-br|digital|hq|manga|cbr|cbz|pdf|epub)\\b"), " ")
        clean = clean.replace(Regex("\\s+"), " ").trim()

        return clean.ifEmpty { rawTitle.trim() }
    }

    private fun getCacheFile(query: String): File {
        val md5 = MessageDigest.getInstance("MD5").digest(query.lowercase(Locale.ROOT).toByteArray())
            .joinToString("") { "%02x".format(it) }
        return File(cacheDir, "$md5.json")
    }

    suspend fun getMetadata(title: String, customQuery: String? = null, forceRefresh: Boolean = false): SynopsisMetadata? = withContext(Dispatchers.IO) {
        val rawQuery = customQuery?.trim()?.ifEmpty { null } ?: cleanTitle(title)
        if (rawQuery.length < 2) return@withContext null

        val cacheFile = getCacheFile(rawQuery)
        if (!forceRefresh && cacheFile.exists()) {
            try {
                val json = cacheFile.readText()
                val cached = gson.fromJson(json, SynopsisMetadata::class.java)
                if (cached != null && cached.synopsis.isNotBlank()) {
                    return@withContext cached
                }
            } catch (e: Exception) {
                e.printStackTrace()
            }
        }

        // --- REGRA 3: Extração e Consulta Direta por ID Único ---
        val explicitAniListId = extractTagId(rawQuery, listOf("al:", "anilist:"))
        val explicitMalId = extractTagId(rawQuery, listOf("mal:", "mal-"))
        val explicitMangaDexId = extractMangaDexUuid(rawQuery)

        var metadata: SynopsisMetadata? = null

        // 1. Busca por ID direto no AniList
        if (explicitAniListId != null) {
            metadata = fetchFromAniListById(explicitAniListId, rawQuery)
        }
        // 2. Busca por ID direto no MyAnimeList
        if (metadata == null && explicitMalId != null) {
            metadata = fetchFromJikanMALById(explicitMalId, rawQuery)
        }
        // 3. Busca por ID direto no MangaDex
        if (metadata == null && explicitMangaDexId != null) {
            metadata = fetchFromMangaDexById(explicitMangaDexId, rawQuery)
        }

        // Se não foi fornecido ID direto, executa a busca com separação estrita por subtítulo e mídia original
        val cleanSearch = stripIdTags(rawQuery)

        // Motor 1: AniList GraphQL (Referência global para Manhwa/Manga/Manhua com separação de linhagem)
        if (metadata == null) {
            metadata = fetchFromAniList(cleanSearch)
        }

        // Motor 2: MangaDex (Excelente para traduções PT-BR nativas e metadados de quadrinhos)
        if (metadata == null) {
            metadata = fetchFromMangaDex(cleanSearch)
        } else if (metadata.synopsis.isNotBlank() && !metadata.source.contains("PT-BR", ignoreCase = true)) {
            // Se o AniList achou mas está em inglês, tenta enriquecer com sinopse em português do MangaDex
            val mdCheck = fetchFromMangaDex(cleanSearch)
            if (mdCheck != null && mdCheck.source.contains("PT-BR", ignoreCase = true)) {
                metadata = metadata.copy(synopsis = mdCheck.synopsis, source = "AniList + MangaDex (PT-BR)")
            }
        }

        // Motor 3: MyAnimeList (Jikan v4 Manga API)
        if (metadata == null) {
            metadata = fetchFromJikanMAL(cleanSearch)
        }

        if (metadata != null && metadata.synopsis.isNotBlank()) {
            try {
                cacheFile.writeText(gson.toJson(metadata))
            } catch (e: Exception) {
                e.printStackTrace()
            }
        }

        return@withContext metadata
    }

    // ==========================================
    // --- MOTOR 1: AniList GraphQL API ---
    // ==========================================

    private fun JsonElement?.asStringOrNull(): String? {
        return if (this != null && !this.isJsonNull && this.isJsonPrimitive) {
            try { this.asString } catch (e: Exception) { null }
        } else null
    }

    private fun JsonElement?.asIntOrNull(): Int? {
        return if (this != null && !this.isJsonNull && this.isJsonPrimitive) {
            try { this.asInt } catch (e: Exception) { null }
        } else null
    }

    private fun fetchFromAniList(query: String): SynopsisMetadata? {
        return try {
            val graphql = """
                query (${'$'}search: String) {
                  Page(page: 1, perPage: 6) {
                    media(search: ${'$'}search, type: MANGA, format_in: [MANGA, ONE_SHOT, NOVEL]) {
                      id
                      title { romaji english native }
                      format
                      countryOfOrigin
                      status
                      startDate { year }
                      genres
                      description(asHtml: false)
                      staff(perPage: 5) {
                        edges {
                          role
                          node { name { full } }
                        }
                      }
                    }
                  }
                }
            """.trimIndent()

            val bodyJson = JsonObject().apply {
                addProperty("query", graphql)
                val vars = JsonObject().apply { addProperty("search", query) }
                add("variables", vars)
            }

            val responseText = executePostJson("https://graphql.anilist.co", bodyJson.toString()) ?: return null
            val root = gson.fromJson(responseText, JsonObject::class.java)
            val mediaArray = root.getAsJsonObject("data")
                ?.getAsJsonObject("Page")
                ?.getAsJsonArray("media") ?: return null

            var bestMedia: JsonObject? = null
            var bestScore = -1.0
            var bestYear = Int.MAX_VALUE

            for (i in 0 until mediaArray.size()) {
                val media = mediaArray.get(i).asJsonObject
                val rawDesc = media.get("description").asStringOrNull().orEmpty()
                if (rawDesc.isBlank()) continue

                val titles = media.getAsJsonObject("title")
                val romaji = titles?.get("romaji").asStringOrNull().orEmpty()
                val english = titles?.get("english").asStringOrNull().orEmpty()
                val nativeTitle = titles?.get("native").asStringOrNull().orEmpty()

                val year = media.getAsJsonObject("startDate")?.get("year").asIntOrNull() ?: 9999

                // Calcula a precisão estrita do título e de subtítulo
                val score = maxOf(
                    calculateTitlePrecision(query, romaji),
                    calculateTitlePrecision(query, english),
                    calculateTitlePrecision(query, nativeTitle)
                )

                if (score >= 0.45) {
                    if (score > bestScore || (score == bestScore && year < bestYear)) {
                        bestScore = score
                        bestYear = year
                        bestMedia = media
                    }
                }
            }

            val chosen = bestMedia ?: return null
            android.util.Log.d("MetadataService", "AniList chosen for '$query': id=${chosen.get("id").asStringOrNull()}, score=$bestScore")
            parseAniListMedia(chosen, query)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun fetchFromAniListById(id: Int, originalQuery: String): SynopsisMetadata? {
        return try {
            val graphql = """
                query (${'$'}id: Int) {
                  Media(id: ${'$'}id, type: MANGA) {
                    id
                    title { romaji english native }
                    format
                    countryOfOrigin
                    status
                    startDate { year }
                    genres
                    description(asHtml: false)
                    staff(perPage: 5) {
                      edges {
                        role
                        node { name { full } }
                      }
                    }
                  }
                }
            """.trimIndent()

            val bodyJson = JsonObject().apply {
                addProperty("query", graphql)
                val vars = JsonObject().apply { addProperty("id", id) }
                add("variables", vars)
            }

            val responseText = executePostJson("https://graphql.anilist.co", bodyJson.toString()) ?: return null
            val root = gson.fromJson(responseText, JsonObject::class.java)
            val media = root.getAsJsonObject("data")?.getAsJsonObject("Media") ?: return null
            parseAniListMedia(media, originalQuery)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun parseAniListMedia(media: JsonObject, query: String): SynopsisMetadata? {
        val titles = media.getAsJsonObject("title")
        val english = titles?.get("english").asStringOrNull()
        val romaji = titles?.get("romaji").asStringOrNull()
        val titleDisplay = english ?: romaji ?: query

        val rawDesc = media.get("description").asStringOrNull().orEmpty()
        if (rawDesc.isBlank()) return null

        val statusRaw = media.get("status").asStringOrNull()
        val statusPt = when (statusRaw) {
            "FINISHED" -> "Concluído"
            "RELEASING" -> "Em Lançamento"
            "HIATUS" -> "Em Hiato"
            "CANCELLED" -> "Cancelado"
            else -> null
        }

        // REGRA 2: Origem da linhagem - data de lançamento original da publicação do quadrinho
        val year = media.getAsJsonObject("startDate")?.get("year").asStringOrNull()

        // Autores / Ilustradores
        var authorName: String? = null
        val staffEdges = media.getAsJsonObject("staff")?.getAsJsonArray("edges")
        if (staffEdges != null && staffEdges.size() > 0) {
            val names = mutableListOf<String>()
            for (i in 0 until staffEdges.size()) {
                val edge = staffEdges.get(i).asJsonObject
                val role = edge.get("role").asStringOrNull().orEmpty()
                val name = edge.getAsJsonObject("node")?.getAsJsonObject("name")?.get("full").asStringOrNull()
                if (name != null && (role.contains("Story", ignoreCase = true) || role.contains("Art", ignoreCase = true) || role.contains("Original", ignoreCase = true))) {
                    names.add(name)
                }
            }
            if (names.isNotEmpty()) {
                authorName = names.distinct().take(2).joinToString(" • ")
            }
        }

        // Gêneros
        val genres = mutableListOf<String>()
        val genresArray = media.getAsJsonArray("genres")
        if (genresArray != null) {
            for (g in 0 until genresArray.size()) {
                val gStr = genresArray.get(g).asStringOrNull()
                if (gStr != null) {
                    genres.add(translateGenre(gStr))
                }
            }
        }

        val cleanedDesc = cleanDescription(rawDesc)
        val ptDesc = translateToPortuguese(cleanedDesc)

        return SynopsisMetadata(
            title = titleDisplay,
            cleanSearchQuery = query,
            synopsis = cleanDescription(ptDesc.ifEmpty { cleanedDesc }),
            genres = genres.distinct().take(5),
            status = statusPt,
            author = authorName,
            year = year,
            source = "AniList"
        )
    }

    // ==========================================
    // --- MOTOR 2: MangaDex API ---
    // ==========================================

    private fun fetchFromMangaDex(query: String): SynopsisMetadata? {
        return try {
            val encoded = URLEncoder.encode(query, "UTF-8")
            val url = URL("https://api.mangadex.org/manga?title=$encoded&limit=6&includes[]=author&contentRating[]=safe&contentRating[]=suggestive")
            val conn = (url.openConnection() as HttpURLConnection).apply {
                connectTimeout = 6000
                readTimeout = 8000
                setRequestProperty("User-Agent", "SENTRYdroid/1.5.6 (Android)")
            }

            if (conn.responseCode != 200) return null
            val responseText = conn.inputStream.bufferedReader().use { it.readText() }
            val root = gson.fromJson(responseText, JsonObject::class.java)
            val dataArray = root.getAsJsonArray("data") ?: return null

            var bestItem: JsonObject? = null
            var bestScore = -1.0
            var bestYear = Int.MAX_VALUE

            for (i in 0 until dataArray.size()) {
                val item = dataArray.get(i).asJsonObject
                val attributes = item.getAsJsonObject("attributes") ?: continue
                val descObj = attributes.getAsJsonObject("description") ?: continue
                val ptBr = descObj.get("pt-br").asStringOrNull().orEmpty()
                val pt = descObj.get("pt").asStringOrNull().orEmpty()
                val en = descObj.get("en").asStringOrNull().orEmpty()
                if (ptBr.isBlank() && pt.isBlank() && en.isBlank()) continue

                val titleObj = attributes.getAsJsonObject("title") ?: continue
                val enTitle = titleObj.get("en").asStringOrNull().orEmpty()
                val jaRoTitle = titleObj.get("ja-ro").asStringOrNull().orEmpty()

                val year = attributes.get("year").asIntOrNull() ?: 9999

                val score = maxOf(
                    calculateTitlePrecision(query, enTitle),
                    calculateTitlePrecision(query, jaRoTitle)
                )

                if (score >= 0.45) {
                    if (score > bestScore || (score == bestScore && year < bestYear)) {
                        bestScore = score
                        bestYear = year
                        bestItem = item
                    }
                }
            }

            val chosen = bestItem ?: return null
            parseMangaDexItem(chosen, query)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun fetchFromMangaDexById(uuid: String, query: String): SynopsisMetadata? {
        return try {
            val url = URL("https://api.mangadex.org/manga/$uuid?includes[]=author")
            val conn = (url.openConnection() as HttpURLConnection).apply {
                connectTimeout = 6000
                readTimeout = 8000
                setRequestProperty("User-Agent", "SENTRYdroid/1.5.6 (Android)")
            }

            if (conn.responseCode != 200) return null
            val responseText = conn.inputStream.bufferedReader().use { it.readText() }
            val root = gson.fromJson(responseText, JsonObject::class.java)
            val item = root.getAsJsonObject("data") ?: return null
            parseMangaDexItem(item, query)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun parseMangaDexItem(item: JsonObject, query: String): SynopsisMetadata? {
        val attributes = item.getAsJsonObject("attributes") ?: return null
        val descObj = attributes.getAsJsonObject("description") ?: return null

        val ptDesc = descObj.get("pt-br").asStringOrNull() ?: descObj.get("pt").asStringOrNull()

        val titleEn = attributes.getAsJsonObject("title")?.let {
            it.get("en").asStringOrNull() ?: it.entrySet().firstOrNull()?.value.asStringOrNull()
        } ?: query

        val genres = mutableListOf<String>()
        val tagsArray = attributes.getAsJsonArray("tags")
        if (tagsArray != null) {
            for (t in 0 until tagsArray.size()) {
                val tagObj = tagsArray.get(t).asJsonObject
                val group = tagObj.getAsJsonObject("attributes")?.get("group").asStringOrNull()
                if (group == "genre" || group == "theme") {
                    val nameEn = tagObj.getAsJsonObject("attributes")?.getAsJsonObject("name")?.get("en").asStringOrNull()
                    if (nameEn != null) genres.add(translateGenre(nameEn))
                }
            }
        }

        val statusRaw = attributes.get("status").asStringOrNull()
        val statusPt = when (statusRaw) {
            "ongoing" -> "Em Lançamento"
            "completed" -> "Concluído"
            "hiatus" -> "Em Hiato"
            "cancelled" -> "Cancelado"
            else -> null
        }

        val year = attributes.get("year").asStringOrNull()

        var authorName: String? = null
        val relationships = item.getAsJsonArray("relationships")
        if (relationships != null) {
            for (r in 0 until relationships.size()) {
                val relObj = relationships.get(r).asJsonObject
                if (relObj.get("type").asStringOrNull() == "author") {
                    authorName = relObj.getAsJsonObject("attributes")?.get("name").asStringOrNull()
                    if (authorName != null) break
                }
            }
        }

        val enDesc = descObj.get("en").asStringOrNull()

        return if (!ptDesc.isNullOrBlank()) {
            SynopsisMetadata(
                title = titleEn,
                cleanSearchQuery = query,
                synopsis = cleanDescription(ptDesc),
                genres = genres.distinct().take(5),
                status = statusPt,
                author = authorName,
                year = year,
                source = "MangaDex (PT-BR)"
            )
        } else if (!enDesc.isNullOrBlank()) {
            val translated = translateToPortuguese(enDesc)
            SynopsisMetadata(
                title = titleEn,
                cleanSearchQuery = query,
                synopsis = cleanDescription(translated.ifEmpty { enDesc }),
                genres = genres.distinct().take(5),
                status = statusPt,
                author = authorName,
                year = year,
                source = "MangaDex"
            )
        } else {
            null
        }
    }

    // ==========================================
    // --- MOTOR 3: MyAnimeList (Jikan v4 Manga API) ---
    // ==========================================

    private fun fetchFromJikanMAL(query: String): SynopsisMetadata? {
        return try {
            val encoded = URLEncoder.encode(query, "UTF-8")
            val url = URL("https://api.jikan.moe/v4/manga?q=$encoded&limit=5")
            val conn = (url.openConnection() as HttpURLConnection).apply {
                connectTimeout = 6000
                readTimeout = 8000
                setRequestProperty("User-Agent", "SENTRYdroid/1.5.6 (Android)")
            }

            if (conn.responseCode != 200) return null
            val responseText = conn.inputStream.bufferedReader().use { it.readText() }
            val root = gson.fromJson(responseText, JsonObject::class.java)
            val dataArray = root.getAsJsonArray("data") ?: return null

            var bestItem: JsonObject? = null
            var bestScore = -1.0
            var bestYear = Int.MAX_VALUE

            for (i in 0 until dataArray.size()) {
                val item = dataArray.get(i).asJsonObject
                val enSynopsis = item.get("synopsis").asStringOrNull().orEmpty()
                if (enSynopsis.isBlank()) continue

                val title = item.get("title").asStringOrNull().orEmpty()
                val titleEng = item.get("title_english").asStringOrNull().orEmpty()

                val year = item.getAsJsonObject("published")
                    ?.getAsJsonObject("prop")
                    ?.getAsJsonObject("from")
                    ?.get("year").asIntOrNull() ?: 9999

                val score = maxOf(
                    calculateTitlePrecision(query, title),
                    calculateTitlePrecision(query, titleEng)
                )

                if (score >= 0.45) {
                    if (score > bestScore || (score == bestScore && year < bestYear)) {
                        bestScore = score
                        bestYear = year
                        bestItem = item
                    }
                }
            }

            val chosen = bestItem ?: return null
            parseJikanItem(chosen, query)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun fetchFromJikanMALById(id: Int, query: String): SynopsisMetadata? {
        return try {
            val url = URL("https://api.jikan.moe/v4/manga/$id")
            val conn = (url.openConnection() as HttpURLConnection).apply {
                connectTimeout = 6000
                readTimeout = 8000
                setRequestProperty("User-Agent", "SENTRYdroid/1.5.6 (Android)")
            }

            if (conn.responseCode != 200) return null
            val responseText = conn.inputStream.bufferedReader().use { it.readText() }
            val root = gson.fromJson(responseText, JsonObject::class.java)
            val item = root.getAsJsonObject("data") ?: return null
            parseJikanItem(item, query)
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun parseJikanItem(item: JsonObject, query: String): SynopsisMetadata? {
        val title = item.get("title").asStringOrNull() ?: query
        val enSynopsis = item.get("synopsis").asStringOrNull() ?: return null
        if (enSynopsis.isBlank()) return null

        val statusRaw = item.get("status").asStringOrNull()
        val statusPt = when (statusRaw) {
            "Publishing" -> "Em Lançamento"
            "Finished" -> "Concluído"
            "On Hiatus" -> "Em Hiato"
            "Discontinued" -> "Descontinuado"
            else -> null
        }

        // REGRA 2: Ano original do quadrinho no MAL
        val year = item.getAsJsonObject("published")
            ?.getAsJsonObject("prop")
            ?.getAsJsonObject("from")
            ?.get("year").asStringOrNull()

        val genres = mutableListOf<String>()
        val genresArray = item.getAsJsonArray("genres")
        if (genresArray != null) {
            for (g in 0 until genresArray.size()) {
                val gName = genresArray.get(g).asJsonObject.get("name").asStringOrNull()
                if (gName != null) genres.add(translateGenre(gName))
            }
        }

        var authorName: String? = null
        val authorsArray = item.getAsJsonArray("authors")
        if (authorsArray != null && authorsArray.size() > 0) {
            authorName = authorsArray.get(0).asJsonObject.get("name").asStringOrNull()
        }

        val translatedSynopsis = translateToPortuguese(enSynopsis)

        return SynopsisMetadata(
            title = title,
            cleanSearchQuery = query,
            synopsis = cleanDescription(translatedSynopsis.ifEmpty { enSynopsis }),
            genres = genres.distinct().take(5),
            status = statusPt,
            author = authorName,
            year = year,
            source = "MyAnimeList"
        )
    }

    // ==========================================
    // --- REGRAS 1 & 2: Cálculo de Precisão e Subtítulos ---
    // ==========================================

    /**
     * Calcula a precisão entre o que foi buscado e o candidato.
     * Aplica a REGRA 1 (Separação Estrita por Temporadas/Subtítulos):
     * - Se a busca tem subtítulo (ex: "New Waves"), o candidato TEM que conter esse subtítulo.
     * - Se a busca NÃO tem subtítulo, o candidato com subtítulos extras é penalizado.
     */
    fun calculateTitlePrecision(query: String, candidateTitle: String): Double {
        if (candidateTitle.isBlank() || query.isBlank()) return 0.0

        val qNorm = normalizeForMatch(query)
        val cNorm = normalizeForMatch(candidateTitle)

        if (qNorm == cNorm) return 1.0

        // Extrai tokens de subtítulo significativos (ex: new waves, eternal force, ragnarok, re, season 2, etc.)
        val knownSubtitleCues = listOf(
            "new waves", "eternal force", "ragnarok", "re", ":re", "season 2", "season 3", "season 4",
            "part 2", "part 3", "shippuden", "brotherhood", "before the fall", "side story", "gaiden"
        )

        for (cue in knownSubtitleCues) {
            val qHasCue = qNorm.contains(cue)
            val cHasCue = cNorm.contains(cue)

            // Se o usuário procurou explicitamente o subtítulo mas o candidato NÃO tem, rejeita (0.0)
            if (qHasCue && !cHasCue) {
                return 0.0
            }
            // Se o usuário NÃO procurou o subtítulo mas o candidato É uma sequência/spin-off, penaliza fortemente
            if (!qHasCue && cHasCue) {
                return 0.2
            }
        }

        // Token Overlap (Jaccard)
        val qTokens = qNorm.split(" ").filter { it.length > 1 }.toSet()
        val cTokens = cNorm.split(" ").filter { it.length > 1 }.toSet()

        if (qTokens.isEmpty() || cTokens.isEmpty()) return 0.0

        val intersection = qTokens.intersect(cTokens).size
        val union = qTokens.union(cTokens).size

        var score = intersection.toDouble() / union.toDouble()

        // Bônus se um começa com o outro
        if (cNorm.startsWith(qNorm) || qNorm.startsWith(cNorm)) {
            score += 0.2
        }

        return score.coerceIn(0.0, 1.0)
    }

    private fun normalizeForMatch(str: String): String {
        return str.lowercase(Locale.ROOT)
            .replace(Regex("[^a-z0-9\\s]"), " ")
            .replace(Regex("\\s+"), " ")
            .trim()
    }

    // ==========================================
    // --- REGRA 3: Extração de IDs Únicos ---
    // ==========================================

    private fun extractTagId(text: String, prefixes: List<String>): Int? {
        for (prefix in prefixes) {
            val pattern = Regex("(?i)\\[?\\b${Regex.escape(prefix)}(\\d+)\\]?")
            val match = pattern.find(text)
            if (match != null) {
                return match.groupValues[1].toIntOrNull()
            }
        }
        return null
    }

    private fun extractMangaDexUuid(text: String): String? {
        val uuidPattern = Regex("(?i)([0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12})")
        val match = uuidPattern.find(text)
        return match?.groupValues?.get(1)
    }

    private fun stripIdTags(text: String): String {
        return text
            .replace(Regex("(?i)\\[?(al|anilist|mal|md|mangadex):[^\\]\\s]+\\]?"), " ")
            .replace(Regex("(?i)[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"), " ")
            .replace(Regex("\\s+"), " ")
            .trim()
    }

    // ==========================================
    // --- Utilitários de Tradução e Limpeza ---
    // ==========================================

    private fun executePostJson(urlString: String, jsonBody: String): String? {
        return try {
            val url = URL(urlString)
            val conn = (url.openConnection() as HttpURLConnection).apply {
                requestMethod = "POST"
                connectTimeout = 6000
                readTimeout = 8000
                doOutput = true
                setRequestProperty("Content-Type", "application/json")
                setRequestProperty("Accept", "application/json")
                setRequestProperty("User-Agent", "SENTRYdroid/1.5.6 (Android)")
            }
            OutputStreamWriter(conn.outputStream).use { it.write(jsonBody) }
            if (conn.responseCode != 200) return null
            conn.inputStream.bufferedReader().use { it.readText() }
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    private fun translateToPortuguese(text: String): String {
        return try {
            val encoded = URLEncoder.encode(text.take(1500), "UTF-8")
            val url = URL("https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&tl=pt&dt=t&q=$encoded")
            val conn = (url.openConnection() as HttpURLConnection).apply {
                connectTimeout = 5000
                readTimeout = 6000
                setRequestProperty("User-Agent", "Mozilla/5.0")
            }
            if (conn.responseCode != 200) return text
            val json = conn.inputStream.bufferedReader().use { it.readText() }

            val rootArray = gson.fromJson(json, JsonArray::class.java)
            val sentences = rootArray.get(0).asJsonArray
            val sb = StringBuilder()
            for (i in 0 until sentences.size()) {
                val sentence = sentences.get(i).asJsonArray
                sb.append(sentence.get(0).asString)
            }
            val result = sb.toString().trim()
            if (result.isNotBlank()) result else text
        } catch (e: Exception) {
            e.printStackTrace()
            text
        }
    }

    private fun cleanDescription(raw: String): String {
        return raw
            .replace(Regex("(?i)\\[Written by MAL Rewrite\\]"), "")
            .replace(Regex("(?i)---.*"), "")
            .replace(Regex("(?i)<br\\s*/?>"), "\n")
            .replace(Regex("(?i)</?[a-z0-9]+[^>]*>"), "")
            .replace("\r", "")
            .replace(Regex("\n{3,}"), "\n\n")
            .trim()
    }

    private fun translateGenre(genreEn: String): String {
        return when (genreEn.lowercase(Locale.ROOT)) {
            "action" -> "Ação"
            "adventure" -> "Aventura"
            "comedy" -> "Comédia"
            "drama" -> "Drama"
            "fantasy" -> "Fantasia"
            "horror" -> "Terror"
            "mystery" -> "Mistério"
            "psychological" -> "Psicológico"
            "romance" -> "Romance"
            "sci-fi" -> "Ficção Científica"
            "slice of life" -> "Cotidiano"
            "supernatural" -> "Sobrenatural"
            "thriller" -> "Suspense"
            "martial arts" -> "Artes Marciais"
            "historical" -> "Histórico"
            "school life" -> "Vida Escolar"
            "sports" -> "Esportes"
            "mecha" -> "Mecha"
            "isekai" -> "Isekai"
            "magic" -> "Magia"
            "military" -> "Militar"
            "monsters" -> "Monstros"
            "super power" -> "Superpoderes"
            "vampire" -> "Vampiro"
            "survival" -> "Sobrevivência"
            else -> genreEn
        }
    }
}
