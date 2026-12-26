package com.cover.reader.ui

import android.graphics.Color
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.TextView
import androidx.core.content.ContextCompat
import androidx.recyclerview.widget.RecyclerView
import com.cover.reader.R
import com.cover.reader.model.ComicBook

class ReaderChapterAdapter(
    private var chapters: List<ComicBook>,
    private var currentBookId: String,
    private val onChapterClick: (ComicBook) -> Unit
) : RecyclerView.Adapter<ReaderChapterAdapter.ViewHolder>() {

    fun updateData(newChapters: List<ComicBook>, currentId: String) {
        chapters = newChapters
        currentBookId = currentId
        notifyDataSetChanged()
    }

    fun updateCurrentId(newId: String) {
        if (currentBookId != newId) {
            currentBookId = newId
            notifyDataSetChanged()
        }
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
        val view = LayoutInflater.from(parent.context).inflate(R.layout.item_reader_chapter, parent, false)
        return ViewHolder(view)
    }

    override fun onBindViewHolder(holder: ViewHolder, position: Int) {
        val book = chapters[position]
        val context = holder.itemView.context

        holder.txtTitle.text = if (book.title.isNotBlank()) book.title else (if (book.file.isDirectory) book.file.name else book.file.nameWithoutExtension)
        if (book.startPage > 0 || (book.format == com.cover.reader.model.BookFormat.EPUB && book.id.contains("#ch_"))) {
            holder.txtMeta.text = context.getString(com.cover.reader.R.string.reader_page_of_pages, book.startPage + 1, book.totalPages)
        } else {
            holder.txtMeta.text = if (book.totalPages > 0) context.getString(com.cover.reader.R.string.reader_pages_and_size, book.totalPages, book.formattedFileSize) else book.formattedFileSize
        }

        val isCurrent = book.id == currentBookId ||
                (book.subfolder != null && currentBookId.contains("#") && book.id.equals(currentBookId, ignoreCase = true)) ||
                (book.subfolder == null && !currentBookId.contains("#") && (book.id == currentBookId || book.filePath == currentBookId))

        if (isCurrent) {
            holder.txtStatus.visibility = View.VISIBLE
            holder.txtStatus.text = context.getString(com.cover.reader.R.string.reader_badge_reading)
            holder.txtStatus.setTextColor(ContextCompat.getColor(context, R.color.cyan_accent))
            holder.itemView.setBackgroundColor(Color.parseColor("#2606B6D4"))
        } else if (book.isFinished) {
            holder.txtStatus.visibility = View.VISIBLE
            holder.txtStatus.text = context.getString(com.cover.reader.R.string.reader_badge_read)
            holder.txtStatus.setTextColor(Color.parseColor("#10B981"))
            holder.itemView.setBackgroundColor(Color.TRANSPARENT)
        } else {
            holder.txtStatus.visibility = View.GONE
            holder.itemView.setBackgroundColor(Color.TRANSPARENT)
        }

        holder.itemView.setOnClickListener {
            onChapterClick(book)
        }
    }

    override fun getItemCount(): Int = chapters.size

    class ViewHolder(itemView: View) : RecyclerView.ViewHolder(itemView) {
        val txtTitle: TextView = itemView.findViewById(R.id.txtChapterTitle)
        val txtMeta: TextView = itemView.findViewById(R.id.txtChapterMeta)
        val txtStatus: TextView = itemView.findViewById(R.id.txtChapterStatus)
    }
}
