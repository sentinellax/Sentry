package com.cover.reader.parser

import android.graphics.Bitmap
import java.io.Closeable

interface IBookParser : Closeable {
    fun getTotalPages(): Int
    fun getPageBitmap(pageIndex: Int): Bitmap?
    fun extractCover(): Bitmap?
}
