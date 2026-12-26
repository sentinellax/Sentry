package com.cover.reader.ui

import android.view.LayoutInflater
import android.view.ViewGroup
import androidx.recyclerview.widget.RecyclerView
import com.cover.reader.databinding.ItemFolderBinding
import java.io.File

data class FolderItem(val folder: File, val count: Int)

class FolderAdapter(
    private var folders: List<FolderItem>,
    private val onFolderClick: (FolderItem) -> Unit,
    private val onFolderRemove: (FolderItem) -> Unit
) : RecyclerView.Adapter<FolderAdapter.FolderViewHolder>() {

    fun updateData(newFolders: List<FolderItem>) {
        folders = newFolders
        notifyDataSetChanged()
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): FolderViewHolder {
        val binding = ItemFolderBinding.inflate(LayoutInflater.from(parent.context), parent, false)
        return FolderViewHolder(binding)
    }

    override fun onBindViewHolder(holder: FolderViewHolder, position: Int) {
        holder.bind(folders[position])
    }

    override fun getItemCount(): Int = folders.size

    inner class FolderViewHolder(private val binding: ItemFolderBinding) :
        RecyclerView.ViewHolder(binding.root) {

        fun bind(item: FolderItem) {
            binding.txtFolderName.text = item.folder.name
            binding.txtFolderPath.text = item.folder.absolutePath
            binding.txtFolderCount.text = binding.root.context.getString(com.cover.reader.R.string.folder_files_count, item.count)

            binding.root.setOnClickListener {
                onFolderClick(item)
            }

            binding.root.setOnLongClickListener {
                onFolderRemove(item)
                true
            }

            binding.btnRemoveFolder.setOnClickListener {
                onFolderRemove(item)
            }
        }
    }
}
