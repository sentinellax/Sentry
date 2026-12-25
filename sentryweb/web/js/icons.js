// Exact 1:1 Vector Drawable Icons ported from SENTRYdroid (CoverDroid/app/src/main/res/drawable/)

export const ICONS = {
  // Official SENTRYdroid app icon (512px PNG with SVG fallback)
  logo: (size = 24) => `<img src="/icon-512.png" alt="SENTRY" class="sentry-brand-icon" width="${size}" height="${size}" onerror="this.src='/icon.svg'" />`,

  // ic_avatar_profile.xml
  avatar: (size = 20) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12,11 C13.6569,11 15,9.65685 15,8 C15,6.34315 13.6569,5 12,5 C10.3431,5 9,6.34315 9,8 C9,9.65685 10.3431,11 12,11 Z"/><path d="M5.5,19 C5.5,15.6863 8.41015,13 12,13 C15.5899,13 18.5,15.6863 18.5,19"/></svg>`,

  // Search icon matching activity_main.xml (#CBD5E1)
  search: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round"><circle cx="11" cy="11" r="7"/><path d="M20,20 L16.2,16.2"/></svg>`,

  // ic_star_filled.xml (#F59E0B)
  starFilled: (size = 16) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="#F59E0B"><path d="M12,17.77 L18.18,21.5 L16.54,14.47 L22,9.74 L14.81,9.13 L12,2.5 L9.19,9.13 L2,9.74 L7.46,14.47 L5.82,21.5 Z"/></svg>`,

  // ic_star_outline.xml (#94A3B8)
  starOutline: (size = 16) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="currentColor"><path d="M22,9.74 L14.81,9.13 L12,2.5 L9.19,9.13 L2,9.74 L7.46,14.47 L5.82,21.5 L12,17.77 L18.18,21.5 L16.54,14.47 Z M12,15.9 L8.24,18.17 L9.24,13.89 L5.92,11.01 L10.3,10.63 L12,6.6 L13.7,10.63 L18.08,11.01 L14.76,13.89 L15.76,18.17 Z"/></svg>`,

  // ic_reader_back.xml
  back: (size = 19) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="M15,18l-6,-6 6,-6"/></svg>`,

  // ic_reader_check.xml
  check: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="M20,6L9,17l-5,-5"/></svg>`,

  // ic_reader_crop.xml
  crop: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M6,2v14a2,2 0,0 0,2 2h14"/><path d="M18,22V8a2,2 0,0 0,-2 -2H2"/></svg>`,

  // ic_reader_font.xml
  font: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="currentColor"><path d="M9.93,13.5h4.14L12,7.98zM20,2H4c-1.1,0 -2,0.9 -2,2v16c0,1.1 0.9,2 2,2h16c1.1,0 2,-0.9 2,-2V4c0,-1.1 -0.9,-2 -2,-2zm-4.05,16.5l-1.14,-3H9.17l-1.12,3H5.96l5.11,-13h1.86l5.11,13h-2.09z"/></svg>`,

  // ic_reader_pag.xml
  pages: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M3,5a2,2 0,0 1,2 -2h14a2,2 0,0 1,2 2v14a2,2 0,0 1,-2 2H5a2,2 0,0 1,-2 -2V5z"/><path d="M3,10h18M3,15h18"/></svg>`,

  // ic_reader_rtl.xml
  rtl: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"><path d="M19,12H5M12,19l-7,-7 7,-7"/></svg>`,

  // ic_reader_sun.xml
  sun: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><circle cx="12" cy="12" r="4"/><path d="M12,2v2M12,20v2M4.93,4.93l1.41,1.41M17.66,17.66l1.41,1.41M2,12h2M20,12h2M4.93,19.07l1.41,-1.41M17.66,6.34l1.41,-1.41"/></svg>`,

  // ic_reader_toc.xml
  toc: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round"><path d="M8,6h13M8,12h13M8,18h13M3,6h.01M3,12h.01M3,18h.01"/></svg>`,

  // Double-page / Screen Layout icon (PC Horizontal / Vertical)
  spread: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="4" width="20" height="16" rx="2"/><path d="M12,4v16"/></svg>`,

  // Fullscreen icon
  fullscreen: (size = 18) => `<svg class="svg-icon" width="${size}" height="${size}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M8,3H5a2,2 0 0 0-2,2v3m18,0V5a2,2 0 0 0-2-2h-3m0,18h3a2,2 0 0 0 2-2v-3M3,16v3a2,2 0 0 0 2,2h3"/></svg>`,
};
