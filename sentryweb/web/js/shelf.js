// Biblioteca / Estante (#/) — 1:1 com SENTRYdroid v1.8.7.8

import { api, esc, coverHTML, showToast, openModal, closeModal, generateAndUploadChapterCover } from './api.js';
import { ICONS } from './icons.js';
import { applyContentProtection } from './app.js';
import { haptics } from './haptics.js';
import { enqueueAchievements } from './steam-popup.js';
import { openProfileSwitcherModal } from './profiles.js';
import { t } from './i18n.js';

const PILLS = [
  { id: 'all', key: 'pill_all' },
  { id: 'reading', key: 'pill_reading' },
  { id: 'plan', key: 'pill_plan' },
  { id: 'completed', key: 'pill_completed' },
  { id: 'fav', key: 'pill_fav' },
];

const FORMATS = ['Todos', 'CBZ', 'CBR', 'PDF', 'EPUB', 'MOBI', 'IMG'];
const attemptedClientCovers = new Set();
let clientCoverWorkerRunning = false;

let activePill = 'all';
let activeFormat = 'Todos';
let searchOpen = false;
let searchQuery = '';

function getSortForPill(pill) {
  const key = `pref_sort_filter_${pill}`;
  const stored = localStorage.getItem(key);
  if (stored === 'name' || stored === 'date') return stored;
  return pill === 'reading' ? 'date' : 'name';
}

function setSortForPill(pill, mode) {
  localStorage.setItem(`pref_sort_filter_${pill}`, mode);
}

export async function renderShelf(root, state) {
  let data = state.libraryCache;
  let scanPollTimer = null;
  let carouselTimer = null;
  let destroyed = false;

  if (!data) {
    root.innerHTML = `<div class="empty-state"><div class="empty-icon">🛡️</div><p>${esc(t('loading_library'))}</p></div>`;
  }

  async function fetchAndRender(silent = false) {
    try {
      const fresh = await api.getLibrary();
      if (destroyed) return;
      data = fresh;
      state.libraryCache = fresh;
      state.settings = fresh.settings || state.settings;
      if (state.settings.content_protection !== undefined) {
        applyContentProtection(state.settings.content_protection !== 'false');
      }
      if (fresh.pending_achievements?.length) {
        enqueueAchievements(fresh.pending_achievements, state.settings);
      }
      paint();

      if (fresh.scan?.running || (fresh.scan?.covers_pending || 0) > 0) {
        clearTimeout(scanPollTimer);
        scanPollTimer = setTimeout(() => fetchAndRender(true), 2500);
      } else {
        hydrateMissingClientCovers();
      }
    } catch (err) {
      if (!silent) {
        const isPinErr = /PIN/i.test(err.message || '');
        root.innerHTML = `<div class="empty-state"><div class="empty-icon">${isPinErr ? '🔒' : '⚠️'}</div><h3>${esc(isPinErr ? t('profile_pin_title') : t('server_err_title'))}</h3><p>${esc(err.message)}</p><div style="display:flex;gap:8px;justify-content:center;flex-wrap:wrap"><button class="btn-cyan" style="max-width:220px" id="retry-lib">${esc(isPinErr ? t('profile_select_unlock') : t('retry'))}</button></div></div>`;
        root.querySelector('#retry-lib')?.addEventListener('click', () => {
          if (isPinErr) openProfileSwitcherModal(state, () => fetchAndRender(false));
          else fetchAndRender(false);
        });
      }
    }
  }

  async function hydrateMissingClientCovers() {
    if (clientCoverWorkerRunning || !data?.series) return;
    const candidates = data.series.filter(
      (s) => !s.cover_hash && s.next_chapter_id && (s.format === 'CBZ' || s.format === 'CBR' || s.format === 'IMG') && !attemptedClientCovers.has(s.id),
    );
    if (!candidates.length) return;
    clientCoverWorkerRunning = true;
    try {
      for (const ser of candidates) {
        if (destroyed) break;
        attemptedClientCovers.add(ser.id);
        try {
          const res = await generateAndUploadChapterCover(ser.next_chapter_id);
          if (res?.cover_hash && !destroyed) {
            ser.cover_hash = res.cover_hash;
            paint();
          }
        } catch {}
      }
    } finally {
      clientCoverWorkerRunning = false;
    }
  }

  function filteredSeries() {
    const showHidden = state.settings?.show_hidden === 'true';
    const list = (data?.series || []).slice();
    const q = searchQuery.trim().toLowerCase();

    const filtered = list.filter((s) => {
      if (!showHidden && s.is_hidden) return false;
      if (activePill === 'reading' && s.reading_state !== 'reading') return false;
      if (activePill === 'plan' && s.reading_state !== 'plan') return false;
      if (activePill === 'completed' && s.reading_state !== 'completed') return false;
      if (activePill === 'fav' && !s.is_favorite) return false;

      if (activeFormat !== 'Todos') {
        const fmts = s.formats || [s.format];
        if (!fmts.includes(activeFormat)) return false;
      }

      if (q) {
        const hay = `${s.title} ${s.author || ''} ${(s.genres || []).join(' ')}`.toLowerCase();
        if (!hay.includes(q)) return false;
      }
      return true;
    });

    const sortMode = getSortForPill(activePill);
    if (sortMode === 'date') {
      filtered.sort((a, b) => (b.last_read_at || b.updated_at || 0) - (a.last_read_at || a.updated_at || 0));
    } else {
      filtered.sort((a, b) => a.title.localeCompare(b.title, 'pt-BR', { numeric: true, sensitivity: 'base' }));
    }
    return filtered;
  }

  function seriesSubtitleHTML(s) {
    if (s.reading_state === 'completed') {
      return `<div class="series-subtitle sub-completed">${esc(t('status_completed'))}</div>`;
    }
    const capWord = s.total_chapters === 1 ? t('cap_singular') : t('cap_plural');
    if (s.reading_state === 'plan' && s.completed_chapters === 0 && s.progress_percent === 0) {
      return `<div class="series-subtitle sub-plan">${esc(t('status_plan'))} • ${s.total_chapters} ${esc(capWord)}</div>`;
    }
    if (s.completed_chapters > 0 || s.progress_percent > 0 || s.reading_state === 'reading') {
      return `<div class="series-subtitle sub-reading">${s.progress_percent}% (${s.completed_chapters}/${s.total_chapters} ${esc(capWord)})</div>`;
    }
    const fullWord = s.total_chapters === 1 ? t('capitulo_singular') : t('capitulo_plural');
    return `<div class="series-subtitle sub-muted">${s.total_chapters} ${esc(fullWord)}</div>`;
  }

  function paint() {
    if (!data) return;
    const showHidden = state.settings?.show_hidden === 'true';
    const sortMode = getSortForPill(activePill);
    const items = filteredSeries();
    const visibleTotal = showHidden
      ? (data.series || []).length
      : (data.series || []).filter((s) => !s.is_hidden).length;
    const inProg = (data.in_progress || []).filter((c) => showHidden || !c.is_hidden);
    const showInProgress = inProg.length > 0 && activePill === 'all' && activeFormat === 'Todos' && !searchQuery.trim();
    const scanBanner = data.scan?.running
      ? `<div style="margin:0 12px 6px;padding:7px 12px;border-radius:8px;background:rgba(0,229,255,0.10);border:1px solid rgba(0,229,255,0.3);font-size:11.5px;color:var(--cyan);display:flex;justify-content:space-between;">
          <span>🔄 ${esc(data.scan.phase || 'Escaneando...')}</span>
          <span>${data.scan.scanned_series || 0} obras • ${data.scan.scanned_files || 0} arquivos</span>
        </div>`
      : '';

    root.innerHTML = `
      <header class="top-header">
        <div class="brand-block">
          <div class="brand-row">
            <div class="brand-logo">${ICONS.logo(24)} SENTRY<span class="accent">web</span></div>
            <span class="version-badge">v${esc(data.version || '1.0.0')}</span>
          </div>
          <div class="brand-subtitle">${esc(t('files_series_count', { files: data.total_files || 0, series: visibleTotal }))}</div>
        </div>
        <div class="header-actions">
          <div class="desktop-nav-inline">
            <button class="desktop-nav-btn active" data-nav="#/">📖 ${esc(t('nav_library'))}</button>
            <button class="desktop-nav-btn" data-nav="#/history">🕒 ${esc(t('nav_history'))}</button>
            <button class="desktop-nav-btn" data-nav="#/settings">⚙️ ${esc(t('nav_settings'))}</button>
          </div>
          <button class="icon-circle-btn" id="btn-switch-profile" title="${esc(t('switch_profile'))}">👤</button>
          <button class="icon-circle-btn" id="btn-toggle-search" title="${esc(t('search_lib_title'))}">${ICONS.search(18)}</button>
          <button class="avatar-btn" id="btn-open-stats" title="${esc(t('reader_hub'))}">
            <img src="${api.getAvatarUrl(null, state.avatarBust)}" alt="Avatar" onerror="this.remove()" />
            <span style="pointer-events:none;display:flex;color:#CBD5E1">${ICONS.avatar(20)}</span>
          </button>
        </div>
      </header>

      <div class="search-bar-wrap ${searchOpen ? '' : 'hidden'}" id="search-wrap">
        <div class="search-input-box">
          <span style="color:#64748B;display:flex">${ICONS.search(16)}</span>
          <input type="search" id="shelf-search-input" placeholder="${esc(t('search_placeholder'))}" value="${esc(searchQuery)}" autocomplete="off" />
          ${searchQuery ? `<button id="btn-clear-search" style="color:var(--text-secondary);font-size:15px">✕</button>` : ''}
        </div>
      </div>

      ${scanBanner}

      <div class="status-pills-wrap">
        <div class="status-pills">
          ${PILLS.map((p) => `<button class="pill-btn ${activePill === p.id ? 'active' : ''}" data-pill="${p.id}">${esc(t(p.key))}</button>`).join('')}
        </div>
      </div>

      ${showInProgress ? `
        <section class="continue-section">
          <div class="section-kicker-row">
            <div class="section-kicker">${esc(t('in_progress'))}</div>
            ${inProg.length > 1 ? `
              <div class="carousel-dots" id="carousel-dots">
                ${inProg.map((_, idx) => `<button class="carousel-dot ${idx === 0 ? 'active' : ''}" data-dot="${idx}" aria-label="Card ${idx + 1}"></button>`).join('')}
              </div>
            ` : ''}
          </div>
          <div class="carousel-shell" id="carousel-shell">
            <button class="carousel-arrow left" id="car-prev" aria-label="Anterior">‹</button>
            <div class="continue-carousel" id="continue-carousel">
              ${inProg.map((c) => {
                const pageLine = c.page_count > 0
                  ? t('page_progress_line', { cur: c.current_page, total: c.page_count, pct: c.percent, rem: c.remaining_pages })
                  : t('in_progress_fmt', { fmt: c.format });
                return `
                  <article class="continue-card" data-chapter="${esc(c.chapter_id)}">
                    <div class="continue-cover">${coverHTML(c.cover_hash, c.series_title, c.format)}</div>
                    <div class="continue-info">
                      <div class="continue-title" title="${esc(c.series_title)}"><span class="marquee-text">${c.is_hidden ? '🙈 ' : ''}${esc(c.series_title)}</span></div>
                      <div class="continue-chapter">${esc(c.chapter_title)}</div>
                      <div class="continue-progress-line">${esc(pageLine)}</div>
                      <div class="continue-bottom-row">
                        <div class="progress-bar-track"><div class="progress-bar-fill" style="width:${c.percent}%"></div></div>
                        <span class="continue-cta">${esc(t('continue_cta'))}</span>
                      </div>
                    </div>
                  </article>`;
              }).join('')}
            </div>
            <button class="carousel-arrow right" id="car-next" aria-label="Next">›</button>
          </div>
        </section>
      ` : ''}

      <div class="sticky-shelf-header">
        <span class="shelf-header-label">${esc(t('shelf_label'))}</span>
        <div class="shelf-controls">
          <button class="chip-control-btn ${activeFormat !== 'Todos' ? 'highlight' : ''}" id="btn-format-filter">
            📁 ${esc(t('format_label', { fmt: activeFormat === 'Todos' ? t('format_all') : activeFormat }))} ▾
          </button>
          <button class="chip-control-btn" id="btn-sort-toggle">
            ${sortMode === 'date' ? esc(t('sort_date')) : esc(t('sort_name'))}
          </button>
        </div>
      </div>

      ${items.length === 0 ? emptyStateHTML() : `
        <main class="shelf-grid" id="shelf-grid">
          ${items.map((s) => `
            <article class="series-card" data-series-id="${esc(s.id)}">
              <div class="series-cover-box">
                ${coverHTML(s.cover_hash, s.title, s.format)}
                <span class="format-badge fmt-${esc(s.format)}">${esc(s.format)}</span>
                ${s.is_hidden ? `<span class="hidden-badge" title="Obra oculta">🙈</span>` : ''}
                <button class="fav-star-btn ${s.is_favorite ? 'active' : ''}" data-fav-id="${esc(s.id)}" title="${esc(t('fav_title'))}">
                  ${s.is_favorite ? ICONS.starFilled(15) : ICONS.starOutline(15)}
                </button>
                <button class="card-menu-btn" data-menu-id="${esc(s.id)}" title="${esc(t('quick_opts'))}">⋮</button>
                <span class="caps-badge">${s.total_chapters} ${esc(s.total_chapters === 1 ? t('cap_singular') : t('cap_plural'))}</span>
              </div>
              <div class="series-meta">
                <div class="series-title" title="${esc(s.title)}"><span class="marquee-text">${s.is_hidden ? '🙈 ' : ''}${esc(s.title)}</span></div>
                ${seriesSubtitleHTML(s)}
              </div>
            </article>
          `).join('')}
        </main>
      `}
    `;

    bindEvents();
    requestAnimationFrame(applyTitleMarquees);
  }

  function applyTitleMarquees() {
    root.querySelectorAll('.series-title, .continue-title').forEach((el) => {
      const span = el.querySelector('.marquee-text');
      if (!span) return;
      el.classList.remove('is-overflowing');
      const overflow = span.scrollWidth - el.clientWidth;
      if (overflow > 2) {
        const dist = overflow + 10;
        const dur = Math.max(5.5, Math.min(18, 3.2 + dist / 24));
        el.style.setProperty('--marquee-dist', `-${dist}px`);
        el.style.setProperty('--marquee-dur', `${dur.toFixed(1)}s`);
        el.classList.add('is-overflowing');
      }
    });
  }

  function emptyStateHTML() {
    if ((data?.roots_count || 0) === 0) {
      return `
        <div class="empty-state">
          <div class="empty-icon">📁</div>
          <h3>${esc(t('empty_no_roots_title'))}</h3>
          <p>${esc(t('empty_no_roots_desc'))}</p>
          <button class="btn-cyan" style="max-width:240px" id="btn-go-settings">${esc(t('configure_folders'))}</button>
        </div>`;
    }
    return `
      <div class="empty-state">
        <div class="empty-icon">🔍</div>
        <h3>${esc(t('empty_search_title'))}</h3>
        <p>${esc(t('empty_search_desc'))}</p>
      </div>`;
  }

  function bindEvents() {
    root.querySelectorAll('.desktop-nav-btn').forEach((b) => {
      b.onclick = () => { window.location.hash = b.dataset.nav; };
    });

    root.querySelector('#btn-switch-profile')?.addEventListener('click', () => {
      openProfileSwitcherModal(state, () => fetchAndRender(false));
    });

    root.querySelector('#btn-open-stats')?.addEventListener('click', () => {
      window.location.hash = '#/stats';
    });

    root.querySelector('#btn-go-settings')?.addEventListener('click', () => {
      window.location.hash = '#/settings';
    });

    // Search toggle & live 0ms filter
    root.querySelector('#btn-toggle-search')?.addEventListener('click', () => {
      searchOpen = !searchOpen;
      if (!searchOpen) searchQuery = '';
      paint();
      if (searchOpen) root.querySelector('#shelf-search-input')?.focus();
    });

    const searchInput = root.querySelector('#shelf-search-input');
    if (searchInput) {
      searchInput.addEventListener('input', (e) => {
        searchQuery = e.target.value;
        paint();
        const inp = root.querySelector('#shelf-search-input');
        if (inp) {
          inp.focus();
          inp.setSelectionRange(searchQuery.length, searchQuery.length);
        }
      });
    }
    root.querySelector('#btn-clear-search')?.addEventListener('click', () => {
      searchQuery = '';
      paint();
      root.querySelector('#shelf-search-input')?.focus();
    });

    // 5 Status Pills
    root.querySelectorAll('.pill-btn').forEach((btn) => {
      btn.addEventListener('click', () => {
        activePill = btn.dataset.pill;
        paint();
      });
    });

    // Carousel arrows, auto-scroller & pagination dots
    clearInterval(carouselTimer);
    const carousel = root.querySelector('#continue-carousel');
    const carouselShell = root.querySelector('#carousel-shell');
    const dots = [...root.querySelectorAll('#carousel-dots .carousel-dot')];

    if (carousel) {
      let paused = false;

      const getStep = () => {
        const firstCard = carousel.querySelector('.continue-card');
        return firstCard ? firstCard.offsetWidth + 10 : 390;
      };

      const updateActiveDot = () => {
        if (!dots.length) return;
        const step = getStep();
        const maxScroll = Math.max(0, carousel.scrollWidth - carousel.clientWidth);
        let idx = Math.round(carousel.scrollLeft / step);
        if (maxScroll > 4 && carousel.scrollLeft >= maxScroll - 8) {
          idx = dots.length - 1;
        }
        idx = Math.min(Math.max(0, idx), dots.length - 1);
        dots.forEach((d, i) => d.classList.toggle('active', i === idx));
      };

      const scrollNext = () => {
        const maxScroll = carousel.scrollWidth - carousel.clientWidth;
        if (maxScroll <= 4) return;
        if (carousel.scrollLeft >= maxScroll - 12) {
          carousel.scrollTo({ left: 0, behavior: 'smooth' });
        } else {
          carousel.scrollBy({ left: getStep(), behavior: 'smooth' });
        }
      };

      const scrollPrev = () => {
        const maxScroll = carousel.scrollWidth - carousel.clientWidth;
        if (maxScroll <= 4) return;
        if (carousel.scrollLeft <= 12) {
          carousel.scrollTo({ left: maxScroll, behavior: 'smooth' });
        } else {
          carousel.scrollBy({ left: -getStep(), behavior: 'smooth' });
        }
      };

      const resetAutoTimer = () => {
        clearInterval(carouselTimer);
        if ((data?.in_progress?.length || 0) <= 1) return;
        carouselTimer = setInterval(() => {
          if (destroyed || paused || document.visibilityState !== 'visible') return;
          scrollNext();
        }, 2500);
      };

      root.querySelector('#car-prev')?.addEventListener('click', () => {
        scrollPrev();
        resetAutoTimer();
      });
      root.querySelector('#car-next')?.addEventListener('click', () => {
        scrollNext();
        resetAutoTimer();
      });

      dots.forEach((dot) => {
        dot.addEventListener('click', () => {
          const idx = Number(dot.dataset.dot);
          carousel.scrollTo({ left: idx * getStep(), behavior: 'smooth' });
          resetAutoTimer();
        });
      });

      carousel.addEventListener('scroll', updateActiveDot, { passive: true });

      if (carouselShell) {
        carouselShell.addEventListener('mouseenter', () => { paused = true; });
        carouselShell.addEventListener('mouseleave', () => { paused = false; });
        carouselShell.addEventListener('touchstart', () => { paused = true; }, { passive: true });
        carouselShell.addEventListener('touchend', () => {
          setTimeout(() => { paused = false; resetAutoTimer(); }, 2000);
        }, { passive: true });
      }

      resetAutoTimer();
    }

    root.querySelectorAll('.continue-card').forEach((card) => {
      card.addEventListener('click', () => {
        window.location.hash = `#/read/${encodeURIComponent(card.dataset.chapter)}`;
      });
    });

    // Format filter modal (SentryDialog)
    root.querySelector('#btn-format-filter')?.addEventListener('click', () => {
      openModal(`
        <div class="dialog-title">
          <span>📁 Filtrar por Formato</span>
          <button id="dlg-close" style="color:var(--text-secondary);font-size:18px">✕</button>
        </div>
        <div class="dialog-option-list">
          ${FORMATS.map((f) => `
            <button class="dialog-option-btn ${activeFormat === f ? 'selected' : ''}" data-fmt="${f}">
              <span>Formato: ${f}</span>
              <span>${activeFormat === f ? '✓' : ''}</span>
            </button>
          `).join('')}
        </div>
      `, (dlg) => {
        dlg.querySelector('#dlg-close').onclick = closeModal;
        dlg.querySelectorAll('[data-fmt]').forEach((b) => {
          b.onclick = () => {
            activeFormat = b.dataset.fmt;
            closeModal();
            paint();
          };
        });
      });
    });

    // Independent per-pill sort toggle
    root.querySelector('#btn-sort-toggle')?.addEventListener('click', () => {
      const next = getSortForPill(activePill) === 'name' ? 'date' : 'name';
      setSortForPill(activePill, next);
      paint();
    });

    // Cards click, 1-tap fav, right-click & long-press Quick Action Modal
    root.querySelectorAll('.series-card').forEach((card) => {
      const id = card.dataset.seriesId;
      const series = (data.series || []).find((s) => s.id === id);
      if (!series) return;

      let pressTimer = null;
      let longPressed = false;

      card.addEventListener('touchstart', (e) => {
        if (e.target.closest('.fav-star-btn') || e.target.closest('.card-menu-btn')) return;
        longPressed = false;
        pressTimer = setTimeout(() => {
          longPressed = true;
          openQuickActionModal(series);
        }, 480);
      }, { passive: true });
      card.addEventListener('touchend', () => clearTimeout(pressTimer));
      card.addEventListener('touchmove', () => clearTimeout(pressTimer));

      card.addEventListener('contextmenu', (e) => {
        e.preventDefault();
        openQuickActionModal(series);
      });

      card.addEventListener('click', (e) => {
        if (longPressed) {
          longPressed = false;
          return;
        }
        if (e.target.closest('.fav-star-btn')) return;
        if (e.target.closest('.card-menu-btn')) {
          e.stopPropagation();
          openQuickActionModal(series);
          return;
        }
        window.location.hash = `#/series/${encodeURIComponent(id)}`;
      });
    });

    // 1-tap Favorite star directly on card
    root.querySelectorAll('.fav-star-btn').forEach((btn) => {
      btn.addEventListener('click', async (e) => {
        e.stopPropagation();
        const id = btn.dataset.favId;
        const ser = (data.series || []).find((s) => s.id === id);
        if (!ser) return;
        const nextFav = !ser.is_favorite;
        ser.is_favorite = nextFav;
        paint();
        try {
          const res = await api.patchSeries(id, { is_favorite: nextFav });
          showToast(nextFav ? t('fav_add') : t('fav_remove'));
          enqueueAchievements(res.newly_unlocked, state.settings);
        } catch (err) {
          ser.is_favorite = !nextFav;
          paint();
          showToast(err.message);
        }
      });
    });
  }

  function openQuickActionModal(s) {
    const isCompleted = s.reading_state === 'completed';
    const nextLabel = s.next_chapter_title ? t('read_next', { title: s.next_chapter_title }) : t('start_reading');
    const capWord = t('cap_plural');

    openModal(`
      <div style="display:flex;gap:12px;margin-bottom:12px">
        <div style="width:76px;aspect-ratio:2/3;border-radius:8px;overflow:hidden;flex-shrink:0;border:1px solid var(--oled-border-light)">
          ${coverHTML(s.cover_hash, s.title, s.format)}
        </div>
        <div style="flex:1;min-width:0;display:flex;flex-direction:column;justify-content:center;gap:5px">
          <div style="font-size:15px;font-weight:800;line-height:1.25">${esc(s.title)}</div>
          <div style="display:flex;flex-wrap:wrap;gap:5px">
            <span class="meta-pill">${esc(s.format)}</span>
            <span class="meta-pill">${s.completed_chapters}/${s.total_chapters} ${esc(capWord)}</span>
            <span class="meta-pill">${s.progress_percent}%</span>
          </div>
          ${s.author ? `<div style="font-size:11.5px;color:var(--cyan)">${esc(s.author)}</div>` : ''}
        </div>
      </div>

      <div class="status-ruler" style="margin-bottom:10px">
        <button class="ruler-btn ${s.reading_state === 'plan' ? 'active-plan' : ''}" id="qa-plan">${esc(t('status_plan'))}</button>
        <button class="ruler-btn ${s.reading_state === 'reading' ? 'active-reading' : ''}" id="qa-reading">${esc(t('status_reading'))}</button>
        <button class="ruler-btn ${isCompleted ? 'active-completed' : ''}" id="qa-completed">${esc(t('status_mark_read'))}</button>
        <button class="ruler-btn ${s.is_favorite ? 'active-fav' : ''}" id="qa-fav" title="${esc(t('fav_title'))}">${s.is_favorite ? ICONS.starFilled(16) : ICONS.starOutline(16)}</button>
      </div>

      <button class="btn-cyan" id="qa-read" style="margin-bottom:8px">${esc(nextLabel)}</button>
      <button class="btn-secondary" id="qa-hide" style="width:100%;margin-bottom:8px">${esc(s.is_hidden ? t('show_btn_long') : t('hide_btn_long'))}</button>

      <div style="display:flex;gap:8px">
        <button class="btn-secondary" id="qa-meta" style="flex:1">${esc(t('btn_meta_rescan'))}</button>
        <button class="btn-secondary" id="qa-close" style="width:44px">✕</button>
      </div>
    `, (dlg) => {
      dlg.querySelector('#qa-close').onclick = closeModal;
      dlg.querySelector('#qa-read').onclick = () => {
        closeModal();
        if (s.next_chapter_id) {
          window.location.hash = `#/read/${encodeURIComponent(s.next_chapter_id)}`;
        } else {
          window.location.hash = `#/series/${encodeURIComponent(s.id)}`;
        }
      };

      const applyPatch = async (payload, toastMsg, vibrateComplete = false) => {
        try {
          const res = await api.patchSeries(s.id, payload);
          if (vibrateComplete) haptics.seriesCompleted();
          showToast(toastMsg);
          enqueueAchievements(res.newly_unlocked, state.settings);
          closeModal();
          await fetchAndRender(true);
        } catch (err) {
          showToast(err.message);
        }
      };

      dlg.querySelector('#qa-plan').onclick = () => applyPatch({ reading_state: 'plan' }, t('moved_plan'));
      dlg.querySelector('#qa-reading').onclick = () => applyPatch({ reading_state: 'reading' }, t('marked_reading'));
      dlg.querySelector('#qa-completed').onclick = () => {
        if (isCompleted) {
          applyPatch({ action: 'unmark_all_read' }, t('unmarked_all_read'));
        } else {
          applyPatch({ action: 'mark_all_read' }, t('marked_all_read'), true);
        }
      };
      dlg.querySelector('#qa-fav').onclick = () => applyPatch({ is_favorite: !s.is_favorite }, !s.is_favorite ? t('fav_add') : t('fav_remove'));
      dlg.querySelector('#qa-hide').onclick = () => applyPatch({ is_hidden: !s.is_hidden }, !s.is_hidden ? t('toast_hidden') : t('toast_shown'));

      dlg.querySelector('#qa-meta').onclick = async () => {
        const btn = dlg.querySelector('#qa-meta');
        btn.textContent = t('searching_apis');
        btn.disabled = true;
        try {
          const res = await api.fetchSeriesMetadata(s.id, { force_refresh: true });
          showToast(res.ok ? t('meta_updated', { src: res.source }) : (res.message || t('meta_not_found')));
          closeModal();
          await fetchAndRender(true);
        } catch (err) {
          showToast(err.message);
          btn.disabled = false;
          btn.textContent = t('btn_meta_rescan');
        }
      };
    });
  }

  const onResize = () => applyTitleMarquees();
  window.addEventListener('resize', onResize);

  if (data) paint();
  fetchAndRender(!!data);

  return () => {
    destroyed = true;
    clearTimeout(scanPollTimer);
    clearInterval(carouselTimer);
    window.removeEventListener('resize', onResize);
  };
}
