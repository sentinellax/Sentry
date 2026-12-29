package com.cover.reader.parser

import com.cover.reader.model.BookFormat
import com.cover.reader.model.InternalChapter
import com.google.gson.Gson
import com.google.gson.reflect.TypeToken
import java.io.File
import java.io.FileInputStream
import java.util.concurrent.ConcurrentHashMap

object BookParserFactory {

    private val chaptersCache = ConcurrentHashMap<String, List<InternalChapter>>()
    private var cacheFile: File? = null
    private val gson = Gson()

    fun initCache(context: android.content.Context) {
        if (cacheFile != null) return
        val file = File(context.filesDir, "chapters_cache.json")
        cacheFile = file
        if (file.exists()) {
            try {
                val json = file.readText()
                val type = object : TypeToken<Map<String, List<InternalChapter>>>() {}.type
                val map: Map<String, List<InternalChapter>> = gson.fromJson(json, type) ?: emptyMap()
                chaptersCache.putAll(map)
            } catch (e: Exception) {
                e.printStackTrace()
            }
        }
    }

    fun clearChaptersCache() {
        chaptersCache.clear()
        try {
            cacheFile?.delete()
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    private fun persistCacheAsync() {
        val file = cacheFile ?: return
        try {
            val json = gson.toJson(chaptersCache)
            file.writeText(json)
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    fun isZipArchive(file: File): Boolean {
        if (!file.exists() || file.length() < 4) return false
        return try {
            FileInputStream(file).use { input ->
                val b1 = input.read()
                val b2 = input.read()
                b1 == 0x50 && b2 == 0x4B // 'P', 'K'
            }
        } catch (e: Exception) {
            false
        }
    }

    fun isRarArchive(file: File): Boolean {
        if (!file.exists() || file.length() < 4) return false
        return try {
            FileInputStream(file).use { input ->
                val b1 = input.read()
                val b2 = input.read()
                val b3 = input.read()
                val b4 = input.read()
                b1 == 0x52 && b2 == 0x61 && b3 == 0x72 && b4 == 0x21 // 'R', 'a', 'r', '!'
            }
        } catch (e: Exception) {
            false
        }
    }

    fun createParser(file: File, format: BookFormat, subfolder: String? = null): IBookParser? {
        if (!file.exists()) return null
        return try {
            when (format) {
                BookFormat.CBZ, BookFormat.CBR -> {
                    // Detecção Inteligente por Magic Bytes:
                    // Suporta arquivos ZIP salvos com extensão .cbr ou arquivos RAR salvos com extensão .cbz
                    when {
                        isZipArchive(file) -> {
                            val cbz = CbzParser(file, subfolder)
                            if (cbz.getTotalPages() > 0) cbz else {
                                cbz.close()
                                CbrParser(file, subfolder)
                            }
                        }
                        isRarArchive(file) -> {
                            val cbr = CbrParser(file, subfolder)
                            if (cbr.getTotalPages() > 0) cbr else {
                                cbr.close()
                                CbzParser(file, subfolder)
                            }
                        }
                        else -> {
                            // Fallback mútuo: tenta primeiro o formato declarado; se falhar ou 0 páginas, tenta o outro
                            if (format == BookFormat.CBZ) {
                                val p1 = CbzParser(file, subfolder)
                                if (p1.getTotalPages() > 0) p1 else {
                                    p1.close()
                                    CbrParser(file, subfolder)
                                }
                            } else {
                                val p1 = CbrParser(file, subfolder)
                                if (p1.getTotalPages() > 0) p1 else {
                                    p1.close()
                                    CbzParser(file, subfolder)
                                }
                            }
                        }
                    }
                }
                BookFormat.PDF -> PdfParser(file)
                BookFormat.EPUB -> EpubParser(file, subfolder)
                BookFormat.MOBI -> MobiParser(file)
                BookFormat.IMG -> ImageFolderParser(file, subfolder)
            }
        } catch (e: Exception) {
            e.printStackTrace()
            null
        }
    }

    fun getInternalChapters(file: File, format: BookFormat): List<InternalChapter> {
        if (!file.exists()) return emptyList()
        val cacheKey = "${file.absolutePath}#${file.length()}#${file.lastModified()}"
        chaptersCache[cacheKey]?.let { return it }

        val chapters = try {
            when (format) {
                BookFormat.EPUB -> EpubParser.getInternalChapters(file)
                BookFormat.CBZ, BookFormat.CBR -> {
                    if (isZipArchive(file)) {
                        val chs = CbzParser.getInternalChapters(file)
                        if (chs.isNotEmpty()) chs else CbrParser.getInternalChapters(file)
                    } else if (isRarArchive(file)) {
                        val chs = CbrParser.getInternalChapters(file)
                        if (chs.isNotEmpty()) chs else CbzParser.getInternalChapters(file)
                    } else {
                        val first = if (format == BookFormat.CBZ) CbzParser.getInternalChapters(file) else CbrParser.getInternalChapters(file)
                        if (first.isNotEmpty()) first else {
                            if (format == BookFormat.CBZ) CbrParser.getInternalChapters(file) else CbzParser.getInternalChapters(file)
                        }
                    }
                }
                else -> emptyList()
            }
        } catch (e: Exception) {
            e.printStackTrace()
            emptyList()
        }

        chaptersCache[cacheKey] = chapters
        persistCacheAsync()
        return chapters
    }
}
