// Histórico (#/history) — Linha do tempo cronológica pura (SEM botão de ordenação)

import { api, esc, coverHTML, formatRelativeTime } from './api.js';
import { ICONS } from './icons.js';
import { t } from './i18n.js';

export async function renderHistory(root, state) {
  root.innerHTML = `
    <header class="top-header">
      <div class="brand-block">
        <div class="brand-logo">🕒 ${esc(t('nav_history'))}</div>
        <div class="brand-subtitle">${esc(t('history_sub'))}</div>
      </div>
      <div class="header-actions">
        <div class="desktop-nav-inline">
          <button class="desktop-nav-btn" data-nav="#/">📖 ${esc(t('nav_library'))}</button>
          <button class="desktop-nav-btn active" data-nav="#/history">🕒 ${esc(t('nav_history'))}</button>
          <button class="desktop-nav-btn" data-nav="#/settings">⚙️ ${esc(t('nav_settings'))}</button>
        </div>
        <button class="avatar-btn" id="btn-open-stats" title="${esc(t('reader_hub'))}">
          <img src="${api.getAvatarUrl(null, state.avatarBust)}" alt="Avatar" onerror="this.remove()" />
          <span style="pointer-events:none;display:flex;color:#CBD5E1">${ICONS.avatar(20)}</span>
        </button>
      </div>
    </header>
    <div class="page-container" id="history-body">
      <div class="empty-state"><p>${esc(t('loading_history'))}</p></div>
    </div>
  `;

  root.querySelectorAll('.desktop-nav-btn').forEach((b) => {
    b.onclick = () => { window.location.hash = b.dataset.nav; };
  });
  root.querySelector('#btn-open-stats')?.addEventListener('click', () => {
    window.location.hash = '#/stats';
  });

  const body = root.querySelector('#history-body');
  try {
    if (state.settings?.show_hidden === undefined) {
      try { state.settings = await api.getSettings(); } catch {}
    }
    const showHidden = state.settings?.show_hidden === 'true';
    const data = await api.getHistory();
    const items = (data.items || []).filter((it) => showHidden || !it.is_hidden);
    if (items.length === 0) {
      body.innerHTML = `
        <div class="empty-state">
          <div class="empty-icon">🕒</div>
          <h3>${esc(t('history_empty_title'))}</h3>
          <p>${esc(t('history_empty_desc'))}</p>
        </div>`;
      return;
    }

    body.innerHTML = `
      <div class="history-list">
        ${items.map((it) => `
          <article class="history-card" data-ch="${esc(it.chapter_id)}">
            <div class="chapter-thumb" style="width:48px;height:66px">
              ${coverHTML(it.cover_hash, it.series_title, it.format)}
            </div>
            <div class="chapter-body">
              <div style="font-size:13.5px;font-weight:800;white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${it.is_hidden ? '🙈 ' : ''}${esc(it.series_title)}</div>
              <div style="font-size:12px;color:var(--text-secondary);white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${esc(it.chapter_title)}</div>
              <div class="chapter-sub" style="margin-top:4px">
                <span style="color:var(--cyan)">${formatRelativeTime(it.last_read_at)}</span>
                <span>•</span>
                ${it.is_completed
                  ? `<span class="badge-read">${esc(t('badge_read'))}</span>`
                  : `<span>${esc(t('reader_page'))} ${it.current_page}${it.page_count ? `/${it.page_count} (${it.percent}%)` : ''}</span>`}
              </div>
            </div>
            <button class="chip-control-btn" data-series="${esc(it.series_id)}">${esc(t('open_series_btn'))}</button>
          </article>
        `).join('')}
      </div>
    `;

    body.querySelectorAll('.history-card').forEach((card) => {
      card.addEventListener('click', (e) => {
        const serBtn = e.target.closest('[data-series]');
        if (serBtn) {
          e.stopPropagation();
          window.location.hash = `#/series/${encodeURIComponent(serBtn.dataset.series)}`;
          return;
        }
        window.location.hash = `#/read/${encodeURIComponent(card.dataset.ch)}`;
      });
    });
  } catch (err) {
    body.innerHTML = `<div class="empty-state"><p>${esc(err.message)}</p></div>`;
  }
}
