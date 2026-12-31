package com.cover.reader.data

import android.content.Context
import android.graphics.Bitmap
import android.net.Uri
import android.os.Environment
import android.provider.DocumentsContract
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import com.cover.reader.parser.BookParserFactory
import com.google.gson.Gson
import com.google.gson.reflect.TypeToken
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileOutputStream
import java.security.MessageDigest

class BookRepository(private val context: Context) {

    companion object {
        private val cacheLock = Any()
        @Volatile
        private var sharedCachedBooks: MutableList<ComicBook>? = null

        fun clearMemoryCache() {
            synchronized(cacheLock) {
                sharedCachedBooks = null
            }
        }
    }

    private val gson = Gson()
    private val progressFile = File(context.filesDir, "library_metadata.json")
    private val ignoredFile = File(context.filesDir, "ignored_folders.json")
    // Capas persistentes no filesDir: nunca são apagadas pelo limpador do Android/MIUI!
    private val coversDir = File(context.filesDir, "covers").apply { mkdirs() }

    private var ignoredFolders: MutableSet<String> = mutableSetOf()

    init {
        // Migração suave: move capas antigas de cacheDir para filesDir protegido
        try {
            val oldCoversDir = File(context.cacheDir, "covers")
            if (oldCoversDir.exists() && oldCoversDir.isDirectory) {
                oldCoversDir.listFiles()?.forEach { file ->
                    val dest = File(coversDir, file.name)
                    if (!dest.exists()) {
                        file.copyTo(dest, overwrite = true)
                    }
                    file.delete()
                }
                oldCoversDir.delete()
            }
        } catch (e: Exception) {
            e.printStackTrace()
        }

        // Inicializa cache em memória/disco do BookParserFactory
        BookParserFactory.initCache(context)

        // Reset any stale blacklists so Download and manga folders are completely unblocked
        try {
            if (ignoredFile.exists()) {
                ignoredFile.delete()
            }
        } catch (e: Exception) {
            e.printStackTrace()
        }
        ignoredFolders.clear()
    }

    suspend fun getLibraryBooks(): List<ComicBook> = withContext(Dispatchers.IO) {
        synchronized(cacheLock) {
            val rawList = loadSavedMetadata()
            val valid = rawList.filter { book ->
                val isExternalTemp = book.filePath.contains("/external_open/") || book.filePath.contains("\\external_open\\")
                !isExternalTemp && File(book.filePath).exists() && !isIgnored(book.filePath)
            }.toMutableList()
            if (valid.size != rawList.size) {
                // Prune dead/moved files from metadata immediately
                saveMetadata(valid)
            }
            sharedCachedBooks = valid
        }
        sharedCachedBooks ?: emptyList()
    }

    suspend fun scanAllStorage(): List<ComicBook> = withContext(Dispatchers.IO) {
        val rootDir = Environment.getExternalStorageDirectory()
        val foundFiles = mutableListOf<File>()

        android.util.Log.d("SENTRYdroid", "scanAllStorage starting...")

        // 1. Common folders (scanned first with depth 8)
        val commonFolders = listOf(
            File(rootDir, "Download/manga"),
            File(rootDir, "Download/Mangas"),
            File(rootDir, "Download"),
            Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),
            Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOCUMENTS),
            File(rootDir, "Comics"),
            File(rootDir, "Books"),
            File(rootDir, "manga"),
            File(rootDir, "Mangas"),
            File(rootDir, "HQ"),
            File(rootDir, "Livros")
        )

        for (folder in commonFolders) {
            if (folder != null && folder.exists() && !isIgnored(folder.absolutePath)) {
                findSupportedFiles(folder, foundFiles, maxDepth = 8)
            }
        }

        // 2. Scan internal storage root (excluding non-comic system directories like WhatsApp, MIUI, Android)
        if (rootDir != null && rootDir.exists() && !isIgnored(rootDir.absolutePath)) {
            val rootChildren = rootDir.listFiles() ?: emptyArray()
            for (child in rootChildren) {
                val name = child.name
                if (child.isDirectory &&
                    !name.startsWith(".") &&
                    !name.equals("Android", ignoreCase = true) &&
                    !name.equals("WhatsApp", ignoreCase = true) &&
                    !name.equals("DCIM", ignoreCase = true) &&
                    !name.equals("MIUI", ignoreCase = true) &&
                    !name.equals("Movies", ignoreCase = true) &&
                    !name.equals("Music", ignoreCase = true) &&
                    !name.equals("Subtitles", ignoreCase = true) &&
                    !name.equals("data", ignoreCase = true) &&
                    !name.equals("cache", ignoreCase = true) &&
                    !isIgnored(child.absolutePath)
                ) {
                    findSupportedFiles(child, foundFiles, maxDepth = 8)
                }
            }
        }

        android.util.Log.d("SENTRYdroid", "scanAllStorage found ${foundFiles.size} total supported files")
        processFoundFiles(foundFiles.distinctBy { it.absolutePath })
    }

    suspend fun scanDirectory(dir: File): List<ComicBook> = withContext(Dispatchers.IO) {
        android.util.Log.d("SENTRYdroid", "Repository scanDirectory for: ${dir.absolutePath}")
        // If it was ignored, un-ignore this dir and all subdirectories, and also un-ignore any parent
        ignoredFolders.removeAll { it == dir.absolutePath || it.startsWith("${dir.absolutePath}/") || dir.absolutePath.startsWith("$it/") }
        saveIgnoredFolders()

        val foundFiles = mutableListOf<File>()
        if (BookFormat.isSupported(dir)) {
            foundFiles.add(dir)
        }
        findSupportedFiles(dir, foundFiles, maxDepth = 8)
        android.util.Log.d("SENTRYdroid", "findSupportedFiles found: ${foundFiles.size} files in ${dir.absolutePath}")
        for (f in foundFiles) {
            android.util.Log.d("SENTRYdroid", "Found file: ${f.absolutePath}")
        }
        processFoundFiles(foundFiles.distinctBy { it.absolutePath }, scannedDir = dir)
    }

    private fun processFoundFiles(foundFiles: List<File>, scannedDir: File? = null): List<ComicBook> {
        android.util.Log.d("SENTRYdroid", "processFoundFiles: ${foundFiles.size} files, scannedDir = ${scannedDir?.absolutePath}")
        val metadataMap = loadSavedMetadata().associateBy { it.filePath }.toMutableMap()
        val currentScannedList = mutableListOf<ComicBook>()

        for (file in foundFiles) {
            if (isIgnored(file.absolutePath)) {
                android.util.Log.d("SENTRYdroid", "Skipping ignored file: ${file.absolutePath}")
                continue
            }
            val format = BookFormat.fromFile(file) ?: continue
            val id = generateFileId(file)
            val existing = metadataMap.values.firstOrNull { it.filePath == file.absolutePath && it.subfolder == null }

            if (existing != null) {
                if (file.isDirectory) {
                    existing.title = cleanBookTitle(file.name)
                }
                if (file.isDirectory && (existing.fileSize <= 4096L || existing.fileSize == 0L)) {
                    existing.fileSize = ComicBook.computeFolderSize(file)
                }
                if (existing.coverPath == null || !File(existing.coverPath!!).exists()) {
                    existing.coverPath = extractAndCacheCover(file, format, id)
                }
                if (existing.totalPages <= 0) {
                    try {
                        val p = BookParserFactory.createParser(file, format)
                        p?.use { existing.totalPages = it.getTotalPages() }
                    } catch (e: Exception) {
                        e.printStackTrace()
                    }
                }
                currentScannedList.add(existing)
            } else {
                val coverPath = extractAndCacheCover(file, format, id)
                var pages = 0
                try {
                    val p = BookParserFactory.createParser(file, format)
                    p?.use { pages = it.getTotalPages() }
                } catch (e: Exception) {
                    e.printStackTrace()
                }
                val realSize = if (file.isDirectory) ComicBook.computeFolderSize(file) else file.length()
                val rawName = if (file.isDirectory) file.name else file.nameWithoutExtension
                val book = ComicBook(
                    id = id,
                    title = cleanBookTitle(rawName),
                    filePath = file.absolutePath,
                    format = format,
                    coverPath = coverPath,
                    totalPages = pages,
                    currentPage = 0,
                    lastReadTime = 0,
                    isFinished = false,
                    fileSize = realSize
                )
                currentScannedList.add(book)
            }
        }

        synchronized(cacheLock) {
            val oldSaved = (sharedCachedBooks ?: loadSavedMetadata()).filter { File(it.filePath).exists() }
            val subfolderBooks = oldSaved.filter { it.subfolder != null }
            val finalList: MutableList<ComicBook>
            if (scannedDir != null) {
                val dirPath = scannedDir.absolutePath
                val remainingOld = oldSaved.filterNot { book -> book.filePath.startsWith(dirPath) }
                finalList = (remainingOld + currentScannedList + subfolderBooks).distinctBy { it.id }.toMutableList()
            } else {
                finalList = (currentScannedList + subfolderBooks).filter { File(it.filePath).exists() }.distinctBy { it.id }.toMutableList()
            }

            finalList.removeAll { isIgnored(it.filePath) }
            android.util.Log.d("SENTRYdroid", "processFoundFiles: sharedCachedBooks now has ${finalList.size} books")
            sharedCachedBooks = finalList
            saveMetadata(finalList)
            return finalList
        }
    }

    private fun findSupportedFiles(dir: File, result: MutableList<File>, maxDepth: Int) {
        if (maxDepth <= 0 || !dir.exists()) {
            android.util.Log.d("SENTRYdroid", "findSupportedFiles bail out: depth=$maxDepth, exists=${dir.exists()} for ${dir.absolutePath}")
            return
        }
        if (isIgnored(dir.absolutePath)) {
            android.util.Log.d("SENTRYdroid", "findSupportedFiles directory ignored: ${dir.absolutePath}")
            return
        }
        val files = dir.listFiles()
        if (files == null) {
            android.util.Log.d("SENTRYdroid", "dir.listFiles() returned NULL for: ${dir.absolutePath}")
            return
        }

        for (f in files) {
            if (f.isDirectory) {
                val name = f.name
                if (!name.startsWith(".") && !name.equals("Android", ignoreCase = true) &&
                    !name.equals("data", ignoreCase = true) && !name.equals("cache", ignoreCase = true) &&
                    !isIgnored(f.absolutePath)
                ) {
                    if (BookFormat.isSupported(f)) {
                        result.add(f)
                    }
                    findSupportedFiles(f, result, maxDepth - 1)
                }
            } else if (f.isFile && BookFormat.isSupported(f)) {
                result.add(f)
            }
        }
    }

    fun extractAndCacheCover(file: File, format: BookFormat, id: String, subfolder: String? = null): String? {
        val safeId = id.replace(Regex("[^a-zA-Z0-9_-]"), "_")
        val targetCover = File(coversDir, "$safeId.jpg")
        if (targetCover.exists() && targetCover.length() > 500) {
            return targetCover.absolutePath
        }

        try {
            val parser = BookParserFactory.createParser(file, format, subfolder) ?: return null
            parser.use {
                val coverBitmap = it.extractCover()
                if (coverBitmap != null) {
                    FileOutputStream(targetCover).use { out ->
                        coverBitmap.compress(Bitmap.CompressFormat.JPEG, 85, out)
                    }
                    coverBitmap.recycle()
                    return targetCover.absolutePath
                }
            }
        } catch (e: Exception) {
            e.printStackTrace()
        }
        return null
    }

    suspend fun removeFolder(folder: File) = withContext(Dispatchers.IO) {
        val folderPath = folder.absolutePath
        val downloadPath = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS).absolutePath
        if (folderPath.equals(downloadPath, ignoreCase = true) || folderPath.equals("$downloadPath/manga", ignoreCase = true)) {
            // Never blacklist Download or manga root
            return@withContext
        }
        ignoredFolders.add(folderPath)
        saveIgnoredFolders()

        synchronized(cacheLock) {
            val list = (sharedCachedBooks ?: loadSavedMetadata()).toMutableList()
            list.removeAll { book ->
                val parent = File(book.filePath).parentFile?.absolutePath
                parent == folderPath || parent?.startsWith(folderPath) == true
            }
            sharedCachedBooks = list
            saveMetadata(list)
        }
    }

    suspend fun restoreAllFolders(): List<ComicBook> = withContext(Dispatchers.IO) {
        ignoredFolders.clear()
        saveIgnoredFolders()
        scanAllStorage()
    }

    private fun isIgnored(path: String): Boolean {
        val downloadPath = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS).absolutePath
        val rootPath = Environment.getExternalStorageDirectory().absolutePath
        if (path == downloadPath || path == rootPath || path == "$downloadPath/manga" || path == "$downloadPath/Mangas") {
            return false
        }
        return ignoredFolders.any { ignored ->
            if (ignored == downloadPath || ignored == rootPath) false
            else path == ignored || path.startsWith("$ignored/")
        }
    }

    private fun loadIgnoredFolders() {
        if (!ignoredFile.exists()) return
        try {
            val json = ignoredFile.readText()
            android.util.Log.e("SENTRYdroid", "RAW IGNORED FILE CONTENTS: $json")
            val set = gson.fromJson<Set<String>>(json, object : TypeToken<Set<String>>() {}.type)
            if (set != null) ignoredFolders.addAll(set)
            android.util.Log.e("SENTRYdroid", "LOADED ignoredFolders: $ignoredFolders")
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    private fun saveIgnoredFolders() {
        try {
            ignoredFile.writeText(gson.toJson(ignoredFolders))
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    suspend fun updateProgress(
        book: ComicBook,
        page: Int,
        total: Int,
        forceFinished: Boolean? = null
    ): ComicBook = withContext(Dispatchers.IO) {
        synchronized(cacheLock) {
            val list = (sharedCachedBooks ?: loadSavedMetadata()).toMutableList()

            book.currentPage = page
            if (total > 0) book.totalPages = total
            book.lastReadTime = System.currentTimeMillis()

            if (forceFinished != null) {
                book.isFinished = forceFinished
            } else if (book.totalPages > 0 && book.currentPage >= book.totalPages) {
                book.isFinished = true
            }

            val index = if (book.subfolder != null) {
                list.indexOfFirst { it.id == book.id }
            } else {
                list.indexOfFirst { it.id == book.id || it.filePath == book.filePath }
            }
            if (index != -1) {
                val existing = list[index]
                existing.currentPage = book.currentPage
                if (book.totalPages > 0) existing.totalPages = book.totalPages
                existing.lastReadTime = book.lastReadTime
                existing.isFinished = book.isFinished
                if (book.coverPath != null) existing.coverPath = book.coverPath
            } else {
                list.add(book)
            }

            sharedCachedBooks = list
            saveMetadata(list)
            book
        }
    }

    suspend fun batchUpdateBooks(books: List<ComicBook>) = withContext(Dispatchers.IO) {
        if (books.isEmpty()) return@withContext
        synchronized(cacheLock) {
            val list = (sharedCachedBooks ?: loadSavedMetadata()).toMutableList()
            val updatesMap = books.associateBy { it.id }
            val existingIds = mutableSetOf<String>()
            for (i in list.indices) {
                val updated = updatesMap[list[i].id]
                if (updated != null) {
                    list[i] = updated
                    existingIds.add(updated.id)
                } else {
                    existingIds.add(list[i].id)
                }
            }
            // Incluir livros atualizados/favoritados que ainda não existiam no arquivo salvo
            for (b in books) {
                if (!existingIds.contains(b.id)) {
                    list.add(b)
                    existingIds.add(b.id)
                }
            }
            sharedCachedBooks = list
            saveMetadata(list)
        }
    }

    suspend fun toggleFinished(book: ComicBook): Boolean = withContext(Dispatchers.IO) {
        val targetFinished = !book.isFinished
        updateProgress(
            book = book,
            page = if (targetFinished) (if (book.totalPages > 0) book.totalPages else 1) else 0,
            total = book.totalPages,
            forceFinished = targetFinished
        )
        targetFinished
    }

    suspend fun toggleSeriesFavorite(series: com.cover.reader.model.ComicSeries): Boolean = withContext(Dispatchers.IO) {
        val newFav = !series.isFavorite
        for (b in series.books) {
            b.isFavorite = newFav
        }
        batchUpdateBooks(series.books)
        series.recomputeStats()
        newFav
    }

    suspend fun setSeriesFavoriteState(series: com.cover.reader.model.ComicSeries, state: String) = withContext(Dispatchers.IO) {
        for (b in series.books) {
            b.favoriteReadingState = state
        }
        batchUpdateBooks(series.books)
        series.recomputeStats()
    }

    suspend fun clearCoverCache() = withContext(Dispatchers.IO) {
        coversDir.listFiles()?.forEach { it.delete() }
        BookParserFactory.clearChaptersCache()
        synchronized(cacheLock) {
            val list = (sharedCachedBooks ?: loadSavedMetadata()).toMutableList()
            list.forEach { it.coverPath = null }
            sharedCachedBooks = list
            saveMetadata(list)
        }
    }

    fun resolveTreeUriToPath(uri: Uri): String? {
        return try {
            val authority = uri.authority ?: ""
            val docId = try {
                if (DocumentsContract.isTreeUri(uri)) {
                    DocumentsContract.getTreeDocumentId(uri)
                } else {
                    DocumentsContract.getDocumentId(uri)
                }
            } catch (e: Exception) {
                uri.lastPathSegment ?: ""
            }

            android.util.Log.d("SENTRYdroid", "resolveTreeUriToPath: authority=$authority, docId=$docId, uri=$uri")

            if ("com.android.externalstorage.documents" == authority) {
                val split = docId.split(":")
                val type = split[0]
                val subPath = if (split.size > 1) split[1] else ""
                val path = if ("primary".equals(type, ignoreCase = true)) {
                    "${Environment.getExternalStorageDirectory()}/$subPath"
                } else if ("raw".equals(type, ignoreCase = true)) {
                    subPath
                } else {
                    "/storage/$type/$subPath"
                }
                if (File(path).exists()) return path
            }

            if ("com.android.providers.downloads.documents" == authority) {
                if (docId.startsWith("raw:")) {
                    val p = docId.substring(4)
                    if (File(p).exists()) return p
                }
                val split = docId.split(":")
                val sub = if (split.size > 1) split[1] else docId
                val downloads = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS)
                val testFile = File(downloads, sub)
                if (testFile.exists()) return testFile.absolutePath

                val subDir = File(downloads, sub)
                if (subDir.exists()) return subDir.absolutePath
            }

            // Fallback: check /storage/ anywhere in the decoded URI
            val decoded = Uri.decode(uri.toString())
            val storageIndex = decoded.indexOf("/storage/")
            if (storageIndex != -1) {
                val rawPath = decoded.substring(storageIndex)
                if (File(rawPath).exists()) return rawPath
            }

            // Fallback: check if docId exists inside Download or root
            val docName = docId.substringAfterLast("/").substringAfterLast(":")
            if (docName.isNotEmpty()) {
                val inDownloads = File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), docName)
                if (inDownloads.exists()) return inDownloads.absolutePath

                val inRoot = File(Environment.getExternalStorageDirectory(), docName)
                if (inRoot.exists()) return inRoot.absolutePath
            }

            null
        } catch (e: Exception) {
            android.util.Log.e("SENTRYdroid", "resolveTreeUriToPath error", e)
            null
        }
    }

    fun loadSavedMetadata(): List<ComicBook> {
        if (!progressFile.exists()) return emptyList()
        return try {
            val json = progressFile.readText()
            val type = object : TypeToken<List<ComicBook>>() {}.type
            val list: List<ComicBook> = gson.fromJson(json, type) ?: emptyList()
            var fixedAny = false
            for (b in list) {
                if (b.coverPath != null && b.coverPath!!.contains("/cache/covers/")) {
                    val fixed = b.coverPath!!.replace("/cache/covers/", "/files/covers/")
                    if (File(fixed).exists()) {
                        b.coverPath = fixed
                        fixedAny = true
                    }
                }
            }
            if (fixedAny) {
                saveMetadata(list)
            }
            list
        } catch (e: Exception) {
            e.printStackTrace()
            emptyList()
        }
    }

    private fun saveMetadata(books: List<ComicBook>) {
        try {
            val json = gson.toJson(books)
            progressFile.writeText(json)
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    fun generateFileId(file: File): String {
        val input = if (file.isDirectory) file.absolutePath + file.lastModified() else file.absolutePath + file.length()
        val md = MessageDigest.getInstance("MD5")
        val bytes = md.digest(input.toByteArray())
        return bytes.joinToString("") { "%02x".format(it) }
    }

    private fun cleanBookTitle(name: String): String {
        return name.replace("_", " ")
            .replace(Regex("\\[.*?\\]"), "")
            .replace(Regex("\\(.*?\\)"), "")
            .trim()
    }
}
