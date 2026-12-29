package com.cover.reader.ui

import android.content.Context
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.core.content.ContextCompat
import androidx.recyclerview.widget.RecyclerView
import coil.load
import com.cover.reader.R
import com.cover.reader.databinding.ItemContinueReadingCardBinding
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import java.io.File

class ContinueReadingAdapter(
    private var books: List<ComicBook>,
    private val onBookClick: (ComicBook) -> Unit
) : RecyclerView.Adapter<ContinueReadingAdapter.ContinueReadingViewHolder>() {

    fun updateData(newBooks: List<ComicBook>) {
        books = newBooks
        notifyDataSetChanged()
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ContinueReadingViewHolder {
        val binding = ItemContinueReadingCardBinding.inflate(
            LayoutInflater.from(parent.context),
            parent,
            false
        )
        return ContinueReadingViewHolder(binding)
    }

    override fun onBindViewHolder(holder: ContinueReadingViewHolder, position: Int) {
        holder.bind(books[position])
    }

    override fun getItemCount(): Int = books.size

    inner class ContinueReadingViewHolder(
        private val binding: ItemContinueReadingCardBinding
    ) : RecyclerView.ViewHolder(binding.root) {

        fun bind(book: ComicBook) {
            val context = binding.root.context

            // Title & Format Badge
            val hiddenIds = com.cover.reader.data.AppPrefs.getHiddenSeriesIds(context)
            val isHidden = if (book.isRemote) {
                book.remoteSeriesId?.let { hiddenIds.contains("sentryweb://$it") } == true
            } else {
                val parent = File(book.filePath).parentFile?.absolutePath
                hiddenIds.contains(book.filePath) || (parent != null && hiddenIds.contains(parent))
            }
            binding.txtRecentTitle.text = if (isHidden) "🙈 ${book.title}" else book.title
            binding.txtRecentTitle.isSelected = true
            binding.txtRecentBadge.text = book.format.displayName

            val badgeColor = when (book.format) {
                BookFormat.CBR -> ContextCompat.getColor(context, R.color.badge_cbr)
                BookFormat.CBZ -> ContextCompat.getColor(context, R.color.badge_cbz)
                BookFormat.PDF -> ContextCompat.getColor(context, R.color.badge_pdf)
                BookFormat.EPUB -> ContextCompat.getColor(context, R.color.badge_epub)
                BookFormat.MOBI -> ContextCompat.getColor(context, R.color.badge_mobi)
                BookFormat.IMG -> ContextCompat.getColor(context, R.color.badge_img)
            }
            binding.txtRecentBadge.setTextColor(badgeColor)

            // Progress stats
            val hasStarted = book.currentPage > 0 && book.totalPages > 0
            if (hasStarted) {
                val percent = if (book.progressPercentage == 0 && book.currentPage > 0) 1 else book.progressPercentage
                binding.txtRecentProgress.text = context.getString(R.string.continue_page_of, book.currentPage, book.totalPages)
                binding.txtRecentPercent.text = context.getString(R.string.continue_percent_done, percent)
                val remaining = (book.totalPages - book.currentPage).coerceAtLeast(0)
                binding.txtRecentRemaining.visibility = View.VISIBLE
                binding.txtRecentRemaining.text = context.getString(R.string.continue_remaining, remaining)
                binding.progressRecent.progress = percent
            } else if (book.currentPage > 0) {
                binding.txtRecentProgress.text = context.getString(R.string.reader_page_number, book.currentPage)
                binding.txtRecentPercent.text = context.getString(R.string.continue_in_progress)
                binding.txtRecentRemaining.visibility = View.GONE
                binding.progressRecent.progress = 50
            } else {
                binding.txtRecentProgress.text = book.formattedFileSize
                binding.txtRecentPercent.text = context.getString(R.string.continue_not_started)
                binding.txtRecentRemaining.visibility = View.GONE
                binding.progressRecent.progress = 0
            }

            // Cover (local File ou URL HTTP do SENTRYweb)
            val cover = book.coverPath
            val fallbackCover = CoverGenerator.generateStylishCover(book.title, book.format)
            val placeholderDrawable = android.graphics.drawable.BitmapDrawable(context.resources, fallbackCover)
            val isHttp = !cover.isNullOrEmpty() && (cover.startsWith("http://") || cover.startsWith("https://"))
            if (isHttp) {
                binding.imgRecentCover.load(cover) {
                    crossfade(true)
                    placeholder(placeholderDrawable)
                    error(placeholderDrawable)
                }
            } else if (!cover.isNullOrEmpty() && File(cover).exists()) {
                binding.imgRecentCover.load(File(cover)) {
                    crossfade(true)
                    placeholder(placeholderDrawable)
                    error(placeholderDrawable)
                }
            } else {
                binding.imgRecentCover.setImageBitmap(fallbackCover)
            }

            // Click actions
            binding.btnResumeReading.setOnClickListener {
                onBookClick(book)
            }
            binding.root.setOnClickListener {
                onBookClick(book)
            }
        }
    }
}
