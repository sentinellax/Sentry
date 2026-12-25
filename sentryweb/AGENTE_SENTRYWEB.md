# 🛡️ SENTRYweb — Documento Oficial de Contexto do Agente (`AGENTE_SENTRYWEB.md`)

> **Instrução para o Agente na nova conversa:**
> Leia este arquivo inteiro antes de qualquer alteração. Ele consolida toda a arquitetura, regras inegociáveis, decisões de UX/segurança, histórico de melhorias, ambiente de build e backlog do **SENTRYweb** para continuidade imediata com **economia máxima de tokens**.
>
> - **Diretório raiz do projeto:** `L:\APK\PI3 SENTRYweb` *(manter TUDO dentro desta pasta)*
> - **Especificação original:** `L:\APK\SENTRYweb_SPEC.md`
> - **Projeto Android irmão (SOMENTE LEITURA — NUNCA MODIFICAR):** `L:\APK\CoverDroid` (contexto em `L:\APK\agente.md`)

---

## 📌 1. Visão Geral & Ambiente Isolado

- **O que é o SENTRYweb:** Servidor web self-hosted de mangás, HQs, PDFs e EPUBs com paridade visual e funcional **1:1 com o SENTRYdroid (`v1.8.9.0`)**, tema OLED puro (`#000000` / `#0F1115` / `#00E5FF`), 10 idiomas, 16 conquistas (4×4), pop-up estilo Steam, resposta tátil, multi-perfil (`X-Sentry-User`) e offload de renderização para o navegador do cliente.
- **Compilador Go Portátil (100% isolado no projeto):**
  - `GOROOT`: `L:\APK\PI3 SENTRYweb\.toolchain\go` (`go1.24.13 windows/amd64`)
  - `GOPATH`: `L:\APK\PI3 SENTRYweb\.toolchain\gopath`
  - `GOCACHE`: `L:\APK\PI3 SENTRYweb\.toolchain\gocache`
  - **Zero CGO (`CGO_ENABLED=0`)** usando `modernc.org/sqlite` e `golang.org/x/image`.
- **Alvos de Build (`.\scripts\build-pi3.ps1`):**
  1. `dist\SENTRYweb.exe` — **Edição Desktop Portátil Windows** (`-ldflags="-H=windowsgui -s -w"`, ícone oficial embutido via `rsrc_windows_amd64.syso`, Bandeja do Sistema nativa Win32 sem console preto, abre navegador sozinho, single-instance mutex, fallback automático de porta `8080..8099`, opção *Iniciar com o Windows* via HKCU Run).
  2. `dist\sentryweb-linux-armv7` — Raspberry Pi 3 32-bit (`GOOS=linux GOARCH=arm GOARM=7`).
  3. `dist\sentryweb-linux-arm64` — Raspberry Pi 3 64-bit (`GOOS=linux GOARCH=arm64`).
- **Deploy Rápido no Raspberry Pi 3 (CasaOS):**
  - Configurado em `scripts\pi3-config.json` (`sentinela@192.168.0.100`, porta `8080`, biblioteca padrão `/DATA/Downloads/Mangas`, dados `/DATA/AppData/sentryweb`).
  - Janela GUI Windows: **`Atualizar_Pi3.bat`** (`scripts\deploy-pi3-gui.ps1`) → cross-compila no Windows em ~4s, envia via SSH/SCP e reconstrói container Alpine via `Dockerfile.prebuilt` em ~3s (sem gastar a RAM de 1 GB do Pi 3 compilando Go!).
  - Volumes montados automaticamente no container (somente leitura `:ro` para mídia): `/library:ro`, `/mnt:/mnt:ro`, `/media:/media:ro` e `/data` (gravável para `sentry.db`, capas e avatar) + `tmpfs` `/tmp/cbr_cache:size=64m`.

---

## 🗂️ 2. Mapa da Arquitetura do Código

### Backend Go
- `main.go` — Entrypoint, `//go:embed all:web`, flags/env vars (`SENTRY_PORT`, `SENTRY_DATA_DIR`, `SENTRY_DEFAULT_LIBRARY`, `SENTRY_CBR_TMP`, `-no-browser`, `-no-tray`), `listenWithFallback`, single-instance Windows, limpeza de séries órfãs quando `roots == 0`.
- `internal/db/db.go` — SQLite `WAL` + `synchronous=NORMAL` + `temp_store=MEMORY` + `cache_size=-8000` + `busy_timeout=5000`. Tabelas globais (`library_roots`, `series`, `chapters`, `settings`) + tabelas multi-perfil (`users`, `user_series_state`, `user_chapter_progress`, `user_settings`, `user_achievements`, `reading_sessions` com `user_id`), com migração automática dos dados legados para o perfil `"default"`.
- `internal/natural/natural.go` — `NaturalOrderComparator` (1:1 com Android), suporte a `.jpg/.jpeg/.png/.webp/.avif/.jxl/.gif/.bmp` e filtro de arquivos ocultos (`__MACOSX`, `.DS_Store`, `Thumbs.db`).
- `internal/archive/`
  - `cbz.go` — Leitura direta de ZIP em memória + detecção de subpastas internas como capítulos (`cbz_subfolders`).
  - `cbr.go` — Extração sob demanda via `unrar` / `bsdtar` / `7z` (também detecta `unrar.exe`/`7z.exe` portáteis ao lado do `.exe`) + cache LRU em RAM (`/tmp/cbr_cache` / `/dev/shm`, teto de **64 MB**).
  - `epub.go` — Parser OPF / NCX / Spine / TOC + extração em memória de assets internos.
  - `archive.go` — Fachada unificada CBZ / CBR / IMG / EPUB (incluindo MIME `image/avif` e `image/jxl`).
- `internal/covers/covers.go` — **1 único worker** gerando miniaturas `300×450px` JPEG (q=82) + preenchimento gratuito do `page_count` de CBR ao gerar capa + upload de capa (`POST /api/chapters/:id/cover`) gerada no cliente (`pdf.js` para PDFs e `<canvas>` via `generateAndUploadChapterCover` para `.avif`/`.jxl`).
- `internal/scanner/scanner.go` — Scanner incremental ultra-rápido:
  - Cache incremental por `file_path` (`FileSize` + `FileMtime`): pula instantaneamente arquivos inalterados (0 aberturas de disco).
  - Transação SQLite em lote por série + prioridade para capas das obras.
  - Cancelamento imediato via `context.Context` (`StopAndWait()`) ao adicionar/remover pastas.
  - `pruneMissing` estrito: remove tudo que estiver fora das `library_roots` ativas + bloqueio de pastas de sistema (`Windows`, `Program Files`, `AppData`, etc.) + limite de profundidade (`depth <= 3`).
- `internal/metadata/metadata.go` — AniList GraphQL → MangaDex (PT-BR) → MyAnimeList (Jikan), precisão por subtítulo, tags `[al:ID]` / `[mal:ID]` / UUID, detecção automática de inglês (`looksEnglish`) e tradução PT-BR via Google POST (`sl=en&tl=pt-BR`) com fallback MyMemory API.
- `internal/stats/stats.go` — Estatísticas reais de `reading_sessions` (nunca somando Unix timestamps!), streak, heatmap 30 dias, perfil dinâmico, **16 conquistas exatas** (com inicialização silenciosa), favoritos com tempo real e filtro opcional de obras ocultas (`ComputeWithOptions`).
- `internal/applog/applog.go` — Ring-buffer de 200 linhas de log em RAM (zero desgaste de cartão SD).
- `internal/sysinfo/` — `sysinfo.go`, `sysinfo_windows.go` (Win32 `GlobalMemoryStatusEx` + `GetSystemTimes` % real de CPU + nome real da CPU no Registro), `sysinfo_other.go` (Linux/Pi 3 `/sys/class/thermal/thermal_zone0/temp`, `/proc/loadavg`, `/proc/meminfo`, `/proc/device-tree/model`).
- `internal/tray/` — `tray_windows.go` (System Tray Win32 puro sem CGO, menu de contexto, clipboard LAN URL, autostart no Windows) e `tray_other.go` (stub Linux).
- `internal/api/`
  - `api.go` — Endpoints da biblioteca, séries, capítulos, progresso, histórico, stats, backup, settings, perfis (`/api/users`, `/api/users/:id`, `/api/users/verify` via header `X-Sentry-User` e `X-Sentry-User-Pin` opcional, com fallback automático para `"default"`) e `/api/chapters/:id/raw` (**suporta tanto `PDF` quanto `EPUB`** com `HTTP Byte-Range`, compatível com integração direta no SENTRYdroid!).
  - `manager.go` — Endpoints do `SENTRYmanager` (`/api/manager/overview`, `/logs`, `/clear-cbr`, `/optimize-db`, `/restart`, `/browse`, `/pin`, `/protection`), descoberta multi-disco no Linux (`listLinuxVolumes`: `/library`, `/DATA/*`, `/mnt/*`, `/media/*`, `/media/devmon/*` e volumes customizados do CasaOS) e proteção por PIN (`X-Sentry-Pin`).

### Frontend Vanilla ES Modules + PWA (`web/`)
- `web/index.html`, `web/manifest.json`, `web/sw.js` *(atualmente `CACHE_NAME = 'sentryweb-shell-v18'` — **sempre incrementar** ao editar arquivos estáticos JS/CSS/HTML!)*
- `web/icon-512.png`, `web/icon.svg`, `web/icon.ico` + `web/js/icons.js` — Ícones oficiais 1:1 portados dos VectorDrawables do SENTRYdroid.
- `web/css/app.css` — Design system OLED completo, 5 pílulas ajustadas em 1 linha sem vazamento no mobile, carrossel compacto, caixa de sinopse padronizada (`116px` mobile / `152px` PC com scroll), marquee suave em títulos longos, página dupla no PC, badge `.hidden-badge` (`🙈`) e escudo anti-cópia/anti-impressão (`body.protect-content` + `@media print`).
- `web/js/shelf.js` — Estante, busca 0ms, carrossel `EM ANDAMENTO` com auto-scroll a cada **2,5s** + bolinhas indicadoras + pausa no hover/toque, marquee automático em títulos que não cabem, filtro `Formato: <sigla>`, ordenação independente por pílula, hidratação automática de capas `.avif`/`.jxl` em segundo plano, modal rápido com régua de 4 botões + ocultar/exibir (`🙈 Ocultar` / `👁️ Exibir`) e respeito ao switch `show_hidden`.
- `web/js/detail.js` — Banner hero, sinopse padronizada, busca/correção de metadados online, toggle `🙈 Ocultar` / `👁️ Exibir`, régua de 4 botões (com toggle `✓ Lido` 100%) e lista natural de capítulos.
- `web/js/reader.js`, `reader-pdf.js`, `reader-epub.js` — Leitor adaptativo para **PC (Monitor Horizontal = 2 páginas lado a lado auto; Monitor Vertical = 1 página inteira)** e Mobile, teclas `D` (Auto/2P/1P), `V` (Tela/Largura), `M` (RTL), `W` (Webtoon), `C` (Auto-Crop Canvas), `F` (Fullscreen), **Avanço Automático de Capítulo** (`pref_auto_advance_chapter` com debounce de 1s em toque/teclado/swipe LTR+RTL/overscroll Webtoon), `pdf.js` offline (`web/vendor/`), EPUB isolado com temas OLED/Escuro/Sépia/Claro, Dimmer Sistema/Manual, Wake Lock e gaveta sincronizada em tempo real.
- `web/js/stats.js`, `history.js` *(ambos filtram obras ocultas quando `show_hidden` está desativado)*, `settings.js` *(seletor de **Idioma do Aplicativo** em 10 idiomas `en, pt, es, it, fr, de, tr, ru, ko, ja` + detecção automática, switch **Exibir Obras Ocultas** com contador + card de **Perfil Ativo / Gerenciar Perfis**; sem campo público de pastas por segurança!)*, `i18n.js` *(dicionário completo de 10 idiomas + conquistas)*, `profiles.js` *(seletor **Quem está lendo?** e gestão de perfis com PIN opcional)*, `steam-popup.js`, `haptics.js`.
- `web/js/manager.js` — Painel `SENTRYmanager` (`#/manager`) com auto-detecção **`🖥️ Painel PC`** vs **`📊 Painel Pi 3`**, explorador multi-disco (`💾 Todos os Discos`), logs em RAM, QR Code offline (`web/vendor/qrcode.min.js`), trava de PIN e botão liga/desliga de **Proteção Anti-Cópia & Anti-Impressão**.

---

## 🛠️ 3. Como Compilar Rápido no Windows

Sempre que alterar qualquer arquivo `.go` ou `web/*`:
1. Se alterou `web/*`, incremente `CACHE_NAME` em `web/sw.js` (ex: `v18` → `v19`).
2. Se `SENTRYweb.exe` estiver aberto na bandeja do Windows, feche o processo antes de sobrescrever `dist\SENTRYweb.exe`.
3. Rode:
   ```powershell
   powershell -ExecutionPolicy Bypass -File "L:\APK\PI3 SENTRYweb\scripts\build-pi3.ps1"
   ```
4. Para enviar ao Raspberry Pi 3 do usuário, basta o usuário clicar em **`COMPILAR & ATUALIZAR PI 3 AGORA`** no **`L:\APK\PI3 SENTRYweb\Atualizar_Pi3.bat`**.

---

## 💡 4. Backlog / Lembretes Pendentes (NÃO executar sem pedido do usuário)

1. **Otimização Extra de RAM no Pi 3 (de ~79 MB `Go Sys` para ~25–35 MB RSS em repouso):**
   - O usuário pediu para **guardar e lembrar numa próxima ocasião** (não aplicar sem confirmar antes):
     - Ler `VmRSS` real de `/proc/self/status` no Linux para exibir a RAM física real ocupada no `SENTRYmanager` em vez do pico `mem.Sys`.
     - Chamar `debug.FreeOSMemory()` quando a fila do worker de capas esvaziar e ao concluir um scan.
     - Ajustar `GOGC=40` e `GOMEMLIMIT=128MiB` no `Dockerfile` / `Dockerfile.prebuilt` / `docker-compose.yml` (mantendo o cache do SQLite e o `tmpfs` de CBR intactos para **zero** leitura/escrita extra no cartão SD).
2. **Ideias futuras conversadas (apenas referência):**
   - Integração opcional com *Manga Scraper Pro* disparando `POST http://127.0.0.1:8080/api/scan` ao concluir downloads.
   - Publicação opcional no GitHub (lembrar de adicionar `scripts/pi3-config.json` ao `.gitignore` antes de tornar público).
   - *(Multi-perfil `X-Sentry-User` já implementado; evolução futura apenas se um dia precisar de login OAuth/High-Scale fora da LAN.)*
