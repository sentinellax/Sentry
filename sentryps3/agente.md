# SENTRYps3 — Guia de Contexto e Regras do Agente (`agente.md`)

> **Última versão estável compilada e testada no PS3 real + RPCS3:** **`v1.7.3`** (`SFO_VER = 01.73`)
> **Workspace do projeto:** `C:\Users\Michel\.gemini\antigravity\scratch\ps3_cbz_reader`
> **Idioma de comunicação com o usuário:** Português (PT-BR), conciso e direto.

---

## 1. Visão Geral do Projeto
- **Nome:** **SENTRYps3** — Leitor nativo de quadrinhos, mangás e webtoons para **PlayStation 3 (CFW / HEN)** escrito em **C** (PSL1GHT / Tiny3D / RSX / Cell PPU+SPU).
- **Identidade PKG:** `APPID: SNTR00001` | `CONTENTID: UP0001-SNTR00001_00-0000000000000000`
- **Referência Visual / Funcional (SOMENTE LEITURA):**
  - App Android irmão **SENTRYdroid** em `L:\APK\CoverDroid` e `L:\APK\agente.md`.
  - **REGRA ABSOLUTA:** **NUNCA modificar nada dentro de `L:\APK`**.
- **Backup de restauração:** `_backup_v1.4.4/` dentro do workspace.

---

## 2. Build (Docker) e Deploy Obrigatório nos 2 Alvos

### 2.1 Compilação via Docker (`ps3dev-pkgi:latest`)
```powershell
docker run --rm -v "C:\Users\Michel\.gemini\antigravity\scratch\ps3_cbz_reader:/src" -w /src ps3dev-pkgi:latest make pkg
```
- Sempre incrementar `VERSION` e `SFO_VER` no `Makefile` (próxima versão: `1.6.6` / `01.66`).
- Saídas geradas na raiz: `EBOOT.BIN`, `PARAM.SFO`, `SENTRYps3_vX.Y.Z.pkg` e alias `SENTRYps3.pkg`.
- Mover `.pkg` antigos para `releases/` para manter a raiz limpa.

### 2.2 Deploy Obrigatório (SEMPRE atualizar os dois alvos)
1. **RPCS3 (PC):** `C:\Users\Michel\Desktop\Nova pasta (3)\dev_hdd0\game\SNTR00001`
   - Copiar `EBOOT.BIN` → `USRDIR\EBOOT.BIN`
   - Copiar `PARAM.SFO`, `pkg\ICON0.PNG`, `pkg\PIC1.PNG` → raiz de `SNTR00001\`
2. **PS3 Físico (LAN):** IP **`192.168.0.205`** (FTP porta `21` anônimo + webMAN MOD HTTP porta `80`)
   - Verificar se está online (`http://192.168.0.205/` → HTTP 200).
   - Enviar via FTP binário passivo:
     - `EBOOT.BIN` → `/dev_hdd0/game/SNTR00001/USRDIR/EBOOT.BIN`
     - `PARAM.SFO` → `/dev_hdd0/game/SNTR00001/PARAM.SFO`
     - `SENTRYps3_vX.Y.Z.pkg` → `/dev_hdd0/packages/SENTRYps3_vX.Y.Z.pkg`
     - `SENTRYps3.pkg` → `/dev_hdd0/packages/SENTRYps3.pkg`
   - Enviar notificação na XMB: `http://192.168.0.205/popup.ps3/SENTRYps3%20vX.Y.Z%20atualizado!`

---

## 3. Arquitetura dos Módulos (`source/` e `include/`)

| Módulo | Responsabilidade |
| --- | --- |
| `main.c` | Loop 60 FPS, UI OLED Navy (`#0E1525` → `#07090F` → `#040509` + halos ciano/roxo), 5 abas (`Estante`, `Histórico`, `Central`, `Explorar`, `Ajustes`), carrossel "Em Andamento" (3 cards), grade 7×2 (14 cards), tela de Detalhes + Sinopse (15px com auto-scroll suave 60fps), Leitor com barra de 5 botões (`Modo`, `Fit`, `Marcar Lido`, `Sumário`, `Música`) + modal flutuante MP3, modais SENTRYweb/SMB + teclado QWERTY virtual. |
| `renderer.c` / `renderer.h` | Engine Tiny3D 2D RSX com **pool fixo de 96 MB VRAM** (fallback seguro para 48 MB): **6 slots × 16 MB** no modo paginado (`Ocidental`, `Mangá`, `Dupla 16:9`) ou **12 slots × 8 MB** no Webtoon Streaming (`keep_top=-640`, `keep_bot=+860`), prefetch PPU multi-thread (`+1`, `+2`, `-1`). |
| `cbz_loader.c` / `cbz_spu.c` | Leitor CBZ/ZIP/imagens com JPEG, PNG, **WebP nativo** (`third_party/libwebp/libwebpdecoder.a`), auto-crop de margens e aceleração SPU quando disponível. |
| `sentry_data.c` / `sentry_data.h` | Biblioteca local + rede, persistência JSON (`USRDIR/data/sentry_state.json`), **16 conquistas** (1:1 SENTRYdroid) com pop-up estilo Steam + vibração DualShock 3, **cache LRU de 64 capas na VRAM** (10 MB) + cache persistente em disco `.sntc` (`USRDIR/cache/`, textura bruta ARGB8888 136×192). |
| `sentry_audio.c` / `sentry_audio.h` | Player MP3 de fundo nativo (`<audio/audio.h>` + `third_party/dr_libs/dr_mp3.h`). Escaneia pasta customizada (`START` no Explorar) + `/dev_hdd0/MUSIC`, `/dev_hdd0/music`, `USRDIR/music`, `/dev_usb000/MUSIC`. **Pré-carrega a faixa atual em RAM (até 16 MB)** via `drmp3_init_memory()` (zero disputa de HD com o CBZ) + ring buffer `AUDIO_BLOCK_32` mantendo **16 blocos (~85 ms)** sempre cheios à frente do `readIndex`, thread PPU prioridade `500`. |
| `sentry_extfs.c` / `sentry_extfs.h` | Suporte somente-leitura para USB **NTFS / exFAT / ext2-4** (`third_party/ps3ntfs/libntfs_ext.a` + `libfatfs.a`). **Desligado por padrão** em Ajustes (`0 ms` de impacto no boot quando OFF). |
| `sentry_net.c` / `sentry_smb.c` | Cliente **SENTRYweb** (HTTP puro porta 80 + `/api/stats` + progresso de capítulo) e **SMBv2/v3** nativo (`libsmb2`). |
| `sentry_meta.c` | Tradução assíncrona de sinopses em thread PPU separada via HTTP puro (`translate.googleapis.com:80`) + cache em HDD. |
| `sentry_i18n.c` / `sentry_i18n.h` | **6 idiomas 100% traduzidos** (`PT-BR`, `EN`, `ES`, `IT`, `FR`, `DE`): todas as abas, filtros, detalhes, modos, ajustes, **16 conquistas**, **8 perfis de leitor**, barra do leitor, modal MP3 e rodapés. Apenas caracteres ASCII/Latin-1 (compatível com atlas FreeType). |
| `ui_gfx.c` / `ui_font.c` | Primitivas SDF na VRAM (1,5 MB) + atlas FreeType TTF (4 MB) com suporte a marquee horizontal (`ui_font_draw_marquee_vcentered_z`) e scroll vertical suave (`ui_font_draw_wrapped_smooth_z`). |

---

## 4. Armadilhas Críticas do Hardware PS3 (NÃO REINTRODUZIR!)

1. **NUNCA adicionar SSL/TLS (`libcurl+polarssl` ou `mbedtls`):** ambos travam/congelam o console PS3 real. Manter **100% HTTP puro porta 80** em `sentry_net.c` e `sentry_meta.c`.
2. **`libaudio` `readIndex` é `u64` Big-Endian:** `audioPortConfig.readIndex` aponta para um `volatile u64` em Cell BE (ler como `u32` sempre retorna `0`!). Sincronizar sempre com `audioCreateNotifyEventQueue` + `sysEventQueueReceive`.
3. **Filesystem do PS3 é case-sensitive:** `/dev_hdd0/MUSIC` e `/dev_hdd0/music` são pastas diferentes (sempre escanear ambas).
4. **Orçamento de Memória Segura (HEN/CFW + webMAN MOD + XMB In-Game):**
   - **VRAM RSX:** ~135 MB de 256 MB usados (~120 MB livres para XMB/webMAN). Evitar passar de ~150 MB.
   - **RAM XDR:** ~35 MB de ~213 MB úteis (~175 MB livres).
5. **Macros PSL1GHT:** usar `SYS_MUTEX_ATTR_NOT_RECURSIVE` / `SYS_MUTEX_ATTR_NOT_PSHARED`, `dent.d_type == 1` para diretórios, e `-UWEBP_USE_THREAD` se recompilar `libwebp`.
6. **XMB Assets:** `pkg/ICON0.PNG` (`320×176`, ícone oficial SENTRY) e `pkg/PIC1.PNG` (`1920×1080`, wallpaper mangá).

---

## 5. Estado Atual dos Recursos (`v1.6.5`)
- ✅ Leitor CBZ/ZIP/JPG/PNG/WebP com modos `Ocidental`, `Mangá`, `Dupla 16:9`, `Webtoon` (scroll infinito + 12 slots VRAM anti-pulo)
- ✅ VRAM Turbo `96 MB` (6 páginas / 12 fatias Webtoon) + `64` capas em VRAM + cache `.sntc` em disco
- ✅ Player MP3 nativo em RAM (zero engasgos) + botão `Música` com playlist flutuante no Leitor + pasta customizada (`START` no Explorar)
- ✅ USB NTFS / exFAT / ext2-4 opcional (OFF por padrão)
- ✅ SENTRYweb (HTTP) + SMBv2/v3 (`libsmb2`) + teclado QWERTY virtual
- ✅ 6 idiomas (`PT`, `EN`, `ES`, `IT`, `FR`, `DE`) em 100% da interface, 16 conquistas e tradução automática de sinopses
- ✅ Menu de Ajustes com etiquetas de categoria (`GERAL`, `MIDIA`, `USB`, `LEITOR`, `REDE`, `SIST.`), barra de rolagem vertical, dica contextual e aviso `v Mais X opcoes abaixo`
