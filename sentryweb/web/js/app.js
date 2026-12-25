// SENTRYweb SPA Router & Global State

import { api, closeModal } from './api.js';
import { applyStaticI18n } from './i18n.js';
import { renderShelf } from './shelf.js';
import { renderDetail } from './detail.js';
import { renderReader } from './reader.js';
import { renderHistory } from './history.js';
import { renderStats } from './stats.js';
import { renderSettings } from './settings.js';
import { renderManager } from './manager.js';

export const state = {
  settings: {},
  libraryCache: null,
  avatarBust: Date.now(),
  cleanupCurrentView: null,
};

export async function refreshSettings() {
  try {
    state.settings = await api.getSettings();
    applyContentProtection(state.settings.content_protection !== 'false');
  } catch {}
  return state.settings;
}

// Global Anti-Copy / Anti-Save / Anti-Print Protection (controlled by SENTRYmanager)
let protectionEnabled = false;

export function applyContentProtection(enabled) {
  protectionEnabled = !!enabled;
  document.body.classList.toggle('protect-content', protectionEnabled);
}

document.addEventListener('contextmenu', (e) => {
  if (!protectionEnabled) return;
  // Allow our own app quick-menu on series cards, block browser native context menu everywhere else
  if (!e.target.closest('.series-card') && !e.target.closest('input, textarea')) {
    e.preventDefault();
  }
}, true);

document.addEventListener('dragstart', (e) => {
  if (protectionEnabled && (e.target.tagName === 'IMG' || e.target.tagName === 'CANVAS')) {
    e.preventDefault();
  }
}, true);

document.addEventListener('copy', (e) => {
  if (!protectionEnabled) return;
  if (!e.target.closest('input, textarea')) {
    e.preventDefault();
  }
}, true);

document.addEventListener('cut', (e) => {
  if (!protectionEnabled) return;
  if (!e.target.closest('input, textarea')) {
    e.preventDefault();
  }
}, true);

window.addEventListener('keydown', (e) => {
  if (!protectionEnabled) return;
  const k = e.key.toLowerCase();
  if ((e.ctrlKey || e.metaKey) && (k === 'p' || k === 's' || k === 'u')) {
    e.preventDefault();
    e.stopPropagation();
  }
  if ((e.ctrlKey || e.metaKey) && k === 'c' && !e.target.closest('input, textarea')) {
    e.preventDefault();
    e.stopPropagation();
  }
}, true);

function updateNavActive(hash) {
  const nav = document.getElementById('bottom-nav');
  const root = document.getElementById('app-root');
  const isReader = hash.startsWith('#/read/');

  if (nav) nav.classList.toggle('hidden', isReader);
  if (root) root.classList.toggle('reader-active', isReader);

  document.querySelectorAll('#bottom-nav .nav-item').forEach((btn) => {
    const r = btn.dataset.route;
    const active = (r === '#/' && (hash === '' || hash === '#/' || hash.startsWith('#/series/'))) ||
      (r !== '#/' && hash.startsWith(r));
    btn.classList.toggle('active', active);
  });
}

async function route() {
  closeModal();

  if (typeof state.cleanupCurrentView === 'function') {
    try { state.cleanupCurrentView(); } catch {}
    state.cleanupCurrentView = null;
  }

  const rawHash = window.location.hash || '#/';
  const [pathPart, queryPart] = rawHash.split('?');
  const params = new URLSearchParams(queryPart || '');
  const root = document.getElementById('app-root');

  updateNavActive(pathPart);

  if (!Object.keys(state.settings).length) {
    await refreshSettings();
  }

  if (pathPart === '' || pathPart === '#/' || pathPart === '#') {
    state.cleanupCurrentView = await renderShelf(root, state);
  } else if (pathPart.startsWith('#/series/')) {
    const id = decodeURIComponent(pathPart.slice('#/series/'.length));
    state.cleanupCurrentView = await renderDetail(root, id, state);
  } else if (pathPart.startsWith('#/read/')) {
    const chId = decodeURIComponent(pathPart.slice('#/read/'.length));
    state.cleanupCurrentView = await renderReader(root, chId, state);
  } else if (pathPart.startsWith('#/history')) {
    state.cleanupCurrentView = await renderHistory(root, state);
  } else if (pathPart.startsWith('#/stats')) {
    state.cleanupCurrentView = await renderStats(root, state, params);
  } else if (pathPart.startsWith('#/settings')) {
    state.cleanupCurrentView = await renderSettings(root, state);
  } else if (pathPart.startsWith('#/manager')) {
    state.cleanupCurrentView = await renderManager(root, state);
  } else {
    window.location.hash = '#/';
  }
}

document.querySelectorAll('#bottom-nav .nav-item').forEach((btn) => {
  btn.addEventListener('click', () => {
    window.location.hash = btn.dataset.route;
  });
});

window.addEventListener('hashchange', route);
window.addEventListener('DOMContentLoaded', () => {
  applyStaticI18n();
  if ('serviceWorker' in navigator && (location.protocol === 'https:' || location.hostname === 'localhost' || location.hostname === '127.0.0.1')) {
    navigator.serviceWorker.register('/sw.js').catch(() => {});
  }
  route();
});
