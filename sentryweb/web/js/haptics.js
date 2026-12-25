// Smart Haptic Feedback (1:1 with SENTRYdroid HapticManager.kt)

const KEY_HAPTICS = 'sentry_haptics_enabled';

export function isHapticsEnabled() {
  const v = localStorage.getItem(KEY_HAPTICS);
  return v === null ? true : v === 'true';
}

export function setHapticsEnabled(enabled) {
  localStorage.setItem(KEY_HAPTICS, enabled ? 'true' : 'false');
}

function vibrate(pattern) {
  if (!isHapticsEnabled()) return;
  if (typeof navigator !== 'undefined' && 'vibrate' in navigator) {
    try {
      navigator.vibrate(pattern);
    } catch {}
  }
}

export const haptics = {
  chapterCompleted() {
    vibrate(45);
  },
  seriesCompleted() {
    vibrate([60, 80, 120]);
  },
  achievementUnlocked() {
    vibrate([40, 50, 40, 50, 110]);
  },
};
