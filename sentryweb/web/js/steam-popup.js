// Steam-Style Achievement Unlock Popup Banner (1:1 with AchievementPopupHelper.kt)

import { api } from './api.js';
import { haptics } from './haptics.js';
import { t, tAch } from './i18n.js';

const queue = [];
let showing = false;
let currentAch = null;
let hideTimer = null;

export function enqueueAchievements(list, globalSettings) {
  if (!Array.isArray(list) || list.length === 0) return;

  const ids = list.map((a) => a.id).filter(Boolean);
  if (ids.length > 0) {
    api.ackAchievements(ids).catch(() => {});
  }

  if (globalSettings && globalSettings.steam_popup_enabled === 'false') {
    return;
  }

  for (const a of list) {
    queue.push(a);
  }
  if (!showing) showNext();
}

function showNext() {
  if (queue.length === 0) {
    showing = false;
    currentAch = null;
    return;
  }
  showing = true;
  currentAch = queue.shift();

  const banner = document.getElementById('steam-banner');
  const iconEl = document.getElementById('steam-banner-icon');
  const titleEl = document.getElementById('steam-banner-title');
  const descEl = document.getElementById('steam-banner-desc');
  if (!banner) return;

  const tagEl = banner.querySelector('.steam-banner-tag');
  if (tagEl) tagEl.textContent = t('ach_unlocked_tag');
  const tr = tAch(currentAch);
  iconEl.textContent = currentAch.icon || '🏆';
  titleEl.textContent = tr.title || t('ach_default_title');
  descEl.textContent = tr.description || '';

  banner.classList.remove('hidden');
  requestAnimationFrame(() => banner.classList.add('show'));
  haptics.achievementUnlocked();

  banner.onclick = () => {
    const targetId = currentAch?.id;
    dismissBanner();
    if (targetId) {
      window.location.hash = `#/stats?ach=${encodeURIComponent(targetId)}`;
    } else {
      window.location.hash = '#/stats';
    }
  };

  clearTimeout(hideTimer);
  hideTimer = setTimeout(() => {
    dismissBanner();
  }, 4400);
}

function dismissBanner() {
  clearTimeout(hideTimer);
  const banner = document.getElementById('steam-banner');
  if (!banner) return;
  banner.classList.remove('show');
  setTimeout(() => {
    banner.classList.add('hidden');
    showNext();
  }, 380);
}
