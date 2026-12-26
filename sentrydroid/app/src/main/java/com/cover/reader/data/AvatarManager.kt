package com.cover.reader.data

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.Matrix
import android.net.Uri
import android.widget.ImageView
import androidx.core.content.ContextCompat
import androidx.core.widget.ImageViewCompat
import android.media.ExifInterface
import coil.load
import coil.transform.CircleCropTransformation
import com.cover.reader.R
import java.io.File
import java.io.FileOutputStream
import kotlin.math.max
import kotlin.math.min

object AvatarManager {

    private const val AVATAR_FILE_NAME = "user_custom_avatar.jpg"
    private const val MAX_SIZE = 512

    fun getAvatarFile(context: Context): File? {
        val file = File(context.filesDir, AVATAR_FILE_NAME)
        return if (file.exists() && file.length() > 0) file else null
    }

    fun hasCustomAvatar(context: Context): Boolean {
        return getAvatarFile(context) != null
    }

    fun saveAvatarFromUri(context: Context, uri: Uri): Boolean {
        return try {
            // 1. Obter orientação EXIF (para evitar fotos deitadas ou invertidas)
            val orientation = try {
                context.contentResolver.openInputStream(uri)?.use { stream ->
                    val exif = ExifInterface(stream)
                    exif.getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
                } ?: ExifInterface.ORIENTATION_NORMAL
            } catch (t: Throwable) {
                ExifInterface.ORIENTATION_NORMAL
            }

            val matrix = Matrix()
            when (orientation) {
                ExifInterface.ORIENTATION_ROTATE_90 -> matrix.postRotate(90f)
                ExifInterface.ORIENTATION_ROTATE_180 -> matrix.postRotate(180f)
                ExifInterface.ORIENTATION_ROTATE_270 -> matrix.postRotate(270f)
                ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> matrix.postScale(-1f, 1f)
                ExifInterface.ORIENTATION_FLIP_VERTICAL -> matrix.postScale(1f, -1f)
            }

            // 2. Medir dimensões sem carregar em memória (Anti-OOM para câmeras de 48MP/108MP)
            val boundsOptions = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            context.contentResolver.openInputStream(uri)?.use { stream ->
                BitmapFactory.decodeStream(stream, null, boundsOptions)
            }
            if (boundsOptions.outWidth <= 0 || boundsOptions.outHeight <= 0) return false

            // 3. Subamostragem inteligente (sample size) visando ~512 a 1024 px
            var inSampleSize = 1
            val maxDim = max(boundsOptions.outWidth, boundsOptions.outHeight)
            while (maxDim / (inSampleSize * 2) >= MAX_SIZE) {
                inSampleSize *= 2
            }

            val decodeOptions = BitmapFactory.Options().apply {
                this.inSampleSize = inSampleSize
                inPreferredConfig = Bitmap.Config.ARGB_8888
            }

            val decoded = context.contentResolver.openInputStream(uri)?.use { stream ->
                BitmapFactory.decodeStream(stream, null, decodeOptions)
            } ?: return false

            // 4. Recorte central quadrado perfeito 1:1 (Center-Crop Inteligente)
            val minEdge = min(decoded.width, decoded.height)
            val cropX = (decoded.width - minEdge) / 2
            val cropY = (decoded.height - minEdge) / 2

            val squareBitmap = Bitmap.createBitmap(decoded, cropX, cropY, minEdge, minEdge, matrix, true)
            if (squareBitmap != decoded) {
                decoded.recycle()
            }

            // 5. Redimensionamento final para 512x512
            val finalBitmap = if (squareBitmap.width > MAX_SIZE || squareBitmap.height > MAX_SIZE) {
                val scaled = Bitmap.createScaledBitmap(squareBitmap, MAX_SIZE, MAX_SIZE, true)
                if (scaled != squareBitmap) {
                    squareBitmap.recycle()
                }
                scaled
            } else {
                squareBitmap
            }

            // 6. Gravação atômica em disco
            val targetFile = File(context.filesDir, AVATAR_FILE_NAME)
            FileOutputStream(targetFile).use { out ->
                finalBitmap.compress(Bitmap.CompressFormat.JPEG, 92, out)
            }
            finalBitmap.recycle()
            true
        } catch (e: Exception) {
            e.printStackTrace()
            false
        }
    }

    fun removeAvatar(context: Context): Boolean {
        val file = File(context.filesDir, AVATAR_FILE_NAME)
        return if (file.exists()) file.delete() else false
    }

    fun loadAvatar(imageView: ImageView, placeholderResId: Int, isLarge: Boolean = false) {
        val file = getAvatarFile(imageView.context)
        if (file != null) {
            // Remove qualquer ColorFilter ou imageTintList que cobria a imagem
            ImageViewCompat.setImageTintList(imageView, null)
            imageView.imageTintList = null
            imageView.clearColorFilter()
            imageView.scaleType = ImageView.ScaleType.CENTER_CROP
            imageView.load(file) {
                crossfade(true)
                memoryCacheKey("avatar_${file.lastModified()}")
                diskCacheKey("avatar_${file.lastModified()}")
                transformations(CircleCropTransformation())
            }
        } else {
            imageView.scaleType = ImageView.ScaleType.CENTER_INSIDE
            imageView.load(placeholderResId) {
                crossfade(false)
            }
            val tint = if (isLarge) {
                ContextCompat.getColor(imageView.context, R.color.cyan_accent)
            } else {
                Color.parseColor("#CBD5E1")
            }
            ImageViewCompat.setImageTintList(imageView, ColorStateList.valueOf(tint))
        }
    }
}
