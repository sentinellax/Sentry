package com.cover.reader.model

import java.io.Serializable

data class InternalChapter(
    val name: String,
    val startPage: Int,
    val pageCount: Int,
    val folderName: String = name
) : Serializable
