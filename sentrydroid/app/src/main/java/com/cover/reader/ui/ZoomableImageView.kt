package com.cover.reader.ui

import android.content.Context
import android.graphics.Matrix
import android.graphics.PointF
import android.util.AttributeSet
import android.view.GestureDetector
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import androidx.appcompat.widget.AppCompatImageView
import kotlin.math.min

class ZoomableImageView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null,
    defStyleAttr: Int = 0
) : AppCompatImageView(context, attrs, defStyleAttr) {

    private val currentMatrix = Matrix()
    private val lastTouch = PointF()
    private var currentScale = 1f
    private val minScale = 1f
    private val maxScale = 4f

    private var scaleDetector: ScaleGestureDetector
    private var gestureDetector: GestureDetector

    var onSingleTap: ((x: Float, y: Float) -> Unit)? = null

    init {
        scaleType = ScaleType.MATRIX
        scaleDetector = ScaleGestureDetector(context, ScaleListener())
        gestureDetector = GestureDetector(context, GestureListener())
        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
            isForceDarkAllowed = false
        }
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        fitImageToCenter()
    }

    override fun setImageBitmap(bm: android.graphics.Bitmap?) {
        super.setImageBitmap(bm)
        fitImageToCenter()
    }

    fun resetZoom() {
        currentScale = 1f
        fitImageToCenter()
    }

    private fun fitImageToCenter() {
        val d = drawable ?: return
        val viewWidth = width.toFloat()
        val viewHeight = height.toFloat()
        if (viewWidth <= 0 || viewHeight <= 0) return

        val drawableWidth = d.intrinsicWidth.toFloat()
        val drawableHeight = d.intrinsicHeight.toFloat()
        if (drawableWidth <= 0 || drawableHeight <= 0) return

        val scale = min(viewWidth / drawableWidth, viewHeight / drawableHeight)
        val dx = (viewWidth - drawableWidth * scale) / 2f
        val dy = (viewHeight - drawableHeight * scale) / 2f

        currentMatrix.reset()
        currentMatrix.postScale(scale, scale)
        currentMatrix.postTranslate(dx, dy)
        imageMatrix = currentMatrix
        currentScale = 1f
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        // Passa os eventos para os detectores de gesto e pinça
        scaleDetector.onTouchEvent(event)
        gestureDetector.onTouchEvent(event)

        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                lastTouch.set(event.x, event.y)
                parent?.requestDisallowInterceptTouchEvent(currentScale > 1.05f)
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                // Segundo dedo na tela: SEMPRE bloqueia o ViewPager2 para permitir pinça livre e fluida!
                parent?.requestDisallowInterceptTouchEvent(true)
            }
            MotionEvent.ACTION_MOVE -> {
                if (event.pointerCount >= 2 || scaleDetector.isInProgress) {
                    parent?.requestDisallowInterceptTouchEvent(true)
                } else if (currentScale > 1.05f) {
                    val deltaX = event.x - lastTouch.x
                    val deltaY = event.y - lastTouch.y
                    currentMatrix.postTranslate(deltaX, deltaY)
                    imageMatrix = currentMatrix
                    lastTouch.set(event.x, event.y)
                    parent?.requestDisallowInterceptTouchEvent(true)
                } else {
                    parent?.requestDisallowInterceptTouchEvent(false)
                }
            }
            MotionEvent.ACTION_POINTER_UP -> {
                if (event.pointerCount <= 2 && currentScale <= 1.05f) {
                    fitImageToCenter()
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                parent?.requestDisallowInterceptTouchEvent(false)
                // Se o usuário deu zoom out até voltar ao tamanho normal, auto-alinha no centro!
                if (currentScale <= 1.05f) {
                    fitImageToCenter()
                }
            }
        }
        return true
    }

    private inner class ScaleListener : ScaleGestureDetector.SimpleOnScaleGestureListener() {
        override fun onScale(detector: ScaleGestureDetector): Boolean {
            val scaleFactor = detector.scaleFactor
            val targetScale = currentScale * scaleFactor
            if (targetScale in minScale..maxScale) {
                currentScale = targetScale
                currentMatrix.postScale(scaleFactor, scaleFactor, detector.focusX, detector.focusY)
                imageMatrix = currentMatrix
                parent?.requestDisallowInterceptTouchEvent(true)
            }
            return true
        }

        override fun onScaleEnd(detector: ScaleGestureDetector) {
            super.onScaleEnd(detector)
            // Ao terminar o movimento de pinça, se estiver perto de 1x, centraliza perfeitamente
            if (currentScale <= 1.05f) {
                fitImageToCenter()
            }
        }
    }

    private inner class GestureListener : GestureDetector.SimpleOnGestureListener() {
        override fun onSingleTapConfirmed(e: MotionEvent): Boolean {
            onSingleTap?.invoke(e.x, e.y)
            return true
        }

        override fun onDoubleTap(e: MotionEvent): Boolean {
            if (currentScale > 1.2f) {
                resetZoom()
            } else {
                currentScale = 2.5f
                currentMatrix.postScale(2.5f, 2.5f, e.x, e.y)
                imageMatrix = currentMatrix
            }
            return true
        }
    }
}
