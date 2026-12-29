package com.cover.reader.parser

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.RandomAccessFile
import java.nio.charset.Charset
import kotlin.math.min

/**
 * Parser nativo 100% offline para arquivos MOBI / PRC / AZW (PalmDB + PalmDOC LZ77 + EXTH).
 * Suporta renderização tipográfica paginada com os mesmos temas e fontes do EpubParser.
 */
class MobiParser(private val file: File) : IBookParser {

    var fontSize: Float = 33f
    var fontFamily: String = "serif"
    var themeBgColor: Int = Color.parseColor("#000000")
    var themeTextColor: Int = Color.parseColor("#F8FAFC")
    var themeDividerColor: Int = Color.parseColor("#1E293B")
    var themeSecondaryColor: Int = Color.parseColor("#64748B")

    private var bookTitle: String = file.nameWithoutExtension
    private var fullPlainText: String = ""
    private val pages: MutableList<String> = mutableListOf()
    private var coverBytes: ByteArray? = null

    init {
        parseMobi()
        repaginate()
    }

    fun updateAppearance(
        fontSize: Float,
        fontFamily: String,
        bgColor: Int,
        textColor: Int,
        dividerColor: Int,
        secondaryColor: Int
    ): Boolean {
        val layoutChanged = this.fontSize != fontSize || this.fontFamily != fontFamily
        this.fontSize = fontSize
        this.fontFamily = fontFamily
        this.themeBgColor = bgColor
        this.themeTextColor = textColor
        this.themeDividerColor = dividerColor
        this.themeSecondaryColor = secondaryColor
        if (layoutChanged) {
            repaginate()
        }
        return layoutChanged
    }

    private fun parseMobi() {
        if (!file.exists() || file.length() < 80) return
        try {
            RandomAccessFile(file, "r").use { raf ->
                val totalLen = raf.length().toInt()
                if (totalLen < 80) return

                raf.seek(76)
                val numRecords = raf.readUnsignedShort()
                if (numRecords <= 0 || 78 + numRecords * 8 > totalLen) return

                val offsets = IntArray(numRecords)
                for (i in 0 until numRecords) {
                    raf.seek((78 + i * 8).toLong())
                    offsets[i] = raf.readInt()
                }

                fun readRecord(idx: Int): ByteArray {
                    if (idx < 0 || idx >= numRecords) return ByteArray(0)
                    val start = offsets[idx].coerceIn(0, totalLen)
                    val end = if (idx + 1 < numRecords) offsets[idx + 1].coerceIn(start, totalLen) else totalLen
                    val len = (end - start).coerceAtLeast(0)
                    if (len == 0) return ByteArray(0)
                    val buf = ByteArray(len)
                    raf.seek(start.toLong())
                    raf.readFully(buf)
                    return buf
                }

                val rec0 = readRecord(0)
                if (rec0.size < 16) return

                val compression = readUInt16BE(rec0, 0)
                val textRecordCount = readUInt16BE(rec0, 8)
                val encryptionType = readUInt16BE(rec0, 12)

                var encoding = 65001 // UTF-8 default
                var firstImageIndex = -1
                var coverOffset = -1
                var thumbOffset = -1

                // Verifica header MOBI (magic "MOBI" no offset 16)
                if (rec0.size >= 132 &&
                    rec0[16] == 'M'.code.toByte() &&
                    rec0[17] == 'O'.code.toByte() &&
                    rec0[18] == 'B'.code.toByte() &&
                    rec0[19] == 'I'.code.toByte()
                ) {
                    val mobiHeaderLen = readUInt32BE(rec0, 20).toInt()
                    encoding = readUInt32BE(rec0, 28).toInt()
                    val fullNameOffset = readUInt32BE(rec0, 84).toInt()
                    val fullNameLength = readUInt32BE(rec0, 88).toInt()
                    if (fullNameOffset > 0 && fullNameLength > 0 && fullNameOffset + fullNameLength <= rec0.size) {
                        val cs = if (encoding == 1252) Charset.forName("windows-1252") else Charsets.UTF_8
                        val rawName = String(rec0, fullNameOffset, fullNameLength, cs).trim()
                        if (rawName.isNotEmpty()) bookTitle = rawName
                    }
                    firstImageIndex = readUInt32BE(rec0, 108).toInt()
                    val exthFlags = readUInt32BE(rec0, 128).toInt()

                    // Parse EXTH header para encontrar capa oficial (CoverOffset = 201 / ThumbOffset = 202)
                    val exthStart = 16 + mobiHeaderLen
                    if ((exthFlags and 0x40) != 0 && exthStart + 12 <= rec0.size &&
                        rec0[exthStart] == 'E'.code.toByte() &&
                        rec0[exthStart + 1] == 'X'.code.toByte() &&
                        rec0[exthStart + 2] == 'T'.code.toByte() &&
                        rec0[exthStart + 3] == 'H'.code.toByte()
                    ) {
                        val exthCount = readUInt32BE(rec0, exthStart + 8).toInt()
                        var pos = exthStart + 12
                        for (j in 0 until exthCount) {
                            if (pos + 8 > rec0.size) break
                            val recType = readUInt32BE(rec0, pos).toInt()
                            val recLen = readUInt32BE(rec0, pos + 4).toInt()
                            if (recLen < 8 || pos + recLen > rec0.size) break
                            if (recType == 201 && recLen >= 12) {
                                coverOffset = readUInt32BE(rec0, pos + 8).toInt()
                            } else if (recType == 202 && recLen >= 12) {
                                thumbOffset = readUInt32BE(rec0, pos + 8).toInt()
                            }
                            pos += recLen
                        }
                    }
                }

                // Extrair capa (se disponível)
                if (firstImageIndex in 1 until numRecords) {
                    val chosenIdx = when {
                        coverOffset >= 0 && firstImageIndex + coverOffset < numRecords -> firstImageIndex + coverOffset
                        thumbOffset >= 0 && firstImageIndex + thumbOffset < numRecords -> firstImageIndex + thumbOffset
                        else -> firstImageIndex
                    }
                    val imgCandidate = readRecord(chosenIdx)
                    if (isImageBytes(imgCandidate)) {
                        coverBytes = imgCandidate
                    } else {
                        // Procura primeira imagem válida a partir de firstImageIndex
                        for (idx in firstImageIndex until min(numRecords, firstImageIndex + 12)) {
                            val b = readRecord(idx)
                            if (isImageBytes(b)) {
                                coverBytes = b
                                break
                            }
                        }
                    }
                }

                if (encryptionType != 0) {
                    fullPlainText = "Este arquivo MOBI possui proteção DRM e não pode ser aberto."
                    return
                }

                // Descomprimir registros de texto (1..textRecordCount)
                val outStream = ByteArrayOutputStream()
                val maxTextRec = min(textRecordCount, numRecords - 1)
                for (i in 1..maxTextRec) {
                    val rec = readRecord(i)
                    if (rec.isEmpty()) continue
                    when (compression) {
                        1 -> outStream.write(rec)
                        2 -> outStream.write(decompressPalmDoc(rec))
                        else -> {
                            // Compressão não suportada (ex: Huff/CDIC 17480)
                            if (outStream.size() == 0) {
                                fullPlainText = "Este arquivo MOBI usa compressão avançada (Huff/CDIC) ainda não suportada."
                                return
                            }
                        }
                    }
                }

                val charset = if (encoding == 1252) Charset.forName("windows-1252") else Charsets.UTF_8
                val rawHtml = String(outStream.toByteArray(), charset)
                fullPlainText = htmlToCleanText(rawHtml)
            }
        } catch (e: Exception) {
            e.printStackTrace()
            if (fullPlainText.isEmpty()) {
                fullPlainText = "Não foi possível ler o conteúdo deste arquivo MOBI."
            }
        }
    }

    private fun decompressPalmDoc(data: ByteArray): ByteArray {
        val out = ByteArrayOutputStream(data.size * 2)
        var i = 0
        while (i < data.size) {
            val b = data[i].toInt() and 0xFF
            i++
            when {
                b == 0 -> out.write(0)
                b in 1..8 -> {
                    val count = min(b, data.size - i)
                    for (k in 0 until count) {
                        out.write(data[i + k].toInt() and 0xFF)
                    }
                    i += count
                }
                b in 9..0x7F -> out.write(b)
                b in 0x80..0xBF -> {
                    if (i >= data.size) break
                    val next = data[i].toInt() and 0xFF
                    i++
                    val combined = (b shl 8) or next
                    val distance = (combined shr 3) and 0x07FF
                    val length = (combined and 0x07) + 3
                    val cur = out.toByteArray()
                    if (distance in 1..cur.size) {
                        val startPos = cur.size - distance
                        for (k in 0 until length) {
                            val srcIdx = startPos + (k % distance)
                            if (srcIdx in cur.indices) {
                                out.write(cur[srcIdx].toInt() and 0xFF)
                            }
                        }
                    }
                }
                else -> {
                    // 0xC0..0xFF: espaço seguido do caractere (b xor 0x80)
                    out.write(' '.code)
                    out.write(b xor 0x80)
                }
            }
        }
        return out.toByteArray()
    }

    private fun htmlToCleanText(html: String): String {
        var text = html
            .replace(Regex("<head[^>]*>[\\s\\S]*?</head>", RegexOption.IGNORE_CASE), "")
            .replace(Regex("<style[^>]*>[\\s\\S]*?</style>", RegexOption.IGNORE_CASE), "")
            .replace(Regex("<script[^>]*>[\\s\\S]*?</script>", RegexOption.IGNORE_CASE), "")
            .replace(Regex("<br\\s*/?>", RegexOption.IGNORE_CASE), "\n")
            .replace(Regex("</(p|div|h[1-6]|li|blockquote|tr)>", RegexOption.IGNORE_CASE), "\n\n")
            .replace(Regex("<(p|h[1-6]|li)[^>]*>", RegexOption.IGNORE_CASE), "\n")
            .replace(Regex("<[^>]+>"), "")

        text = decodeHtmlEntities(text)
            .replace("\r\n", "\n")
            .replace("\r", "\n")
            .replace(Regex("[ \t]+"), " ")
            .replace(Regex("\n{3,}"), "\n\n")
            .trim()

        return text.ifEmpty { "Arquivo MOBI vazio." }
    }

    private fun decodeHtmlEntities(input: String): String {
        var s = input
            .replace("&nbsp;", " ")
            .replace("&amp;", "&")
            .replace("&lt;", "<")
            .replace("&gt;", ">")
            .replace("&quot;", "\"")
            .replace("&apos;", "'")
            .replace("&#39;", "'")
            .replace("&mdash;", "—")
            .replace("&ndash;", "–")
            .replace("&hellip;", "…")
            .replace("&laquo;", "«")
            .replace("&raquo;", "»")

        s = Regex("&#(\\d+);").replace(s) { m ->
            val code = m.groupValues[1].toIntOrNull()
            if (code != null && code in 1..0x10FFFF) String(Character.toChars(code)) else m.value
        }
        s = Regex("&#x([0-9a-fA-F]+);").replace(s) { m ->
            val code = m.groupValues[1].toIntOrNull(16)
            if (code != null && code in 1..0x10FFFF) String(Character.toChars(code)) else m.value
        }
        return s
    }

    private fun repaginate() {
        pages.clear()
        if (fullPlainText.isEmpty()) {
            pages.add(" ")
            return
        }

        val textPaint = createTextPaint()
        val contentWidth = 920
        val maxPageHeight = 1600

        val layout = StaticLayout.Builder.obtain(fullPlainText, 0, fullPlainText.length, textPaint, contentWidth)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
            .setLineSpacing(8f, 1.25f)
            .setIncludePad(true)
            .build()

        var pageStartChar = 0
        var pageTopY = 0
        val totalLines = layout.lineCount

        for (line in 0 until totalLines) {
            val lineBottom = layout.getLineBottom(line)
            if (lineBottom - pageTopY > maxPageHeight && line > 0) {
                val lineStart = layout.getLineStart(line)
                val chunk = fullPlainText.substring(pageStartChar, lineStart).trim()
                if (chunk.isNotEmpty()) pages.add(chunk)
                pageStartChar = lineStart
                pageTopY = layout.getLineTop(line)
            }
        }
        if (pageStartChar < fullPlainText.length) {
            val tail = fullPlainText.substring(pageStartChar).trim()
            if (tail.isNotEmpty()) pages.add(tail)
        }
        if (pages.isEmpty()) pages.add(fullPlainText)
    }

    private fun createTextPaint(): TextPaint {
        val tf = when (fontFamily.lowercase()) {
            "sans", "sans-serif" -> Typeface.SANS_SERIF
            "mono", "monospace" -> Typeface.MONOSPACE
            else -> Typeface.SERIF
        }
        return TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = themeTextColor
            textSize = fontSize
            typeface = tf
        }
    }

    override fun getTotalPages(): Int = pages.size

    override fun getPageBitmap(pageIndex: Int): Bitmap? {
        if (pages.isEmpty()) return null
        val safeIdx = pageIndex.coerceIn(0, pages.size - 1)
        val pageText = pages[safeIdx]

        return try {
            val width = 1080
            val height = 1920
            val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(bitmap)
            canvas.drawColor(themeBgColor)

            val headerPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = themeSecondaryColor
                textSize = 24f
                typeface = Typeface.SANS_SERIF
            }
            val titleShort = if (bookTitle.length > 42) bookTitle.take(40) + "…" else bookTitle
            canvas.drawText(titleShort, 80f, 82f, headerPaint)

            val dividerPaint = Paint().apply {
                color = themeDividerColor
                strokeWidth = 2f
            }
            canvas.drawLine(80f, 102f, (width - 80).toFloat(), 102f, dividerPaint)

            val textPaint = createTextPaint()
            val layout = StaticLayout.Builder.obtain(pageText, 0, pageText.length, textPaint, 920)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                .setLineSpacing(8f, 1.25f)
                .setIncludePad(true)
                .build()

            canvas.save()
            canvas.translate(80f, 140f)
            layout.draw(canvas)
            canvas.restore()

            canvas.drawLine(80f, (height - 105).toFloat(), (width - 80).toFloat(), (height - 105).toFloat(), dividerPaint)
            val footerText = "${safeIdx + 1} / ${pages.size}"
            val footerWidth = headerPaint.measureText(footerText)
            canvas.drawText(footerText, (width - 80 - footerWidth), (height - 60).toFloat(), headerPaint)

            bitmap
        } catch (t: Throwable) {
            null
        }
    }

    override fun extractCover(): Bitmap? {
        val bytes = coverBytes ?: return null
        return try {
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
        } catch (e: Exception) {
            null
        }
    }

    override fun close() {
        pages.clear()
        coverBytes = null
    }

    private fun isImageBytes(bytes: ByteArray): Boolean {
        if (bytes.size < 4) return false
        val b0 = bytes[0].toInt() and 0xFF
        val b1 = bytes[1].toInt() and 0xFF
        val b2 = bytes[2].toInt() and 0xFF
        val b3 = bytes[3].toInt() and 0xFF
        // JPEG, PNG, GIF, BMP
        return (b0 == 0xFF && b1 == 0xD8) ||
               (b0 == 0x89 && b1 == 0x50 && b2 == 0x4E && b3 == 0x47) ||
               (b0 == 0x47 && b1 == 0x49 && b2 == 0x46) ||
               (b0 == 0x42 && b1 == 0x4D)
    }

    private fun readUInt16BE(b: ByteArray, off: Int): Int =
        ((b[off].toInt() and 0xFF) shl 8) or (b[off + 1].toInt() and 0xFF)

    private fun readUInt32BE(b: ByteArray, off: Int): Long =
        ((b[off].toLong() and 0xFF) shl 24) or
        ((b[off + 1].toLong() and 0xFF) shl 16) or
        ((b[off + 2].toLong() and 0xFF) shl 8) or
        (b[off + 3].toLong() and 0xFF)
}
