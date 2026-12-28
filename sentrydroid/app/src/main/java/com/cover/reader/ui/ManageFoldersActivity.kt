package com.cover.reader.ui

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.view.View
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.widget.addTextChangedListener
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.LinearLayoutManager
import com.cover.reader.R
import com.cover.reader.data.BookRepository
import com.cover.reader.databinding.ActivityManageFoldersBinding
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

class ManageFoldersActivity : AppCompatActivity() {

    private lateinit var binding: ActivityManageFoldersBinding
    private lateinit var repository: BookRepository
    private lateinit var folderAdapter: FolderAdapter
    private var allFolders: List<FolderItem> = emptyList()
    private var filteredFolders: List<FolderItem> = emptyList()

    private val folderPickerLauncher = registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        if (uri != null) {
            takePersistablePermission(uri)
            val resolvedPath = repository.resolveTreeUriToPath(uri)
            if (resolvedPath != null) {
                val targetDir = File(resolvedPath)
                if (targetDir.exists() && targetDir.isDirectory) {
                    scanFolder(targetDir)
                } else {
                    Toast.makeText(this, getString(R.string.toast_folder_not_found), Toast.LENGTH_SHORT).show()
                }
            } else {
                Toast.makeText(this, getString(R.string.toast_folder_resolve_fail), Toast.LENGTH_SHORT).show()
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivityManageFoldersBinding.inflate(layoutInflater)
        setContentView(binding.root)

        repository = BookRepository(this)

        setupViews()
        loadFolders()
    }

    private fun setupViews() {
        binding.btnBack.setOnClickListener {
            setResult(Activity.RESULT_OK)
            finish()
        }

        binding.btnAddFolder.setOnClickListener {
            folderPickerLauncher.launch(null)
        }

        binding.btnRescan.setOnClickListener {
            rescanActiveFolders()
        }

        binding.rvManageFolders.layoutManager = LinearLayoutManager(this)
        folderAdapter = FolderAdapter(
            emptyList(),
            onFolderClick = { folderItem ->
                val intent = Intent().apply {
                    putExtra("selected_folder", folderItem.folder.absolutePath)
                }
                setResult(Activity.RESULT_OK, intent)
                finish()
            },
            onFolderRemove = { folderItem ->
                showRemoveFolderDialog(folderItem.folder)
            }
        )
        binding.rvManageFolders.adapter = folderAdapter

        binding.editSearchFolders.addTextChangedListener { text ->
            filterFolders(text?.toString().orEmpty())
        }
    }

    private fun loadFolders() {
        lifecycleScope.launch {
            val books = repository.getLibraryBooks()
            allFolders = withContext(Dispatchers.Default) {
                books.groupBy { File(it.filePath).parentFile }
                    .filterKeys { it != null }
                    .map { FolderItem(it.key!!, it.value.size) }
                    .sortedByDescending { it.count }
            }
            filterFolders(binding.editSearchFolders.text?.toString().orEmpty())
        }
    }

    private fun filterFolders(query: String) {
        val q = query.trim().lowercase()
        filteredFolders = if (q.isEmpty()) {
            allFolders
        } else {
            allFolders.filter { it.folder.name.lowercase().contains(q) || it.folder.absolutePath.lowercase().contains(q) }
        }
        folderAdapter.updateData(filteredFolders)
        binding.txtFolderCountBadge.text = getString(R.string.folder_count_badge, allFolders.size)
        binding.txtEmptyFolders.visibility = if (filteredFolders.isEmpty()) View.VISIBLE else View.GONE
    }

    private fun scanFolder(folder: File) {
        Toast.makeText(this, getString(R.string.toast_scanning_folder, folder.name), Toast.LENGTH_SHORT).show()
        lifecycleScope.launch {
            repository.scanDirectory(folder)
            loadFolders()
            setResult(Activity.RESULT_OK)
            Toast.makeText(this@ManageFoldersActivity, getString(R.string.toast_folder_added), Toast.LENGTH_SHORT).show()
        }
    }

    private fun rescanActiveFolders() {
        Toast.makeText(this, getString(R.string.toast_rescanning_folders), Toast.LENGTH_SHORT).show()
        lifecycleScope.launch {
            val active = allFolders.map { it.folder }.filter { it.exists() && it.isDirectory }
            for (folder in active) {
                repository.scanDirectory(folder)
            }
            loadFolders()
            setResult(Activity.RESULT_OK)
            Toast.makeText(this@ManageFoldersActivity, getString(R.string.toast_folders_updated), Toast.LENGTH_SHORT).show()
        }
    }

    private fun showRemoveFolderDialog(folder: File) {
        SentryDialog.showConfirmation(
            context = this,
            title = getString(R.string.dialog_remove_folder_title),
            message = getString(R.string.dialog_remove_folder_msg, folder.name),
            icon = "📁",
            positiveText = getString(R.string.btn_remove),
            negativeText = getString(R.string.btn_cancel),
            isDestructive = true
        ) {
            lifecycleScope.launch {
                repository.removeFolder(folder)
                loadFolders()
                setResult(Activity.RESULT_OK)
                Toast.makeText(this@ManageFoldersActivity, getString(R.string.toast_folder_removed), Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun takePersistablePermission(uri: Uri) {
        try {
            val flags = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
            contentResolver.takePersistableUriPermission(uri, flags)
        } catch (e: Exception) {
            e.printStackTrace()
        }
    }
}
