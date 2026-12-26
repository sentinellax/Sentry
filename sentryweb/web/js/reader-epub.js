// Client-side Native HTML/CSS EPUB Reflowable Reader (isolated iframe)

const PREFS_KEY = 'sentry_epub_prefs';

const THEMES = {
  oled:  { bg: '#000000', fg: '#E2E8F0', link: '#00E5FF' },
  dark:  { bg: '#111318', fg: '#E2E8F0', link: '#38BDF8' },
  sepia: { bg: '#F4ECD8', fg: '#3B2E1E', link: '#9A3412' },
  light: { bg: '#FFFFFF', fg: '#111827', link: '#0284C7' },
};

const FONTS = {
  sans:  '-apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif',
  serif: 'Georgia, "Times New Roman", Cambria, serif',
  mono:  'ui-monospace, SFMono-Regular, Menlo, Consolas, monospace',
};

export function getEpubPrefs() {
  try {
    const p = JSON.parse(localStorage.getItem(PREFS_KEY) || '{}');
    return {
      theme: p.theme || 'oled',
      font: p.font || 'serif',
      fontSize: p.fontSize || 18,
      lineHeight: p.lineHeight || 1.65,
      margin: p.margin || 24,
    };
  } catch {
    return { theme: 'oled', font: 'serif', fontSize: 18, lineHeight: 1.65, margin: 24 };
  }
}

export function saveEpubPrefs(prefs) {
  localStorage.setItem(PREFS_KEY, JSON.stringify(prefs));
}

export class EpubReaderController {
  constructor(iframeEl, baseUrl, spine, onTapCenter, onNavigate) {
    this.iframe = iframeEl;
    this.baseUrl = baseUrl;
    this.spine = spine || [];
    this.onTapCenter = onTapCenter;
    this.onNavigate = onNavigate;
    this.prefs = getEpubPrefs();
  }

  loadSection(index) {
    if (!this.spine.length) return;
    const clamped = Math.min(Math.max(0, index), this.spine.length - 1);
    const ref = this.spine[clamped];
    this.iframe.onload = () => {
      this.applyStyles();
      this.bindIframeInteractions();
    };
    this.iframe.src = this.baseUrl + ref.href;
  }

  applyStyles() {
    let doc;
    try {
      doc = this.iframe.contentDocument;
    } catch { return; }
    if (!doc || !doc.head) return;

    const t = THEMES[this.prefs.theme] || THEMES.oled;
    const fontFamily = FONTS[this.prefs.font] || FONTS.serif;

    let styleEl = doc.getElementById('sentry-epub-style');
    if (!styleEl) {
      styleEl = doc.createElement('style');
      styleEl.id = 'sentry-epub-style';
      doc.head.appendChild(styleEl);
    }

    const protectOn = document.body.classList.contains('protect-content');
    styleEl.textContent = `
      html, body {
        background: ${t.bg} !important;
        color: ${t.fg} !important;
        font-family: ${fontFamily} !important;
        font-size: ${this.prefs.fontSize}px !important;
        line-height: ${this.prefs.lineHeight} !important;
        margin: 0 auto !important;
        padding: 58px ${this.prefs.margin}px 96px !important;
        max-width: 760px !important;
        box-sizing: border-box !important;
        word-wrap: break-word !important;
        ${protectOn ? '-webkit-touch-callout: none !important; -webkit-user-select: none !important; user-select: none !important;' : ''}
      }
      p, div, span, li, blockquote, h1, h2, h3, h4 {
        color: ${t.fg} !important;
        background: transparent !important;
        font-family: inherit !important;
      }
      a { color: ${t.link} !important; }
      img, svg {
        max-width: 100% !important;
        height: auto !important;
        display: block;
        margin: 12px auto;
        ${protectOn ? 'pointer-events: none !important; -webkit-user-drag: none !important;' : ''}
      }
      ${protectOn ? '@media print { html, body, * { display: none !important; } }' : ''}
    `;
  }

  bindIframeInteractions() {
    let doc;
    try { doc = this.iframe.contentDocument; } catch { return; }
    if (!doc) return;

    if (document.body.classList.contains('protect-content')) {
      doc.addEventListener('contextmenu', (e) => e.preventDefault());
      doc.addEventListener('copy', (e) => e.preventDefault());
      doc.addEventListener('dragstart', (e) => e.preventDefault());
      doc.addEventListener('keydown', (e) => {
        const k = e.key.toLowerCase();
        if ((e.ctrlKey || e.metaKey) && (k === 'p' || k === 's' || k === 'c' || k === 'u')) {
          e.preventDefault();
        }
      });
    }

    doc.addEventListener('click', (e) => {
      if (e.target.closest('a')) return;
      const w = doc.documentElement.clientWidth || window.innerWidth;
      const x = e.clientX;
      if (x < w * 0.25) {
        this.onNavigate(-1);
      } else if (x > w * 0.75) {
        this.onNavigate(1);
      } else {
        this.onTapCenter();
      }
    });
  }

  updatePrefs(patch) {
    this.prefs = { ...this.prefs, ...patch };
    saveEpubPrefs(this.prefs);
    this.applyStyles();
  }
}
