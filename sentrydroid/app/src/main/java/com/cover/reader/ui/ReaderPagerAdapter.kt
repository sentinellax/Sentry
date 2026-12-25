package com.cover.reader.ui

import android.graphics.Bitmap
import android.graphics.Canvas
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.recyclerview.widget.RecyclerView
import com.cover.reader.databinding.ItemReaderPageBinding
import com.cover.reader.parser.EpubParser
import com.cover.reader.parser.IBookParser
import com.cover.reader.parser.ImageCropper
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class ReaderPagerAdapter(
    private val parser: IBookParser,
    var totalPages: Int,
    private val scope: CoroutineScope,
    private val onPageTap: (isLeft: Boolean, isRight: Boolean, isCenter: Boolean) -> Unit
) : RecyclerView.Adapter<ReaderPagerAdapter.PageViewHolder>() {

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

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): PageViewHolder {
        val binding = ItemReaderPageBinding.inflate(LayoutInflater.from(parent.context), parent, false)
        return PageViewHolder(binding)
    }

    override fun onBindViewHolder(holder: PageViewHolder, position: Int) {
        holder.bind(position)
    }

    override fun getItemCount(): Int = totalPages

    override fun onViewRecycled(holder: PageViewHolder) {
        super.onViewRecycled(holder)
        holder.cancelLoading()
        holder.resetZoom()
    }

    override fun onViewDetachedFromWindow(holder: PageViewHolder) {
        super.onViewDetachedFromWindow(holder)
        holder.resetZoom()
    }

    inner class PageViewHolder(private val binding: ItemReaderPageBinding) :
        RecyclerView.ViewHolder(binding.root) {

        private var loadJob: Job? = null

        fun resetZoom() {
            binding.imgReaderPage.resetZoom()
        }

        fun bind(pageIndex: Int) {
            cancelLoading()
            binding.root.setBackgroundColor(themeBgColor)
            binding.imgReaderPage.setBackgroundColor(themeBgColor)
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
                binding.root.isForceDarkAllowed = false
                binding.imgReaderPage.isForceDarkAllowed = false
            }
            binding.pageProgressBar.visibility = View.VISIBLE
            binding.imgReaderPage.setImageBitmap(null)
            binding.imgReaderPage.resetZoom()

            binding.imgReaderPage.onSingleTap = { x, y ->
                val width = binding.imgReaderPage.width
                val leftThreshold = width * 0.22f
                val rightThreshold = width * 0.78f

                when {
                    x < leftThreshold -> onPageTap(true, false, false)
                    x > rightThreshold -> onPageTap(false, true, false)
                    else -> onPageTap(false, false, true)
                }
            }

            loadJob = scope.launch(Dispatchers.IO) {
                var bitmap = parser.getPageBitmap(pageIndex)
                val isMangaEpub = (parser as? com.cover.reader.parser.EpubParser)?.isComicOrManga == true
                if (bitmap != null && isCropEnabled && (parser !is com.cover.reader.parser.EpubParser || isMangaEpub)) {
                    bitmap = ImageCropper.autoCropBorders(bitmap)
                }
                if (bitmap == null && parser is com.cover.reader.parser.EpubParser) {
                    val safeBitmap = Bitmap.createBitmap(1080, 1920, Bitmap.Config.RGB_565)
                    Canvas(safeBitmap).drawColor(themeBgColor)
                    bitmap = safeBitmap
                }

                withContext(Dispatchers.Main) {
                    binding.pageProgressBar.visibility = View.GONE
                    if (bitmap != null) {
                        binding.imgReaderPage.setImageBitmap(bitmap)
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
