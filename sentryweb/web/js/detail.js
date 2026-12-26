// Detalhes da Série (#/series/:id) — 1:1 com SENTRYdroid SeriesDetailActivity

import { api, esc, coverHTML, showToast, openModal, closeModal } from './api.js';
import { ICONS } from './icons.js';
import { haptics } from './haptics.js';
import { enqueueAchievements } from './steam-popup.js';
import { t } from './i18n.js';

export async function renderDetail(root, seriesId, state) {
  let payload = null;
  let destroyed = false;

  root.innerHTML = `<div class="empty-state"><div class="empty-icon">📖</div><p>${esc(t('loading_series'))}</p></div>`;

  async function load(autoFetchMeta = false) {
    try {
      payload = await api.getSeries(seriesId);
      if (destroyed) return;
      paint();

      // Auto-fetch metadata once if online_metadata enabled and never fetched
      if (autoFetchMeta && state.settings.online_metadata !== 'false' && !payload.series.synopsis && !payload.series.meta_updated_at) {
        api.fetchSeriesMetadata(seriesId, { force_refresh: false }).then((res) => {
          if (!destroyed && res.ok) {
            payload.series.synopsis = res.synopsis;
            payload.series.author = res.author;
            payload.series.genres = res.genres;
            payload.series.meta_status = res.status;
            payload.series.meta_year = res.year;
            payload.series.meta_source = res.source;
            paint();
          }
        }).catch(() => {});
      }
    } catch (err) {
      root.innerHTML = `<div class="empty-state"><div class="empty-icon">⚠️</div><h3>${esc(t('series_not_found'))}</h3><p>${esc(err.message)}</p><button class="btn-secondary" onclick="window.location.hash='#/'">← ${esc(t('back'))}</button></div>`;
    }
  }

  function paint() {
    const s = payload.series;
    const chapters = payload.chapters || [];
    const isCompleted = s.reading_state === 'completed';
    const nextLabel = s.next_chapter_title ? t('read_next', { title: s.next_chapter_title }) : t('start_reading');
    const showThumbs = state.settings.individual_covers !== 'false';

    root.innerHTML = `
      <header class="sub-header">
        <button class="back-btn" id="btn-back" aria-label="${esc(t('back'))}">${ICONS.back(20)}</button>
        <div class="sub-header-title" title="${esc(s.title)}">${esc(s.title)}</div>
      </header>

      <div class="detail-container">
        <section class="hero-card">
          <div class="hero-top">
            <div class="hero-cover">${coverHTML(s.cover_hash, s.title, s.format)}</div>
            <div class="hero-info">
              <div class="hero-title">${esc(s.title)}</div>
              ${s.author ? `<div class="hero-author">${esc(s.author)}</div>` : ''}
              <div class="hero-badges">
                <span class="meta-pill">${esc(s.format)}</span>
                <span class="meta-pill">${s.completed_chapters}/${s.total_chapters} ${esc(t('cap_plural'))}</span>
                ${s.is_hidden ? `<span class="meta-pill">${esc(t('hidden_pill'))}</span>` : ''}
                ${s.meta_year ? `<span class="meta-pill">${esc(s.meta_year)}</span>` : ''}
                ${s.meta_status ? `<span class="meta-pill">${esc(s.meta_status)}</span>` : ''}
                ${(s.genres || []).map((g) => `<span class="meta-pill">${esc(g)}</span>`).join('')}
              </div>
            </div>
          </div>

          <button class="btn-cyan" id="btn-read-next">${esc(nextLabel)}</button>

          <div class="status-ruler">
            <button class="ruler-btn ${s.reading_state === 'plan' ? 'active-plan' : ''}" id="st-plan">${esc(t('status_plan'))}</button>
            <button class="ruler-btn ${s.reading_state === 'reading' ? 'active-reading' : ''}" id="st-reading">${esc(t('status_reading'))}</button>
            <button class="ruler-btn ${isCompleted ? 'active-completed' : ''}" id="st-completed">${esc(t('status_mark_read'))}</button>
            <button class="ruler-btn ${s.is_favorite ? 'active-fav' : ''}" id="st-fav" title="${esc(t('fav_title'))}">${s.is_favorite ? ICONS.starFilled(16) : ICONS.starOutline(16)}</button>
          </div>

          ${s.synopsis ? `
            <div class="hero-synopsis">${esc(s.synopsis)}</div>
          ` : `
            <div class="hero-synopsis" style="color:var(--text-muted)">${esc(t('no_synopsis'))}</div>
          `}

          <div class="hero-synopsis-actions">
            <span>${s.meta_source ? esc(t('meta_source', { src: s.meta_source })) : esc(t('meta_default'))}</span>
            <div style="display:flex;gap:6px;flex-wrap:wrap">
              <button class="chip-control-btn" id="btn-toggle-hidden">${esc(s.is_hidden ? t('show_btn') : t('hide_btn'))}</button>
              <button class="chip-control-btn" id="btn-refresh-meta">${esc(t('btn_meta_fix'))}</button>
            </div>
          </div>
        </section>

        <div class="chapter-section-title">
          <span>${esc(t('chapters_header', { n: chapters.length }))}</span>
          <span>${esc(t('natural_order'))}</span>
        </div>

        <div class="chapter-list">
          ${chapters.map((ch) => {
            const pct = ch.is_completed ? 100 : (ch.page_count > 0 ? Math.round((ch.current_page * 100) / ch.page_count) : 0);
            const pageInfo = ch.page_count > 0
              ? (ch.is_completed ? t('pages_n', { n: ch.page_count }) : t('page_x_of_y', { cur: ch.current_page, total: ch.page_count, pct }))
              : ch.format;
            return `
              <div class="chapter-row ${ch.is_completed ? 'completed' : ''}" data-ch-id="${esc(ch.id)}">
                ${showThumbs ? `<div class="chapter-thumb">${coverHTML(ch.cover_hash, ch.title, ch.format)}</div>` : ''}
                <div class="chapter-body">
                  <div class="chapter-title">${esc(ch.title)}</div>
                  <div class="chapter-sub">
                    <span>${esc(ch.format)} • ${esc(pageInfo)}</span>
                    ${ch.is_completed ? `<span class="badge-read">${esc(t('badge_read'))}</span>` : ''}
                  </div>
                  ${pct > 0 && !ch.is_completed ? `
                    <div class="progress-bar-track" style="margin-top:5px"><div class="progress-bar-fill" style="width:${pct}%"></div></div>
                  ` : ''}
                </div>
                <button class="chapter-toggle-btn ${ch.is_completed ? 'done' : ''}" data-toggle-ch="${esc(ch.id)}" title="${esc(ch.is_completed ? t('unmark_read') : t('mark_read'))}">
                  ${ch.is_completed ? ICONS.check(15) : '○'}
                </button>
              </div>`;
          }).join('')}
        </div>
      </div>
    `;

    bindEvents();
  }

  function bindEvents() {
    const s = payload.series;
    const isCompleted = s.reading_state === 'completed';

    root.querySelector('#btn-back').onclick = () => { window.location.hash = '#/'; };

    root.querySelector('#btn-read-next').onclick = () => {
      if (s.next_chapter_id) {
        window.location.hash = `#/read/${encodeURIComponent(s.next_chapter_id)}`;
      }
    };

    const patch = async (body, msg, celebrate = false) => {
      try {
        const res = await api.patchSeries(seriesId, body);
        state.libraryCache = null;
        if (celebrate) haptics.seriesCompleted();
        showToast(msg);
        enqueueAchievements(res.newly_unlocked, state.settings);
        await load(false);
      } catch (err) {
        showToast(err.message);
      }
    };

    root.querySelector('#st-plan').onclick = () => patch({ reading_state: 'plan' }, t('moved_plan'));
    root.querySelector('#st-reading').onclick = () => patch({ reading_state: 'reading' }, t('marked_reading'));
    root.querySelector('#st-completed').onclick = () => {
      if (isCompleted) {
        patch({ action: 'unmark_all_read' }, t('unmarked_all_read'));
      } else {
        patch({ action: 'mark_all_read' }, t('marked_all_read'), true);
      }
    };
    root.querySelector('#st-fav').onclick = () => patch({ is_favorite: !s.is_favorite }, !s.is_favorite ? t('fav_add') : t('fav_remove'));
    root.querySelector('#btn-toggle-hidden').onclick = () => patch({ is_hidden: !s.is_hidden }, !s.is_hidden ? t('toast_hidden') : t('toast_shown'));

    // Manual metadata search / ID override ([al:123], [mal:123], UUID MangaDex)
    root.querySelector('#btn-refresh-meta').onclick = () => {
      openModal(`
        <div class="dialog-title">
          <span>${esc(t('meta_modal_title'))}</span>
          <button id="dlg-close" style="color:var(--text-secondary);font-size:18px">✕</button>
        </div>
        <p style="font-size:12px;color:var(--text-secondary);margin:0 0 10px">
          ${esc(t('meta_modal_desc'))}
        </p>
        <input class="input-oled" id="meta-query-input" value="${esc(s.title)}" placeholder="${esc(t('meta_input_ph'))}" style="margin-bottom:12px" />
        <button class="btn-cyan" id="meta-submit">${esc(t('search_now'))}</button>
      `, (dlg) => {
        dlg.querySelector('#dlg-close').onclick = closeModal;
        dlg.querySelector('#meta-submit').onclick = async () => {
          const btn = dlg.querySelector('#meta-submit');
          const q = dlg.querySelector('#meta-query-input').value.trim();
          btn.disabled = true;
          btn.textContent = t('searching_apis');
          try {
            const res = await api.fetchSeriesMetadata(seriesId, { custom_query: q, force_refresh: true });
            if (res.ok) {
              showToast(t('meta_updated', { src: res.source }));
              closeModal();
              state.libraryCache = null;
              await load(false);
            } else {
              showToast(res.message || t('meta_not_found'));
              btn.disabled = false;
              btn.textContent = t('search_now');
            }
          } catch (err) {
            showToast(err.message);
            btn.disabled = false;
            btn.textContent = t('search_now');
          }
        };
      });
    };

    // Chapter open & individual toggle read/unread
    root.querySelectorAll('.chapter-row').forEach((row) => {
      row.addEventListener('click', (e) => {
        if (e.target.closest('.chapter-toggle-btn')) return;
        window.location.hash = `#/read/${encodeURIComponent(row.dataset.chId)}`;
      });
    });

    root.querySelectorAll('.chapter-toggle-btn').forEach((btn) => {
      btn.addEventListener('click', async (e) => {
        e.stopPropagation();
        const chId = btn.dataset.toggleCh;
        const ch = (payload.chapters || []).find((c) => c.id === chId);
        if (!ch) return;
        const nextComp = !ch.is_completed;
        try {
          const res = await api.saveChapterProgress(chId, {
            is_completed: nextComp,
            current_page: nextComp ? (ch.page_count || ch.current_page) : 0,
          });
          state.libraryCache = null;
          if (nextComp) {
            if (res.series_completed) haptics.seriesCompleted();
            else haptics.chapterCompleted();
          }
          enqueueAchievements(res.newly_unlocked, state.settings);
          await load(false);
        } catch (err) {
          showToast(err.message);
        }
      });
    });
  }

  await load(true);
  return () => { destroyed = true; };
}
