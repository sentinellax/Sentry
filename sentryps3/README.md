# 🎮 SENTRYps3 (`v1.7.5.1` • `SFO_VER 01.75`)

Leitor homebrew nativo de alta performance para **PlayStation 3 (CFW e HEN)** escrito em **C** com **PSL1GHT** e **Tiny3D (RSX)**, aproveitando a arquitetura **Cell BE (PPU + SPU)** a **60 FPS** e com identidade visual **OLED Navy/Cyan** em paridade com o SENTRYdroid e SENTRYweb.

<p align="center">
  <img src="../docs/screenshots/sentryps3-shelf.png" alt="SENTRYps3 — Estante OLED" width="85%" />
</p>

---

## 📚 Formatos & Recursos Suportados

* **Quadrinhos / Mangás / Webtoons:** **`.sent` / `.sentr`** (formato nativo ultrarrápido com texturas DXT1 pré-fatiadas), `.cbz`, `.zip`, pastas de imagens (`.jpg`, `.png`, **`.webp` nativo** via `libwebp`).
* **E-books:** suporte a **`.epub`** integrado ao loader (`cbz_loader.c` / `main.c`).
* **Áudio de Fundo:** player **MP3 nativo** (`sentry_audio.c` + `dr_mp3.h`) com pré-carregamento em RAM (até 16 MB) para leitura sem engasgos.
* **Armazenamento:** HDD interno (`/dev_hdd0/`), pendrives FAT32 (`/dev_usb000/`) e suporte opcional (desligado por padrão em Ajustes) a **USB NTFS / exFAT / ext2-4** (`ps3ntfs`).
* **Rede Local:**
  * **Cliente SENTRYweb (HTTP puro porta 80):** carrega estante, capas e sincroniza progresso/estatísticas na LAN.
  * **Cliente SMBv2/v3 nativo (`libsmb2`):** lê pastas compartilhadas do PC/NAS diretamente no PS3, com teclado QWERTY virtual.

---

## ✨ Funcionalidades

* **5 Abas Principais:** `Estante`, `Histórico`, `Central`, `Explorar` e `Ajustes`.
* **Modos de Leitura:** `Ocidental (LTR)`, `Mangá (RTL)`, `Dupla 16:9` e **`Webtoon` (Streaming contínuo)** com auto-crop de bordas.
* **Motor Gráfico RSX (`renderer.c`):**
  * Pool fixo de **96 MB de VRAM** (fallback seguro para 48 MB): **6 slots × 16 MB** no modo paginado ou **12 slots × 8 MB** no Webtoon Streaming.
  * Prefetch multi-thread na PPU (`+1`, `+2`, `-1`) e liberação segura de VRAM (`rsxFree` adiado).
* **Cache de Capas:** Cache LRU de **64 capas na VRAM** (10 MB) + cache persistente em disco **`.sntc`** (`USRDIR/cache/`).
* **Central do Leitor & 16 Conquistas:** Paridade 1:1 com o SENTRYdroid, com pop-up estilo Steam e vibração no **DualShock 3**, além de **8 perfis de leitor** e persistência em `USRDIR/data/sentry_state.json`.
* **6 Idiomas + Tradução de Sinopses:** Interface completa em `PT-BR`, `EN`, `ES`, `IT`, `FR` e `DE`, com tradução assíncrona de sinopses em thread PPU separada.

---

## ⚡ Formato Nativo `.sent` / `.sentr` (DXT1 + Pré-Fatiado)

Para leitura instantânea no PlayStation 3 (eliminando o gargalo de decodificar JPEG/PNG/WebP na CPU), o **SENTRYps3 `v1.7.5`** introduz o formato próprio **`.sent`** / **`.sentr`** (`sent_loader.c` / `sent_loader.h`):

* **Header binário de 64 bytes** (`SENT`) + **TOC `O(1)`** (32 bytes por fatia física, separando página lógica de fatia).
* **Payloads DXT1 / BC1** (blocos 4×4, 8 bytes/bloco) alinhados a 128 bytes — enviados direto para a VRAM do RSX sem decodificação pesada.
* **Pré-fatiamento automático** múltiplo de 4 px para Webtoons contínuos sem costura.

### Conversor PC (`tools/sent_converter_go/` e `tools/convert_to_sent.py`)
* **Executável Windows (`SENTRY_Conversor.exe` — código em `tools/sent_converter_go/`):** conversor nativo em Go multi-thread (zero dependências, basta baixar na aba **Releases**).
* **Script Python (`tools/convert_to_sent.py`):** requer Python 3 + Pillow (`pip install pillow`):
```bash
python tools/convert_to_sent.py entrada.cbz saida.sent --webtoon --max-w 1280 --slice-h 1024
python tools/convert_to_sent.py pasta_imagens/ saida.sentr --webtoon --rtl
```
> 📖 Veja também o guia completo em [`GUIA_SENTRYps3.html`](./GUIA_SENTRYps3.html).

---

## 🗂️ Arquitetura (`source/` e `include/`)

| Módulo | Responsabilidade |
| :--- | :--- |
| `main.c` | Loop 60 FPS, UI OLED, 5 abas, carrossel "Em Andamento", grade, Detalhes + Sinopse, Leitor (5 botões + modal MP3) e modais SENTRYweb/SMB + teclado QWERTY |
| `renderer.c` / `renderer.h` | Engine Tiny3D 2D RSX, pool de 96 MB VRAM, Webtoon Streaming e prefetch PPU |
| `cbz_loader.c` / `cbz_spu.c` | Leitor CBZ/ZIP/EPUB/imagens (JPEG, PNG, WebP), Natural Sort, auto-crop e aceleração SPU |
| `sent_loader.c` / `sent_loader.h` | Leitor nativo **`.sent` / `.sentr`** (TOC `O(1)`, payloads DXT1/BC1 alinhados a 128 bytes) |
| `spu_dxt1.c` / `spu/` | Compressão/processamento **DXT1 acelerado na SPU** do Cell BE (`dxt1_spu.bin`) |
| `sentry_data.c` / `sentry_data.h` | Biblioteca local + rede, JSON (`sentry_state.json`), 16 conquistas, cache LRU de capas + `.sntc` |
| `sentry_audio.c` / `sentry_audio.h` | Player MP3 nativo em RAM (`libaudio` + `dr_mp3.h`) com ring buffer dedicado |
| `sentry_extfs.c` / `sentry_extfs.h` | Leitura USB NTFS / exFAT / ext2-4 (`libntfs_ext.a` + `libfatfs.a`) |
| `sentry_net.c` / `sentry_smb.c` | Cliente SENTRYweb (HTTP porta 80) e SMBv2/v3 (`libsmb2`) |
| `sentry_meta.c` | Tradução assíncrona de sinopses em thread PPU separada |
| `sentry_i18n.c` / `sentry_i18n.h` | Tradução completa em 6 idiomas (`PT-BR`, `EN`, `ES`, `IT`, `FR`, `DE`) |
| `ui_gfx.c` / `ui_font.c` | Primitivas SDF na VRAM e atlas FreeType TTF com marquee e scroll suave |

---

## 🎮 Controles (DualShock 3)

### Estante / File Browser
| Botão | Ação |
| :--- | :--- |
| `D-Pad` | Navegar na grade/lista |
| `L1 / R1` | Alternar abas / pular página |
| `L2 / R2` | Alternar pílulas de status |
| `X` (Cross) | Abrir obra, pasta ou arquivo |
| `O` (Circle) | Voltar ao diretório pai / tela anterior |
| `Triângulo` | Menu da Obra / Atualizar diretório |
| `Quadrado` | Filtro de formato |
| `START` | Retomar última leitura |

### Leitor
| Botão | Ação |
| :--- | :--- |
| `Analógico Esquerdo` | **Pan** (Paginado com zoom) / **Scroll Vertical Contínuo** (Webtoon) |
| `L2 / R2` (ou `Analógico Direito`) | **Zoom suave** |
| `R1 / L1` (ou `D-Pad Esq/Dir`) | **Próxima / Anterior página** (respeita LTR ou Mangá RTL) |
| `Triângulo` | **Girar / Mudar orientação da tela** (`0° / 90° / 180° / 270°`) |
| `Quadrado` | **Alternar Ajuste (Fit)** |
| `SELECT` | **Alternar Modo de Leitura** (`Ocidental`, `Mangá`, `Dupla 16:9`, `Webtoon`) |
| `L3 / R3` | **Resetar zoom e posição** |
| `X` (Cross) | **Confirmar / Abrir menu do leitor** |
| `O` (Circle) | **Fechar leitura e voltar** |

---

## 🛠️ Compilação (`ps3toolchain` / `PSL1GHT`)

Requer `ps3toolchain`, `PSL1GHT` e `Tiny3D` (ou container Docker `ps3dev`):

```bash
cd sentryps3
make       # Gera EBOOT.BIN
make pkg   # Gera EBOOT.BIN, PARAM.SFO e SENTRYps3_v1.7.5.1.pkg
make clean # Limpa build/
```
