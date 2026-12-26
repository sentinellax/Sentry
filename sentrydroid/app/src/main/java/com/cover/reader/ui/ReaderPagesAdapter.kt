package com.cover.reader.ui

import android.graphics.Color
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.TextView
import androidx.core.content.ContextCompat
import androidx.recyclerview.widget.RecyclerView
import com.cover.reader.R

class ReaderPagesAdapter(
    private var totalPages: Int,
    private var currentPage: Int,
    private val onPageClick: (Int) -> Unit
) : RecyclerView.Adapter<ReaderPagesAdapter.ViewHolder>() {

    fun updateData(newTotal: Int, newCurrent: Int) {
        totalPages = newTotal
        currentPage = newCurrent
        notifyDataSetChanged()
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
        val view = LayoutInflater.from(parent.context).inflate(R.layout.item_reader_page_thumb, parent, false)
        return ViewHolder(view)
    }

    override fun onBindViewHolder(holder: ViewHolder, position: Int) {
        val pageNum = position + 1
        val isCurrent = pageNum == currentPage
        val context = holder.itemView.context

        holder.txtNumber.text = pageNum.toString()

        if (isCurrent) {
            holder.itemView.setBackgroundResource(R.drawable.bg_reader_btn_toc)
            holder.txtNumber.setTextColor(Color.parseColor("#C084FC"))
            holder.txtLabel.setTextColor(Color.parseColor("#C084FC"))
        } else {
            holder.itemView.setBackgroundResource(R.drawable.bg_reader_btn)
            holder.txtNumber.setTextColor(ContextCompat.getColor(context, R.color.text_primary))
            holder.txtLabel.setTextColor(ContextCompat.getColor(context, R.color.text_secondary))
        }

        holder.itemView.setOnClickListener {
            onPageClick(position)
        }
    }

    override fun getItemCount(): Int = totalPages

    class ViewHolder(itemView: View) : RecyclerView.ViewHolder(itemView) {
        val txtLabel: TextView = itemView.findViewById(R.id.txtPageLabel)
        val txtNumber: TextView = itemView.findViewById(R.id.txtPageNumber)
    }
}
