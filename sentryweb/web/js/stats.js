// Central do Leitor (#/stats) — Estatísticas Avançadas, 16 Conquistas (4x4) & Meus Favoritos

import { api, esc, coverHTML, formatDuration, showToast, openModal, closeModal } from './api.js';
import { ICONS } from './icons.js';
import { haptics } from './haptics.js';
import { enqueueAchievements } from './steam-popup.js';
import { t, tAch, getEffectiveLang } from './i18n.js';

let activeTab = 'stats'; // 'stats' | 'favorites'
let favFilter = 'all';   // 'all' | 'reading' | 'plan' | 'completed'

export async function renderStats(root, state, queryParams) {
  let statsData = null;
  let destroyed = false;

  if (queryParams?.get('tab') === 'favorites') activeTab = 'favorites';
  if (queryParams?.get('ach')) activeTab = 'stats';

  root.innerHTML = `<div class="empty-state"><div class="empty-icon">📊</div><p>${esc(t('loading_stats'))}</p></div>`;

  async function load() {
    try {
      if (state.settings?.show_hidden === undefined) {
        try { state.settings = await api.getSettings(); } catch {}
      }
      statsData = await api.getStats();
      if (destroyed) return;
      paint();

      // Open specific achievement modal if navigated from Steam popup
      const targetAchId = queryParams?.get('ach');
      if (targetAchId) {
        const found = (statsData.achievements || []).find((a) => a.id === targetAchId);
        if (found) openAchievementModal(found);
        queryParams.delete('ach');
      }
    } catch (err) {
      root.innerHTML = `<div class="empty-state"><p>${esc(err.message)}</p></div>`;
    }
  }

  function openAchievementModal(a) {
    const tr = tAch(a);
    openModal(`
      <div style="text-align:center;padding:8px 0">
        <div style="font-size:48px;margin-bottom:8px;${a.is_unlocked ? '' : 'filter:grayscale(1);opacity:0.5'}">${a.icon}</div>
        <div style="font-size:11px;font-weight:800;letter-spacing:1px;color:${a.is_unlocked ? '#FACC15' : 'var(--text-muted)'};margin-bottom:4px">
          ${esc(a.is_unlocked ? t('ach_unlocked_tag') : t('ach_locked_tag'))}
        </div>
        <div style="font-size:19px;font-weight:800;margin-bottom:6px">${esc(tr.title)}</div>
        <p style="font-size:13px;color:var(--text-secondary);margin:0 0 12px">${esc(tr.description)}</p>
        <div class="meta-pill" style="display:inline-block;padding:5px 12px;font-size:12px;color:var(--cyan);border-color:rgba(0,229,255,0.35)">
          ${esc(a.progress_text)}
        </div>
        <div style="margin-top:16px">
          <button class="btn-secondary" id="ach-close" style="width:100%">${esc(t('close'))}</button>
        </div>
      </div>
    `, (dlg) => {
      dlg.querySelector('#ach-close').onclick = closeModal;
    });
  }

  function paint() {
    if (!statsData) return;
    const totalSec = Math.floor((statsData.total_reading_time_ms || 0) / 1000);
    const avgDailySec = Math.floor((statsData.avg_daily_reading_time_ms || 0) / 1000);
    const unlockedCount = (statsData.achievements || []).filter((a) => a.is_unlocked).length;

    root.innerHTML = `
      <header class="sub-header">
        <button class="back-btn" id="btn-back" aria-label="${esc(t('back'))}">${ICONS.back(20)}</button>
        <div class="sub-header-title">${esc(t('reader_hub'))}</div>
      </header>

      <div class="page-container">
        <div class="sub-tabs">
          <button class="sub-tab-btn ${activeTab === 'stats' ? 'active' : ''}" id="tab-stats">${esc(t('tab_stats'))}</button>
          <button class="sub-tab-btn ${activeTab === 'favorites' ? 'active' : ''}" id="tab-favs">${esc(t('tab_favs'))}</button>
        </div>

        ${activeTab === 'stats' ? renderStatsTab(totalSec, avgDailySec, unlockedCount) : renderFavoritesTab()}
      </div>
    `;

    bindEvents();
  }

  function renderStatsTab(totalSec, avgDailySec, unlockedCount) {
    const s = statsData;
    const genres = s.top_genres || [];
    const maxGenre = genres.length ? Math.max(...genres.map((g) => g.count)) : 1;

    return `
      <!-- Profile & Avatar Upload -->
      <section class="profile-card">
        <div class="profile-avatar-wrap" id="avatar-upload-trigger">
          <img src="${api.getAvatarUrl(null, state.avatarBust)}" alt="Avatar" onerror="this.remove()" />
          <span style="pointer-events:none;display:flex;color:#CBD5E1">${ICONS.avatar(30)}</span>
        </div>
        <input type="file" id="avatar-file-input" accept="image/*" class="hidden" />
        <div style="flex:1;min-width:0">
          <div style="font-size:17px;font-weight:800;color:var(--text-primary)">${esc(s.reader_profile_title)}</div>
          <div style="font-size:12px;color:var(--text-secondary);margin-top:2px">${esc(s.reader_profile_subtitle)}</div>
          <div style="font-size:11px;color:var(--cyan);margin-top:5px">${esc(t('avatar_hint'))}<strong>${esc(s.top_day_of_week)}</strong></div>
        </div>
      </section>

      <!-- Core Metrics -->
      <section class="metrics-grid">
        <div class="metric-card">
          <div class="metric-label">⏱️ ${esc(t('stat_time'))}</div>
          <div class="metric-val cyan">${formatDuration(totalSec)}</div>
          <div class="metric-sub">${esc(t('stat_daily_avg'))}: ${formatDuration(avgDailySec)}</div>
        </div>
        <div class="metric-card">
          <div class="metric-label">📖 ${esc(t('stat_pages'))}</div>
          <div class="metric-val">${(s.total_pages_read || 0).toLocaleString(getEffectiveLang())}</div>
          <div class="metric-sub">${s.seconds_per_page > 0 ? `~${s.seconds_per_page} s/p` : '...'}</div>
        </div>
        <div class="metric-card">
          <div class="metric-label">🔥 ${esc(t('stat_streak'))}</div>
          <div class="metric-val">${s.current_streak_days || 0}d</div>
          <div class="metric-sub">${esc(t('stat_best_streak', { n: s.best_streak_days || 0 }))}</div>
        </div>
        <div class="metric-card">
          <div class="metric-label">✓ ${esc(t('stat_chapters'))}</div>
          <div class="metric-val">${s.total_chapters_finished || 0} ${esc(t('cap_plural'))}</div>
          <div class="metric-sub">${s.total_series_completed || 0} ${esc(t('stat_series'))}</div>
        </div>
      </section>

      <!-- 30-Day Heatmap -->
      <section class="stats-panel">
        <div class="stats-panel-title">
          <span>${esc(t('heatmap_title'))}</span>
          <span style="color:var(--cyan)">${esc(t('stat_active_days', { n: s.active_days_count || 0 }))}</span>
        </div>
        <div class="heatmap-grid">
          ${(s.heatmap_days || []).map((d) => `
            <div class="heat-cell ${d.intensity ? `lv${d.intensity}` : ''}" title="${esc(d.date)} — ${d.minutes} min"></div>
          `).join('')}
        </div>
      </section>

      <!-- Top Genres -->
      ${genres.length ? `
        <section class="stats-panel">
          <div class="stats-panel-title"><span>${esc(t('top_genres'))}</span></div>
          <div style="display:flex;flex-direction:column;gap:8px">
            ${genres.map((g) => `
              <div>
                <div style="display:flex;justify-content:space-between;font-size:12px;margin-bottom:3px">
                  <span style="font-weight:700">${esc(g.name)}</span>
                  <span style="color:var(--text-secondary)">${g.count}</span>
                </div>
                <div class="progress-bar-track">
                  <div class="progress-bar-fill" style="width:${Math.round((g.count * 100) / maxGenre)}%"></div>
                </div>
              </div>
            `).join('')}
          </div>
        </section>
      ` : ''}

      <!-- Exact 4x4 Grid of 16 Achievements -->
      <section class="stats-panel">
        <div class="stats-panel-title">
          <span>${esc(t('ach_grid_title'))}</span>
          <span style="color:#FACC15">${esc(t('ach_unlocked_count', { n: unlockedCount }))}</span>
        </div>
        <div class="achievements-grid">
          ${(s.achievements || []).map((a) => {
            const tr = tAch(a);
            return `
              <button class="ach-tile ${a.is_unlocked ? 'unlocked' : 'locked'}" data-ach-id="${esc(a.id)}">
                <div class="ach-icon">${a.icon}</div>
                <div class="ach-name">${esc(tr.title)}</div>
              </button>
            `;
          }).join('')}
        </div>
      </section>
    `;
  }

  function renderFavoritesTab() {
    const showHidden = state.settings?.show_hidden === 'true';
    const allFavs = (statsData.favorites || []).filter((f) => showHidden || !f.is_hidden);
    const filtered = allFavs.filter((f) => favFilter === 'all' || f.reading_state === favFilter);

    return `
      <!-- Summary Card FILA DE PRIORIDADES -->
      <section class="priority-summary">
        <div>
          <div style="font-size:10.5px;font-weight:800;letter-spacing:0.8px;color:#FACC15">${esc(t('priority_queue'))}</div>
          <div style="font-size:20px;font-weight:800;margin-top:3px">${esc(allFavs.length === 1 ? t('marked_one') : t('marked_many', { n: allFavs.length }))}</div>
        </div>
        <div style="text-align:right">
          <div style="font-size:10.5px;font-weight:700;color:var(--text-secondary)">${esc(t('accumulated_time'))}</div>
          <div style="font-size:20px;font-weight:800;color:var(--cyan);margin-top:3px">${formatDuration(statsData.favorites_total_time_sec || 0)}</div>
        </div>
      </section>

      <!-- Filters: Todos, Lendo, Vou Ler, Concluídos (ZERO "Pausado") -->
      <div class="status-pills" style="margin-bottom:12px">
        ${[
          ['all', t('pill_all')],
          ['reading', t('status_reading')],
          ['plan', t('status_plan')],
          ['completed', t('pill_completed')],
        ].map(([id, lbl]) => `
          <button class="pill-btn ${favFilter === id ? 'active' : ''}" data-fav-filter="${id}">${esc(lbl)}</button>
        `).join('')}
      </div>

      ${filtered.length === 0 ? `
        <div class="empty-state">
          <div class="empty-icon">⭐</div>
          <h3>${esc(t('fav_empty_title'))}</h3>
          <p>${esc(t('fav_empty_desc'))}</p>
        </div>
      ` : filtered.map((f) => `
        <article class="fav-card">
          <div class="fav-cover" data-open-series="${esc(f.id)}" style="cursor:pointer">
            ${coverHTML(f.cover_hash, f.title, f.format)}
          </div>
          <div style="flex:1;min-width:0;display:flex;flex-direction:column;justify-content:space-between;gap:6px">
            <div>
              <div style="display:flex;align-items:flex-start;justify-content:space-between;gap:8px">
                <div style="font-size:14px;font-weight:800;cursor:pointer" data-open-series="${esc(f.id)}">${f.is_hidden ? '🙈 ' : ''}${esc(f.title)}</div>
                <button style="display:flex;align-items:center" data-unfav="${esc(f.id)}" title="${esc(t('remove_fav'))}">${ICONS.starFilled(18)}</button>
              </div>
              <div style="font-size:11.5px;color:var(--text-secondary);margin-top:2px">
                ${f.finished_chapters}/${f.total_chapters} ${esc(t('cap_plural'))} (${f.progress_percent}%) • ${formatDuration(f.reading_time_sec)}
              </div>
              <div class="progress-bar-track" style="margin-top:5px">
                <div class="progress-bar-fill" style="width:${f.progress_percent}%"></div>
              </div>
            </div>

            <div style="display:flex;align-items:center;gap:6px;flex-wrap:wrap">
              <button class="chip-control-btn" data-status-pick="${esc(f.id)}">
                ${esc(f.reading_state === 'completed' ? t('status_completed') : f.reading_state === 'reading' ? t('status_reading') : t('status_plan'))} ▾
              </button>
              <button class="btn-cyan" style="width:auto;padding:6px 12px;font-size:12px;margin-left:auto" data-read-ch="${esc(f.next_chapter_id)}">
                ${esc(f.action_label === 'Reler' ? t('act_reread') : f.action_label === 'Continuar' ? t('act_continue') : t('act_start'))} ▶
              </button>
            </div>
          </div>
        </article>
      `).join('')}
    `;
  }

  function bindEvents() {
    root.querySelector('#btn-back').onclick = () => { window.location.hash = '#/'; };
    root.querySelector('#tab-stats').onclick = () => { activeTab = 'stats'; paint(); };
    root.querySelector('#tab-favs').onclick = () => { activeTab = 'favorites'; paint(); };

    // Avatar upload
    const avatarInp = root.querySelector('#avatar-file-input');
    root.querySelector('#avatar-upload-trigger')?.addEventListener('click', () => avatarInp?.click());
    avatarInp?.addEventListener('change', async () => {
      const f = avatarInp.files?.[0];
      if (!f) return;
      try {
        await api.uploadAvatar(f);
        state.avatarBust = Date.now();
        showToast('Avatar atualizado!');
        paint();
      } catch (err) {
        showToast(err.message);
      }
    });

    // Achievement tiles
    root.querySelectorAll('[data-ach-id]').forEach((btn) => {
      btn.onclick = () => {
        const a = (statsData.achievements || []).find((x) => x.id === btn.dataset.achId);
        if (a) openAchievementModal(a);
      };
    });

    // Favorites filters & actions
    root.querySelectorAll('[data-fav-filter]').forEach((b) => {
      b.onclick = () => { favFilter = b.dataset.favFilter; paint(); };
    });

    root.querySelectorAll('[data-open-series]').forEach((el) => {
      el.onclick = () => { window.location.hash = `#/series/${encodeURIComponent(el.dataset.openSeries)}`; };
    });

    root.querySelectorAll('[data-read-ch]').forEach((el) => {
      el.onclick = () => {
        if (el.dataset.readCh) window.location.hash = `#/read/${encodeURIComponent(el.dataset.readCh)}`;
      };
    });

    root.querySelectorAll('[data-unfav]').forEach((el) => {
      el.onclick = async () => {
        try {
          await api.patchSeries(el.dataset.unfav, { is_favorite: false });
          state.libraryCache = null;
          showToast('Removido dos Favoritos');
          await load();
        } catch (err) { showToast(err.message); }
      };
    });

    // Strictly the 3 official statuses (ZERO "Pausado")
    root.querySelectorAll('[data-status-pick]').forEach((el) => {
      el.onclick = () => {
        const serId = el.dataset.statusPick;
        const item = (statsData.favorites || []).find((x) => x.id === serId);
        if (!item) return;
        openModal(`
          <div class="dialog-title">
            <span>Alterar Status</span>
            <button id="dlg-x">✕</button>
          </div>
          <div class="dialog-option-list">
            <button class="dialog-option-btn ${item.reading_state === 'plan' ? 'selected' : ''}" data-st="plan"><span>⏳ Vou Ler</span></button>
            <button class="dialog-option-btn ${item.reading_state === 'reading' ? 'selected' : ''}" data-st="reading"><span>📖 Lendo</span></button>
            <button class="dialog-option-btn ${item.reading_state === 'completed' ? 'selected' : ''}" data-st="completed"><span>✓ Lido</span></button>
          </div>
        `, (dlg) => {
          dlg.querySelector('#dlg-x').onclick = closeModal;
          dlg.querySelectorAll('[data-st]').forEach((b) => {
            b.onclick = async () => {
              const st = b.dataset.st;
              try {
                const payload = st === 'completed' ? { action: 'mark_all_read' } : { reading_state: st };
                const res = await api.patchSeries(serId, payload);
                state.libraryCache = null;
                if (st === 'completed') haptics.seriesCompleted();
                enqueueAchievements(res.newly_unlocked, state.settings);
                closeModal();
                await load();
              } catch (err) { showToast(err.message); }
            };
          });
        });
      };
    });
  }

  await load();
  return () => { destroyed = true; };
}
