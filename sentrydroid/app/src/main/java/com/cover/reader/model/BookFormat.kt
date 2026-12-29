package com.cover.reader.model

import java.io.File
import java.util.Locale

enum class BookFormat(val extension: String, val displayName: String) {
    CBZ("cbz", "CBZ"),
    CBR("cbr", "CBR"),
    PDF("pdf", "PDF"),
    EPUB("epub", "EPUB"),
    MOBI("mobi", "MOBI"),
    IMG("img", "IMG");

    companion object {
        fun fromFile(file: File): BookFormat? {
            if (file.isDirectory) {
                val children = file.listFiles() ?: return null
                // Se a pasta contém arquivos de quadrinhos ou livros (.cbz, .cbr, .pdf, .epub),
                // ela é um diretório de série/obra, e NUNCA um livro solto IMG!
                val hasBookArchives = children.any { child ->
                    if (child.isDirectory) false
                    else {
                        val n = child.name.lowercase(Locale.ROOT)
                        n.endsWith(".cbz") || n.endsWith(".zip") ||
                        n.endsWith(".cbr") || n.endsWith(".rar") ||
                        n.endsWith(".pdf") || n.endsWith(".epub") ||
                        n.endsWith(".mobi") || n.endsWith(".prc") || n.endsWith(".azw")
                    }
                }
                if (hasBookArchives) return null

                val hasImages = children.any { it.isFile && com.cover.reader.parser.ImageFolderParser.isImageFile(it.name) }
                return if (hasImages) IMG else null
            }
            val name = file.name.lowercase(Locale.ROOT)
            return when {
                name.endsWith(".cbz") || name.endsWith(".zip") -> CBZ
                name.endsWith(".cbr") || name.endsWith(".rar") -> CBR
                name.endsWith(".pdf") -> PDF
                name.endsWith(".epub") -> EPUB
                name.endsWith(".mobi") || name.endsWith(".prc") || name.endsWith(".azw") -> MOBI
                else -> null
            }
        }

        fun isSupported(file: File): Boolean = fromFile(file) != null
    }
}
