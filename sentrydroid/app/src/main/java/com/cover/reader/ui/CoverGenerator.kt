package com.cover.reader.ui

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.util.LruCache
import com.cover.reader.model.BookFormat

object CoverGenerator {

    private val coverCache = LruCache<String, Bitmap>(60)

    fun generateStylishCover(title: String, format: BookFormat): Bitmap {
        val cacheKey = "${title}_${format.name}"
        synchronized(coverCache) {
            val cached = coverCache.get(cacheKey)
            if (cached != null && !cached.isRecycled) {
                return cached
            }
        }

        val width = 360
        val height = 520
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.RGB_565) // 50% lighter memory than ARGB_8888
        val canvas = Canvas(bitmap)

        // Exact Mockup B Colors
        val (colorStart, colorEnd, accentColor) = when (format) {
            BookFormat.CBZ -> Triple(Color.parseColor("#4C1D95"), Color.parseColor("#0F0728"), Color.parseColor("#A855F7")) // Deep Purple
            BookFormat.CBR -> Triple(Color.parseColor("#164E63"), Color.parseColor("#041B26"), Color.parseColor("#06B6D4")) // Cyan/Blue
            BookFormat.PDF -> Triple(Color.parseColor("#78350F"), Color.parseColor("#260E04"), Color.parseColor("#F59E0B")) // Warm Amber/Bronze
            BookFormat.EPUB -> Triple(Color.parseColor("#1E3A8A"), Color.parseColor("#0B132B"), Color.parseColor("#38BDF8")) // Dark Blue
            BookFormat.MOBI -> Triple(Color.parseColor("#7C2D12"), Color.parseColor("#1C0A04"), Color.parseColor("#F97316")) // Kindle Orange
            BookFormat.IMG -> Triple(Color.parseColor("#854D0E"), Color.parseColor("#1C1004"), Color.parseColor("#FBBF24")) // Warm Amber Gold
        }

        // Draw Background Gradient (Top-left to bottom-right)
        val bgPaint = Paint().apply {
            shader = LinearGradient(0f, 0f, width.toFloat(), height.toFloat(), colorStart, colorEnd, Shader.TileMode.CLAMP)
        }
        canvas.drawRect(0f, 0f, width.toFloat(), height.toFloat(), bgPaint)

        // Subtle diagonal artistic overlay lines
        val linePaint = Paint().apply {
            color = Color.parseColor("#12FFFFFF")
            strokeWidth = 2f
            isAntiAlias = true
        }
        canvas.drawLine(0f, height * 0.3f, width.toFloat(), height * 0.6f, linePaint)
        canvas.drawLine(0f, height * 0.5f, width.toFloat(), height * 0.8f, linePaint)

        // Draw Book Title in Bold Uppercase (Mockup B style)
        val titlePaint = TextPaint().apply {
            color = Color.WHITE
            textSize = 28f
            isFakeBoldText = true
            isAntiAlias = true
            setShadowLayer(10f, 0f, 4f, Color.parseColor("#99000000"))
        }

        val textWidth = width - 48
        val displayTitle = title.take(35).uppercase()

        val staticLayout = StaticLayout.Builder.obtain(displayTitle, 0, displayTitle.length, titlePaint, textWidth)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
            .setLineSpacing(4f, 1.15f)
            .build()

        canvas.save()
        // Position title near the middle-bottom like Mockup B
        val titleY = (height * 0.55f) - (staticLayout.height / 2f)
        canvas.translate(24f, titleY)
        staticLayout.draw(canvas)
        canvas.restore()

        synchronized(coverCache) {
            coverCache.put(cacheKey, bitmap)
        }

        return bitmap
    }
}
