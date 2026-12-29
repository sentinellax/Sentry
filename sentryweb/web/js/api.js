// SENTRYweb API Client & Shared UI Utilities
import { t, getEffectiveLang } from './i18n.js';

export const api = {
  getActiveUserId() {
    return localStorage.getItem('sentry_user_id') || 'default';
  },
  setActiveUser(id, pin = '') {
    localStorage.setItem('sentry_user_id', id || 'default');
    if (pin) sessionStorage.setItem(`sentry_user_pin_${id}`, pin);
    else if (id) sessionStorage.removeItem(`sentry_user_pin_${id}`);
  },
  getUserPin(id = api.getActiveUserId()) {
    return sessionStorage.getItem(`sentry_user_pin_${id}`) || '';
  },
  _userHeaders() {
    const uid = api.getActiveUserId();
    const pin = api.getUserPin(uid);
    return pin ? { 'X-Sentry-User': uid, 'X-Sentry-User-Pin': pin } : { 'X-Sentry-User': uid };
  },
  getAvatarUrl(userId = null, bust = '') {
    const uid = userId || api.getActiveUserId();
    return `/api/avatar?user=${encodeURIComponent(uid)}${bust ? `&v=${encodeURIComponent(bust)}` : ''}`;
  },

  async request(url, opts = {}) {
    const userHdrs = api._userHeaders();
    const res = await fetch(url, {
      ...opts,
      headers: opts.body instanceof Blob || opts.body instanceof ArrayBuffer
        ? { ...userHdrs, ...(opts.headers || {}) }
        : { 'Content-Type': 'application/json', ...userHdrs, ...(opts.headers || {}) },
    });
    if (!res.ok) {
      let msg = `Erro HTTP ${res.status}`;
      try {
        const j = await res.json();
        if (j.error) msg = j.error;
      } catch {}
      throw new Error(msg);
    }
    const ct = res.headers.get('content-type') || '';
    if (ct.includes('application/json')) return res.json();
    return res;
  },

  getLibrary: () => api.request('/api/library'),
  getSeries: (id) => api.request(`/api/series/${encodeURIComponent(id)}`),
  patchSeries: (id, body) => api.request(`/api/series/${encodeURIComponent(id)}`, {
    method: 'PATCH', body: JSON.stringify(body),
  }),
  fetchSeriesMetadata: (id, body = {}) => api.request(`/api/series/${encodeURIComponent(id)}/metadata`, {
    method: 'POST', body: JSON.stringify(body),
  }),
  getChapterManifest: (id) => api.request(`/api/chapters/${encodeURIComponent(id)}/manifest`),
  saveChapterProgress: (id, body) => api.request(`/api/chapters/${encodeURIComponent(id)}/progress`, {
    method: 'POST', body: JSON.stringify(body),
  }),
  uploadChapterCover: (id, blob) => api.request(`/api/chapters/${encodeURIComponent(id)}/cover`, {
    method: 'POST', body: blob, headers: { 'Content-Type': 'image/jpeg' },
  }),
  getHistory: () => api.request('/api/history'),
  getStats: () => api.request('/api/stats'),
  ackAchievements: (ids) => api.request('/api/achievements/ack', {
    method: 'POST', body: JSON.stringify({ ids }),
  }),
  getSettings: () => api.request('/api/settings'),
  patchSettings: (patch) => api.request('/api/settings', {
    method: 'PATCH', body: JSON.stringify(patch),
  }),
  getRoots: () => api.request('/api/roots'),
  addRoot: (path) => api.request('/api/roots', { method: 'POST', headers: api._mgrHeaders(), body: JSON.stringify({ path }) }),
  deleteRoot: (id) => api.request(`/api/roots/${encodeURIComponent(id)}`, { method: 'DELETE', headers: api._mgrHeaders() }),
  startScan: () => api.request('/api/scan', { method: 'POST' }),
  getScanStatus: () => api.request('/api/scan/status'),
  clearCovers: () => api.request('/api/maintenance/clear-covers', { method: 'POST', headers: api._mgrHeaders() }),
  resetData: () => api.request('/api/maintenance/reset', { method: 'POST', headers: api._mgrHeaders(), body: JSON.stringify({ confirm: true }) }),
  getSystemInfo: () => api.request('/api/system/info'),
  importBackup: (jsonText) => api.request('/api/backup', { method: 'POST', headers: api._mgrHeaders(), body: jsonText }),
  uploadAvatar: (blob) => api.request('/api/avatar', {
    method: 'POST', body: blob, headers: { 'Content-Type': 'image/jpeg' },
  }),

  // SENTRYmanager endpoints (send X-Sentry-Pin when set in sessionStorage)
  _mgrHeaders() {
    const pin = sessionStorage.getItem('sentry_mgr_pin') || '';
    return pin ? { 'X-Sentry-Pin': pin } : {};
  },
  managerOverview: () => api.request('/api/manager/overview', { headers: api._mgrHeaders() }),
  managerLogs: (level = 'all') => api.request(`/api/manager/logs?level=${encodeURIComponent(level)}`, { headers: api._mgrHeaders() }),
  managerClearLogs: () => api.request('/api/manager/logs/clear', { method: 'POST', headers: api._mgrHeaders() }),
  managerClearCBR: () => api.request('/api/manager/clear-cbr', { method: 'POST', headers: api._mgrHeaders() }),
  managerOptimizeDB: () => api.request('/api/manager/optimize-db', { method: 'POST', headers: api._mgrHeaders() }),
  managerRestart: () => api.request('/api/manager/restart', { method: 'POST', headers: api._mgrHeaders() }),
  managerBrowse: (path = '') => api.request(`/api/manager/browse?path=${encodeURIComponent(path)}`, { headers: api._mgrHeaders() }),
  managerSetPin: (enabled, pin = '') => api.request('/api/manager/pin', {
    method: 'POST', headers: api._mgrHeaders(), body: JSON.stringify({ enabled, pin }),
  }),
  managerVerifyPin: (pin) => api.request('/api/manager/pin/verify', {
    method: 'POST', body: JSON.stringify({ pin }),
  }),
  managerSetProtection: (enabled) => api.request('/api/manager/protection', {
    method: 'POST', headers: api._mgrHeaders(), body: JSON.stringify({ enabled }),
  }),

  // Multi-user profiles
  getUsers: () => api.request('/api/users'),
  createUser: (name, pin = '') => api.request('/api/users', {
    method: 'POST', headers: api._mgrHeaders(), body: JSON.stringify({ name, pin }),
  }),
  patchUser: (id, body) => api.request(`/api/users/${encodeURIComponent(id)}`, {
    method: 'PATCH', headers: api._mgrHeaders(), body: JSON.stringify(body),
  }),
  deleteUser: (id) => api.request(`/api/users/${encodeURIComponent(id)}`, {
    method: 'DELETE', headers: api._mgrHeaders(),
  }),
  verifyUserPin: (user_id, pin) => api.request('/api/users/verify', {
    method: 'POST', body: JSON.stringify({ user_id, pin }),
  }),
};

export function esc(str) {
  return String(str ?? '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;')
    .replace(/'/g, '&#39;');
}

export function formatDuration(totalSec) {
  const sec = Math.max(0, Math.floor(totalSec || 0));
  const h = Math.floor(sec / 3600);
  const m = Math.floor((sec % 3600) / 60);
  if (h > 0) return `${h}h ${m}m`;
  if (m > 0) return `${m}m`;
  return sec > 0 ? `${sec}s` : '0m';
}

export function formatRelativeTime(ms) {
  if (!ms) return '';
  const diffSec = Math.max(0, Math.floor((Date.now() - ms) / 1000));
  if (diffSec < 60) return t('just_now');
  const min = Math.floor(diffSec / 60);
  if (min < 60) return t('mins_ago', { n: min });
  const h = Math.floor(min / 60);
  if (h < 24) return t('hours_ago', { n: h });
  const d = Math.floor(h / 24);
  if (d === 1) return t('yesterday');
  if (d < 7) return t('days_ago', { n: d });
  return new Date(ms).toLocaleDateString(getEffectiveLang(), { day: '2-digit', month: 'short' });
}

export function coverHTML(hash, title = '', format = '') {
  if (hash) {
    return `<img src="/api/covers/${encodeURIComponent(hash)}" alt="${esc(title)}" loading="lazy" decoding="async" />`;
  }
  const icons = { PDF: '📄', EPUB: '📘', MOBI: '📙', CBR: '📚', CBZ: '📖', IMG: '🖼️' };
  const ic = icons[format] || '📖';
  return `<div class="cover-placeholder"><div class="ph-icon">${ic}</div><div class="ph-title">${esc(title)}</div></div>`;
}

export function showToast(msg, duration = 2600) {
  const host = document.getElementById('toast-container');
  if (!host) return;
  const el = document.createElement('div');
  el.className = 'toast';
  el.textContent = msg;
  host.appendChild(el);
  setTimeout(() => {
    el.style.opacity = '0';
    el.style.transition = 'opacity 0.2s';
    setTimeout(() => el.remove(), 220);
  }, duration);
}

export function openModal(html, onMount) {
  const root = document.getElementById('modal-root');
  root.innerHTML = `<div class="sentry-dialog">${html}</div>`;
  root.classList.remove('hidden');

  const onBackdrop = (e) => {
    if (e.target === root) closeModal();
  };
  root.onclick = onBackdrop;

  if (onMount) onMount(root.firstElementChild);
}

export function closeModal() {
  const root = document.getElementById('modal-root');
  if (!root) return;
  root.classList.add('hidden');
  root.innerHTML = '';
  root.onclick = null;
}

export function avatarImgHTML(cacheBust = '') {
  const q = cacheBust ? `?v=${cacheBust}` : '';
  return `<img src="/api/avatar${q}" alt="Avatar" onerror="this.style.display='none';this.parentElement.dataset.fallback='1'" />`;
}

export async function generateAndUploadChapterCover(chapterId) {
  if (!chapterId) return null;
  const img = await new Promise((resolve, reject) => {
    const el = new Image();
    el.onload = () => resolve(el);
    el.onerror = reject;
    el.src = `/api/chapters/${encodeURIComponent(chapterId)}/page/0`;
  });
  const w = img.naturalWidth;
  const h = img.naturalHeight;
  if (!w || !h) return null;

  const targetW = 300;
  const targetH = 450;
  const targetAspect = targetW / targetH;
  const srcAspect = w / h;

  let sx = 0, sy = 0, sw = w, sh = h;
  if (srcAspect > targetAspect) {
    sw = Math.floor(h * targetAspect);
    sx = Math.floor((w - sw) / 2);
  } else if (srcAspect < targetAspect) {
    sh = Math.floor(w / targetAspect);
    sy = 0; // Tall webtoon strip: crop from top
  }

  const canvas = document.createElement('canvas');
  canvas.width = targetW;
  canvas.height = targetH;
  const ctx = canvas.getContext('2d', { alpha: false });
  ctx.fillStyle = '#000000';
  ctx.fillRect(0, 0, targetW, targetH);
  ctx.drawImage(img, sx, sy, sw, sh, 0, 0, targetW, targetH);

  const blob = await new Promise((resolve) => canvas.toBlob(resolve, 'image/jpeg', 0.82));
  if (!blob) return null;
  return api.uploadChapterCover(chapterId, blob);
}
