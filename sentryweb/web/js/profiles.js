// Seletor e Gestão de Perfis Multi-Usuário
import { api, esc, showToast, openModal, closeModal } from './api.js';
import { ICONS } from './icons.js';
import { t } from './i18n.js';

export async function openProfileSwitcherModal(state, onSwitched) {
  let users = [];
  try {
    const res = await api.getUsers();
    users = res.users || [];
  } catch (err) {
    showToast(err.message);
    return;
  }

  const activeId = api.getActiveUserId();

  openModal(`
    <div class="dialog-title">
      <span>${esc(t('who_is_reading'))}</span>
      <button id="prof-close" style="color:var(--text-secondary);font-size:18px">✕</button>
    </div>
    <div style="display:flex;flex-direction:column;gap:8px;margin-bottom:12px">
      ${users.map((u) => {
        const isActive = u.id === activeId;
        return `
          <button class="dialog-option-btn ${isActive ? 'selected' : ''}" data-pick-user="${esc(u.id)}" style="display:flex;align-items:center;gap:10px;padding:10px 12px">
            <div style="width:36px;height:36px;border-radius:50%;overflow:hidden;background:#1A1D24;display:flex;align-items:center;justify-content:center;position:relative;flex-shrink:0;border:1px solid ${isActive ? 'var(--cyan)' : 'var(--oled-border-light)'}">
              <img src="${api.getAvatarUrl(u.id, state.avatarBust)}" alt="" style="position:absolute;inset:0;width:100%;height:100%;object-fit:cover" onerror="this.remove()" />
              <span style="display:flex;color:#CBD5E1">${ICONS.avatar(18)}</span>
            </div>
            <div style="flex:1;min-width:0;text-align:left">
              <div style="font-size:14px;font-weight:800;color:var(--text-primary);white-space:nowrap;overflow:hidden;text-overflow:ellipsis">
                ${esc(u.name)} ${u.has_pin ? '🔒' : ''}
              </div>
              <div style="font-size:11px;color:${isActive ? 'var(--cyan)' : 'var(--text-secondary)'}">
                ${esc(isActive ? t('prof_active_lbl') : (u.is_admin ? t('prof_main_lbl') : t('prof_reader_lbl')))}
              </div>
            </div>
          </button>
        `;
      }).join('')}
    </div>
    <button class="btn-secondary" id="prof-manage" style="width:100%">${esc(t('prof_manage_btn'))}</button>
  `, (dlg) => {
    dlg.querySelector('#prof-close').onclick = closeModal;
    dlg.querySelector('#prof-manage').onclick = () => {
      closeModal();
      openManageProfilesModal(state, onSwitched);
    };

    dlg.querySelectorAll('[data-pick-user]').forEach((btn) => {
      btn.onclick = async () => {
        const uid = btn.dataset.pickUser;
        const user = users.find((x) => x.id === uid);
        if (!user) return;

        let pin = api.getUserPin(uid);
        if (user.has_pin && !pin) {
          const entered = window.prompt(t('prof_pin_prompt', { name: user.name }));
          if (entered === null) return;
          try {
            const v = await api.verifyUserPin(uid, entered);
            if (!v.ok) {
              showToast(t('prof_pin_wrong'));
              return;
            }
            pin = entered;
          } catch (err) {
            showToast(err.message);
            return;
          }
        }

        api.setActiveUser(uid, pin);
        state.libraryCache = null;
        state.settings = {};
        state.avatarBust = Date.now();
        closeModal();
        showToast(t('prof_active_toast', { name: user.name }));
        if (onSwitched) onSwitched(user);
      };
    });
  });
}

export async function openManageProfilesModal(state, onChanged) {
  let users = [];
  try {
    const res = await api.getUsers();
    users = res.users || [];
  } catch (err) {
    showToast(err.message);
    return;
  }

  openModal(`
    <div class="dialog-title">
      <span>${esc(t('prof_manage_btn'))}</span>
      <button id="mprof-close" style="color:var(--text-secondary);font-size:18px">✕</button>
    </div>

    <div style="display:flex;flex-direction:column;gap:8px;margin-bottom:14px;max-height:240px;overflow-y:auto">
      ${users.map((u) => `
        <div style="display:flex;align-items:center;justify-content:space-between;gap:8px;padding:8px 10px;border-radius:10px;background:#090B0E;border:1px solid var(--oled-border-light)">
          <div style="min-width:0;flex:1">
            <div style="font-size:13.5px;font-weight:700;white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${esc(u.name)} ${u.has_pin ? '🔒' : ''}</div>
            <div style="font-size:11px;color:var(--text-secondary)">${u.id === 'default' ? esc(t('prof_main_lbl')) : `ID: ${esc(u.id)}`}</div>
          </div>
          <div style="display:flex;gap:5px">
            <button class="chip-control-btn" data-rename-u="${esc(u.id)}">✏️</button>
            <button class="chip-control-btn" data-pin-u="${esc(u.id)}">🔑</button>
            ${u.id !== 'default' ? `<button class="chip-control-btn" data-del-u="${esc(u.id)}" style="color:#F87171;border-color:rgba(248,113,113,0.35)">🗑️</button>` : ''}
          </div>
        </div>
      `).join('')}
    </div>

    <div style="border-top:1px solid var(--oled-border-light);padding-top:12px">
      <div style="font-size:12px;font-weight:700;color:var(--cyan);margin-bottom:8px">${esc(t('prof_new_title'))}</div>
      <input class="input-oled" id="new-prof-name" placeholder="${esc(t('prof_name_ph'))}" style="margin-bottom:8px" />
      <input class="input-oled" id="new-prof-pin" type="password" inputmode="numeric" placeholder="${esc(t('prof_pin_ph'))}" style="margin-bottom:10px" />
      <button class="btn-cyan" id="btn-create-prof">${esc(t('prof_create_btn'))}</button>
    </div>
  `, (dlg) => {
    dlg.querySelector('#mprof-close').onclick = closeModal;

    dlg.querySelector('#btn-create-prof').onclick = async () => {
      const name = dlg.querySelector('#new-prof-name').value.trim();
      const pin = dlg.querySelector('#new-prof-pin').value.trim();
      if (!name) {
        showToast('Digite um nome para o perfil');
        return;
      }
      try {
        await api.createUser(name, pin);
        showToast(t('prof_created', { name }));
        closeModal();
        await openManageProfilesModal(state, onChanged);
        if (onChanged) onChanged();
      } catch (err) {
        showToast(err.message);
      }
    };

    dlg.querySelectorAll('[data-rename-u]').forEach((b) => {
      b.onclick = async () => {
        const uid = b.dataset.renameU;
        const u = users.find((x) => x.id === uid);
        const next = window.prompt(t('prof_rename_prompt'), u?.name || '');
        if (!next || !next.trim()) return;
        try {
          await api.patchUser(uid, { name: next.trim() });
          showToast(t('prof_renamed'));
          closeModal();
          await openManageProfilesModal(state, onChanged);
          if (onChanged) onChanged();
        } catch (err) {
          showToast(err.message);
        }
      };
    });

    dlg.querySelectorAll('[data-pin-u]').forEach((b) => {
      b.onclick = async () => {
        const uid = b.dataset.pinU;
        const u = users.find((x) => x.id === uid);
        const next = window.prompt(t('prof_pin_set_prompt', { name: u?.name || '' }));
        if (next === null) return;
        try {
          if (next.trim() === '') {
            await api.patchUser(uid, { clear_pin: true });
            showToast(t('prof_pin_removed'));
          } else {
            await api.patchUser(uid, { pin: next.trim() });
            showToast(t('prof_pin_updated'));
          }
          closeModal();
          await openManageProfilesModal(state, onChanged);
        } catch (err) {
          showToast(err.message);
        }
      };
    });

    dlg.querySelectorAll('[data-del-u]').forEach((b) => {
      b.onclick = async () => {
        const uid = b.dataset.delU;
        const u = users.find((x) => x.id === uid);
        if (!window.confirm(t('prof_del_confirm', { name: u?.name || '' }))) return;
        try {
          await api.deleteUser(uid);
          if (api.getActiveUserId() === uid) {
            api.setActiveUser('default');
            state.libraryCache = null;
            state.settings = {};
          }
          showToast(t('prof_deleted'));
          closeModal();
          await openManageProfilesModal(state, onChanged);
          if (onChanged) onChanged();
        } catch (err) {
          showToast(err.message);
        }
      };
    });
  });
}
