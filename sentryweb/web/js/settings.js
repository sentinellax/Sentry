// Ajustes (#/settings) — Espelho completo das chaves do SENTRYdroid + Gestão Pi 3 / CasaOS

import { api, esc, showToast, openModal, closeModal } from './api.js';
import { ICONS } from './icons.js';
import { isHapticsEnabled, setHapticsEnabled } from './haptics.js';
import { openProfileSwitcherModal, openManageProfilesModal } from './profiles.js';
import { t, LANG_OPTIONS, getLangPref, setLangPref } from './i18n.js';

export async function renderSettings(root, state) {
  let settings = {};
  let roots = [];
  let sysInfo = null;
  let hiddenCount = 0;
  let users = [];

  async function loadAll() {
    const [s, r, info, lib, uRes] = await Promise.all([
      api.getSettings(),
      api.getRoots(),
      api.getSystemInfo(),
      api.getLibrary().catch(() => ({ series: [] })),
      api.getUsers().catch(() => ({ users: [] })),
    ]);
    settings = s;
    state.settings = s;
    roots = r.roots || [];
    sysInfo = info;
    hiddenCount = (lib.series || []).filter((ser) => ser.is_hidden).length;
    users = uRes.users || [];
    paint();
  }

  function paint() {
    const boolVal = (k, def = true) => (settings[k] === undefined ? def : settings[k] === 'true');
    const hapticsOn = isHapticsEnabled();
    const autoAdvanceOn = localStorage.getItem('pref_auto_advance_chapter') !== 'false';
    const langPref = getLangPref();

    root.innerHTML = `
      <header class="top-header">
        <div class="brand-block">
          <div class="brand-logo">⚙️ ${esc(t('nav_settings'))}</div>
          <div class="brand-subtitle">${esc(t('settings_sub'))}</div>
        </div>
        <div class="header-actions">
          <div class="desktop-nav-inline">
            <button class="desktop-nav-btn" data-nav="#/">📖 ${esc(t('nav_library'))}</button>
            <button class="desktop-nav-btn" data-nav="#/history">🕒 ${esc(t('nav_history'))}</button>
            <button class="desktop-nav-btn active" data-nav="#/settings">⚙️ ${esc(t('nav_settings'))}</button>
          </div>
          <button class="avatar-btn" id="btn-open-stats" title="${esc(t('reader_hub'))}">
            <img src="${api.getAvatarUrl(null, state.avatarBust)}" alt="Avatar" onerror="this.remove()" />
            <span style="pointer-events:none;display:flex;color:#CBD5E1">${ICONS.avatar(20)}</span>
          </button>
        </div>
      </header>

      <div class="page-container">
        <!-- Perfil de Leitura (Multi-Usuário) -->
        <section class="settings-group">
          <div style="padding:14px;display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap">
            <div style="display:flex;align-items:center;gap:10px;min-width:0">
              <div style="width:40px;height:40px;border-radius:50%;overflow:hidden;background:#1A1D24;display:flex;align-items:center;justify-content:center;position:relative;flex-shrink:0;border:1px solid var(--cyan)">
                <img src="${api.getAvatarUrl(null, state.avatarBust)}" alt="" style="position:absolute;inset:0;width:100%;height:100%;object-fit:cover" onerror="this.remove()" />
                <span style="display:flex;color:#CBD5E1">${ICONS.avatar(20)}</span>
              </div>
              <div style="min-width:0">
                <div style="font-size:14px;font-weight:800;color:var(--text-primary)">${esc(t('profile_active', { name: (users.find((u) => u.id === api.getActiveUserId()) || {}).name || t('prof_main_lbl') }))}</div>
                <div style="font-size:11.5px;color:var(--text-secondary)">${users.length === 1 ? esc(t('profiles_count_1')) : esc(t('profiles_count_n', { n: users.length }))}</div>
              </div>
            </div>
            <div style="display:flex;gap:8px;flex-wrap:wrap">
              <button class="chip-control-btn highlight" id="btn-switch-user">${esc(t('btn_switch_profile'))}</button>
              <button class="chip-control-btn" id="btn-manage-users">${esc(t('btn_manage'))}</button>
            </div>
          </div>
        </section>

        <!-- Atalho SENTRYmanager (Painel Pi 3) -->
        <section class="settings-group" style="border-color:rgba(0,229,255,0.35);background:linear-gradient(135deg,#0B111C,#0F1115)">
          <div style="padding:14px;display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap">
            <div style="min-width:0">
              <div style="font-size:14.5px;font-weight:800;color:var(--text-primary)">🛡️ ${esc(t('mgr_card_title'))}</div>
              <div style="font-size:12px;color:var(--text-secondary);margin-top:2px">${esc(t('mgr_card_desc'))}</div>
            </div>
            <button class="btn-cyan" id="btn-open-manager" style="width:auto;padding:9px 16px;font-size:12.5px">${esc(t('open_mgr'))}</button>
          </div>
        </section>

        <!-- Leitura & Feedback -->
        <section class="settings-group">
          <div class="settings-group-title">${esc(t('sec_reading'))}</div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">🌐 ${esc(t('set_lang_title'))}</div>
              <div class="setting-desc">${esc(t('set_lang_desc'))}</div>
            </div>
            <select id="select-app-lang" class="input-oled" style="width:auto;min-width:148px;padding:6px 10px;font-size:12.5px">
              ${LANG_OPTIONS.map((opt) => `<option value="${opt.code}" ${langPref === opt.code ? 'selected' : ''}>${esc(opt.label)}</option>`).join('')}
            </select>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_sys_bright_title'))}</div>
              <div class="setting-desc">${esc(t('set_sys_bright_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" data-setting="use_system_brightness" ${boolVal('use_system_brightness', true) ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_haptics_title'))}</div>
              <div class="setting-desc">${esc(t('set_haptics_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" id="toggle-haptics" ${hapticsOn ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_steam_title'))}</div>
              <div class="setting-desc">${esc(t('set_steam_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" data-setting="steam_popup_enabled" ${boolVal('steam_popup_enabled', true) ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_wake_title'))}</div>
              <div class="setting-desc">${esc(t('set_wake_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" data-setting="keep_screen_on" ${boolVal('keep_screen_on', true) ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_auto_adv_title'))}</div>
              <div class="setting-desc">${esc(t('set_auto_adv_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" id="toggle-auto-advance" ${autoAdvanceOn ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>
        </section>

        <!-- Biblioteca & Indexação -->
        <section class="settings-group">
          <div class="settings-group-title">${esc(t('sec_library'))}</div>

          <div style="padding:12px 14px;display:flex;flex-direction:column;gap:8px">
            <div style="display:flex;align-items:center;justify-content:space-between;gap:8px">
              <div>
                <div style="font-size:13px;font-weight:700">${esc(t('lib_folders_title', { n: roots.length }))}</div>
                <div style="font-size:11.5px;color:var(--text-secondary)">${esc(t('lib_folders_desc'))}</div>
              </div>
              <button class="chip-control-btn highlight" id="btn-manage-folders">${esc(t('manage_btn'))}</button>
            </div>
            <button class="btn-secondary" id="btn-rescan" style="width:100%">
              ${esc(t('rescan_btn'))}
            </button>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_cbz_sub_title'))}</div>
              <div class="setting-desc">${esc(t('set_cbz_sub_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" data-setting="cbz_subfolders" ${boolVal('cbz_subfolders', true) ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_ind_cov_title'))}</div>
              <div class="setting-desc">${esc(t('set_ind_cov_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" data-setting="individual_covers" ${boolVal('individual_covers', true) ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_meta_title'))}</div>
              <div class="setting-desc">${esc(t('set_meta_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" data-setting="online_metadata" ${boolVal('online_metadata', true) ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>

          <div class="setting-row">
            <div class="setting-info">
              <div class="setting-title">${esc(t('set_hidden_title', { n: hiddenCount }))}</div>
              <div class="setting-desc">${esc(t('set_hidden_desc'))}</div>
            </div>
            <label class="toggle-switch">
              <input type="checkbox" data-setting="show_hidden" ${boolVal('show_hidden', false) ? 'checked' : ''} />
              <span class="toggle-slider"></span>
            </label>
          </div>
        </section>

        <!-- Armazenamento & Manutenção -->
        <section class="settings-group">
          <div class="settings-group-title">${esc(t('sec_storage'))}</div>
          <div style="padding:12px 14px;display:flex;flex-direction:column;gap:8px">
            <button class="btn-secondary" id="btn-clear-covers">${esc(t('clear_covers_btn', { info: sysInfo ? `${sysInfo.covers_count} • ${sysInfo.covers_size_mb.toFixed(1)} MB` : '...' }))}</button>
            <div style="display:grid;grid-template-columns:1fr 1fr;gap:8px">
              <button class="btn-secondary" id="btn-export-backup">${esc(t('export_backup'))}</button>
              <button class="btn-secondary" id="btn-import-backup">${esc(t('import_backup'))}</button>
              <input type="file" id="backup-file-input" accept=".json,application/json" class="hidden" />
            </div>
            <button class="btn-danger" id="btn-reset-all">${esc(t('reset_all'))}</button>
          </div>
        </section>

        <!-- Sobre & Diagnóstico Pi 3 -->
        <section class="settings-group">
          <div class="settings-group-title">${esc(t('sec_about'))}</div>
          <div style="padding:12px 14px;font-size:12.5px;color:var(--text-secondary);display:flex;flex-direction:column;gap:5px">
            <div><strong style="color:var(--text-primary)">SENTRYweb v${esc(sysInfo?.version || '1.0.0')}</strong> — Paridade 1:1 com SENTRYdroid v1.8.7.8</div>
            ${sysInfo ? `
              <div>Arquitetura: <code style="color:var(--cyan)">${esc(sysInfo.os_arch)}</code> (${esc(sysInfo.go_version)})</div>
              <div>RAM em uso (Go Alloc / Sys): <strong style="color:var(--text-primary)">${sysInfo.ram_alloc_mb.toFixed(1)} MB</strong> / ${sysInfo.ram_sys_mb.toFixed(1)} MB • Goroutines: ${sysInfo.goroutines}</div>
              <div>Cache CBR em RAM: <strong>${sysInfo.cbr_cache_mb.toFixed(1)} MB</strong> / 64 MB (${esc(sysInfo.cbr_cache_dir)})</div>
              <div>Extrator CBR/RAR: <code style="color:var(--cyan)">${esc(sysInfo.cbr_tool)}</code></div>
              <div>Scanner: ${sysInfo.scan?.running ? '🔄 Escaneando...' : '✓ Pronto'} (Capas na fila: ${sysInfo.scan?.covers_pending || 0})</div>
            ` : ''}
          </div>
        </section>
      </div>
    `;

    bindEvents();
  }

  function bindEvents() {
    root.querySelectorAll('.desktop-nav-btn').forEach((b) => {
      b.onclick = () => { window.location.hash = b.dataset.nav; };
    });
    root.querySelector('#btn-open-stats')?.addEventListener('click', () => {
      window.location.hash = '#/stats';
    });
    root.querySelector('#btn-switch-user')?.addEventListener('click', () => {
      openProfileSwitcherModal(state, () => loadAll());
    });
    root.querySelector('#btn-manage-users')?.addEventListener('click', () => {
      openManageProfilesModal(state, () => loadAll());
    });

    root.querySelector('#btn-open-manager')?.addEventListener('click', () => {
      window.location.hash = '#/manager';
    });

    // App language selector (re-renders UI immediately)
    root.querySelector('#select-app-lang')?.addEventListener('change', (e) => {
      setLangPref(e.target.value);
      showToast(t('toast_lang_changed'));
      paint();
    });

    // Global server settings toggles
    root.querySelectorAll('[data-setting]').forEach((inp) => {
      inp.addEventListener('change', async () => {
        const k = inp.dataset.setting;
        const v = inp.checked ? 'true' : 'false';
        try {
          settings = await api.patchSettings({ [k]: v });
          state.settings = settings;
          state.libraryCache = null;
          if (k === 'cbz_subfolders' || k === 'individual_covers') {
            showToast(t('toast_saved_rescan'));
          } else {
            showToast(t('toast_saved'));
          }
        } catch (err) {
          showToast(err.message);
        }
      });
    });

    // Local device haptics toggle
    root.querySelector('#toggle-haptics')?.addEventListener('change', (e) => {
      setHapticsEnabled(e.target.checked);
      showToast(e.target.checked ? t('toast_haptics_on') : t('toast_haptics_off'));
    });

    // Auto-advance chapter toggle (localStorage, default ON)
    root.querySelector('#toggle-auto-advance')?.addEventListener('change', (e) => {
      localStorage.setItem('pref_auto_advance_chapter', e.target.checked ? 'true' : 'false');
      showToast(e.target.checked ? t('toast_autoadv_on') : t('toast_autoadv_off'));
    });

    // Folder management redirected securely to PIN-protected SENTRYmanager
    root.querySelector('#btn-manage-folders')?.addEventListener('click', () => {
      window.location.hash = '#/manager';
    });

    root.querySelector('#btn-rescan')?.addEventListener('click', async () => {
      try {
        await api.startScan();
        state.libraryCache = null;
        showToast('🔄 Scan incremental iniciado em segundo plano!');
        setTimeout(() => loadAll().catch(() => {}), 1000);
      } catch (err) {
        showToast(err.message);
      }
    });

    // Maintenance
    root.querySelector('#btn-clear-covers')?.addEventListener('click', async () => {
      try {
        const res = await api.clearCovers();
        state.libraryCache = null;
        showToast(`🧹 ${res.removed} miniaturas removidas — regenerando em segundo plano.`);
        await loadAll();
      } catch (err) {
        showToast(err.message);
      }
    });

    root.querySelector('#btn-export-backup')?.addEventListener('click', () => {
      window.location.href = '/api/backup';
    });

    const fileInput = root.querySelector('#backup-file-input');
    root.querySelector('#btn-import-backup')?.addEventListener('click', () => fileInput.click());
    fileInput?.addEventListener('change', async () => {
      const file = fileInput.files?.[0];
      if (!file) return;
      try {
        const txt = await file.text();
        const res = await api.importBackup(txt);
        state.libraryCache = null;
        showToast(`✓ Backup restaurado (${res.restored_chapters} caps, ${res.restored_sessions} sessões)`);
        await loadAll();
      } catch (err) {
        showToast(err.message);
      }
      fileInput.value = '';
    });

    // Double confirmation reset
    root.querySelector('#btn-reset-all')?.addEventListener('click', () => {
      openModal(`
        <div class="dialog-title"><span>⚠️ Restaurar Tudo?</span><button id="dlg-x">✕</button></div>
        <p style="font-size:13px;color:var(--text-secondary);margin:0 0 12px">
          Isso apagará todo o progresso de leitura, favoritos, histórico, sessões de tempo e conquistas. Seus arquivos de mangás/livros no disco NÃO serão alterados.
        </p>
        <p style="font-size:12px;color:#FDA4AF;margin:0 0 14px">Confirmação dupla: clique abaixo para confirmar definitivamente.</p>
        <div style="display:flex;gap:8px">
          <button class="btn-secondary" id="dlg-cancel" style="flex:1">Cancelar</button>
          <button class="btn-danger" id="dlg-confirm" style="flex:1">Sim, Restaurar</button>
        </div>
      `, (dlg) => {
        dlg.querySelector('#dlg-x').onclick = closeModal;
        dlg.querySelector('#dlg-cancel').onclick = closeModal;
        dlg.querySelector('#dlg-confirm').onclick = async () => {
          try {
            await api.resetData();
            state.libraryCache = null;
            closeModal();
            showToast('Dados e configurações restaurados');
            await loadAll();
          } catch (err) {
            showToast(err.message);
          }
        };
      });
    });
  }

  root.innerHTML = `<div class="empty-state"><p>Carregando ajustes...</p></div>`;
  await loadAll();
}
