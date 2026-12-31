// Leitor Imersivo (#/read/:chapterId) — Adaptativo para PC (Monitor Horizontal & Vertical) + Mobile
// CBZ, CBR, IMG, PDF (pdf.js) & EPUB (HTML/CSS) | Ícones 1:1 do SENTRYdroid

import { api, esc, showToast, openModal, closeModal, generateAndUploadChapterCover } from './api.js';
import { ICONS } from './icons.js';
import { haptics } from './haptics.js';
import { enqueueAchievements } from './steam-popup.js';
import { PdfReaderController, cropCanvasMargins } from './reader-pdf.js';
import { EpubReaderController, getEpubPrefs } from './reader-epub.js';
import { t } from './i18n.js';

const MODE_STORAGE_KEY = 'sentry_reader_mode';
const LAYOUT_STORAGE_KEY = 'sentry_reader_layout';       // 'auto' | 'single' | 'double'
const FIT_STORAGE_KEY = 'sentry_reader_fit';             // 'contain' | 'width'
const COVER_SOLO_KEY = 'sentry_reader_isolate_cover';    // 'true' | 'false'
const WEBTOON_W_KEY = 'sentry_reader_webtoon_w';         // px for horizontal monitor

function detectOrientation() {
  const w = window.innerWidth;
  const h = window.innerHeight;
  const ratio = w / Math.max(1, h);
  return {
    w,
    h,
    isHorizontal: ratio >= 1.15,
    isDesktopWide: w >= 900 && ratio >= 1.15,
  };
}

export async function renderReader(root, chapterId, state) {
  let manifest = null;
  let currentPage = 0; // 0-based index of first visible page
  let visibleCount = 1; // 1 or 2 when showing a double-page spread
  let totalPages = 0;

  let readMode = localStorage.getItem(MODE_STORAGE_KEY) || 'ltr';        // 'ltr' | 'rtl' | 'webtoon'
  let layoutPref = localStorage.getItem(LAYOUT_STORAGE_KEY) || 'auto';   // 'auto' | 'single' | 'double'
  let fitMode = localStorage.getItem(FIT_STORAGE_KEY) || 'contain';      // 'contain' | 'width'
  let isolateCover = localStorage.getItem(COVER_SOLO_KEY) !== 'false';
  let webtoonMaxW = Number(localStorage.getItem(WEBTOON_W_KEY) || 860);

  let autoCrop = false;
  let hudVisible = true;
  let hudTimer = null;
  let activePanel = null; // 'mode' | 'dimmer' | 'epub' | null
  let drawerOpen = false;
  let destroyed = false;
  let lastOrient = detectOrientation();

  // Zoom / Pan state
  let scale = 1;
  let panX = 0;
  let panY = 0;
  let lastTapTime = 0;
  let lastWheelTurnTs = 0;
  let isAdvancingChapter = false;
  let chapterPromptLockTs = 0;
  const isModalOpen = () => {
    const m = document.getElementById('modal-root');
    return m && !m.classList.contains('hidden');
  };

  // Controllers
  let pdfCtrl = null;
  let epubCtrl = null;
  let webtoonObserver = null;
  let wakeLock = null;

  // Accurate activity-aware reading time tracker
  let lastActivityTs = Date.now();
  let accumulatedSec = 0;
  let accumulatedPages = 0;
  let tickTimer = null;
  let heartbeatTimer = null;
  let chapterFinishedPrompted = false;
  let renderSeq = 0;

  // Cache natural aspect ratios of loaded images so wide splash spreads never get paired!
  const imageAspects = new Map();

  const markActivity = () => { lastActivityTs = Date.now(); };

  root.innerHTML = `<div class="reader-shell"><div class="empty-state" style="margin:auto"><div class="empty-icon">📖</div><p>Carregando capítulo...</p></div></div>`;

  try {
    manifest = await api.getChapterManifest(chapterId);
  } catch (err) {
    root.innerHTML = `<div class="empty-state"><div class="empty-icon">⚠️</div><h3>Não foi possível abrir o capítulo</h3><p>${esc(err.message)}</p><button class="btn-secondary" onclick="window.history.back()">← Voltar</button></div>`;
    return () => {};
  }
  if (destroyed) return () => {};

  const isPDF = manifest.format === 'PDF';
  const isEPUB = manifest.format === 'EPUB' || manifest.format === 'MOBI';
  const isImageBased = !isPDF && !isEPUB;

  if (isPDF) {
    pdfCtrl = new PdfReaderController(manifest.id, manifest.raw_url, manifest.has_cover);
    try {
      totalPages = await pdfCtrl.load();
      if (manifest.page_count !== totalPages) {
        api.saveChapterProgress(manifest.id, { page_count: totalPages }).catch(() => {});
      }
    } catch (err) {
      root.innerHTML = `<div class="empty-state"><div class="empty-icon">📄</div><h3>Erro ao carregar PDF</h3><p>${esc(err.message)}</p><button class="btn-secondary" onclick="window.history.back()">← Voltar</button></div>`;
      return () => {};
    }
  } else {
    totalPages = Math.max(1, manifest.page_count || 1);
  }

  currentPage = manifest.current_page > 0 ? Math.min(manifest.current_page - 1, totalPages - 1) : 0;
  if (manifest.is_completed && currentPage >= totalPages - 1) {
    currentPage = 0;
  }

  function isDoublePageActive() {
    if (isEPUB || readMode === 'webtoon') return false;
    if (layoutPref === 'double') return true;
    if (layoutPref === 'single') return false;
    return detectOrientation().isDesktopWide;
  }

  // Wake Lock API
  async function acquireWakeLock() {
    if (state.settings.keep_screen_on === 'false') return;
    if ('wakeLock' in navigator) {
      try { wakeLock = await navigator.wakeLock.request('screen'); } catch {}
    }
  }
  acquireWakeLock();

  function getDimmerOpacity() {
    if (state.settings.use_system_brightness !== 'false') return 0;
    const pct = Math.min(100, Math.max(20, Number(state.settings.reader_dimmer || 100)));
    return (100 - pct) / 100;
  }

  function applyDimmer() {
    const dim = root.querySelector('#reader-dimmer');
    if (dim) dim.style.opacity = String(getDimmerOpacity());
  }

  // Shell DOM with exact SENTRYdroid vector icons
  root.innerHTML = `
    <div class="reader-shell" id="reader-shell">
      <div class="reader-dimmer" id="reader-dimmer"></div>

      <header class="reader-hud-top">
        <button class="back-btn" id="r-back" aria-label="Voltar">${ICONS.back(20)}</button>
        <div style="flex:1;min-width:0">
          <div style="font-size:13.5px;font-weight:800;white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${esc(manifest.title)}</div>
          <div style="font-size:11px;color:var(--text-secondary);white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${esc(manifest.series_title)}</div>
        </div>
        <span class="orientation-chip" id="r-orient-chip" title="Orientação detectada automaticamente"></span>
        <div id="r-page-indicator" style="font-size:12px;font-weight:800;color:var(--cyan);white-space:nowrap">Pág 1 / ${totalPages}</div>
      </header>

      <div class="reader-viewport" id="reader-viewport"></div>

      <!-- Desktop Hover Side Arrows -->
      <button class="reader-nav-arrow left" id="r-arrow-left" aria-label="Esquerda">‹</button>
      <button class="reader-nav-arrow right" id="r-arrow-right" aria-label="Direita">›</button>

      <footer class="reader-hud-bottom">
        <div class="reader-slider-row">
          <button class="chip-control-btn" id="r-prev-ch" ${manifest.prev_chapter_id ? '' : 'disabled style="opacity:0.35"'} title="${esc(t('reader_prev_ch'))}">⏮</button>
          <input type="range" class="reader-range" id="r-slider" min="1" max="${totalPages}" value="${currentPage + 1}" />
          <button class="chip-control-btn" id="r-next-ch" ${manifest.next_chapter_id ? '' : 'disabled style="opacity:0.35"'} title="${esc(t('reader_next_ch'))}">⏭</button>
        </div>

        <div class="reader-tools-row">
          <button class="hud-tool-btn" id="t-toc" title="${esc(t('reader_toc'))}">${ICONS.toc(19)}<span class="lbl">${esc(t('reader_section'))}</span></button>
          ${isImageBased ? `<button class="hud-tool-btn" id="t-thumbs" title="${esc(t('reader_thumbs_title', { n: totalPages }))}">${ICONS.pages(19)}<span class="lbl">${esc(t('stat_pages'))}</span></button>` : ''}
          ${isEPUB
            ? `<button class="hud-tool-btn" id="t-epub-style" title="${esc(t('reader_epub_title'))}">${ICONS.font(19)}<span class="lbl">EPUB</span></button>`
            : `<button class="hud-tool-btn" id="t-mode" title="${esc(t('reader_mode_title'))}">${ICONS.spread(19)}<span class="lbl" id="t-mode-lbl">Auto</span></button>`
          }
          ${!isEPUB ? `<button class="hud-tool-btn" id="t-crop" title="Auto-Crop (C)">${ICONS.crop(19)}<span class="lbl">Crop</span></button>` : ''}
          <button class="hud-tool-btn" id="t-dimmer" title="${esc(t('reader_dimmer_title'))}">${ICONS.sun(19)}<span class="lbl">Dimmer</span></button>
          <button class="hud-tool-btn" id="t-fs" title="Fullscreen (F)">${ICONS.fullscreen(19)}<span class="lbl">Full</span></button>
          <button class="hud-tool-btn ${manifest.is_completed ? 'done' : ''}" id="t-read" title="${esc(t('mark_read'))}">${ICONS.check(19)}<span class="lbl">${esc(t('status_mark_read'))}</span></button>
        </div>
      </footer>

      <div id="reader-panel-host"></div>
      <div id="reader-drawer-host"></div>
    </div>
  `;

  const shell = root.querySelector('#reader-shell');
  const viewport = root.querySelector('#reader-viewport');
  const slider = root.querySelector('#r-slider');
  const pageInd = root.querySelector('#r-page-indicator');
  const orientChip = root.querySelector('#r-orient-chip');
  const panelHost = root.querySelector('#reader-panel-host');
  const drawerHost = root.querySelector('#reader-drawer-host');

  applyDimmer();

  function showHud(autoHide = true) {
    hudVisible = true;
    shell.classList.remove('hud-hidden');
    clearTimeout(hudTimer);
    if (autoHide && !activePanel && !drawerOpen) {
      hudTimer = setTimeout(() => {
        if (!activePanel && !drawerOpen) hideHud();
      }, 3500);
    }
  }
  function hideHud() {
    hudVisible = false;
    activePanel = null;
    panelHost.innerHTML = '';
    shell.classList.add('hud-hidden');
    clearTimeout(hudTimer);
  }
  function toggleHud() {
    if (hudVisible) hideHud();
    else showHud(true);
  }

  function syncPageUI() {
    const orient = detectOrientation();
    const doubleOn = isDoublePageActive();
    if (orientChip) {
      if (isEPUB) {
        orientChip.textContent = orient.isHorizontal ? '🖥️ Horizontal' : '📱 Vertical';
      } else {
        const dirLbl = orient.isHorizontal ? '🖥️ Horiz' : '📱 Vert';
        const spreadLbl = readMode === 'webtoon' ? 'Webtoon' : (doubleOn ? '2 Págs' : '1 Pág');
        orientChip.textContent = `${dirLbl} • ${spreadLbl}`;
      }
    }

    const labelPrefix = isEPUB ? 'Seção' : (visibleCount === 2 ? 'Págs' : 'Pág');
    const pageText = visibleCount === 2
      ? `${labelPrefix} ${currentPage + 1}–${currentPage + 2} / ${totalPages}`
      : `${labelPrefix} ${currentPage + 1} / ${totalPages}`;
    pageInd.textContent = pageText;
    slider.value = String(currentPage + 1);

    const modeLbl = root.querySelector('#t-mode-lbl');
    if (modeLbl) {
      if (readMode === 'webtoon') modeLbl.textContent = 'Webtoon';
      else if (doubleOn) modeLbl.textContent = readMode === 'rtl' ? '2P RTL' : '2P LTR';
      else modeLbl.textContent = readMode === 'rtl' ? 'Mangá' : 'LTR';
    }
    root.querySelector('#t-crop')?.classList.toggle('active', autoCrop);
    root.querySelector('#t-read')?.classList.toggle('done', !!manifest.is_completed);
    root.querySelector('#t-fs')?.classList.toggle('active', !!document.fullscreenElement);

    const showArrows = !isEPUB && readMode !== 'webtoon';
    root.querySelector('#r-arrow-left')?.classList.toggle('hidden', !showArrows);
    root.querySelector('#r-arrow-right')?.classList.toggle('hidden', !showArrows);
  }

  function pageURL(idx) {
    return `/api/chapters/${encodeURIComponent(manifest.id)}/page/${idx}`;
  }

  const preloaded = new Set();
  function preloadAhead(idx) {
    if (!isImageBased) return;
    for (let i = 1; i <= 4; i++) {
      const n = idx + i;
      if (n < totalPages && !preloaded.has(n)) {
        preloaded.add(n);
        const im = new Image();
        im.onload = () => {
          if (im.naturalWidth && im.naturalHeight) {
            imageAspects.set(n, im.naturalWidth / im.naturalHeight);
          }
        };
        im.src = pageURL(n);
      }
    }
  }

  function resetZoom() {
    scale = 1;
    panX = 0;
    panY = 0;
    applyStageTransform();
  }
  function applyStageTransform() {
    const stage = viewport.querySelector('.reader-stage');
    if (stage) {
      stage.style.transform = `translate3d(${panX}px, ${panY}px, 0) scale(${scale})`;
    }
  }

  function applyResponsiveCSSVars() {
    const orient = detectOrientation();
    // Vertical monitor / mobile: use full width for webtoon & fit-width!
    // Horizontal monitor: center comfortably at user's webtoonMaxW (or full width for double-page spread)
    const wtWidth = orient.isHorizontal ? `${webtoonMaxW}px` : '100%';
    viewport.style.setProperty('--webtoon-max-w', wtWidth);
    const fitMaxW = (!orient.isHorizontal || isDoublePageActive()) ? '100%' : `${Math.max(webtoonMaxW, 980)}px`;
    viewport.style.setProperty('--reader-fit-max-w', fitMaxW);
  }

  async function renderViewport() {
    if (isImageBased && !manifest.cover_hash) {
      manifest.cover_hash = 'pending';
      generateAndUploadChapterCover(manifest.id).then((res) => {
        if (res?.cover_hash) manifest.cover_hash = res.cover_hash;
      }).catch(() => {});
    }
    if (webtoonObserver) {
      webtoonObserver.disconnect();
      webtoonObserver = null;
    }
    applyResponsiveCSSVars();
    viewport.classList.toggle('webtoon-mode', !isEPUB && readMode === 'webtoon');
    viewport.classList.toggle('fit-width', !isEPUB && readMode !== 'webtoon' && fitMode === 'width');
    resetZoom();

    if (isEPUB) {
      visibleCount = 1;
      viewport.innerHTML = `<div class="epub-viewport"><iframe class="epub-iframe" id="epub-iframe" sandbox="allow-same-origin"></iframe></div>`;
      const iframe = viewport.querySelector('#epub-iframe');
      epubCtrl = new EpubReaderController(
        iframe,
        manifest.epub_base_url,
        manifest.epub?.spine || [],
        () => toggleHud(),
        (dir) => stepPage(dir),
      );
      epubCtrl.loadSection(currentPage);
      syncPageUI();
      return;
    }

    if (readMode === 'webtoon' && isImageBased) {
      visibleCount = 1;
      renderWebtoon();
      syncPageUI();
      return;
    }

    viewport.innerHTML = `<div class="reader-stage" id="reader-stage"></div>`;
    await renderPaginatedPage();
    syncPageUI();
  }

  function loadImageEl(idx) {
    return new Promise((resolve, reject) => {
      const im = new Image();
      im.crossOrigin = 'anonymous';
      im.decoding = 'async';
      im.onload = () => {
        if (im.naturalWidth && im.naturalHeight) {
          imageAspects.set(idx, im.naturalWidth / im.naturalHeight);
        }
        resolve(im);
      };
      im.onerror = reject;
      im.src = pageURL(idx);
    });
  }

  function buildPageNode(im, idx) {
    if (autoCrop) {
      const c = document.createElement('canvas');
      c.className = 'reader-page-canvas';
      c.width = im.naturalWidth;
      c.height = im.naturalHeight;
      c.getContext('2d').drawImage(im, 0, 0);
      cropCanvasMargins(c);
      return c;
    }
    im.className = 'reader-page-img';
    im.alt = `Página ${idx + 1}`;
    return im;
  }

  async function renderPaginatedPage() {
    const seq = ++renderSeq;
    const stage = viewport.querySelector('#reader-stage');
    if (!stage) return;
    resetZoom();
    viewport.scrollTop = 0;

    const wantDouble = isDoublePageActive() && (currentPage + 1 < totalPages) && !(isolateCover && currentPage === 0);

    if (isPDF) {
      if (wantDouble) {
        visibleCount = 2;
        const spread = document.createElement('div');
        spread.className = 'reader-spread';
        const c1 = document.createElement('canvas');
        const c2 = document.createElement('canvas');
        c1.className = 'reader-page-canvas';
        c2.className = 'reader-page-canvas';
        if (readMode === 'rtl') { spread.appendChild(c2); spread.appendChild(c1); }
        else { spread.appendChild(c1); spread.appendChild(c2); }
        stage.innerHTML = '';
        stage.appendChild(spread);

        const halfW = Math.floor(viewport.clientWidth / 2) - 10;
        const h = fitMode === 'width' ? 2400 : viewport.clientHeight;
        await pdfCtrl.renderPageToCanvas(currentPage, c1, halfW, h, autoCrop);
        if (seq !== renderSeq || destroyed) return;
        await pdfCtrl.renderPageToCanvas(currentPage + 1, c2, halfW, h, autoCrop);
      } else {
        visibleCount = 1;
        const canvas = document.createElement('canvas');
        canvas.className = 'reader-page-canvas';
        stage.innerHTML = '';
        stage.appendChild(canvas);
        const targetW = viewport.clientWidth;
        const targetH = fitMode === 'width' ? 3200 : viewport.clientHeight;
        await pdfCtrl.renderPageToCanvas(currentPage, canvas, targetW, targetH, autoCrop);
      }
      syncPageUI();
      return;
    }

    // Image-based (CBZ / CBR / IMG)
    try {
      const img1 = await loadImageEl(currentPage);
      if (seq !== renderSeq || destroyed) return;

      const aspect1 = imageAspects.get(currentPage) || 0.7;
      // Wide splash spread (landscape image) is always displayed solo in full glory!
      let useDouble = wantDouble && aspect1 < 1.15;

      if (useDouble) {
        const img2 = await loadImageEl(currentPage + 1);
        if (seq !== renderSeq || destroyed) return;
        const aspect2 = imageAspects.get(currentPage + 1) || 0.7;
        if (aspect2 >= 1.15) {
          useDouble = false;
        } else {
          visibleCount = 2;
          const spread = document.createElement('div');
          spread.className = 'reader-spread';
          const n1 = buildPageNode(img1, currentPage);
          const n2 = buildPageNode(img2, currentPage + 1);
          if (readMode === 'rtl') {
            spread.appendChild(n2);
            spread.appendChild(n1);
          } else {
            spread.appendChild(n1);
            spread.appendChild(n2);
          }
          stage.innerHTML = '';
          stage.appendChild(spread);
        }
      }

      if (!useDouble) {
        visibleCount = 1;
        const n1 = buildPageNode(img1, currentPage);
        stage.innerHTML = '';
        stage.appendChild(n1);
      }
      syncPageUI();
      preloadAhead(currentPage + visibleCount - 1);
    } catch {
      if (seq !== renderSeq || destroyed) return;
      visibleCount = 1;
      stage.innerHTML = `<div class="empty-state"><p>Erro ao carregar página ${currentPage + 1}</p></div>`;
    }
  }

  // Virtualized Webtoon Mode
  function renderWebtoon() {
    const list = document.createElement('div');
    list.className = 'webtoon-list';
    for (let i = 0; i < totalPages; i++) {
      const slot = document.createElement('div');
      slot.className = 'webtoon-slot';
      slot.dataset.idx = String(i);
      slot.innerHTML = `<span style="color:var(--text-muted);font-size:12px">Página ${i + 1}</span>`;
      list.appendChild(slot);
    }
    viewport.innerHTML = '';
    viewport.appendChild(list);

    const loadSlot = (slot, idx) => {
      if (slot.dataset.loaded === '1') return;
      slot.dataset.loaded = '1';
      if (autoCrop) {
        const im = new Image();
        im.onload = () => {
          const c = document.createElement('canvas');
          c.width = im.naturalWidth;
          c.height = im.naturalHeight;
          c.getContext('2d').drawImage(im, 0, 0);
          cropCanvasMargins(c);
          slot.innerHTML = '';
          slot.appendChild(c);
          slot.style.minHeight = 'auto';
        };
        im.src = pageURL(idx);
      } else {
        const im = document.createElement('img');
        im.src = pageURL(idx);
        im.decoding = 'async';
        im.onload = () => { slot.style.minHeight = 'auto'; };
        slot.innerHTML = '';
        slot.appendChild(im);
      }
    };

    const unloadDistant = (centerIdx) => {
      list.querySelectorAll('.webtoon-slot').forEach((slot) => {
        const idx = Number(slot.dataset.idx);
        if (Math.abs(idx - centerIdx) > 8 && slot.dataset.loaded === '1') {
          const h = slot.offsetHeight;
          slot.style.minHeight = `${Math.max(300, h)}px`;
          slot.innerHTML = `<span style="color:var(--text-muted);font-size:12px">Página ${idx + 1}</span>`;
          slot.dataset.loaded = '0';
        }
      });
    };

    webtoonObserver = new IntersectionObserver((entries) => {
      for (const entry of entries) {
        const idx = Number(entry.target.dataset.idx);
        if (entry.isIntersecting) {
          loadSlot(entry.target, idx);
          if (idx !== currentPage) {
            accumulatedPages += Math.abs(idx - currentPage);
            currentPage = idx;
            markActivity();
            syncPageUI();
            if (currentPage >= totalPages - 1 && !chapterFinishedPrompted) {
              onChapterReachedEnd(false);
            }
          }
          unloadDistant(idx);
        }
      }
    }, { root: viewport, rootMargin: '800px 0px' });

    list.querySelectorAll('.webtoon-slot').forEach((s) => webtoonObserver.observe(s));

    const targetSlot = list.children[currentPage];
    if (targetSlot) {
      loadSlot(targetSlot, currentPage);
      setTimeout(() => targetSlot.scrollIntoView({ behavior: 'instant' }), 40);
    }
  }

  async function goToPage(idx, countTurn = true) {
    markActivity();
    if (idx < 0) {
      if (currentPage > 0) {
        idx = 0;
      } else if (manifest.prev_chapter_id) {
        await flushProgress();
        window.location.replace(`#/read/${encodeURIComponent(manifest.prev_chapter_id)}`);
        return;
      } else {
        showToast(t('reader_start_ch'));
        return;
      }
    }
    if (idx >= totalPages) {
      await onChapterReachedEnd(true);
      return;
    }

    if (countTurn && idx !== currentPage) {
      accumulatedPages += Math.max(1, Math.min(2, Math.abs(idx - currentPage)));
    }
    currentPage = idx;

    if (isEPUB) {
      epubCtrl?.loadSection(currentPage);
    } else if (readMode === 'webtoon' && isImageBased) {
      const slot = viewport.querySelector(`.webtoon-slot[data-idx="${currentPage}"]`);
      slot?.scrollIntoView({ behavior: 'smooth' });
    } else {
      await renderPaginatedPage();
    }
    syncPageUI();

    if (currentPage + visibleCount >= totalPages && !manifest.is_completed) {
      await persistCompletion(false);
    }
  }

  function stepPage(dir) {
    if (dir > 0) {
      goToPage(currentPage + visibleCount, true);
    } else {
      const backStep = isDoublePageActive() && !(isolateCover && currentPage === 1) ? 2 : 1;
      goToPage(currentPage - backStep, true);
    }
  }

  async function flushProgress(extra = {}) {
    const deltaSec = accumulatedSec;
    const deltaPages = accumulatedPages;
    accumulatedSec = 0;
    accumulatedPages = 0;

    try {
      const res = await api.saveChapterProgress(manifest.id, {
        current_page: Math.min(totalPages, currentPage + visibleCount),
        page_count: totalPages,
        delta_sec: deltaSec,
        delta_pages: deltaPages,
        ...extra,
      });
      state.libraryCache = null;
      if (res.newly_unlocked?.length) {
        enqueueAchievements(res.newly_unlocked, state.settings);
      }
      return res;
    } catch {
      return null;
    }
  }

  function sendBeaconFlush() {
    if (accumulatedSec === 0 && accumulatedPages === 0 && currentPage === 0) return;
    const payload = JSON.stringify({
      current_page: Math.min(totalPages, currentPage + visibleCount),
      page_count: totalPages,
      delta_sec: accumulatedSec,
      delta_pages: accumulatedPages,
    });
    accumulatedSec = 0;
    accumulatedPages = 0;
    if (navigator.sendBeacon) {
      navigator.sendBeacon(
        `/api/chapters/${encodeURIComponent(manifest.id)}/progress`,
        new Blob([payload], { type: 'application/json' }),
      );
    }
  }

  function syncLocalChapterStatus(chId, isCompleted) {
    if (chId === manifest.id) manifest.is_completed = isCompleted;
    const item = (manifest.chapters || []).find((c) => c.id === chId);
    if (item) item.is_completed = isCompleted;
    syncPageUI();
    if (drawerOpen) renderDrawer();
  }

  async function persistCompletion(showPrompt) {
    if (destroyed) return;
    const wasCompleted = manifest.is_completed;
    syncLocalChapterStatus(manifest.id, true);
    const res = await flushProgress({ is_completed: true, current_page: totalPages });
    if (destroyed) return;
    if (!wasCompleted) {
      if (res?.series_completed) haptics.seriesCompleted();
      else haptics.chapterCompleted();
    }
    if (showPrompt) showNextChapterPrompt(res?.series_completed);
  }

  async function tryAutoAdvanceChapter() {
    if (destroyed || isAdvancingChapter) return true;
    const autoAdvance = localStorage.getItem('pref_auto_advance_chapter') !== 'false';
    if (!autoAdvance || !manifest.next_chapter_id) return false;
    isAdvancingChapter = true;
    await persistCompletion(false);
    if (!destroyed) {
      showToast(t('reader_advancing'));
      window.location.replace(`#/read/${encodeURIComponent(manifest.next_chapter_id)}`);
    }
    return true;
  }

  async function onChapterReachedEnd(showPrompt) {
    if (destroyed || isAdvancingChapter) return;
    if (chapterFinishedPrompted && !showPrompt) return;
    chapterFinishedPrompted = true;
    if (showPrompt) {
      if (await tryAutoAdvanceChapter()) return;
      if (isModalOpen() || Date.now() - chapterPromptLockTs < 800) return;
      chapterPromptLockTs = Date.now();
    }
    await persistCompletion(showPrompt);
  }

  function showNextChapterPrompt(seriesCompleted) {
    if (destroyed || isModalOpen()) return;
    const hasNext = !!manifest.next_chapter_id;
    openModal(`
      <div class="dialog-title">
        <span>${esc(seriesCompleted ? t('reader_series_completed') : t('reader_ch_completed'))}</span>
        <button id="dlg-x">✕</button>
      </div>
      <p style="font-size:13px;color:var(--text-secondary);margin:0 0 14px">
        ${esc(t('reader_ch_marked_msg', { title: manifest.title }))}
      </p>
      <div style="display:flex;flex-direction:column;gap:8px">
        ${hasNext ? `<button class="btn-cyan" id="btn-go-next-ch">${esc(t('reader_go_next'))}</button>` : ''}
        <button class="btn-secondary" id="btn-back-series">${esc(t('reader_back_series'))}</button>
      </div>
    `, (dlg) => {
      dlg.querySelector('#dlg-x').onclick = () => {
        chapterPromptLockTs = Date.now();
        closeModal();
      };
      dlg.querySelector('#btn-back-series').onclick = () => {
        closeModal();
        window.location.hash = `#/series/${encodeURIComponent(manifest.series_id)}`;
      };
      dlg.querySelector('#btn-go-next-ch')?.addEventListener('click', () => {
        closeModal();
        window.location.replace(`#/read/${encodeURIComponent(manifest.next_chapter_id)}`);
      });
    });
  }

  function renderDrawer() {
    if (!drawerOpen) {
      drawerHost.innerHTML = '';
      return;
    }
    const chapters = manifest.chapters || [];
    const epubToc = isEPUB ? (manifest.epub?.toc || []) : [];

    drawerHost.innerHTML = `
      <div class="reader-drawer-backdrop" id="drawer-backdrop">
        <aside class="reader-drawer">
          <div class="reader-drawer-head">
            <span style="display:flex;align-items:center;gap:8px">${ICONS.toc(17)} ${esc(isEPUB && epubToc.length ? t('reader_toc') : t('reader_chapters', { n: chapters.length }))}</span>
            <button id="drawer-close" style="font-size:18px;color:var(--text-secondary)">✕</button>
          </div>
          <div class="reader-drawer-list">
            ${isEPUB && epubToc.length ? `
              <div style="font-size:10.5px;font-weight:800;color:var(--cyan);padding:6px 4px;text-transform:uppercase">Índice do Livro</div>
              ${epubToc.map((t) => `<button class="drawer-ch-item" data-epub-href="${esc(t.href)}"><span>${esc(t.title)}</span></button>`).join('')}
              <div style="font-size:10.5px;font-weight:800;color:var(--text-secondary);padding:10px 4px 4px;text-transform:uppercase">Arquivos da Obra</div>
            ` : ''}
            ${chapters.map((c) => `
              <button class="drawer-ch-item ${c.id === manifest.id ? 'current' : ''}" data-open-ch="${esc(c.id)}">
                <span style="overflow:hidden;text-overflow:ellipsis;white-space:nowrap">${esc(c.title)}</span>
                ${c.is_completed ? `<span class="badge-read" style="flex-shrink:0">✓ LIDO</span>` : ''}
              </button>
            `).join('')}
          </div>
        </aside>
      </div>
    `;

    drawerHost.querySelector('#drawer-backdrop').onclick = (e) => {
      if (e.target.id === 'drawer-backdrop') { drawerOpen = false; renderDrawer(); }
    };
    drawerHost.querySelector('#drawer-close').onclick = () => { drawerOpen = false; renderDrawer(); };

    drawerHost.querySelectorAll('[data-open-ch]').forEach((b) => {
      b.onclick = async () => {
        const target = b.dataset.openCh;
        drawerOpen = false;
        renderDrawer();
        if (target !== manifest.id) {
          await flushProgress();
          window.location.replace(`#/read/${encodeURIComponent(target)}`);
        }
      };
    });

    drawerHost.querySelectorAll('[data-epub-href]').forEach((b) => {
      b.onclick = () => {
        const href = b.dataset.epubHref;
        const idx = (manifest.epub?.spine || []).findIndex((s) => s.href === href);
        if (idx >= 0) goToPage(idx, false);
        drawerOpen = false;
        renderDrawer();
      };
    });
  }

  // Enhanced Floating Panels (including Horizontal/Vertical Monitor Layout & Fit Controls!)
  function renderFloatingPanel() {
    if (!activePanel) {
      panelHost.innerHTML = '';
      return;
    }

    if (activePanel === 'mode') {
      const orient = detectOrientation();
      panelHost.innerHTML = `
        <div class="reader-floating-panel">
          <div style="font-weight:800;margin-bottom:10px;display:flex;justify-content:space-between;align-items:center">
            <span>📐 Modo &amp; Layout de Tela</span>
            <span class="orientation-chip">${orient.isHorizontal ? '🖥️ Horizontal' : '📱 Vertical'}</span>
          </div>

          <div style="font-size:11px;font-weight:700;color:var(--text-secondary);margin-bottom:5px">DIREÇÃO DE LEITURA</div>
          <div style="display:grid;grid-template-columns:repeat(${isImageBased ? 3 : 2},1fr);gap:6px;margin-bottom:10px">
            <button class="ruler-btn ${readMode === 'ltr' ? 'active-reading' : ''}" data-set-mode="ltr">LTR</button>
            <button class="ruler-btn ${readMode === 'rtl' ? 'active-reading' : ''}" data-set-mode="rtl">Mangá RTL</button>
            ${isImageBased ? `<button class="ruler-btn ${readMode === 'webtoon' ? 'active-reading' : ''}" data-set-mode="webtoon">Webtoon</button>` : ''}
          </div>

          ${readMode !== 'webtoon' ? `
            <div style="font-size:11px;font-weight:700;color:var(--text-secondary);margin-bottom:5px">LAYOUT (TECLA D)</div>
            <div style="display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:10px">
              <button class="ruler-btn ${layoutPref === 'auto' ? 'active-reading' : ''}" data-set-layout="auto">✨ Auto</button>
              <button class="ruler-btn ${layoutPref === 'single' ? 'active-reading' : ''}" data-set-layout="single">1 Página</button>
              <button class="ruler-btn ${layoutPref === 'double' ? 'active-reading' : ''}" data-set-layout="double">2 Páginas</button>
            </div>

            <div style="font-size:11px;font-weight:700;color:var(--text-secondary);margin-bottom:5px">AJUSTE NA TELA (TECLA V)</div>
            <div style="display:grid;grid-template-columns:1fr 1fr;gap:6px;margin-bottom:10px">
              <button class="ruler-btn ${fitMode === 'contain' ? 'active-reading' : ''}" data-set-fit="contain">Ajustar à Tela</button>
              <button class="ruler-btn ${fitMode === 'width' ? 'active-reading' : ''}" data-set-fit="width">Ajustar Largura</button>
            </div>

            <label style="display:flex;align-items:center;justify-content:space-between;font-size:12px;color:var(--text-secondary);padding-top:4px;cursor:pointer">
              <span>Isolar capa (Pág 1 sozinha em 2 páginas)</span>
              <input type="checkbox" id="chk-isolate-cover" ${isolateCover ? 'checked' : ''} style="accent-color:var(--cyan)" />
            </label>
          ` : `
            ${orient.isHorizontal ? `
              <div style="font-size:11.5px;color:var(--text-secondary);margin-bottom:4px">Largura do Webtoon no Monitor Horizontal: <strong id="wt-w-lbl">${webtoonMaxW}px</strong></div>
              <input type="range" class="reader-range" id="wt-w-slider" min="560" max="1400" step="20" value="${webtoonMaxW}" style="width:100%" />
            ` : `<div style="font-size:11.5px;color:var(--cyan)">Monitor Vertical detectado: Webtoon em largura total (100%).</div>`}
          `}
        </div>
      `;

      panelHost.querySelectorAll('[data-set-mode]').forEach((b) => {
        b.onclick = () => {
          readMode = b.dataset.setMode;
          localStorage.setItem(MODE_STORAGE_KEY, readMode);
          renderFloatingPanel();
          renderViewport();
        };
      });
      panelHost.querySelectorAll('[data-set-layout]').forEach((b) => {
        b.onclick = () => {
          layoutPref = b.dataset.setLayout;
          localStorage.setItem(LAYOUT_STORAGE_KEY, layoutPref);
          renderFloatingPanel();
          renderViewport();
        };
      });
      panelHost.querySelectorAll('[data-set-fit]').forEach((b) => {
        b.onclick = () => {
          fitMode = b.dataset.setFit;
          localStorage.setItem(FIT_STORAGE_KEY, fitMode);
          renderFloatingPanel();
          renderViewport();
        };
      });
      panelHost.querySelector('#chk-isolate-cover')?.addEventListener('change', (e) => {
        isolateCover = e.target.checked;
        localStorage.setItem(COVER_SOLO_KEY, isolateCover ? 'true' : 'false');
        renderViewport();
      });
      const wtSl = panelHost.querySelector('#wt-w-slider');
      wtSl?.addEventListener('input', () => {
        webtoonMaxW = Number(wtSl.value);
        localStorage.setItem(WEBTOON_W_KEY, String(webtoonMaxW));
        panelHost.querySelector('#wt-w-lbl').textContent = `${webtoonMaxW}px`;
        applyResponsiveCSSVars();
      });
    } else if (activePanel === 'dimmer') {
      const isSystem = state.settings.use_system_brightness !== 'false';
      const val = Number(state.settings.reader_dimmer || 100);
      panelHost.innerHTML = `
        <div class="reader-floating-panel">
          <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:10px">
            <span style="font-weight:800;display:flex;align-items:center;gap:6px">${ICONS.sun(17)} Brilho / Dimmer</span>
            ${isSystem ? `<span style="color:var(--cyan);font-size:12px;font-weight:700">Sistema</span>` : `<span id="dimmer-pct" style="color:var(--cyan);font-size:12px;font-weight:800">${val}%</span>`}
          </div>
          <input type="range" id="dimmer-slider" class="reader-range" style="width:100%;${isSystem ? 'opacity:0.35' : ''}" min="20" max="100" value="${val}" ${isSystem ? 'disabled' : ''} />
          <div style="font-size:11.5px;color:${isSystem ? 'var(--cyan)' : 'var(--text-secondary)'};margin-top:8px;text-align:center">
            ${isSystem ? 'Controlado pelo Sistema (altere em Ajustes)' : 'Escurecimento suave OLED para leitura noturna'}
          </div>
        </div>
      `;
      const sl = panelHost.querySelector('#dimmer-slider');
      sl?.addEventListener('input', () => {
        state.settings.reader_dimmer = sl.value;
        const pctEl = panelHost.querySelector('#dimmer-pct');
        if (pctEl) pctEl.textContent = `${sl.value}%`;
        applyDimmer();
      });
      sl?.addEventListener('change', () => {
        api.patchSettings({ reader_dimmer: sl.value }).catch(() => {});
      });
    } else if (activePanel === 'epub') {
      const p = getEpubPrefs();
      panelHost.innerHTML = `
        <div class="reader-floating-panel">
          <div style="font-weight:800;margin-bottom:10px;display:flex;justify-content:space-between">
            <span style="display:flex;align-items:center;gap:6px">${ICONS.font(17)} Aparência do EPUB</span>
            <button id="fp-close">✕</button>
          </div>
          <div style="display:grid;grid-template-columns:repeat(4,1fr);gap:6px;margin-bottom:10px">
            ${[['oled','OLED'],['dark','Escuro'],['sepia','Sépia'],['light','Claro']].map(([id, lbl]) => `
              <button class="ruler-btn ${p.theme === id ? 'active-reading' : ''}" data-ep-theme="${id}">${lbl}</button>
            `).join('')}
          </div>
          <div style="display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:10px">
            ${[['serif','Serif'],['sans','Sans'],['mono','Mono']].map(([id, lbl]) => `
              <button class="ruler-btn ${p.font === id ? 'active-reading' : ''}" data-ep-font="${id}">${lbl}</button>
            `).join('')}
          </div>
          <div style="font-size:11.5px;color:var(--text-secondary);margin-bottom:4px">Tamanho da fonte: <strong id="ep-sz-lbl">${p.fontSize}px</strong></div>
          <input type="range" class="reader-range" id="ep-sz" min="14" max="28" value="${p.fontSize}" style="width:100%;margin-bottom:8px" />
          <div style="font-size:11.5px;color:var(--text-secondary);margin-bottom:4px">Margens laterais: <strong id="ep-mg-lbl">${p.margin}px</strong></div>
          <input type="range" class="reader-range" id="ep-mg" min="12" max="72" value="${p.margin}" style="width:100%" />
        </div>
      `;
      panelHost.querySelector('#fp-close').onclick = () => { activePanel = null; renderFloatingPanel(); };
      panelHost.querySelectorAll('[data-ep-theme]').forEach((b) => {
        b.onclick = () => { epubCtrl?.updatePrefs({ theme: b.dataset.epTheme }); renderFloatingPanel(); };
      });
      panelHost.querySelectorAll('[data-ep-font]').forEach((b) => {
        b.onclick = () => { epubCtrl?.updatePrefs({ font: b.dataset.epFont }); renderFloatingPanel(); };
      });
      const sz = panelHost.querySelector('#ep-sz');
      sz.oninput = () => {
        panelHost.querySelector('#ep-sz-lbl').textContent = `${sz.value}px`;
        epubCtrl?.updatePrefs({ fontSize: Number(sz.value) });
      };
      const mg = panelHost.querySelector('#ep-mg');
      mg.oninput = () => {
        panelHost.querySelector('#ep-mg-lbl').textContent = `${mg.value}px`;
        epubCtrl?.updatePrefs({ margin: Number(mg.value) });
      };
    }
  }

  function openThumbsModal() {
    openModal(`
      <div class="dialog-title">
        <span style="display:flex;align-items:center;gap:8px">${ICONS.pages(18)} Páginas (${totalPages})</span>
        <button id="dlg-x">✕</button>
      </div>
      <div class="thumbs-grid">
        ${Array.from({ length: totalPages }, (_, i) => `
          <div class="thumb-cell ${i === currentPage ? 'current' : ''}" data-jump="${i}">
            <img src="${pageURL(i)}" loading="lazy" decoding="async" alt="Página ${i + 1}" />
            <span class="thumb-num">${i + 1}</span>
          </div>
        `).join('')}
      </div>
    `, (dlg) => {
      dlg.querySelector('#dlg-x').onclick = closeModal;
      dlg.querySelectorAll('[data-jump]').forEach((el) => {
        el.onclick = () => {
          closeModal();
          goToPage(Number(el.dataset.jump), false);
        };
      });
    });
  }

  // Pointer / Touch gestures
  const pointers = new Map();
  let pinchStartDist = 0;
  let pinchStartScale = 1;
  let dragStart = null;
  let swipeStart = null;
  let movedDuringGesture = false;

  // Webtoon bottom overscroll tracking
  const isAtWebtoonBottom = () => viewport.scrollTop + viewport.clientHeight >= viewport.scrollHeight - 12;
  let webtoonBottomSince = 0;
  let webtoonPullStartY = null;

  viewport.addEventListener('scroll', () => {
    if (readMode !== 'webtoon') return;
    if (isAtWebtoonBottom()) {
      if (!webtoonBottomSince) webtoonBottomSince = Date.now();
    } else {
      webtoonBottomSince = 0;
    }
  }, { passive: true });

  viewport.addEventListener('touchstart', (e) => {
    if (readMode === 'webtoon' && e.touches.length === 1 && isAtWebtoonBottom()) {
      webtoonPullStartY = e.touches[0].clientY;
    } else {
      webtoonPullStartY = null;
    }
  }, { passive: true });

  viewport.addEventListener('touchend', (e) => {
    if (readMode !== 'webtoon' || webtoonPullStartY === null) return;
    const endY = e.changedTouches[0]?.clientY ?? webtoonPullStartY;
    const pullUp = webtoonPullStartY - endY;
    webtoonPullStartY = null;
    if (pullUp > 55 && isAtWebtoonBottom()) {
      tryAutoAdvanceChapter();
    }
  }, { passive: true });

  viewport.addEventListener('pointerdown', (e) => {
    if (isEPUB) return;
    markActivity();
    if (readMode === 'webtoon' || fitMode === 'width') return;
    pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
    movedDuringGesture = false;

    if (pointers.size === 2) {
      swipeStart = null;
      const [a, b] = [...pointers.values()];
      pinchStartDist = Math.hypot(a.x - b.x, a.y - b.y);
      pinchStartScale = scale;
    } else if (pointers.size === 1) {
      dragStart = { x: e.clientX - panX, y: e.clientY - panY, rawX: e.clientX, rawY: e.clientY };
      swipeStart = scale <= 1.05 ? { x: e.clientX, y: e.clientY, ts: Date.now() } : null;
    }
  });

  viewport.addEventListener('pointermove', (e) => {
    if (isEPUB || readMode === 'webtoon' || fitMode === 'width') return;
    if (!pointers.has(e.pointerId)) return;
    pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });

    if (pointers.size === 2 && pinchStartDist > 0) {
      movedDuringGesture = true;
      const [a, b] = [...pointers.values()];
      const dist = Math.hypot(a.x - b.x, a.y - b.y);
      scale = Math.min(4, Math.max(1, pinchStartScale * (dist / pinchStartDist)));
      if (scale === 1) { panX = 0; panY = 0; }
      applyStageTransform();
    } else if (pointers.size === 1 && dragStart && scale > 1) {
      if (Math.hypot(e.clientX - dragStart.rawX, e.clientY - dragStart.rawY) > 6) {
        movedDuringGesture = true;
      }
      panX = e.clientX - dragStart.x;
      panY = e.clientY - dragStart.y;
      applyStageTransform();
    }
  });

  viewport.addEventListener('pointerup', (e) => {
    if (isEPUB || isModalOpen()) return;
    pointers.delete(e.pointerId);
    if (readMode === 'webtoon') {
      toggleHud();
      return;
    }
    if (fitMode === 'width') {
      const w = viewport.clientWidth;
      if (e.clientX < w * 0.22) stepPage(readMode === 'rtl' ? 1 : -1);
      else if (e.clientX > w * 0.78) stepPage(readMode === 'rtl' ? -1 : 1);
      else toggleHud();
      return;
    }
    if (movedDuringGesture || pointers.size > 0) {
      swipeStart = null;
      return;
    }

    if (scale <= 1.05 && swipeStart) {
      const dx = e.clientX - swipeStart.x;
      const dy = e.clientY - swipeStart.y;
      const dt = Date.now() - swipeStart.ts;
      swipeStart = null;
      if (dt < 600 && Math.abs(dx) > 48 && Math.abs(dx) > Math.abs(dy) * 1.35) {
        const forward = readMode === 'rtl' ? dx > 0 : dx < 0;
        stepPage(forward ? 1 : -1);
        return;
      }
    }

    const now = Date.now();
    if (now - lastTapTime < 280) {
      lastTapTime = 0;
      if (scale > 1.1) resetZoom();
      else { scale = 2.0; panX = 0; panY = 0; applyStageTransform(); }
      return;
    }
    lastTapTime = now;

    if (scale > 1.1) {
      toggleHud();
      return;
    }
    const w = viewport.clientWidth;
    const x = e.clientX;
    if (x < w * 0.28) {
      stepPage(readMode === 'rtl' ? 1 : -1);
    } else if (x > w * 0.72) {
      stepPage(readMode === 'rtl' ? -1 : 1);
    } else {
      toggleHud();
    }
  });

  viewport.addEventListener('pointercancel', (e) => pointers.delete(e.pointerId));

  // Mouse wheel: Ctrl+Wheel zoom, or clean page-flip in contain mode (with cooldown)
  viewport.addEventListener('wheel', (e) => {
    if (isEPUB || isModalOpen()) return;
    markActivity();
    if (e.ctrlKey) {
      e.preventDefault();
      scale = Math.min(4, Math.max(1, scale + (e.deltaY < 0 ? 0.2 : -0.2)));
      if (scale === 1) { panX = 0; panY = 0; }
      applyStageTransform();
      return;
    }
    if (readMode === 'webtoon' && !e.ctrlKey && e.deltaY > 25 && isAtWebtoonBottom() && webtoonBottomSince && (Date.now() - webtoonBottomSince >= 350)) {
      tryAutoAdvanceChapter();
      return;
    }
    if (readMode !== 'webtoon' && fitMode === 'contain' && scale <= 1.05) {
      e.preventDefault();
      const now = Date.now();
      if (now - lastWheelTurnTs < 240) return;
      if (Math.abs(e.deltaY) < 12) return;
      lastWheelTurnTs = now;
      stepPage(e.deltaY > 0 ? 1 : -1);
    }
  }, { passive: false });

  // Desktop side arrows
  root.querySelector('#r-arrow-left').onclick = (e) => {
    e.stopPropagation();
    stepPage(readMode === 'rtl' ? 1 : -1);
  };
  root.querySelector('#r-arrow-right').onclick = (e) => {
    e.stopPropagation();
    stepPage(readMode === 'rtl' ? -1 : 1);
  };

  // Auto-adapt when moving window between Horizontal & Vertical monitor (or rotating!)
  let resizeTimer = null;
  const onResize = () => {
    clearTimeout(resizeTimer);
    resizeTimer = setTimeout(() => {
      if (destroyed) return;
      const cur = detectOrientation();
      const changedOrient = cur.isHorizontal !== lastOrient.isHorizontal || cur.isDesktopWide !== lastOrient.isDesktopWide;
      lastOrient = cur;
      applyResponsiveCSSVars();
      if (changedOrient) {
        if (layoutPref === 'auto' && !isEPUB) {
          showToast(cur.isDesktopWide
            ? '🖥️ Monitor Horizontal detectado — 2 páginas lado a lado'
            : (cur.isHorizontal ? '🖥️ Modo Horizontal' : '📱 Monitor Vertical detectado — 1 página inteira'));
        }
        if (readMode !== 'webtoon' && !isEPUB) {
          renderPaginatedPage();
        } else {
          syncPageUI();
        }
      } else if (isPDF) {
        renderPaginatedPage();
      }
    }, 180);
  };
  window.addEventListener('resize', onResize);

  // HUD Button Handlers
  root.querySelector('#r-back').onclick = async () => {
    await flushProgress();
    window.location.hash = `#/series/${encodeURIComponent(manifest.series_id)}`;
  };
  root.querySelector('#r-prev-ch').onclick = async () => {
    if (!manifest.prev_chapter_id) return;
    await flushProgress();
    window.location.replace(`#/read/${encodeURIComponent(manifest.prev_chapter_id)}`);
  };
  root.querySelector('#r-next-ch').onclick = async () => {
    if (!manifest.next_chapter_id) return;
    await flushProgress();
    window.location.replace(`#/read/${encodeURIComponent(manifest.next_chapter_id)}`);
  };

  slider.addEventListener('input', () => {
    markActivity();
    const p = Number(slider.value) - 1;
    pageInd.textContent = `${isEPUB ? 'Seção' : 'Pág'} ${p + 1} / ${totalPages}`;
  });
  slider.addEventListener('change', () => goToPage(Number(slider.value) - 1, false));

  root.querySelector('#t-toc').onclick = () => {
    activePanel = null;
    renderFloatingPanel();
    drawerOpen = !drawerOpen;
    renderDrawer();
    showHud(false);
  };
  root.querySelector('#t-thumbs')?.addEventListener('click', () => {
    activePanel = null;
    renderFloatingPanel();
    openThumbsModal();
  });
  root.querySelector('#t-mode')?.addEventListener('click', () => {
    activePanel = activePanel === 'mode' ? null : 'mode';
    renderFloatingPanel();
    showHud(false);
  });
  root.querySelector('#t-epub-style')?.addEventListener('click', () => {
    activePanel = activePanel === 'epub' ? null : 'epub';
    renderFloatingPanel();
    showHud(false);
  });
  root.querySelector('#t-crop')?.addEventListener('click', () => {
    autoCrop = !autoCrop;
    showToast(autoCrop ? t('reader_crop_on') : t('reader_crop_off'));
    renderViewport();
  });
  root.querySelector('#t-dimmer').onclick = () => {
    activePanel = activePanel === 'dimmer' ? null : 'dimmer';
    renderFloatingPanel();
    showHud(false);
  };
  root.querySelector('#t-fs').onclick = () => {
    if (!document.fullscreenElement) document.documentElement.requestFullscreen?.().catch(() => {});
    else document.exitFullscreen?.().catch(() => {});
  };
  const onFsChange = () => syncPageUI();
  document.addEventListener('fullscreenchange', onFsChange);

  root.querySelector('#t-read').onclick = async () => {
    const next = !manifest.is_completed;
    syncLocalChapterStatus(manifest.id, next);
    const res = await flushProgress({ is_completed: next, current_page: next ? totalPages : currentPage + 1 });
    if (next) {
      if (res?.series_completed) haptics.seriesCompleted();
      else haptics.chapterCompleted();
      showToast(t('reader_marked_read'));
    } else {
      showToast(t('reader_unmarked_read'));
    }
  };

  // Full Desktop Keyboard Shortcuts
  const onKeyDown = (e) => {
    if (e.target.tagName === 'INPUT' || e.target.tagName === 'TEXTAREA') return;
    if (isModalOpen()) {
      if (e.key === 'Escape') {
        chapterPromptLockTs = Date.now();
        closeModal();
      }
      return;
    }
    markActivity();
    switch (e.key) {
      case 'ArrowRight':
        e.preventDefault();
        stepPage(readMode === 'rtl' ? -1 : 1);
        break;
      case 'ArrowLeft':
        e.preventDefault();
        stepPage(readMode === 'rtl' ? 1 : -1);
        break;
      case 'Home':
        e.preventDefault();
        goToPage(0, false);
        break;
      case 'End':
        e.preventDefault();
        goToPage(totalPages - 1, false);
        break;
      case 'ArrowDown':
      case 'PageDown':
        if (readMode === 'webtoon' && isAtWebtoonBottom() && webtoonBottomSince && (Date.now() - webtoonBottomSince >= 250)) {
          e.preventDefault();
          tryAutoAdvanceChapter();
        }
        break;
      case ' ':
        if (readMode === 'webtoon' && isAtWebtoonBottom() && webtoonBottomSince && (Date.now() - webtoonBottomSince >= 250)) {
          e.preventDefault();
          tryAutoAdvanceChapter();
        } else if (readMode !== 'webtoon' && fitMode !== 'width') {
          e.preventDefault();
          stepPage(e.shiftKey ? -1 : 1);
        }
        break;
      case 'f':
      case 'F':
        if (!document.fullscreenElement) document.documentElement.requestFullscreen?.().catch(() => {});
        else document.exitFullscreen?.().catch(() => {});
        break;
      case 'm':
      case 'M':
        if (!isEPUB) {
          readMode = readMode === 'rtl' ? 'ltr' : 'rtl';
          localStorage.setItem(MODE_STORAGE_KEY, readMode);
          showToast(readMode === 'rtl' ? '🇯🇵 Modo Mangá (RTL)' : '📖 Modo Ocidental (LTR)');
          renderViewport();
        }
        break;
      case 'w':
      case 'W':
        if (isImageBased) {
          readMode = readMode === 'webtoon' ? 'ltr' : 'webtoon';
          localStorage.setItem(MODE_STORAGE_KEY, readMode);
          showToast(readMode === 'webtoon' ? '📜 Modo Webtoon Contínuo' : '📖 Modo Paginado');
          renderViewport();
        }
        break;
      case 'd':
      case 'D':
        if (!isEPUB && readMode !== 'webtoon') {
          const order = ['auto', 'double', 'single'];
          layoutPref = order[(order.indexOf(layoutPref) + 1) % order.length];
          localStorage.setItem(LAYOUT_STORAGE_KEY, layoutPref);
          const lbls = { auto: '✨ Layout Automático (Monitor)', double: '📖 Página Dupla (2 Págs)', single: '📄 Página Única (1 Pág)' };
          showToast(lbls[layoutPref]);
          renderViewport();
        }
        break;
      case 'v':
      case 'V':
        if (!isEPUB && readMode !== 'webtoon') {
          fitMode = fitMode === 'contain' ? 'width' : 'contain';
          localStorage.setItem(FIT_STORAGE_KEY, fitMode);
          showToast(fitMode === 'width' ? '↔️ Ajustar à Largura (scroll vertical)' : '🖥️ Ajustar à Tela Inteira');
          renderViewport();
        }
        break;
      case 'c':
      case 'C':
        if (!isEPUB) {
          autoCrop = !autoCrop;
          showToast(autoCrop ? 'Auto-Crop ativado' : 'Auto-Crop desativado');
          renderViewport();
        }
        break;
      case 'Escape':
        if (drawerOpen) { drawerOpen = false; renderDrawer(); }
        else if (activePanel) { activePanel = null; renderFloatingPanel(); }
        else toggleHud();
        break;
    }
  };
  window.addEventListener('keydown', onKeyDown);

  tickTimer = setInterval(() => {
    if (document.visibilityState === 'visible' && Date.now() - lastActivityTs < 120000) {
      accumulatedSec += 1;
    }
  }, 1000);

  heartbeatTimer = setInterval(() => {
    if (accumulatedSec > 0 || accumulatedPages > 0) {
      flushProgress();
    }
  }, 30000);

  const onVisibility = () => {
    if (document.visibilityState === 'hidden') sendBeaconFlush();
    else { markActivity(); acquireWakeLock(); }
  };
  const onPageHide = () => sendBeaconFlush();
  document.addEventListener('visibilitychange', onVisibility);
  window.addEventListener('pagehide', onPageHide);

  await renderViewport();
  showHud(true);

  return () => {
    destroyed = true;
    clearTimeout(hudTimer);
    clearTimeout(resizeTimer);
    clearInterval(tickTimer);
    clearInterval(heartbeatTimer);
    window.removeEventListener('keydown', onKeyDown);
    window.removeEventListener('resize', onResize);
    document.removeEventListener('fullscreenchange', onFsChange);
    document.removeEventListener('visibilitychange', onVisibility);
    window.removeEventListener('pagehide', onPageHide);
    sendBeaconFlush();
    if (webtoonObserver) webtoonObserver.disconnect();
    if (pdfCtrl) pdfCtrl.destroy();
    if (wakeLock) { try { wakeLock.release(); } catch {} }
    if (document.fullscreenElement) { try { document.exitFullscreen(); } catch {} }
  };
}
