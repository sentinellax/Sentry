package com.cover.reader.ui

import android.graphics.Color
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.core.content.ContextCompat
import androidx.recyclerview.widget.RecyclerView
import coil.load
import com.cover.reader.R
import com.cover.reader.databinding.ItemChapterRowBinding
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import java.io.File

class ChapterAdapter(
    private var chapters: List<ComicBook>,
    private val onChapterClick: (ComicBook) -> Unit,
    private val onChapterLongClick: ((ComicBook) -> Unit)? = null
) : RecyclerView.Adapter<ChapterAdapter.ChapterViewHolder>() {

    fun updateData(newChapters: List<ComicBook>) {
        chapters = newChapters
        notifyDataSetChanged()
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ChapterViewHolder {
        val binding = ItemChapterRowBinding.inflate(LayoutInflater.from(parent.context), parent, false)
        return ChapterViewHolder(binding)
    }

    override fun onBindViewHolder(holder: ChapterViewHolder, position: Int) {
        holder.bind(chapters[position])
    }

    override fun getItemCount(): Int = chapters.size

    inner class ChapterViewHolder(private val binding: ItemChapterRowBinding) :
        RecyclerView.ViewHolder(binding.root) {

        fun bind(book: ComicBook) {
            val context = binding.root.context
            val rawName = if (book.isRemote) book.title else if (book.file.isDirectory) book.file.name else book.file.nameWithoutExtension
            binding.txtChapterTitle.text = if (book.title.isNotBlank()) book.title else rawName
            binding.txtChapterSize.text = if (book.totalPages > 0) context.getString(com.cover.reader.R.string.reader_pages_and_size, book.totalPages, book.formattedFileSize) else book.formattedFileSize

            // Format Badge Style
            binding.txtChapterBadge.text = if (book.isRemote) "${book.format.displayName} • LAN" else book.format.displayName
            val badgeColor = when (book.format) {
                BookFormat.CBR -> ContextCompat.getColor(context, R.color.badge_cbr)
                BookFormat.CBZ -> ContextCompat.getColor(context, R.color.badge_cbz)
                BookFormat.PDF -> ContextCompat.getColor(context, R.color.badge_pdf)
                BookFormat.EPUB -> ContextCompat.getColor(context, R.color.badge_epub)
                BookFormat.MOBI -> ContextCompat.getColor(context, R.color.badge_mobi)
                BookFormat.IMG -> ContextCompat.getColor(context, R.color.badge_img)
            }
            binding.txtChapterBadge.setTextColor(badgeColor)

            // Cover Image (local File ou URL HTTP do SENTRYweb)
            val cover = book.coverPath
            val isHttp = !cover.isNullOrEmpty() && (cover.startsWith("http://") || cover.startsWith("https://"))
            if (isHttp) {
                val fallback = CoverGenerator.generateStylishCover(rawName, book.format)
                val placeholderDrawable = android.graphics.drawable.BitmapDrawable(context.resources, fallback)
                binding.imgChapterCover.load(cover) {
                    crossfade(true)
                    placeholder(placeholderDrawable)
                    error(placeholderDrawable)
                }
            } else if (!cover.isNullOrEmpty() && File(cover).exists()) {
                binding.imgChapterCover.load(File(cover)) {
                    crossfade(true)
                }
            } else {
                val fallback = CoverGenerator.generateStylishCover(rawName, book.format)
                binding.imgChapterCover.setImageBitmap(fallback)
            }

            // Progress Status (Bolinha verde para lidos, barra ciano para em andamento!)
            when {
                book.isFinished -> {
                    binding.dotReadStatus.visibility = View.VISIBLE
                    binding.txtChapterStatus.text = context.getString(com.cover.reader.R.string.chapter_status_read)
                    binding.txtChapterStatus.setTextColor(Color.parseColor("#10B981")) // Verde Esmeralda
                    binding.progressChapter.visibility = View.GONE
                }
                book.currentPage > 0 -> {
                    binding.dotReadStatus.visibility = View.GONE
                    val total = if (book.totalPages > 0) book.totalPages else book.currentPage
                    val percent = if (book.progressPercentage == 0 && book.currentPage > 0) 1 else book.progressPercentage
                    binding.txtChapterStatus.text = "$percent% (${book.currentPage}/$total)"
                    binding.txtChapterStatus.setTextColor(ContextCompat.getColor(context, R.color.cyan_accent))
                    binding.progressChapter.visibility = View.VISIBLE
                    binding.progressChapter.progress = percent
                }
                else -> {
                    binding.dotReadStatus.visibility = View.GONE
                    binding.txtChapterStatus.text = ""
                    binding.progressChapter.visibility = View.GONE
                }
            }

            binding.root.setOnClickListener {
                onChapterClick(book)
            }

            binding.root.setOnLongClickListener {
                onChapterLongClick?.invoke(book)
                true
            }
        }
    }
}
