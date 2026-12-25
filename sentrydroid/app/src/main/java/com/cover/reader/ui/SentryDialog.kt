package com.cover.reader.ui

import android.app.AlertDialog
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.ColorDrawable
import android.view.LayoutInflater
import android.view.View
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.TextView
import androidx.core.content.ContextCompat
import com.cover.reader.R
import com.cover.reader.databinding.DialogSentryGenericBinding

object SentryDialog {

    fun showOptions(
        context: Context,
        title: String,
        options: List<String>,
        icon: String? = null,
        message: String? = null,
        onSelect: (Int) -> Unit
    ) {
        val binding = DialogSentryGenericBinding.inflate(LayoutInflater.from(context))
        binding.txtSentryDialogTitle.text = title

        if (!icon.isNullOrEmpty()) {
            binding.frameSentryDialogIcon.visibility = View.VISIBLE
            binding.txtSentryDialogIcon.text = icon
        } else {
            binding.frameSentryDialogIcon.visibility = View.GONE
        }

        if (!message.isNullOrEmpty()) {
            binding.txtSentryDialogMessage.visibility = View.VISIBLE
            binding.txtSentryDialogMessage.text = message
        } else {
            binding.txtSentryDialogMessage.visibility = View.GONE
        }

        binding.containerSentryDialogOptions.visibility = View.VISIBLE
        binding.containerSentryDialogOptions.removeAllViews()

        val density = context.resources.displayMetrics.density
        val dialog = AlertDialog.Builder(context)
            .setView(binding.root)
            .create()

        options.forEachIndexed { index, optionText ->
            val optionView = TextView(context).apply {
                text = optionText
                textSize = 12.5f
                typeface = android.graphics.Typeface.DEFAULT_BOLD
                setTextColor(Color.WHITE)
                gravity = android.view.Gravity.CENTER
                setBackgroundResource(R.drawable.bg_dialog_option_item)
                setPadding(
                    (16 * density).toInt(),
                    (13 * density).toInt(),
                    (16 * density).toInt(),
                    (13 * density).toInt()
                )
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = (7 * density).toInt()
                }
                isClickable = true
                isFocusable = true
                setOnClickListener {
                    dialog.dismiss()
                    onSelect(index)
                }
            }
            binding.containerSentryDialogOptions.addView(optionView)
        }

        binding.btnSentryDialogCloseX.setOnClickListener {
            dialog.dismiss()
        }

        dialog.show()
        dialog.window?.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
    }

    fun showConfirmation(
        context: Context,
        title: String,
        message: String,
        icon: String? = null,
        positiveText: String = context.getString(R.string.btn_confirm),
        negativeText: String = context.getString(R.string.btn_cancel),
        isDestructive: Boolean = false,
        onConfirm: () -> Unit
    ) {
        val binding = DialogSentryGenericBinding.inflate(LayoutInflater.from(context))
        binding.txtSentryDialogTitle.text = title

        if (!icon.isNullOrEmpty()) {
            binding.frameSentryDialogIcon.visibility = View.VISIBLE
            binding.txtSentryDialogIcon.text = icon
        } else {
            binding.frameSentryDialogIcon.visibility = View.GONE
        }

        binding.txtSentryDialogMessage.visibility = View.VISIBLE
        binding.txtSentryDialogMessage.text = message

        binding.layoutSentryDialogButtons.visibility = View.VISIBLE
        binding.btnSentryDialogPositive.text = positiveText
        binding.btnSentryDialogNegative.text = negativeText

        if (isDestructive) {
            binding.btnSentryDialogPositive.setBackgroundResource(R.drawable.bg_button_danger)
            binding.btnSentryDialogPositive.setTextColor(Color.WHITE)
        } else {
            binding.btnSentryDialogPositive.setBackgroundResource(R.drawable.bg_button_cyan)
            binding.btnSentryDialogPositive.setTextColor(Color.BLACK)
        }

        val dialog = AlertDialog.Builder(context)
            .setView(binding.root)
            .create()

        binding.btnSentryDialogCloseX.setOnClickListener { dialog.dismiss() }
        binding.btnSentryDialogNegative.setOnClickListener { dialog.dismiss() }

        binding.btnSentryDialogPositive.setOnClickListener {
            dialog.dismiss()
            onConfirm()
        }

        dialog.show()
        dialog.window?.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
    }

    fun showInput(
        context: Context,
        title: String,
        message: String? = null,
        icon: String? = null,
        hint: String = "",
        currentText: String = "",
        positiveText: String = context.getString(R.string.btn_search),
        onConfirm: (String) -> Unit
    ) {
        val binding = DialogSentryGenericBinding.inflate(LayoutInflater.from(context))
        binding.txtSentryDialogTitle.text = title

        if (!icon.isNullOrEmpty()) {
            binding.frameSentryDialogIcon.visibility = View.VISIBLE
            binding.txtSentryDialogIcon.text = icon
        } else {
            binding.frameSentryDialogIcon.visibility = View.GONE
        }

        if (!message.isNullOrEmpty()) {
            binding.txtSentryDialogMessage.visibility = View.VISIBLE
            binding.txtSentryDialogMessage.text = message
        } else {
            binding.txtSentryDialogMessage.visibility = View.GONE
        }

        val density = context.resources.displayMetrics.density
        val input = EditText(context).apply {
            setText(currentText)
            setSelection(text.length)
            setTextColor(Color.WHITE)
            setHintTextColor(Color.parseColor("#64748B"))
            this.hint = hint
            textSize = 13f
            setBackgroundResource(R.drawable.bg_subtab_inactive)
            setPadding((12 * density).toInt(), (10 * density).toInt(), (12 * density).toInt(), (10 * density).toInt())
        }

        binding.containerSentryDialogCustomView.visibility = View.VISIBLE
        binding.containerSentryDialogCustomView.removeAllViews()
        binding.containerSentryDialogCustomView.addView(input)

        binding.layoutSentryDialogButtons.visibility = View.VISIBLE
        binding.btnSentryDialogPositive.text = positiveText
        binding.btnSentryDialogNegative.text = "Cancelar"

        val dialog = AlertDialog.Builder(context)
            .setView(binding.root)
            .create()

        binding.btnSentryDialogCloseX.setOnClickListener { dialog.dismiss() }
        binding.btnSentryDialogNegative.setOnClickListener { dialog.dismiss() }

        binding.btnSentryDialogPositive.setOnClickListener {
            val q = input.text.toString().trim()
            dialog.dismiss()
            onConfirm(q)
        }

        dialog.show()
        dialog.window?.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
    }

    fun showServerConfig(
        context: Context,
        currentHost: String,
        currentPort: Int,
        onSave: (host: String, port: Int) -> Unit
    ) {
        val binding = DialogSentryGenericBinding.inflate(LayoutInflater.from(context))
        binding.txtSentryDialogTitle.text = "Servidor SENTRYweb"
        binding.frameSentryDialogIcon.visibility = View.VISIBLE
        binding.txtSentryDialogIcon.text = "🌐"
        binding.txtSentryDialogMessage.visibility = View.VISIBLE
        binding.txtSentryDialogMessage.text = context.getString(R.string.dialog_server_msg)

        val density = context.resources.displayMetrics.density
        val padH = (12 * density).toInt()
        val padV = (10 * density).toInt()

        val form = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }

        val lblHost = TextView(context).apply {
            text = context.getString(R.string.dialog_server_ip_label)
            textSize = 10f
            typeface = android.graphics.Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#94A3B8"))
            letterSpacing = 0.06f
        }

        val inputHost = EditText(context).apply {
            setText(currentHost)
            setSelection(text.length)
            hint = "192.168.0.100"
            setTextColor(Color.WHITE)
            setHintTextColor(Color.parseColor("#64748B"))
            textSize = 13f
            setSingleLine(true)
            setBackgroundResource(R.drawable.bg_subtab_inactive)
            setPadding(padH, padV, padH, padV)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = (5 * density).toInt()
            }
        }

        val lblPort = TextView(context).apply {
            text = context.getString(R.string.dialog_server_port_label)
            textSize = 10f
            typeface = android.graphics.Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#94A3B8"))
            letterSpacing = 0.06f
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = (12 * density).toInt()
            }
        }

        val inputPort = EditText(context).apply {
            setText(currentPort.toString())
            setSelection(text.length)
            hint = "8080"
            inputType = android.text.InputType.TYPE_CLASS_NUMBER
            setTextColor(Color.WHITE)
            setHintTextColor(Color.parseColor("#64748B"))
            textSize = 13f
            setSingleLine(true)
            setBackgroundResource(R.drawable.bg_subtab_inactive)
            setPadding(padH, padV, padH, padV)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = (5 * density).toInt()
            }
        }

        form.addView(lblHost)
        form.addView(inputHost)
        form.addView(lblPort)
        form.addView(inputPort)

        binding.containerSentryDialogCustomView.visibility = View.VISIBLE
        binding.containerSentryDialogCustomView.removeAllViews()
        binding.containerSentryDialogCustomView.addView(form)

        binding.layoutSentryDialogButtons.visibility = View.VISIBLE
        binding.btnSentryDialogNegative.text = context.getString(R.string.btn_cancel)
        binding.btnSentryDialogPositive.text = context.getString(R.string.btn_save)
        binding.btnSentryDialogPositive.setBackgroundResource(R.drawable.bg_button_cyan)
        binding.btnSentryDialogPositive.setTextColor(Color.BLACK)

        val dialog = AlertDialog.Builder(context)
            .setView(binding.root)
            .create()

        binding.btnSentryDialogCloseX.setOnClickListener { dialog.dismiss() }
        binding.btnSentryDialogNegative.setOnClickListener { dialog.dismiss() }
        binding.btnSentryDialogPositive.setOnClickListener {
            val host = inputHost.text?.toString()?.trim().orEmpty()
            val port = inputPort.text?.toString()?.trim()?.toIntOrNull() ?: 8080
            dialog.dismiss()
            onSave(host, port)
        }

        dialog.show()
        dialog.window?.setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
    }
}
