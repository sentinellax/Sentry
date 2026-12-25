package com.cover.reader.ui

import android.content.Context
import android.graphics.Canvas
import android.util.AttributeSet
import android.view.GestureDetector
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import androidx.recyclerview.widget.RecyclerView
import kotlin.math.abs

class ZoomRecyclerView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null,
    defStyleAttr: Int = 0
) : RecyclerView(context, attrs, defStyleAttr) {

    private var scaleFactor = 1.0f
    private val minScale = 1.0f
    private val maxScale = 4.0f

    private var tranX = 0f
    private var tranY = 0f

    private var lastTouchX = 0f
    private var lastTouchY = 0f
    private var isDragging = false

    private val scaleDetector: ScaleGestureDetector
    private val gestureDetector: GestureDetector

    var onSingleTap: (() -> Unit)? = null

    init {
        scaleDetector = ScaleGestureDetector(context, object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
            override fun onScale(detector: ScaleGestureDetector): Boolean {
                val prevScale = scaleFactor
                scaleFactor = (scaleFactor * detector.scaleFactor).coerceIn(minScale, maxScale)

                val focusX = detector.focusX
                val focusY = detector.focusY
                val factor = scaleFactor / prevScale

                tranX = focusX - (focusX - tranX) * factor
                tranY = focusY - (focusY - tranY) * factor
                constrainTranslation()
                invalidate()
                return true
            }
        })

        gestureDetector = GestureDetector(context, object : GestureDetector.SimpleOnGestureListener() {
            override fun onSingleTapConfirmed(e: MotionEvent): Boolean {
                onSingleTap?.invoke()
                return true
            }

            override fun onDoubleTap(e: MotionEvent): Boolean {
                if (scaleFactor > 1.2f) {
                    resetZoom()
                } else {
                    val targetScale = 2.5f
                    val factor = targetScale / scaleFactor
                    scaleFactor = targetScale
                    tranX = e.x - (e.x - tranX) * factor
                    tranY = e.y - (e.y - tranY) * factor
                    constrainTranslation()
                    invalidate()
                }
                return true
            }
        })
    }

    fun resetZoom() {
        scaleFactor = 1.0f
        tranX = 0f
        tranY = 0f
        isDragging = false
        invalidate()
    }

    val isZoomed: Boolean
        get() = scaleFactor > 1.05f

    private fun constrainTranslation() {
        if (scaleFactor <= 1.02f) {
            tranX = 0f
            tranY = 0f
            scaleFactor = 1.0f
            return
        }
        val maxTranX = 0f
        val minTranX = width.toFloat() * (1f - scaleFactor)
        tranX = tranX.coerceIn(minTranX, maxTranX)

        val maxTranY = 0f
        val minTranY = height.toFloat() * (1f - scaleFactor)
        tranY = tranY.coerceIn(minTranY, maxTranY)
    }

    override fun dispatchDraw(canvas: Canvas) {
        canvas.save()
        canvas.translate(tranX, tranY)
        canvas.scale(scaleFactor, scaleFactor)
        super.dispatchDraw(canvas)
        canvas.restore()
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        scaleDetector.onTouchEvent(ev)
        gestureDetector.onTouchEvent(ev)

        if (scaleDetector.isInProgress) {
            return true
        }

        if (scaleFactor > 1.02f) {
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    lastTouchX = ev.x
                    lastTouchY = ev.y
                    isDragging = true
                    parent?.requestDisallowInterceptTouchEvent(true)
                }
                MotionEvent.ACTION_MOVE -> {
                    if (isDragging) {
                        val dx = ev.x - lastTouchX
                        val dy = ev.y - lastTouchY
                        lastTouchX = ev.x
                        lastTouchY = ev.y

                        val oldTranY = tranY
                        tranX += dx
                        tranY += dy
                        constrainTranslation()

                        // Scroll vertical quando o pan atingir a extremidade superior ou inferior
                        val unconsumedY = dy - (tranY - oldTranY)
                        if (abs(unconsumedY) > 0.5f) {
                            scrollBy(0, (-unconsumedY / scaleFactor).toInt())
                        }

                        invalidate()
                    }
                    parent?.requestDisallowInterceptTouchEvent(true)
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    isDragging = false
                    parent?.requestDisallowInterceptTouchEvent(false)
                }
            }
            return true
        }

        return super.dispatchTouchEvent(ev)
    }
}
