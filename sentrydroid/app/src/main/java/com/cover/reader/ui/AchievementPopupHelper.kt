package com.cover.reader.ui

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.view.animation.AccelerateInterpolator
import android.view.animation.OvershootInterpolator
import android.widget.TextView
import com.cover.reader.R
import com.cover.reader.data.AchievementItem
import com.cover.reader.data.HapticManager

object AchievementPopupHelper {

    fun show(activity: Activity, item: AchievementItem) {
        if (activity.isFinishing || activity.isDestroyed) return

        // 1. Dispara vibração tátil de conquista se habilitado
        HapticManager.vibrateAchievementUnlocked(activity)

        // 2. Verifica se o usuário habilitou o pop-up visual nos Ajustes
        val prefs = activity.getSharedPreferences("coverdroid_prefs", Context.MODE_PRIVATE)
        if (!prefs.getBoolean("pref_achievement_popup", true)) return

        activity.runOnUiThread {
            try {
                val parent = activity.findViewById<ViewGroup>(android.R.id.content) ?: return@runOnUiThread

                // Remove banner existente se houver um na tela
                parent.findViewById<View>(R.id.layoutAchievementBannerRoot)?.let { oldBanner ->
                    parent.removeView(oldBanner)
                }

                val bannerView = LayoutInflater.from(activity).inflate(
                    R.layout.view_achievement_steam_banner,
                    parent,
                    false
                )

                val txtIcon = bannerView.findViewById<TextView>(R.id.txtAchievementIcon)
                val txtTitle = bannerView.findViewById<TextView>(R.id.txtAchievementTitle)
                val txtDesc = bannerView.findViewById<TextView>(R.id.txtAchievementDesc)
                val btnClose = bannerView.findViewById<TextView>(R.id.btnAchievementClose)

                txtIcon.text = if (item.icon.isNotEmpty()) item.icon else "🏆"
                txtTitle.text = item.title
                txtDesc.text = item.description

                var isDismissed = false
                val dismissAction = Runnable {
                    if (!isDismissed && bannerView.parent != null) {
                        isDismissed = true
                        bannerView.animate()
                            .translationY(-400f)
                            .alpha(0f)
                            .setDuration(350)
                            .setInterpolator(AccelerateInterpolator())
                            .withEndAction {
                                try {
                                    parent.removeView(bannerView)
                                } catch (_: Exception) {}
                            }
                            .start()
                    }
                }

                // Ao clicar no banner, abre a Central do Leitor com as estatísticas
                bannerView.setOnClickListener {
                    bannerView.removeCallbacks(dismissAction)
                    isDismissed = true
                    try {
                        parent.removeView(bannerView)
                    } catch (_: Exception) {}

                    val intent = Intent(activity, StatsActivity::class.java).apply {
                        putExtra("extra_tab", "stats")
                        putExtra("extra_achievement_id", item.id)
                    }
                    activity.startActivity(intent)
                }

                btnClose.setOnClickListener {
                    bannerView.removeCallbacks(dismissAction)
                    dismissAction.run()
                }

                // Adiciona e anima surgimento do topo
                bannerView.translationY = -400f
                bannerView.alpha = 0f
                parent.addView(bannerView)

                bannerView.animate()
                    .translationY(0f)
                    .alpha(1f)
                    .setDuration(450)
                    .setInterpolator(OvershootInterpolator(1.1f))
                    .withEndAction {
                        bannerView.postDelayed(dismissAction, 4000L)
                    }
                    .start()

            } catch (_: Exception) {}
        }
    }
}
