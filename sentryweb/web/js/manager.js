// SENTRYmanager (#/manager) — Painel de Gerenciamento do Servidor Raspberry Pi 3 / CasaOS

import { api, esc, showToast, openModal, closeModal } from './api.js';
import { ICONS } from './icons.js';
import { applyContentProtection } from './app.js';
import { t } from './i18n.js';

let activeTab = 'overview'; // 'overview' | 'folders' | 'logs' | 'access'
let logFilter = 'all';
let browsePath = '';

function formatUptime(sec) {
  const s = Math.max(0, Math.floor(sec || 0));
  const d = Math.floor(s / 86400);
  const h = Math.floor((s % 86400) / 3600);
  const m = Math.floor((s % 3600) / 60);
  if (d > 0) return `${d}d ${h}h`;
  if (h > 0) return `${h}h ${m}m`;
  return `${m}m ${s % 60}s`;
}

function makeQrSvg(url) {
  if (typeof window.qrcode !== 'function') {
    return `<div style="font-size:11px;color:var(--text-muted)">QR indisponível</div>`;
  }
  try {
    const qr = window.qrcode(0, 'M');
    qr.addData(url);
    qr.make();
    return qr.createSvgTag({ cellSize: 4, margin: 2, scalable: true });
  } catch {
    return '';
  }
}

export async function renderManager(root, state) {
  let overview = null;
  let logsData = [];
  let browseData = null;
  let destroyed = false;
  let pollTimer = null;

  root.innerHTML = `<div class="empty-state"><div class="empty-icon">🛡️</div><p>${esc(t('mgr_connecting'))}</p></div>`;

  function renderPinGate(errMsg = '') {
    root.innerHTML = `
      <header class="sub-header">
        <button class="back-btn" id="mgr-back">${ICONS.back(20)}</button>
        <div class="sub-header-title">🔐 SENTRYmanager</div>
      </header>
      <div class="page-container" style="max-width:420px;margin-top:32px">
        <div class="stats-panel" style="text-align:center">
          <div style="font-size:36px;margin-bottom:8px">🔐</div>
          <div style="font-size:16px;font-weight:800;margin-bottom:4px">${esc(t('mgr_pin_title'))}</div>
          <p style="font-size:12px;color:var(--text-secondary);margin:0 0 14px">${esc(t('mgr_pin_desc'))}</p>
          ${errMsg ? `<div style="color:#FDA4AF;font-size:12px;margin-bottom:10px">${esc(errMsg)}</div>` : ''}
          <input type="password" class="input-oled" id="pin-gate-input" placeholder="${esc(t('mgr_pin_ph'))}" style="text-align:center;font-size:16px;letter-spacing:4px;margin-bottom:10px" />
          <button class="btn-cyan" id="pin-gate-submit">${esc(t('mgr_unlock'))}</button>
        </div>
      </div>
    `;
    root.querySelector('#mgr-back').onclick = () => { window.location.hash = '#/settings'; };
    const inp = root.querySelector('#pin-gate-input');
    inp.focus();
    const submit = async () => {
      const pin = inp.value.trim();
      if (!pin) return;
      try {
        await api.managerVerifyPin(pin);
        sessionStorage.setItem('sentry_mgr_pin', pin);
        await refreshAll();
      } catch {
        renderPinGate(t('mgr_pin_wrong'));
      }
    };
    root.querySelector('#pin-gate-submit').onclick = submit;
    inp.addEventListener('keydown', (e) => { if (e.key === 'Enter') submit(); });
  }

  async function refreshAll(silent = false) {
    try {
      const ov = await api.managerOverview();
      if (destroyed) return;
      overview = ov;

      if (activeTab === 'logs') {
        const l = await api.managerLogs(logFilter);
        if (!destroyed) logsData = l.entries || [];
      } else if (activeTab === 'folders' && !browseData) {
        browseData = await api.managerBrowse(browsePath);
      }
      paint();
    } catch (err) {
      if (destroyed) return;
      if (String(err.message).toLowerCase().includes('pin')) {
        renderPinGate();
        return;
      }
      if (!silent) {
        root.innerHTML = `<div class="empty-state"><div class="empty-icon">⚠️</div><h3>${esc(t('mgr_err_title'))}</h3><p>${esc(err.message)}</p><button class="btn-secondary" onclick="window.location.hash='#/settings'">← ${esc(t('back'))}</button></div>`;
      }
    }
  }

  function formatMemPair(usedMB, totalMB) {
    if (totalMB >= 2048) {
      return `${(usedMB / 1024).toFixed(1)} / ${(totalMB / 1024).toFixed(1)} GB`;
    }
    return `${Math.round(usedMB)} / ${Math.round(totalMB)} MB`;
  }

  function paint() {
    if (!overview) return;
    const h = overview.host || {};
    const isPC = h.platform_type === 'pc';
    const platLabel = h.platform_label || (isPC ? 'PC' : 'Raspberry Pi 3');
    const tabTitle = isPC ? t('mgr_tab_overview_pc') : t('mgr_tab_overview_pi');

    // Card 1: CPU Temp on Pi / Linux OR Real CPU % on PC Windows
    let cpuTitle, cpuVal, cpuPct, cpuColor, cpuBadge, cpuSub;
    if (h.cpu_temp_c !== null && h.cpu_temp_c !== undefined) {
      const t = h.cpu_temp_c;
      cpuTitle = '🌡️ Temp. CPU';
      cpuVal = `${t.toFixed(1)} °C`;
      cpuPct = Math.min(100, Math.max(10, Math.round((t / 85) * 100)));
      cpuColor = t >= 72 ? '#F43F5E' : t >= 60 ? '#F59E0B' : '#10B981';
      cpuBadge = t >= 72 ? 'Quente' : t >= 60 ? 'Morno' : 'Saudável';
      cpuSub = h.load_avg ? `Load: ${h.load_avg}` : `${h.cpu_cores || 4} núcleos`;
    } else if (h.cpu_usage_pct !== null && h.cpu_usage_pct !== undefined) {
      const u = h.cpu_usage_pct;
      cpuTitle = '⚡ CPU do PC';
      cpuVal = `${u.toFixed(1)}%`;
      cpuPct = Math.min(100, Math.max(2, Math.round(u)));
      cpuColor = u >= 85 ? '#F43F5E' : u >= 60 ? '#F59E0B' : '#00E5FF';
      cpuBadge = `${h.cpu_cores || 0} núcleos`;
      cpuSub = h.cpu_model ? h.cpu_model.replace(/\(R\)|\(TM\)|CPU/gi, '').replace(/\s+/g, ' ').trim() : `Goroutines: ${overview.goroutines}`;
    } else {
      cpuTitle = '⚡ Processador';
      cpuVal = `${h.cpu_cores || '?'} cores`;
      cpuPct = 15;
      cpuColor = '#00E5FF';
      cpuBadge = platLabel;
      cpuSub = h.cpu_model || `Goroutines: ${overview.goroutines}`;
    }

    // Card 2: RAM (on PC show PC RAM + SENTRYweb RAM; on Pi show SENTRYweb vs 300M cap + Pi RAM)
    const ramSys = overview.ram_sys_mb || 0;
    const hasSysMem = (h.sys_mem_total_mb || 0) > 0;
    const sysMemPct = hasSysMem ? Math.min(100, Math.round((h.sys_mem_used_mb / h.sys_mem_total_mb) * 100)) : Math.min(100, Math.round((ramSys / 300) * 100));
    const ramPct = isPC && hasSysMem ? sysMemPct : Math.min(100, Math.round((ramSys / 300) * 100));
    const cbrPct = Math.min(100, Math.round(((overview.cbr_cache_mb || 0) / 64) * 100));
    const totalDataMB = (h.db_size_mb || 0) + (overview.covers_size_mb || 0);

    root.innerHTML = `
      <header class="sub-header" style="justify-content:space-between">
        <div style="display:flex;align-items:center;gap:10px;min-width:0">
          <button class="back-btn" id="mgr-back" aria-label="Voltar">${ICONS.back(20)}</button>
          ${ICONS.logo(24)}
          <div style="min-width:0">
            <div style="display:flex;align-items:center;gap:7px">
              <span style="font-size:15.5px;font-weight:800">SENTRY<span style="color:var(--cyan)">manager</span></span>
              <span class="mgr-online-pill">● ${esc(platLabel)}</span>
            </div>
            <div style="font-size:10.5px;color:var(--text-secondary)">${esc(overview.os_arch)} • Uptime ${formatUptime(h.uptime_sec)}</div>
          </div>
        </div>

        <div style="display:flex;align-items:center;gap:6px;flex-shrink:0">
          <button class="btn-cyan" id="mgr-scan-btn" style="width:auto;padding:7px 12px;font-size:12px">
            ${overview.scan?.running ? '⏳ Escaneando...' : '🔄 Escanear'}
          </button>
          <button class="btn-secondary" id="mgr-restart-btn" style="padding:7px 10px;font-size:12px" title="${isPC ? 'Encerrar servidor' : 'Reiniciar serviço'}">⚡</button>
        </div>
      </header>

      <div class="page-container">
        <!-- 4 Sub-tabs -->
        <div class="mgr-tabs">
          <button class="sub-tab-btn ${activeTab === 'overview' ? 'active' : ''}" data-mgr-tab="overview">${tabTitle}</button>
          <button class="sub-tab-btn ${activeTab === 'folders' ? 'active' : ''}" data-mgr-tab="folders">📁 Pastas</button>
          <button class="sub-tab-btn ${activeTab === 'logs' ? 'active' : ''}" data-mgr-tab="logs">📜 Logs</button>
          <button class="sub-tab-btn ${activeTab === 'access' ? 'active' : ''}" data-mgr-tab="access">🔐 Acesso</button>
        </div>

        ${overview.scan?.running ? `
          <div style="padding:10px 12px;border-radius:10px;background:#0B0F17;border:1px solid rgba(0,229,255,0.4);margin-bottom:12px;display:flex;justify-content:space-between;font-size:12px;color:var(--cyan)">
            <span>🔄 ${esc(overview.scan.phase || 'Escaneando biblioteca...')}</span>
            <span>${overview.scan.scanned_series || 0} obras • ${overview.scan.scanned_files || 0} arquivos</span>
          </div>
        ` : ''}

        ${activeTab === 'overview' ? renderOverviewTab(h, isPC, platLabel, { cpuTitle, cpuVal, cpuPct, cpuColor, cpuBadge, cpuSub }, ramSys, hasSysMem, ramPct, cbrPct, totalDataMB) : ''}
        ${activeTab === 'folders' ? renderFoldersTab() : ''}
        ${activeTab === 'logs' ? renderLogsTab() : ''}
        ${activeTab === 'access' ? renderAccessTab(h, isPC) : ''}
      </div>
    `;

    bindEvents();
  }

  function renderOverviewTab(h, isPC, platLabel, cpu, ramSys, hasSysMem, ramPct, cbrPct, totalDataMB) {
    return `
      <section class="metrics-grid">
        <div class="metric-card">
          <div style="display:flex;justify-content:space-between;align-items:center">
            <span class="metric-label">${cpu.cpuTitle}</span>
            <span style="font-size:10px;font-weight:800;color:${cpu.cpuColor}">${esc(cpu.cpuBadge)}</span>
          </div>
          <div class="metric-val">${esc(cpu.cpuVal)}</div>
          <div class="progress-bar-track" style="margin:6px 0"><div class="progress-bar-fill" style="width:${cpu.cpuPct}%;background:${cpu.cpuColor}"></div></div>
          <div class="metric-sub" title="${esc(cpu.cpuSub)}" style="white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${esc(cpu.cpuSub)}</div>
        </div>

        <div class="metric-card">
          <div style="display:flex;justify-content:space-between;align-items:center">
            <span class="metric-label">${isPC ? '🧠 Memória RAM' : '🧠 RAM SENTRYweb'}</span>
            <span style="font-size:10px;font-weight:700;color:var(--cyan)">${isPC ? `App: ${ramSys.toFixed(1)} MB` : 'Teto 300M'}</span>
          </div>
          <div class="metric-val cyan">${isPC && hasSysMem ? formatMemPair(h.sys_mem_used_mb, h.sys_mem_total_mb) : `${ramSys.toFixed(1)} MB`}</div>
          <div class="progress-bar-track" style="margin:6px 0"><div class="progress-bar-fill" style="width:${ramPct}%"></div></div>
          <div class="metric-sub">
            ${isPC
              ? `Uso do PC: ${ramPct}% • Heap Go: ${(overview.ram_alloc_mb || 0).toFixed(1)} MB`
              : (hasSysMem ? `${platLabel}: ${formatMemPair(h.sys_mem_used_mb, h.sys_mem_total_mb)}` : `Go Heap: ${(overview.ram_alloc_mb || 0).toFixed(1)} MB`)}
          </div>
        </div>

        <div class="metric-card">
          <div style="display:flex;justify-content:space-between;align-items:center">
            <span class="metric-label">⚡ Cache CBR</span>
            <span style="font-size:10px;font-weight:800;color:#A855F7">${isPC ? 'Temp' : 'tmpfs'}</span>
          </div>
          <div class="metric-val">${(overview.cbr_cache_mb || 0).toFixed(1)} MB</div>
          <div class="progress-bar-track" style="margin:6px 0"><div class="progress-bar-fill" style="width:${cbrPct}%;background:#A855F7"></div></div>
          <div class="metric-sub">${isPC ? 'Limite 64 MB • Auto-limpeza LRU' : 'Limite 64 MB • 0 escritas SD'}</div>
        </div>

        <div class="metric-card">
          <div style="display:flex;justify-content:space-between;align-items:center">
            <span class="metric-label">💾 Dados (/data)</span>
            <span style="font-size:10px;font-weight:800;color:#10B981">WAL OK</span>
          </div>
          <div class="metric-val">${totalDataMB.toFixed(1)} MB</div>
          <div class="metric-sub" style="margin-top:6px">DB: ${(h.db_size_mb || 0).toFixed(2)} MB • Capas: ${(overview.covers_size_mb || 0).toFixed(1)} MB</div>
          <div class="metric-sub">${overview.total_series || 0} obras • ${overview.total_chapters || 0} capítulos</div>
        </div>
      </section>

      <section class="stats-panel">
        <div class="stats-panel-title">
          <span>🛠️ Ações Rápidas do Servidor</span>
          <span style="font-size:10.5px;color:var(--text-muted)">${isPC ? 'Servidor Local Windows' : 'Sem precisar de SSH'}</span>
        </div>
        <div class="mgr-actions-grid">
          <button class="mgr-action-card" id="act-clear-cbr">
            <div style="font-size:13px;font-weight:800">🧹 Limpar Cache CBR</div>
            <div style="font-size:11px;color:var(--text-secondary);margin-top:2px">Libera cache temporário de RAR</div>
          </button>
          <button class="mgr-action-card" id="act-optimize-db">
            <div style="font-size:13px;font-weight:800">🗜️ Otimizar SQLite (WAL)</div>
            <div style="font-size:11px;color:var(--text-secondary);margin-top:2px">Checkpoint + VACUUM seguro</div>
          </button>
          <button class="mgr-action-card" id="act-clear-covers">
            <div style="font-size:13px;font-weight:800">🖼️ Regenerar Capas</div>
            <div style="font-size:11px;color:var(--text-secondary);margin-top:2px">Recria miniaturas 300×450</div>
          </button>
          <button class="mgr-action-card" id="act-backup">
            <div style="font-size:13px;font-weight:800">⬇️ Baixar Backup JSON</div>
            <div style="font-size:11px;color:var(--text-secondary);margin-top:2px">Progresso, favs e conquistas</div>
          </button>
        </div>
      </section>

      <section class="stats-panel">
        <div class="stats-panel-title"><span>${isPC ? '🖥️ Ambiente do Servidor (' + esc(platLabel) + ')' : '🛡️ Ambiente & Proteção (' + esc(platLabel) + ')'}</span></div>
        <div class="mgr-kv-list">
          ${h.cpu_model ? `<div class="mgr-kv"><span>Processador</span><strong>${esc(h.cpu_model)} (${h.cpu_cores} cores)</strong></div>` : ''}
          <div class="mgr-kv"><span>Sistema / Arquitetura</span><strong>${esc(platLabel)} (${esc(overview.os_arch)})</strong></div>
          <div class="mgr-kv"><span>Versão / Go</span><strong>v${esc(overview.version)} (${esc(overview.go_version)})</strong></div>
          <div class="mgr-kv"><span>Extrator CBR / RAR</span><strong style="color:var(--cyan)">${esc(overview.cbr_tool)}</strong></div>
          <div class="mgr-kv"><span>Pasta Cache CBR</span><strong style="font-family:monospace;font-size:11px">${esc(overview.cbr_cache_dir)}</strong></div>
          <div class="mgr-kv"><span>Capas na Fila (1-Worker)</span><strong>${overview.scan?.covers_pending || 0} pendentes (${overview.covers_count} prontas)</strong></div>
          <div class="mgr-kv"><span>Pastas Monitoradas</span><strong>${(overview.roots || []).length} pasta(s)</strong></div>
        </div>
      </section>
    `;
  }

  function renderFoldersTab() {
    const roots = overview.roots || [];
    const cur = browseData?.current_path || '';
    const parent = browseData?.parent_path || '';
    const items = browseData?.items || [];

    return `
      <section class="stats-panel">
        <div class="stats-panel-title"><span>📌 Pastas Monitoradas Ativas (${roots.length})</span></div>
        ${roots.length === 0 ? `<div style="font-size:12px;color:var(--text-muted)">Nenhuma pasta monitorada ainda. Escolha uma abaixo!</div>` : roots.map((r) => `
          <div class="root-row">
            <span style="overflow:hidden;text-overflow:ellipsis;white-space:nowrap">${esc(r.path)}</span>
            <button class="btn-danger" style="padding:4px 9px;font-size:11px" data-mgr-del-root="${r.id}">Remover</button>
          </div>
        `).join('')}
      </section>

      <section class="stats-panel">
        <div class="stats-panel-title" style="flex-wrap:wrap;gap:6px">
          <span>📁 Explorador de Discos &amp; Pastas</span>
          <span style="font-family:monospace;font-size:11px;color:var(--cyan)">${esc(cur || '💾 Todos os Discos / Volumes')}</span>
        </div>

        <div style="display:flex;gap:6px;margin-bottom:10px;flex-wrap:wrap">
          ${cur ? `<button class="chip-control-btn" id="btn-browse-volumes">💾 Todos os Discos</button>` : ''}
          ${cur ? `<button class="chip-control-btn" id="btn-browse-up">⬆️ Subir nível</button>` : ''}
          ${cur && !(cur.length <= 3 && cur.includes(':')) && !browseData?.is_monitored ? `<button class="btn-cyan" id="btn-add-cur-folder" style="width:auto;padding:5px 12px;font-size:11.5px">+ Monitorar esta pasta</button>` : ''}
          ${cur && browseData?.is_monitored ? `<span class="meta-pill" style="color:#10B981;border-color:#10B981">✓ Pasta já monitorada</span>` : ''}
        </div>

        ${items.length === 0 ? `<div style="font-size:12px;color:var(--text-muted);padding:12px 0">Nenhuma subpasta neste diretório.</div>` : `
          <div style="display:flex;flex-direction:column;gap:6px">
            ${items.map((it) => `
              <div class="mgr-folder-row">
                <button class="mgr-folder-open" data-open-dir="${esc(it.path)}">
                  <span>${it.is_drive_root ? '💾' : '📂'}</span>
                  <div style="min-width:0;text-align:left">
                    <div style="font-size:13px;font-weight:700;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">${esc(it.name)}</div>
                    <div style="font-size:11px;color:var(--text-muted)">${it.is_drive_root ? 'Clique para abrir a unidade e escolher a pasta de mangás' : `${it.subdirs} subpastas • ${it.books} arquivos/imagens`}</div>
                  </div>
                </button>
                ${it.is_drive_root
                  ? `<button class="chip-control-btn" data-open-dir="${esc(it.path)}">Abrir ▸</button>`
                  : (it.is_monitored
                    ? `<span class="meta-pill" style="color:#10B981;border-color:rgba(16,185,129,0.45)">✓ Monitorada</span>`
                    : `<button class="chip-control-btn highlight" data-add-dir="${esc(it.path)}">+ Adicionar</button>`)}
              </div>
            `).join('')}
          </div>
        `}
      </section>
    `;
  }

  function renderLogsTab() {
    return `
      <section class="stats-panel">
        <div class="stats-panel-title" style="flex-wrap:wrap;gap:8px">
          <span>📜 Logs em Memória (RAM Ring Buffer)</span>
          <div style="display:flex;gap:5px">
            ${[['all','Todos'],['scan','Scan'],['warn','Alertas']].map(([id, lbl]) => `
              <button class="chip-control-btn ${logFilter === id ? 'highlight' : ''}" data-log-f="${id}">${lbl}</button>
            `).join('')}
            <button class="chip-control-btn" id="btn-clear-logs">🧹 Limpar</button>
          </div>
        </div>
        <div class="mgr-log-console">
          ${logsData.length === 0 ? `<div style="color:var(--text-muted)">Sem registros neste filtro.</div>` : logsData.map((l) => {
            const color = l.level === 'error' ? '#FDA4AF' : l.level === 'warn' ? '#F59E0B' : l.level === 'scan' ? '#00E5FF' : '#CBD5E1';
            return `<div class="mgr-log-line" style="color:${color}"><span style="color:#64748B">[${esc(l.timestamp)}]</span> ${esc(l.message)}</div>`;
          }).join('')}
        </div>
      </section>
    `;
  }

  function renderAccessTab(h, isPC) {
    const port = location.port ? `:${location.port}` : '';
    const ips = h.lan_ips || [];
    const preferredIP = ips.find((x) => x.startsWith('192.168.')) || ips.find((x) => x.startsWith('10.')) || ips[0];
    const primaryLan = preferredIP ? `http://${preferredIP}${port}` : location.origin;
    const qrSvg = makeQrSvg(primaryLan);

    return `
      <section class="stats-panel">
        <div class="stats-panel-title"><span>📱 Acesso Rápido pelo Celular / Tablet</span></div>
        <div style="display:flex;gap:14px;align-items:center;flex-wrap:wrap">
          <div class="mgr-qr-box">${qrSvg}</div>
          <div style="flex:1;min-width:210px;display:flex;flex-direction:column;gap:8px">
            <div style="font-size:12.5px;color:var(--text-secondary)">
              Escaneie o QR Code na mesma rede Wi-Fi para abrir o SENTRYweb direto no celular:
            </div>
            ${ips.map((ip) => {
              const u = `http://${ip}${port}`;
              return `<div class="root-row" style="margin:0">
                <span style="color:var(--cyan)">${esc(u)}</span>
                <button class="chip-control-btn" data-copy-url="${esc(u)}">Copiar</button>
              </div>`;
            }).join('')}
            <div style="font-size:11px;color:var(--text-muted)">
              ${isPC
                ? 'No PC Windows, você também pode clicar com o botão direito no ícone da bandeja perto do relógio para copiar o link.'
                : `Dica HTTPS (PWA + Wake Lock): rode <code>tailscale serve --bg ${location.port || '8080'}</code> no Pi 3.`}
            </div>
          </div>
        </div>
      </section>

      <section class="stats-panel">
        <div class="stats-panel-title"><span>🛡️ Proteção Anti-Cópia &amp; Anti-Impressão</span></div>
        <div class="setting-row" style="padding:4px 0;border-top:none">
          <div class="setting-info">
            <div class="setting-title">Bloquear cópia, toque longo e impressão</div>
            <div class="setting-desc">
              Impede o menu "Copiar / Baixar imagem" ao segurar no celular, bloqueia clique direito, arrastar imagem, Ctrl+S, Ctrl+C, Ctrl+P e anula impressão/PDF.
            </div>
          </div>
          <label class="toggle-switch">
            <input type="checkbox" id="toggle-content-protection" ${overview.content_protection ? 'checked' : ''} />
            <span class="toggle-slider"></span>
          </label>
        </div>
      </section>

      <section class="stats-panel">
        <div class="stats-panel-title"><span>🔐 Proteção por PIN do Gerenciador</span></div>
        <p style="font-size:12px;color:var(--text-secondary);margin:0 0 12px">
          Opcional: protege o painel SENTRYmanager (logs, pastas e reinício) com um PIN de 4–16 caracteres sem atrapalhar a leitura normal na estante.
        </p>
        <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:10px">
          <span style="font-size:13px;font-weight:700">Status atual: ${overview.pin_enabled ? '<span style="color:#10B981">✓ PIN Ativo</span>' : '<span style="color:var(--text-muted)">Desativado</span>'}</span>
          ${overview.pin_enabled ? `<button class="btn-danger" id="btn-disable-pin" style="padding:6px 12px;font-size:12px">Desativar PIN</button>` : ''}
        </div>
        <div style="display:flex;gap:8px">
          <input type="password" class="input-oled" id="new-pin-input" placeholder="Novo PIN (4 a 16 dígitos)" />
          <button class="btn-cyan" id="btn-save-pin" style="width:auto;padding:0 16px;white-space:nowrap">Salvar PIN</button>
        </div>
      </section>
    `;
  }

  function bindEvents() {
    root.querySelector('#mgr-back').onclick = () => { window.location.hash = '#/settings'; };

    root.querySelectorAll('[data-mgr-tab]').forEach((btn) => {
      btn.onclick = async () => {
        activeTab = btn.dataset.mgrTab;
        if (activeTab === 'folders') {
          try { browseData = await api.managerBrowse(browsePath); } catch {}
        }
        if (activeTab === 'logs') {
          try { logsData = (await api.managerLogs(logFilter)).entries || []; } catch {}
        }
        paint();
      };
    });

    root.querySelector('#mgr-scan-btn').onclick = async () => {
      try {
        await api.startScan();
        state.libraryCache = null;
        showToast('🔄 Scan incremental iniciado!');
        setTimeout(() => refreshAll(true), 600);
      } catch (err) { showToast(err.message); }
    };

    root.querySelector('#mgr-restart-btn').onclick = () => {
      openModal(`
        <div class="dialog-title"><span>⚡ Reiniciar Servidor?</span><button id="dlg-x">✕</button></div>
        <p style="font-size:13px;color:var(--text-secondary);margin:0 0 14px">
          No CasaOS (Docker) ou <code>systemd</code>, o serviço fecha de forma limpa (salvando o SQLite) e volta online sozinho em ~2 segundos.
        </p>
        <div style="display:flex;gap:8px">
          <button class="btn-secondary" id="dlg-cancel" style="flex:1">Cancelar</button>
          <button class="btn-cyan" id="dlg-confirm" style="flex:1">Reiniciar Agora</button>
        </div>
      `, (dlg) => {
        dlg.querySelector('#dlg-x').onclick = closeModal;
        dlg.querySelector('#dlg-cancel').onclick = closeModal;
        dlg.querySelector('#dlg-confirm').onclick = async () => {
          closeModal();
          try {
            await api.managerRestart();
            showToast('⚡ Reiniciando servidor... reconectando em 3s');
            setTimeout(() => refreshAll(true), 3200);
          } catch (err) { showToast(err.message); }
        };
      });
    };

    // Overview quick actions
    root.querySelector('#act-clear-cbr')?.addEventListener('click', async () => {
      try {
        await api.managerClearCBR();
        showToast('🧹 Cache CBR em RAM limpo!');
        await refreshAll(true);
      } catch (err) { showToast(err.message); }
    });
    root.querySelector('#act-optimize-db')?.addEventListener('click', async () => {
      try {
        await api.managerOptimizeDB();
        showToast('🗜️ SQLite otimizado (WAL Checkpoint + VACUUM)!');
        await refreshAll(true);
      } catch (err) { showToast(err.message); }
    });
    root.querySelector('#act-clear-covers')?.addEventListener('click', async () => {
      try {
        const res = await api.clearCovers();
        state.libraryCache = null;
        showToast(`🖼️ ${res.removed} capas limpas — regenerando em 2º plano`);
        await refreshAll(true);
      } catch (err) { showToast(err.message); }
    });
    root.querySelector('#act-backup')?.addEventListener('click', () => {
      window.location.href = '/api/backup';
    });

    // Folder explorer
    root.querySelector('#btn-browse-volumes')?.addEventListener('click', async () => {
      browsePath = '__volumes__';
      browseData = await api.managerBrowse(browsePath);
      paint();
    });
    root.querySelector('#btn-browse-up')?.addEventListener('click', async () => {
      browsePath = browseData?.parent_path || '__volumes__';
      browseData = await api.managerBrowse(browsePath);
      paint();
    });
    root.querySelector('#btn-add-cur-folder')?.addEventListener('click', async () => {
      if (!browseData?.current_path) return;
      try {
        await api.addRoot(browseData.current_path);
        state.libraryCache = null;
        showToast('📁 Pasta adicionada! Scan iniciado.');
        browseData = await api.managerBrowse(browsePath);
        await refreshAll(true);
      } catch (err) { showToast(err.message); }
    });
    root.querySelectorAll('[data-open-dir]').forEach((b) => {
      b.onclick = async () => {
        browsePath = b.dataset.openDir;
        try {
          browseData = await api.managerBrowse(browsePath);
          paint();
        } catch (err) { showToast(err.message); }
      };
    });
    root.querySelectorAll('[data-add-dir]').forEach((b) => {
      b.onclick = async () => {
        try {
          await api.addRoot(b.dataset.addDir);
          state.libraryCache = null;
          showToast('📁 Pasta adicionada! Scan iniciado.');
          browseData = await api.managerBrowse(browsePath);
          await refreshAll(true);
        } catch (err) { showToast(err.message); }
      };
    });
    root.querySelectorAll('[data-mgr-del-root]').forEach((b) => {
      b.onclick = async () => {
        try {
          await api.deleteRoot(b.dataset.mgrDelRoot);
          state.libraryCache = null;
          showToast('Pasta removida');
          browseData = await api.managerBrowse(browsePath);
          await refreshAll(true);
        } catch (err) { showToast(err.message); }
      };
    });

    // Logs
    root.querySelectorAll('[data-log-f]').forEach((b) => {
      b.onclick = async () => {
        logFilter = b.dataset.logF;
        logsData = (await api.managerLogs(logFilter)).entries || [];
        paint();
      };
    });
    root.querySelector('#btn-clear-logs')?.addEventListener('click', async () => {
      await api.managerClearLogs();
      logsData = (await api.managerLogs(logFilter)).entries || [];
      paint();
    });

    // Content Protection toggle (anti-copy / anti-print)
    root.querySelector('#toggle-content-protection')?.addEventListener('change', async (e) => {
      const enabled = e.target.checked;
      try {
        await api.managerSetProtection(enabled);
        state.settings.content_protection = enabled ? 'true' : 'false';
        applyContentProtection(enabled);
        showToast(enabled ? '🛡️ Proteção anti-cópia e anti-impressão ATIVADA' : 'Proteção anti-cópia desativada');
      } catch (err) {
        e.target.checked = !enabled;
        showToast(err.message);
      }
    });

    // Access & PIN
    root.querySelectorAll('[data-copy-url]').forEach((b) => {
      b.onclick = () => {
        navigator.clipboard?.writeText(b.dataset.copyUrl).then(() => showToast('Link copiado!')).catch(() => {});
      };
    });
    root.querySelector('#btn-save-pin')?.addEventListener('click', async () => {
      const pin = root.querySelector('#new-pin-input')?.value.trim() || '';
      try {
        await api.managerSetPin(true, pin);
        sessionStorage.setItem('sentry_mgr_pin', pin);
        showToast('🔐 PIN ativado com sucesso!');
        await refreshAll(true);
      } catch (err) { showToast(err.message); }
    });
    root.querySelector('#btn-disable-pin')?.addEventListener('click', async () => {
      try {
        await api.managerSetPin(false, '');
        sessionStorage.removeItem('sentry_mgr_pin');
        showToast('PIN desativado');
        await refreshAll(true);
      } catch (err) { showToast(err.message); }
    });
  }

  await refreshAll(false);
  pollTimer = setInterval(() => {
    if (!destroyed && (activeTab === 'overview' || activeTab === 'logs')) {
      refreshAll(true);
    }
  }, 4000);

  return () => {
    destroyed = true;
    clearInterval(pollTimer);
  };
}
