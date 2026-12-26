package com.cover.reader.parser

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.os.Build
import android.text.Html
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.InputStream
import java.util.Locale
import java.util.regex.Pattern
import java.util.zip.ZipEntry
import java.util.zip.ZipFile

class EpubParser(private val file: File, private val subfolder: String? = null) : IBookParser {

    sealed class EpubPage {
        data class ImagePage(val zipEntryPath: String) : EpubPage()
        data class TextPage(
            val title: String,
            val pageText: String,
            val chapterPageIndex: Int,
            val chapterTotalPages: Int
        ) : EpubPage()
    }

    sealed class ChapterContent {
        data class ImageContent(val imagePath: String) : ChapterContent()
        data class TextContent(val plainText: String) : ChapterContent()
    }

    private data class RawChapter(
        val title: String,
        val contents: List<ChapterContent>
    )

    private var zipFile: ZipFile? = null
    private val rawChapters: MutableList<RawChapter> = mutableListOf()
    val pages: MutableList<EpubPage> = mutableListOf()
    private var coverEntryPath: String? = null
    private var bookTitle: String = ""

    data class EpubTocItem(
        val title: String,
        val pageIndex: Int,
        val totalPages: Int = 1
    )

    private val tableOfContents = mutableListOf<EpubTocItem>()
    fun getTableOfContents(): List<EpubTocItem> = tableOfContents

    // Style configuration (Customizable by user)
    var fontSize: Float = 33f
    var fontFamily: String = "serif"
    var themeBgColor: Int = Color.parseColor("#000000")
    var themeTextColor: Int = Color.parseColor("#F8FAFC")
    var themeDividerColor: Int = Color.parseColor("#1E293B")
    var themeSecondaryColor: Int = Color.parseColor("#64748B")

    val isComicOrManga: Boolean
        get() {
            if (pages.isEmpty()) return false
            val imgCount = pages.count { it is EpubPage.ImagePage }
            val txtCount = pages.count { it is EpubPage.TextPage }
            return imgCount > 0 && (txtCount == 0 || (imgCount.toFloat() / pages.size.toFloat()) >= 0.5f)
        }

    // Cache to avoid re-creating StaticLayouts on every getPageBitmap
    private val textLayoutCache: MutableMap<String, StaticLayout> = mutableMapOf()

    init {
        try {
            val zip = ZipFile(file)
            zipFile = zip
            loadEpub(zip)
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    private fun loadEpub(zip: ZipFile) {
        // 1. Locate OPF file
        var opfPath: String? = null
        val containerEntry = zip.getEntry("META-INF/container.xml")
        if (containerEntry != null) {
            val containerXml = readText(zip.getInputStream(containerEntry))
            val m = Pattern.compile("full-path=[\"']([^\"']+\\.opf)[\"']", Pattern.CASE_INSENSITIVE).matcher(containerXml)
            if (m.find()) {
                opfPath = m.group(1)
            }
        }
        if (opfPath == null) {
            val en = zip.entries()
            while (en.hasMoreElements()) {
                val e = en.nextElement()
                if (e.name.lowercase(Locale.ROOT).endsWith(".opf")) {
                    opfPath = e.name
                    break
                }
            }
        }

        if (opfPath == null) {
            fallbackScanImagesOrHtml(zip)
            return
        }

        val opfDir = if (opfPath.contains('/')) opfPath.substringBeforeLast('/') + "/" else ""
        val opfEntry = zip.getEntry(opfPath) ?: return
        val opfContent = readText(zip.getInputStream(opfEntry))

        // Extract title if available
        val titleMatcher = Pattern.compile("<dc:title[^>]*>([^<]+)</dc:title>", Pattern.CASE_INSENSITIVE).matcher(opfContent)
        bookTitle = if (titleMatcher.find()) cleanHtml(titleMatcher.group(1) ?: "") else file.nameWithoutExtension

        // 2. Parse Manifest: id -> href
        val manifest = mutableMapOf<String, String>()
        val itemMatcher = Pattern.compile("<item\\s+[^>]*id=[\"']([^\"']+)[\"'][^>]*href=[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE).matcher(opfContent)
        while (itemMatcher.find()) {
            val id = itemMatcher.group(1)
            val href = itemMatcher.group(2)
            if (id != null && href != null) manifest[id] = href
        }
        val itemMatcher2 = Pattern.compile("<item\\s+[^>]*href=[\"']([^\"']+)[\"'][^>]*id=[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE).matcher(opfContent)
        while (itemMatcher2.find()) {
            val href = itemMatcher2.group(1)
            val id = itemMatcher2.group(2)
            if (id != null && href != null) manifest[id] = href
        }

        val cleanSubfolder = subfolder?.trim()?.trim('/', '\\') ?: ""

        // 3. Find Cover Image (apenas se não for um subcapítulo específico)
        if (cleanSubfolder.isBlank()) {
            val coverMeta = Pattern.compile("<meta\\s+[^>]*name=[\"']cover[\"'][^>]*content=[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE).matcher(opfContent)
            if (coverMeta.find()) {
                val coverId = coverMeta.group(1)
                val href = manifest[coverId]
                if (href != null) {
                    coverEntryPath = resolvePath(opfDir, href)
                }
            }
            if (coverEntryPath == null) {
                val coverProp = Pattern.compile("<item\\s+[^>]*properties=[\"'][^\"']*cover-image[^\"']*[\"'][^>]*href=[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE).matcher(opfContent)
                if (coverProp.find()) {
                    val href = coverProp.group(1)
                    if (href != null) coverEntryPath = resolvePath(opfDir, href)
                }
            }
        }

        // 4. Parse Spine
        val spineIds = mutableListOf<String>()
        val spineStart = opfContent.indexOf("<spine")
        val spineEnd = opfContent.indexOf("</spine>")
        if (spineStart != -1 && spineEnd != -1) {
            val spineXml = opfContent.substring(spineStart, spineEnd)
            val refMatcher = Pattern.compile("<itemref\\s+[^>]*idref=[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE).matcher(spineXml)
            while (refMatcher.find()) {
                val ref = refMatcher.group(1)
                if (ref != null) spineIds.add(ref)
            }
        }

        if (spineIds.isEmpty()) {
            fallbackScanImagesOrHtml(zip)
            return
        }

        // 4b. Parse Table of Contents (toc.ncx / nav.xhtml)
        val ncxItemHref = manifest["ncx"] ?: manifest["toc"] ?: manifest.entries.firstOrNull { it.value.endsWith(".ncx") }?.value
        var ncxPath = if (ncxItemHref != null) resolvePath(opfDir, ncxItemHref) else resolvePath(opfDir, "toc.ncx")
        var ncxEntry = zip.getEntry(ncxPath)
        if (ncxEntry == null) {
            val anyNcx = zip.entries().asSequence().firstOrNull { it.name.endsWith(".ncx") }
            if (anyNcx != null) {
                ncxEntry = anyNcx
                ncxPath = anyNcx.name
            }
        }
        val ncxDir = if (ncxPath.contains('/')) ncxPath.substringBeforeLast('/') + "/" else ""

        val rawToc = mutableListOf<Pair<String, String>>() // (Title, normalizedSrcPath)
        if (ncxEntry != null) {
            val ncxXml = readText(zip.getInputStream(ncxEntry))
            val navPointMatcher = Pattern.compile(
                "(?s)<navPoint[^>]*>.*?<text>([^<]+)</text>.*?<content\\s+src=[\"']([^\"']+)[\"']",
                Pattern.CASE_INSENSITIVE
            ).matcher(ncxXml)
            while (navPointMatcher.find()) {
                val t = cleanHtml(navPointMatcher.group(1) ?: "")
                val src = navPointMatcher.group(2) ?: ""
                if (t.isNotBlank() && src.isNotBlank()) {
                    val fullSrc = resolvePath(ncxDir, src)
                    rawToc.add(Pair(t, fullSrc))
                }
            }
        }

        // 5. Load Raw Chapters in Memory
        for (id in spineIds) {
            val href = manifest[id] ?: continue
            val xhtmlPath = resolvePath(opfDir, href)
            val xhtmlEntry = zip.getEntry(xhtmlPath) ?: continue

            val xhtmlContent = readText(zip.getInputStream(xhtmlEntry))
            val xhtmlDir = if (xhtmlPath.contains('/')) xhtmlPath.substringBeforeLast('/') + "/" else ""

            if (cleanSubfolder.isNotBlank()) {
                val matchesSubfolder = xhtmlPath.contains(cleanSubfolder, ignoreCase = true) ||
                        xhtmlContent.contains(cleanSubfolder, ignoreCase = true)
                if (!matchesSubfolder) {
                    continue
                }
            }


            // Check if toc.ncx has entries targeting this xhtml file
            val fileToc = rawToc.filter {
                val p = it.second.substringBefore('#')
                p == xhtmlPath || p.endsWith("/$xhtmlPath") || xhtmlPath.endsWith("/$p") || File(p).name.equals(File(xhtmlPath).name, ignoreCase = true)
            }

            if (fileToc.size > 1) {
                // Single file containing multiple subchapters with anchors (e.g. Sakurasou)
                data class AnchorSplit(val title: String, val pos: Int)
                val splits = mutableListOf<AnchorSplit>()
                for ((title, fullSrc) in fileToc) {
                    val anchor = if (fullSrc.contains('#')) fullSrc.substringAfter('#') else ""
                    val pos = if (anchor.isNotBlank()) {
                        val idx = xhtmlContent.indexOf(anchor)
                        if (idx != -1) idx else -1
                    } else {
                        0
                    }
                    if (pos != -1) {
                        splits.add(AnchorSplit(title, pos))
                    }
                }
                splits.sortBy { it.pos }
                if (splits.isNotEmpty()) {
                    for (i in splits.indices) {
                        val current = splits[i]
                        val nextPos = if (i + 1 < splits.size) splits[i + 1].pos else xhtmlContent.length
                        val chunkHtml = if (current.pos < xhtmlContent.length && nextPos > current.pos) {
                            xhtmlContent.substring(current.pos, nextPos.coerceAtMost(xhtmlContent.length))
                        } else ""
                        val contents = parseChapterContents(chunkHtml, xhtmlDir)
                        if (contents.isNotEmpty()) {
                            rawChapters.add(RawChapter(current.title, contents))
                        }
                    }
                    continue
                }
            }

            // Normal file (1 chapter/section per file, e.g. Cover.xhtml, Illustrations.xhtml, s1..s13.xhtml)
            val chapterTitle = if (fileToc.isNotEmpty()) {
                fileToc[0].first
            } else {
                val tMatcher = Pattern.compile("<title[^>]*>(.*?)</title>", Pattern.CASE_INSENSITIVE or Pattern.DOTALL).matcher(xhtmlContent)
                val rawTitle = if (tMatcher.find()) cleanHtml(tMatcher.group(1) ?: "") else ""
                val hMatcher = Pattern.compile("<h[1-4][^>]*>(.*?)</h[1-4]>", Pattern.CASE_INSENSITIVE or Pattern.DOTALL).matcher(xhtmlContent)
                val hTitle = if (hMatcher.find()) cleanHtml(hMatcher.group(1) ?: "") else ""

                when {
                    hTitle.isNotBlank() -> hTitle
                    rawTitle.isNotBlank() && !rawTitle.equals(bookTitle, ignoreCase = true) -> {
                        if (rawTitle.equals("Cobrir", ignoreCase = true) || rawTitle.equals("Cover", ignoreCase = true)) "Capa" else rawTitle
                    }
                    xhtmlPath.contains("Cover", ignoreCase = true) || xhtmlPath.contains("Capa", ignoreCase = true) -> "Capa"
                    xhtmlPath.contains("Illustration", ignoreCase = true) -> "Ilustrações"
                    else -> bookTitle
                }
            }

            val contents = parseChapterContents(xhtmlContent, xhtmlDir)
            if (contents.isNotEmpty()) {
                rawChapters.add(RawChapter(chapterTitle, contents))
            }
        }

        // Build Pages from Raw Chapters
        rebuildPages()

        // Fallback: if no pages could be built
        if (pages.isEmpty()) {
            fallbackScanImagesOrHtml(zip)
        }
    }

    private fun isValidTextContent(text: String): Boolean {
        if (text.isBlank()) return false
        val lettersOrDigits = text.count { it.isLetterOrDigit() }
        return lettersOrDigits >= 3
    }

    private fun parseChapterContents(xhtmlChunk: String, xhtmlDir: String): List<ChapterContent> {
        val result = mutableListOf<ChapterContent>()
        // Captura a tag inteira de imagem consumindo o fechamento da tag (ex. <image ...></image> ou <img ... />)
        val imgPattern = Pattern.compile("<(?:img|image)[^>]+(?:src|xlink:href|href)=[\"']([^\"']+)[\"'][^>]*>(?:\\s*</(?:img|image)>)?", Pattern.CASE_INSENSITIVE)
        val matcher = imgPattern.matcher(xhtmlChunk)

        var lastPos = 0
        while (matcher.find()) {
            val imgStart = matcher.start()
            val imgEnd = matcher.end()

            if (imgStart > lastPos) {
                val textBefore = cleanHtml(xhtmlChunk.substring(lastPos, imgStart))
                if (isValidTextContent(textBefore)) {
                    result.add(ChapterContent.TextContent(textBefore))
                }
            }

            val rawImg = matcher.group(1)
            if (rawImg != null) {
                val resolvedImg = resolvePath(xhtmlDir, rawImg)
                result.add(ChapterContent.ImageContent(resolvedImg))
            }

            lastPos = imgEnd
        }

        if (lastPos < xhtmlChunk.length) {
            val textAfter = cleanHtml(xhtmlChunk.substring(lastPos))
            if (isValidTextContent(textAfter)) {
                result.add(ChapterContent.TextContent(textAfter))
            }
        }

        return result
    }

    fun rebuildPages() {
        pages.clear()
        tableOfContents.clear()
        val textPaint = createTextPaint()
        val contentWidth = 920
        val maxPageHeight = 1600

        for (ch in rawChapters) {
            val startPageIndex = pages.size

            // 1. Contar total de páginas de texto deste capítulo para o indicador de capítulo
            var chapterTotalTextPages = 0
            for (content in ch.contents) {
                if (content is ChapterContent.TextContent) {
                    val plainText = content.plainText
                    if (plainText.isNotEmpty()) {
                        val layout = StaticLayout.Builder.obtain(plainText, 0, plainText.length, textPaint, contentWidth)
                            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                            .setLineSpacing(8f, 1.25f)
                            .setIncludePad(true)
                            .build()
                        val lineCount = layout.lineCount
                        var startLine = 0
                        while (startLine < lineCount) {
                            val startY = layout.getLineTop(startLine)
                            var endLine = startLine
                            while (endLine < lineCount - 1) {
                                val bottomY = layout.getLineBottom(endLine + 1)
                                if (bottomY - startY > maxPageHeight) break
                                endLine++
                            }
                            chapterTotalTextPages++
                            startLine = endLine + 1
                        }
                    }
                }
            }

            // 2. Construir páginas preservando estritamente a sequência entre imagem e texto
            var currentChapterTextPageIndex = 0
            for (content in ch.contents) {
                when (content) {
                    is ChapterContent.ImageContent -> {
                        if (zipFile?.getEntry(content.imagePath) != null) {
                            pages.add(EpubPage.ImagePage(content.imagePath))
                            if (coverEntryPath == null) coverEntryPath = content.imagePath
                        }
                    }
                    is ChapterContent.TextContent -> {
                        val plainText = content.plainText
                        if (plainText.isNotEmpty()) {
                            val layout = StaticLayout.Builder.obtain(plainText, 0, plainText.length, textPaint, contentWidth)
                                .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                                .setLineSpacing(8f, 1.25f)
                                .setIncludePad(true)
                                .build()

                            val lineCount = layout.lineCount
                            var startLine = 0
                            while (startLine < lineCount) {
                                val startY = layout.getLineTop(startLine)
                                var endLine = startLine
                                while (endLine < lineCount - 1) {
                                    val bottomY = layout.getLineBottom(endLine + 1)
                                    if (bottomY - startY > maxPageHeight) break
                                    endLine++
                                }
                                val startChar = layout.getLineStart(startLine)
                                val endChar = layout.getLineEnd(endLine)
                                val sliceText = plainText.substring(startChar, endChar).trimEnd()
                                if (sliceText.isNotBlank()) {
                                    currentChapterTextPageIndex++
                                    pages.add(
                                        EpubPage.TextPage(
                                            title = ch.title,
                                            pageText = sliceText,
                                            chapterPageIndex = currentChapterTextPageIndex,
                                            chapterTotalPages = chapterTotalTextPages.coerceAtLeast(1)
                                        )
                                    )
                                }
                                startLine = endLine + 1
                            }
                        }
                    }
                }
            }

            val pageCount = pages.size - startPageIndex
            if (pageCount > 0) {
                tableOfContents.add(EpubTocItem(ch.title, startPageIndex, pageCount))
            }
        }

        // Se for mangá / quadrinho (maioria ou todas as páginas são imagens puras),
        // verificar se o tableOfContents é falso (uma entrada por página gerada pelo KCC/spine):
        if (isComicOrManga) {
            val totalBookPages = pages.size
            val isPageByPageToc = tableOfContents.isNotEmpty() && (
                tableOfContents.size >= totalBookPages ||
                tableOfContents.all { it.totalPages <= 1 } ||
                tableOfContents.all { item ->
                    val t = item.title.trim()
                    t.matches(Regex("(?i)^(page|pág|página|p)?\\s*\\d+$")) || t.isBlank()
                }
            )
            if (isPageByPageToc) {
                tableOfContents.clear()
            }
        }
    }

    fun applyStyle(
        fontSize: Float,
        fontFamily: String,
        bgColor: Int,
        textColor: Int,
        dividerColor: Int,
        secondaryColor: Int
    ): Boolean {
        val sizeChanged = this.fontSize != fontSize || this.fontFamily != fontFamily
        this.fontSize = fontSize
        this.fontFamily = fontFamily
        this.themeBgColor = bgColor
        this.themeTextColor = textColor
        this.themeDividerColor = dividerColor
        this.themeSecondaryColor = secondaryColor
        textLayoutCache.clear()

        if (rawChapters.isNotEmpty()) {
            val oldTotal = pages.size
            rebuildPages()
            return oldTotal != pages.size || sizeChanged
        }
        return false
    }

    private fun fallbackScanImagesOrHtml(zip: ZipFile) {
        val entries = zip.entries()
        val images = mutableListOf<String>()
        val htmls = mutableListOf<String>()
        while (entries.hasMoreElements()) {
            val e = entries.nextElement()
            val lower = e.name.lowercase(Locale.ROOT)
            if (lower.endsWith(".jpg") || lower.endsWith(".jpeg") || lower.endsWith(".png") || lower.endsWith(".webp") ||
                lower.endsWith(".bmp") || lower.endsWith(".jfif") || lower.endsWith(".avif") || lower.endsWith(".gif")) {
                images.add(e.name)
            } else if (lower.endsWith(".html") || lower.endsWith(".xhtml") || lower.endsWith(".htm")) {
                htmls.add(e.name)
            }
        }
        val cleanSubfolder = subfolder?.trim()?.trim('/', '\\') ?: ""
        if (cleanSubfolder.isNotBlank()) {
            images.removeAll { !it.contains(cleanSubfolder, ignoreCase = true) }
            htmls.removeAll { !it.contains(cleanSubfolder, ignoreCase = true) }
        }
        if (images.isNotEmpty()) {
            images.sort()
            for (img in images) {
                pages.add(EpubPage.ImagePage(img))
            }
            coverEntryPath = images.firstOrNull()
        } else if (htmls.isNotEmpty()) {
            htmls.sort()
            for (h in htmls) {
                val e = zip.getEntry(h) ?: continue
                val text = cleanHtml(readText(zip.getInputStream(e)))
                if (text.isNotEmpty()) {
                    pages.add(
                        EpubPage.TextPage(
                            title = file.nameWithoutExtension,
                            pageText = text,
                            chapterPageIndex = 1,
                            chapterTotalPages = 1
                        )
                    )
                }
            }
        }
    }

    override fun getTotalPages(): Int = if (pages.isEmpty()) 1 else pages.size

    override fun extractCover(): Bitmap? {
        val coverPath = coverEntryPath ?: run {
            val firstImgPage = pages.firstOrNull { it is EpubPage.ImagePage } as? EpubPage.ImagePage
            firstImgPage?.zipEntryPath
        }

        if (coverPath != null) {
            val entry = zipFile?.getEntry(coverPath)
            if (entry != null) {
                return try {
                    val bytes = zipFile?.getInputStream(entry)?.use { it.readBytes() } ?: return null
                    val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                    ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, options)

                    val reqWidth = 400
                    val reqHeight = 600
                    var inSampleSize = 1
                    if (options.outHeight > reqHeight || options.outWidth > reqWidth) {
                        val halfHeight = options.outHeight / 2
                        val halfWidth = options.outWidth / 2
                        while ((halfHeight / inSampleSize) >= reqHeight && (halfWidth / inSampleSize) >= reqWidth) {
                            inSampleSize *= 2
                        }
                    }

                    val decodeOptions = BitmapFactory.Options().apply {
                        this.inSampleSize = inSampleSize
                        inPreferredConfig = Bitmap.Config.RGB_565
                    }
                    ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, decodeOptions)
                } catch (e: Exception) {
                    e.printStackTrace()
                    null
                }
            }
        }

        // If no image cover, render first text page thumbnail
        return getPageBitmap(0)
    }

    override fun getPageBitmap(pageIndex: Int): Bitmap? {
        if (pages.isEmpty()) {
            val emptyBitmap = Bitmap.createBitmap(1080, 1920, Bitmap.Config.RGB_565)
            Canvas(emptyBitmap).drawColor(themeBgColor)
            return emptyBitmap
        }
        val safeIndex = pageIndex.coerceIn(0, pages.size - 1)
        val page = pages[safeIndex]

        return when (page) {
            is EpubPage.ImagePage -> {
                val entry = zipFile?.getEntry(page.zipEntryPath)
                if (entry != null) {
                    try {
                        val bytes = zipFile?.getInputStream(entry)?.use { it.readBytes() }
                        if (bytes != null && bytes.isNotEmpty()) {
                            val options = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                            ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, options)

                            var sampleSize = 1
                            val maxDimension = 4096
                            while (options.outHeight / sampleSize > maxDimension || options.outWidth / sampleSize > maxDimension) {
                                sampleSize *= 2
                            }

                            val decodeOptions = BitmapFactory.Options().apply {
                                inSampleSize = sampleSize
                                inPreferredConfig = Bitmap.Config.ARGB_8888
                            }
                            val decodedImg = ImageDecoderCompat.decodeByteArray(bytes, 0, bytes.size, decodeOptions)

                            if (decodedImg != null) {
                                if (isComicOrManga) {
                                    // Mangá / Graphic Novel em EPUB:
                                    // Retorna o bitmap nativo original com suas dimensões puras!
                                    // Permite preenchimento perfeito de tela, centralização e zero espaçamento no Webtoon.
                                    return decodedImg
                                } else {
                                    // Livro de literatura com ilustração / capa interna:
                                    // Compõe suavemente sobre a cor do tema de leitura ativo
                                    val pageBitmap = Bitmap.createBitmap(1080, 1920, Bitmap.Config.ARGB_8888)
                                    val canvas = Canvas(pageBitmap)
                                    canvas.drawColor(themeBgColor)

                                    val maxW = 1080f
                                    val maxH = 1920f
                                    val scale = minOf(maxW / decodedImg.width.toFloat(), maxH / decodedImg.height.toFloat(), 1.0f)
                                    val drawW = decodedImg.width * scale
                                    val drawH = decodedImg.height * scale
                                    val left = (1080f - drawW) / 2f
                                    val top = (1920f - drawH) / 2f

                                    val destRect = RectF(left, top, left + drawW, top + drawH)
                                    val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
                                    canvas.drawBitmap(decodedImg, null, destRect, paint)

                                    if (!decodedImg.isRecycled && decodedImg != pageBitmap) {
                                        decodedImg.recycle()
                                    }
                                    return pageBitmap
                                }
                            }
                        }
                    } catch (e: Throwable) {
                        e.printStackTrace()
                    }
                }
                val fallbackBitmap = Bitmap.createBitmap(1080, 1920, Bitmap.Config.ARGB_8888)
                Canvas(fallbackBitmap).drawColor(themeBgColor)
                fallbackBitmap
            }

            is EpubPage.TextPage -> {
                renderTextPage(page, pageIndex, pages.size)
            }
        }
    }

    private fun renderTextPage(page: EpubPage.TextPage, pageIndex: Int, totalPages: Int): Bitmap? {
        return try {
            val width = 1080
            val height = 1920
            val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(bitmap)

            // Dynamic theme background
            canvas.drawColor(themeBgColor)

            // Decorative top header bar
            val headerPaint = Paint().apply {
                color = themeSecondaryColor
                textSize = 28f
                isAntiAlias = true
            }
            val titleText = if (page.title.length > 40) page.title.take(38) + "…" else page.title
            canvas.drawText(titleText, 80f, 80f, headerPaint)

            // Thin top accent divider line
            val dividerPaint = Paint().apply {
                color = themeDividerColor
                strokeWidth = 2f
            }
            canvas.drawLine(80f, 100f, 1000f, 100f, dividerPaint)

            // Draw this page's exact text
            if (page.pageText.isNotEmpty()) {
                val textPaint = createTextPaint()
                val layout = StaticLayout.Builder.obtain(page.pageText, 0, page.pageText.length, textPaint, 920)
                    .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                    .setLineSpacing(8f, 1.25f)
                    .setIncludePad(true)
                    .build()

                canvas.save()
                canvas.translate(80f, 130f)
                layout.draw(canvas)
                canvas.restore()
            }

            // Left Footer: Chapter Progress (e.g. "Capítulo: pág. 3 de 15")
            if (page.chapterTotalPages > 1) {
                val leftFooterPaint = Paint().apply {
                    color = themeSecondaryColor
                    textSize = 24f
                    isAntiAlias = true
                    textAlign = Paint.Align.LEFT
                }
                val chapStr = "Capítulo: pág. ${page.chapterPageIndex} de ${page.chapterTotalPages}"
                canvas.drawText(chapStr, 80f, 1875f, leftFooterPaint)
            }

            // Right Footer: Book Global Page Counter (identico a barra do leitor, ex. "38 / 121")
            val footerPaint = Paint().apply {
                color = themeSecondaryColor
                textSize = 26f
                isAntiAlias = true
                textAlign = Paint.Align.RIGHT
            }
            val currentGlobalPage = pageIndex + 1
            val pageStr = "$currentGlobalPage / $totalPages"
            canvas.drawText(pageStr, 1000f, 1875f, footerPaint)

            bitmap
        } catch (e: Throwable) {
            e.printStackTrace()
            // Even on unexpected error, return a clean theme canvas instead of null black screen
            try {
                val width = 1080
                val height = 1920
                val fallbackBitmap = Bitmap.createBitmap(width, height, Bitmap.Config.RGB_565)
                val canvas = Canvas(fallbackBitmap)
                canvas.drawColor(themeBgColor)
                fallbackBitmap
            } catch (t: Throwable) {
                null
            }
        }
    }

    private fun createTextPaint(): TextPaint {
        val tf = when (fontFamily.lowercase()) {
            "sans", "sans-serif" -> Typeface.SANS_SERIF
            "mono", "monospace" -> Typeface.MONOSPACE
            else -> Typeface.SERIF
        }
        return TextPaint().apply {
            color = themeTextColor
            textSize = this@EpubParser.fontSize
            typeface = tf
            isAntiAlias = true
            letterSpacing = 0.02f
        }
    }

    override fun close() {
        try {
            textLayoutCache.clear()
            rawChapters.clear()
            pages.clear()
            zipFile?.close()
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }

    companion object {
        private fun resolvePath(baseDir: String, relative: String): String {
            val combined = if (baseDir.isEmpty()) relative else baseDir + relative
            val parts = combined.replace('\\', '/').split("/")
            val resolved = mutableListOf<String>()
            for (p in parts) {
                if (p.isEmpty() || p == ".") continue
                if (p == "..") {
                    if (resolved.isNotEmpty()) resolved.removeAt(resolved.size - 1)
                } else {
                    resolved.add(p)
                }
            }
            return resolved.joinToString("/")
        }

        private val NUMERIC_ENTITY_REGEX = Regex("&#([0-9]{1,7});")
        private val HEX_ENTITY_REGEX = Regex("(?i)&#x([0-9a-f]{1,6});")

        private fun decodeEntities(input: String): String {
            // 1. Decodifica entidades numéricas decimais: &#243; -> ó, &#233; -> é, &#231; -> ç, etc.
            var text = NUMERIC_ENTITY_REGEX.replace(input) { match ->
                try {
                    val code = match.groupValues[1].toInt()
                    if (Character.isValidCodePoint(code)) {
                        String(Character.toChars(code))
                    } else {
                        match.value
                    }
                } catch (e: Exception) {
                    match.value
                }
            }
            // 2. Decodifica entidades numéricas hexadecimais: &#xE9; -> é
            text = HEX_ENTITY_REGEX.replace(text) { match ->
                try {
                    val code = match.groupValues[1].toInt(16)
                    if (Character.isValidCodePoint(code)) {
                        String(Character.toChars(code))
                    } else {
                        match.value
                    }
                } catch (e: Exception) {
                    match.value
                }
            }
            // 3. Decodifica entidades nomeadas (&aacute;, &ccedil;, &quot;, etc.) via Html.fromHtml
            return try {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                    Html.fromHtml(text, Html.FROM_HTML_MODE_LEGACY).toString()
                } else {
                    @Suppress("DEPRECATION")
                    Html.fromHtml(text).toString()
                }
            } catch (e: Exception) {
                text
            }
        }

        private fun cleanHtml(html: String): String {
            val noTags = html
                .replace(Regex("(?s)<head.*?</head>"), "")
                .replace(Regex("(?s)<script.*?</script>"), "")
                .replace(Regex("(?s)<style.*?</style>"), "")
                .replace(Regex("[\\r\\n]+"), " ")
                .replace(Regex("(?i)<br[^>]*>"), "\n")
                .replace(Regex("(?i)</?(?:p|div|h[1-6]|li|blockquote|tr|section|article)[^>]*>"), "\n\n")
                .replace(Regex("<[^>]+>"), "")

            val decoded = decodeEntities(noTags)

            return decoded.replace(Regex("[ \\t]+"), " ")
                .replace(Regex(" *\\n *"), "\n")
                .replace(Regex("\\n{3,}"), "\n\n")
                .trim()
        }

        private fun readText(inputStream: InputStream): String {
            val baos = ByteArrayOutputStream()
            val buf = ByteArray(8192)
            var n: Int
            while (inputStream.read(buf).also { n = it } != -1) {
                baos.write(buf, 0, n)
            }
            return baos.toString("UTF-8")
        }

        fun getInternalChapters(file: File): List<com.cover.reader.model.InternalChapter> {
            if (!file.exists()) return emptyList()
            return try {
                val zip = ZipFile(file)
                val tocMap = mutableMapOf<String, String>()
                var ncxEntry: ZipEntry? = null
                val containerEntry = zip.getEntry("META-INF/container.xml")
                if (containerEntry != null) {
                    val cXml = readText(zip.getInputStream(containerEntry))
                    val m = Pattern.compile("full-path=[\"']([^\"']+\\.opf)[\"']", Pattern.CASE_INSENSITIVE).matcher(cXml)
                    if (m.find()) {
                        val opf = zip.getEntry(m.group(1) ?: "")
                        if (opf != null) {
                            val opfContent = readText(zip.getInputStream(opf))
                            val ncxMatcher = Pattern.compile("<item\\s+[^>]*id=[\"']ncx[\"'][^>]*href=[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE).matcher(opfContent)
                            if (ncxMatcher.find()) {
                                val opfDir = if (opf.name.contains('/')) opf.name.substringBeforeLast('/') + "/" else ""
                                ncxEntry = zip.getEntry(opfDir + ncxMatcher.group(1))
                            }
                        }
                    }
                }
                if (ncxEntry == null) {
                    val en = zip.entries()
                    while (en.hasMoreElements()) {
                        val e = en.nextElement()
                        if (e.name.endsWith(".ncx", ignoreCase = true)) {
                            ncxEntry = e
                            break
                        }
                    }
                }
                if (ncxEntry != null) {
                    val ncxXml = readText(zip.getInputStream(ncxEntry))
                    val navRegex = Pattern.compile("(?s)<navPoint[^>]*>.*?<text>([^<]+)</text>.*?<content\\s+src=[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE).matcher(ncxXml)
                    while (navRegex.find()) {
                        val t = navRegex.group(1)?.trim() ?: ""
                        val src = navRegex.group(2)?.trim()?.replace('\\', '/') ?: ""
                        if (t.isNotBlank() && src.isNotBlank()) {
                            tocMap[src] = cleanHtml(t)
                        }
                    }
                }

                val folderPages = linkedMapOf<String, MutableList<Int>>()
                val imageEntries = mutableListOf<ZipEntry>()
                val en = zip.entries()
                while (en.hasMoreElements()) {
                    val e = en.nextElement()
                    if (!e.isDirectory && CbzParser.isImageFileStatic(e.name)) {
                        imageEntries.add(e)
                    }
                }
                imageEntries.sortWith { o1, o2 -> com.cover.reader.model.NaturalOrderComparator.compare(o1.name, o2.name) }

                for ((idx, e) in imageEntries.withIndex()) {
                    val clean = e.name.replace('\\', '/').trimStart('/')
                    val parts = clean.split('/').filter { part -> part.isNotEmpty() }
                    var folder = if (parts.size >= 2) parts[parts.size - 2] else ""
                    if (folder.equals("Images", ignoreCase = true) || folder.equals("OEBPS", ignoreCase = true) || folder.equals("Text", ignoreCase = true)) {
                        folder = ""
                    }
                    if (folder.isNotEmpty()) {
                        folderPages.getOrPut(folder) { mutableListOf() }.add(idx)
                    }
                }
                zip.close()

                if (folderPages.size >= 2) {
                    folderPages.map { (folder, pages) ->
                        var prettyName = folder
                        for ((src, label) in tocMap) {
                            if (src.contains(folder, ignoreCase = true)) {
                                prettyName = label
                                break
                            }
                        }
                        com.cover.reader.model.InternalChapter(
                            name = prettyName,
                            startPage = pages.first(),
                            pageCount = pages.size,
                            folderName = folder
                        )
                    }
                } else {
                    emptyList()
                }
            } catch (t: Throwable) {
                t.printStackTrace()
                emptyList()
            }
        }
    }
}
