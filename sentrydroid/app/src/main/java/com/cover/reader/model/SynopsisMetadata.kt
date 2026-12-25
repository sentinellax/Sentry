package com.cover.reader.model

import java.io.Serializable

data class SynopsisMetadata(
    val title: String,
    val cleanSearchQuery: String,
    val synopsis: String,
    val genres: List<String> = emptyList(),
    val status: String? = null,
    val author: String? = null,
    val year: String? = null,
    val source: String = "MangaDex (PT-BR)",
    val fetchedAt: Long = System.currentTimeMillis()
) : Serializable
