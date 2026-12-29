package com.cover.reader.ui

import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.core.content.ContextCompat
import androidx.recyclerview.widget.RecyclerView
import coil.load
import com.cover.reader.R
import com.cover.reader.databinding.ItemComicCardBinding
import com.cover.reader.model.BookFormat
import com.cover.reader.model.ComicBook
import com.cover.reader.model.ComicSeries
import java.io.File

class ComicAdapter(
    private var seriesList: List<ComicSeries>,
    private val onSeriesClicked: (ComicSeries) -> Unit,
    private val onSeriesLongClicked: (ComicSeries) -> Unit = {},
    private val onFavoriteClicked: (ComicSeries) -> Unit = {}
) : RecyclerView.Adapter<ComicAdapter.SeriesViewHolder>() {

    fun updateData(newSeries: List<ComicSeries>) {
        seriesList = newSeries
        notifyDataSetChanged()
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): SeriesViewHolder {
        val binding = ItemComicCardBinding.inflate(LayoutInflater.from(parent.context), parent, false)
        return SeriesViewHolder(binding)
    }

    override fun onBindViewHolder(holder: SeriesViewHolder, position: Int) {
        holder.bind(seriesList[position])
    }

    override fun getItemCount(): Int = seriesList.size

    inner class SeriesViewHolder(private val binding: ItemComicCardBinding) :
        RecyclerView.ViewHolder(binding.root) {

        fun bind(series: ComicSeries) {
            val context = binding.root.context
            val isHidden = com.cover.reader.data.AppPrefs.isSeriesHidden(context, series.folderPath)
            binding.txtTitle.text = if (isHidden) "🙈 ${series.title}" else series.title
            binding.txtTitle.isSelected = true
            binding.txtBadgeHidden.visibility = if (isHidden) View.VISIBLE else View.GONE

            // Top-left: Sempre exibe o Formato do arquivo (CBZ, CBR, PDF, EPUB)
            binding.txtBadgeFormat.text = series.format.displayName
            val badgeColor = when (series.format) {
                BookFormat.CBR -> ContextCompat.getColor(context, R.color.badge_cbr)
                BookFormat.CBZ -> ContextCompat.getColor(context, R.color.badge_cbz)
                BookFormat.PDF -> ContextCompat.getColor(context, R.color.badge_pdf)
                BookFormat.EPUB -> ContextCompat.getColor(context, R.color.badge_epub)
                BookFormat.MOBI -> ContextCompat.getColor(context, R.color.badge_mobi)
                BookFormat.IMG -> ContextCompat.getColor(context, R.color.badge_img)
            }
            binding.txtBadgeFormat.setTextColor(badgeColor)

            // Favorito
            if (series.isFavorite) {
                binding.imgFavoriteStar.setImageResource(R.drawable.ic_star_filled)
            } else {
                binding.imgFavoriteStar.setImageResource(R.drawable.ic_star_outline)
            }

            binding.btnFavorite.setOnClickListener {
                onFavoriteClicked(series)
            }

            // Bottom-left: Selo LAN apenas para obras vindas do servidor SENTRYweb
            binding.txtBadgeLan.visibility = if (series.isRemote) View.VISIBLE else View.GONE

            // Bottom-right: Quantidade de capítulos (Estilo Cyber Glow: "9 caps" ou "1 cap")
            binding.txtBadgeChapterCount.text = if (series.count > 1) context.getString(R.string.card_caps_plural, series.count) else context.getString(R.string.card_cap_single)
            binding.txtBadgeChapterCount.visibility = View.VISIBLE

            // Cover Image (Zero UI-thread disk I/O; suporta File local e URL HTTP do SENTRYweb)
            val cover = series.coverPath
            if (!cover.isNullOrEmpty()) {
                val isHttp = cover.startsWith("http://") || cover.startsWith("https://")
                if (isHttp) {
                    val fallbackCover = CoverGenerator.generateStylishCover(series.title, series.format)
                    val placeholderDrawable = android.graphics.drawable.BitmapDrawable(context.resources, fallbackCover)
                    binding.imgCover.load(cover) {
                        crossfade(true)
                        placeholder(placeholderDrawable)
                        error(placeholderDrawable)
                    }
                } else {
                    val file = File(cover)
                    if (file.exists()) {
                        binding.imgCover.load(file) {
                            crossfade(true)
                        }
                    } else {
                        val fallbackCover = CoverGenerator.generateStylishCover(series.title, series.format)
                        binding.imgCover.setImageBitmap(fallbackCover)
                    }
                }
            } else {
                val fallbackCover = CoverGenerator.generateStylishCover(series.title, series.format)
                binding.imgCover.setImageBitmap(fallbackCover)
            }

            // Progress status & Informações
            if (series.count > 1) {
                val readCount = series.totalReadCount
                val hasStartedReading = (readCount > 0 || series.books.any { it.isFinishedComputed || it.currentPage > 0 }) && series.progressPercentage > 0
                val percent = series.progressPercentage

                binding.progressBar.visibility = if (hasStartedReading) View.VISIBLE else View.GONE
                binding.progressBar.progress = percent
                binding.txtProgress.visibility = View.VISIBLE

                val state = series.favoriteReadingState
                if (series.isAllFinished || state == "COMPLETED") {
                    binding.txtProgress.text = context.getString(R.string.card_completed_caps, series.count)
                    binding.txtProgress.setTextColor(android.graphics.Color.parseColor("#10B981"))
                } else if (hasStartedReading || state == "READING") {
                    val statusText = if (readCount > 0) {
                        "$percent% ($readCount/${series.count})"
                    } else if (percent > 0) {
                        context.getString(R.string.card_percent_read, percent)
                    } else {
                        context.getString(R.string.card_reading_caps, series.count)
                    }
                    binding.txtProgress.text = statusText
                    binding.txtProgress.setTextColor(ContextCompat.getColor(context, R.color.cyan_accent))
                } else if (state == "PLAN") {
                    binding.txtProgress.text = context.getString(R.string.card_plan_caps, series.count)
                    binding.txtProgress.setTextColor(android.graphics.Color.parseColor("#F59E0B"))
                } else {
                    binding.txtProgress.text = context.getString(R.string.card_chapters_total, series.count)
                    binding.txtProgress.setTextColor(ContextCompat.getColor(context, R.color.text_muted))
                }
            } else if (series.count == 1) {
                val single = series.singleBook ?: return
                val state = single.favoriteReadingState
                if (single.isFinished || state == "COMPLETED") {
                    binding.progressBar.visibility = View.VISIBLE
                    binding.progressBar.progress = 100
                    binding.txtProgress.visibility = View.VISIBLE
                    binding.txtProgress.text = context.getString(R.string.card_completed_one)
                    binding.txtProgress.setTextColor(android.graphics.Color.parseColor("#10B981"))
                } else if (single.currentPage > 0 || state == "READING") {
                    val percent = if (single.progressPercentage == 0) 1 else single.progressPercentage
                    binding.progressBar.visibility = View.VISIBLE
                    binding.progressBar.progress = percent
                    binding.txtProgress.visibility = View.VISIBLE
                    binding.txtProgress.text = context.getString(R.string.card_percent_read_one, percent)
                    binding.txtProgress.setTextColor(ContextCompat.getColor(context, R.color.cyan_accent))
                } else if (state == "PLAN") {
                    binding.progressBar.visibility = View.GONE
                    binding.txtProgress.visibility = View.VISIBLE
                    binding.txtProgress.text = context.getString(R.string.card_plan_one)
                    binding.txtProgress.setTextColor(android.graphics.Color.parseColor("#F59E0B"))
                } else {
                    binding.progressBar.visibility = View.GONE
                    binding.txtProgress.visibility = View.VISIBLE
                    binding.txtProgress.text = context.getString(R.string.card_one_chapter_size, single.formattedFileSize)
                    binding.txtProgress.setTextColor(ContextCompat.getColor(context, R.color.text_muted))
                }
            } else {
                binding.progressBar.visibility = View.GONE
                binding.txtProgress.visibility = View.GONE
            }

            binding.root.setOnClickListener {
                onSeriesClicked(series)
            }
            binding.root.setOnLongClickListener {
                onSeriesLongClicked(series)
                true
            }
        }
    }
}
