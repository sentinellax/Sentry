package com.cover.reader.parser

import android.graphics.Bitmap
import android.graphics.Color
import kotlin.math.max
import kotlin.math.min

object ImageCropper {

    /**
     * Detects solid borders (white or black) and crops them to maximize reading area on OLED screens.
     */
    fun autoCropBorders(source: Bitmap, tolerance: Int = 18): Bitmap {
        val width = source.width
        val height = source.height

        if (width < 50 || height < 50) return source

        // Check top margin
        var top = 0
        val sampleColor = source.getPixel(width / 2, 0)
        val isLight = isColorLight(sampleColor)

        for (y in 0 until height / 6) {
            var rowMatch = true
            for (x in 0 until width step 20) {
                if (isLight != isColorLight(source.getPixel(x, y))) {
                    rowMatch = false
                    break
                }
            }
            if (!rowMatch) {
                top = max(0, y - 2)
                break
            }
        }

        // Check bottom margin
        var bottom = height
        for (y in height - 1 downTo height - (height / 6)) {
            var rowMatch = true
            for (x in 0 until width step 20) {
                if (isLight != isColorLight(source.getPixel(x, y))) {
                    rowMatch = false
                    break
                }
            }
            if (!rowMatch) {
                bottom = min(height, y + 2)
                break
            }
        }

        // Check left margin
        var left = 0
        for (x in 0 until width / 6) {
            var colMatch = true
            for (y in top until bottom step 20) {
                if (isLight != isColorLight(source.getPixel(x, y))) {
                    colMatch = false
                    break
                }
            }
            if (!colMatch) {
                left = max(0, x - 2)
                break
            }
        }

        // Check right margin
        var right = width
        for (x in width - 1 downTo width - (width / 6)) {
            var colMatch = true
            for (y in top until bottom step 20) {
                if (isLight != isColorLight(source.getPixel(x, y))) {
                    colMatch = false
                    break
                }
            }
            if (!colMatch) {
                right = min(width, x + 2)
                break
            }
        }

        val cropWidth = right - left
        val cropHeight = bottom - top

        return if (cropWidth > width * 0.7 && cropHeight > height * 0.7 && (left > 4 || right < width - 4 || top > 4 || bottom < height - 4)) {
            try {
                Bitmap.createBitmap(source, left, top, cropWidth, cropHeight)
            } catch (e: Exception) {
                source
            }
        } else {
            source
        }
    }

    private fun isColorLight(pixel: Int): Boolean {
        val r = Color.red(pixel)
        val g = Color.green(pixel)
        val b = Color.blue(pixel)
        val luminance = (0.299 * r + 0.587 * g + 0.114 * b)
        return luminance > 225 // near white margin
    }
}
