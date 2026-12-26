package com.cover.reader.ui

import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.recyclerview.widget.RecyclerView
import com.cover.reader.databinding.ItemWebtoonPageBinding
import com.cover.reader.parser.EpubParser
import com.cover.reader.parser.IBookParser
import com.cover.reader.parser.ImageCropper
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class WebtoonAdapter(
    private val parser: IBookParser,
    var totalPages: Int,
    private val scope: CoroutineScope,
    private val onPageTap: () -> Unit
) : RecyclerView.Adapter<WebtoonAdapter.WebtoonViewHolder>() {

    var isCropEnabled: Boolean = false
        set(value) {
            field = value
            notifyDataSetChanged()
        }

    var themeBgColor: Int = android.graphics.Color.BLACK
        set(value) {
            field = value
            notifyDataSetChanged()
        }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): WebtoonViewHolder {
        val binding = ItemWebtoonPageBinding.inflate(LayoutInflater.from(parent.context), parent, false)
        return WebtoonViewHolder(binding)
    }

    override fun onBindViewHolder(holder: WebtoonViewHolder, position: Int) {
        holder.bind(position)
    }

    override fun getItemCount(): Int = totalPages

    override fun onViewRecycled(holder: WebtoonViewHolder) {
        super.onViewRecycled(holder)
        holder.cancelLoading()
    }

    inner class WebtoonViewHolder(private val binding: ItemWebtoonPageBinding) :
        RecyclerView.ViewHolder(binding.root) {

        private var loadJob: Job? = null

        fun bind(pageIndex: Int) {
            cancelLoading()
            binding.root.setBackgroundColor(themeBgColor)
            binding.imgWebtoonPage.setBackgroundColor(themeBgColor)
            binding.webtoonProgressBar.visibility = View.VISIBLE
            binding.imgWebtoonPage.setImageBitmap(null)

            binding.imgWebtoonPage.isClickable = false
            binding.imgWebtoonPage.isFocusable = false
            binding.root.isClickable = false
            binding.root.isFocusable = false

            loadJob = scope.launch(Dispatchers.IO) {
                var bitmap = parser.getPageBitmap(pageIndex)
                val isMangaEpub = (parser as? com.cover.reader.parser.EpubParser)?.isComicOrManga == true
                if (bitmap != null && isCropEnabled && (parser !is com.cover.reader.parser.EpubParser || isMangaEpub)) {
                    bitmap = ImageCropper.autoCropBorders(bitmap)
                }

                withContext(Dispatchers.Main) {
                    binding.webtoonProgressBar.visibility = View.GONE
                    if (bitmap != null) {
                        binding.imgWebtoonPage.setImageBitmap(bitmap)
                    }
                }
            }
        }

        fun cancelLoading() {
            loadJob?.cancel()
            loadJob = null
        }
    }
}