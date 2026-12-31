# 🛡️ Sentry — Ecossistema Multiplataforma de Leitura

<p align="center">
  <strong>Leitor e gerenciador de mangás, quadrinhos e webtoons para Android, Web/Server e PlayStation 3</strong>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/SENTRYdroid-v1.8.9.6-00E5FF?style=for-the-badge&logo=android&logoColor=white" alt="SENTRYdroid" />
  <img src="https://img.shields.io/badge/SENTRYweb-Go%20%2B%20SQLite-00E5FF?style=for-the-badge&logo=go&logoColor=white" alt="SENTRYweb" />
  <img src="https://img.shields.io/badge/SENTRYps3-v1.7.5.1-00E5FF?style=for-the-badge&logo=playstation&logoColor=white" alt="SENTRYps3" />
</p>

O **Sentry** é um ecossistema completo de leitura com identidade visual **OLED Dark** (`#000000` / `#0F1115` / Ciano `#00E5FF`), sistema compartilhado de **16 conquistas** (com pop-up estilo Steam), estatísticas reais de leitura e sincronização em rede local (**LAN**).

---

## 🔗 Como o Ecossistema Funciona

Os três aplicativos funcionam de forma independente **ou conectados em rede local** usando o **SENTRYweb** como servidor central (por exemplo, rodando em um Raspberry Pi 3 / CasaOS ou PC):

```mermaid
flowchart LR
    LIB["📚 Biblioteca (CBZ, CBR, EPUB, PDF, IMG)"] --> WEB["🌐 SENTRYweb (Servidor Go + SQLite WAL)"]
    WEB <-->|"Streaming + Progresso + Favoritos (HTTP LAN)"| DROID["📱 SENTRYdroid (Android)"]
    WEB <-->|"Streaming + Progresso + Stats (HTTP Porta 80)"| PS3["🎮 SENTRYps3 (PS3 CFW/HEN)"]
    WEB <-->|"PWA / Navegador"| BROWSER["💻 PC / Tablet / Celular"]
    NAS["💾 Pasta Compartilhada (SMBv2/v3)"] -.->|"Acesso direto"| PS3
```

---

## 📊 Comparativo dos Módulos

| Módulo | Pasta | Plataforma | Stack Principal | Versão Atual | Formatos Suportados | Rede / Sync |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **SENTRYdroid** | [`sentrydroid/`](./sentrydroid) | Android 5.0+ (`minSdk 21`) | Kotlin, Gradle, Coil, Junrar, AVIF | **`v1.8.9.6`** (`124`) | CBZ, CBR (RAR4/5), EPUB, MOBI, PDF, IMG, AVIF | Cliente **SENTRYweb** (streaming + sync bidirecional) |
| **SENTRYweb** | [`sentryweb/`](./sentryweb) | Linux, Windows, ARM (Pi 3), Docker | Go (`//go:embed`), SQLite WAL, JS/CSS | **Self-Hosted** | CBZ, CBR, EPUB, MOBI, PDF (`206 Range`), IMG | Servidor central REST + **AniList / MangaDex / MAL** |
| **SENTRYps3** | [`sentryps3/`](./sentryps3) | PlayStation 3 (CFW / HEN) | C, PSL1GHT, Tiny3D (RSX), Cell PPU/SPU | **`v1.7.5.1`** (`01.75`) | **`.sent` (DXT1)**, CBZ, ZIP, EPUB, JPG, PNG, WebP (+ MP3) | Cliente **SENTRYweb** (HTTP) + **SMBv2/v3** + USB NTFS/exFAT |

---

## 📱 1. SENTRYdroid (`sentrydroid/`) — `v1.8.9.6`

> 📖 Documentação técnica completa dentro da pasta: [`sentrydroid/README.md`](./sentrydroid/README.md)

Aplicativo Android nativo (ID `com.sentinellax.sentrydroid`) projetado para leitura fluida em telas AMOLED/OLED, com suporte completo a bibliotecas locais e integração transparente com o servidor **SENTRYweb** na rede Wi-Fi.

### Principais Recursos (SENTRYdroid)
<p align="center">
  <img src="./docs/screenshots/sentrydroid-home.png" alt="SENTRYdroid — Estante OLED" width="19%" />
  <img src="./docs/screenshots/sentrydroid-modal.png" alt="SENTRYdroid — Modal de Informações" width="19%" />
  <img src="./docs/screenshots/sentrydroid-reader.png" alt="SENTRYdroid — Leitor com Controles" width="19%" />
  <img src="./docs/screenshots/sentrydroid-stats.png" alt="SENTRYdroid — Central do Leitor e Conquistas" width="19%" />
  <img src="./docs/screenshots/sentrydroid-settings.png" alt="SENTRYdroid — Ajustes e Biblioteca" width="19%" />
</p>

* **Formatos & Decodificação:** Suporte nativo a **CBZ/ZIP**, **CBR** (RAR4 e RAR5 via `junrar`), **EPUB**, **MOBI**, **PDF** e pastas de imagens, incluindo fallback nativo **AVIF** (`org.aomedia.avif.android`) para Android 10/11 e inferiores.
* **Leitor Completo:**
  * Modos **Ocidental (LTR)**, **Mangá (RTL)** e **Webtoon Contínuo**.
  * **Auto-Crop** automático de bordas brancas/pretas.
  * **Avanço Automático de Capítulo:** ao avançar na última página (toque, swipe ou overscroll no Webtoon), passa automaticamente para o próximo capítulo.
  * **Streaming LAN em 100% da resolução original** via `SentryWebParser` com cache LRU em RAM (~16 MB) e cache temporário de PDFs remotos.
* **Estante & Organização:**
  * 5 pílulas de status (`Todos`, `Lendo`, `Vou Ler`, `Concluídos`, `Fav`), carrossel compacto `EM ANDAMENTO` e cabeçalho fixo (*sticky*) com filtro de formato e ordenação independente.
  * Obras remotas do Pi 3 aparecem integradas na estante com selo **`LAN`** esmeralda (com timeout curto de 2s para não travar fora de casa).
  * **Ocultar Obras Manualmente** (local e LAN) via toque longo no card.
* **Central do Leitor & Feedback:**
  * **16 Conquistas** baseadas em obras reais, com **pop-up animado estilo Steam** e **resposta tátil** (`HapticManager` com padrões distintos para fim de capítulo, obra concluída e conquista).
* **Internacionalização (10 Idiomas):** `EN`, `PT`, `ES`, `IT`, `FR`, `DE`, `TR`, `RU`, `KO` e `JA` com detecção automática e seletor nos Ajustes.

### Como Compilar (`sentrydroid/`)
Requer **JDK 17**, **Android SDK (API 34)** e **Gradle 8.x**:
```bash
cd sentrydroid
# Configure a keystore de release via variáveis de ambiente (ou gradle.properties):
# SENTRYDROID_STORE_PASSWORD, SENTRYDROID_KEY_ALIAS, SENTRYDROID_KEY_PASSWORD
gradle assembleRelease
```

---

## 🌐 2. SENTRYweb (`sentryweb/`)

> 📖 Documentação técnica completa dentro da pasta: [`sentryweb/README.md`](./sentryweb/README.md)

Servidor web **self-hosted** escrito em **Go** (binário único com frontend embutido via `//go:embed` e **SQLite WAL** sem CGO via `modernc.org/sqlite`). Foi arquitetado especificamente para rodar tranquilamente em hardware modesto, como um **Raspberry Pi 3 (1 GB RAM + Cartão SD / CasaOS)**, delegando o processamento pesado (PDF, EPUB, Webtoon, Auto-Crop, Zoom/Pan) para o navegador do cliente.

### Principais Recursos (SENTRYweb)
<p align="center">
  <img src="./docs/screenshots/sentryweb-shelf.png" alt="SENTRYweb — Estante OLED" width="96%" />
</p>
<p align="center">
  <img src="./docs/screenshots/sentryweb-detail.png" alt="SENTRYweb — Detalhes da Obra" width="48%" />
  <img src="./docs/screenshots/sentryweb-reader.png" alt="SENTRYweb — Leitor" width="48%" />
</p>
<p align="center">
  <img src="./docs/screenshots/sentryweb-stats.png" alt="SENTRYweb — Central do Leitor" width="48%" />
  <img src="./docs/screenshots/sentryweb-settings.png" alt="SENTRYweb — Ajustes e SENTRYmanager" width="48%" />
</p>

* **Paridade 1:1 com o SENTRYdroid:** Mesma estética OLED, 5 pílulas de status, carrossel `EM ANDAMENTO`, header sticky, grade responsiva (3 colunas no mobile / fluida no desktop) e **16 conquistas** com pop-up estilo Steam e vibração (`navigator.vibrate`).
* **Leitor Client-Side:**
  * **CBZ / CBR / IMG:** Paginado LTR, Mangá RTL, Webtoon virtualizado com liberação de memória, pinça/duplo-toque, Auto-Crop em `<canvas>` e grade de miniaturas.
  * **PDF:** `pdf.js` offline em `web/vendor/` usando **HTTP Byte-Range (`206 Partial Content`)** + geração automática de capa na primeira abertura.
  * **EPUB & MOBI:** Renderização HTML/CSS isolada com temas OLED, Escuro, Sépia e Claro, ajuste de fonte, tamanho e margens.
  * **SENTRYmanager & Perfis:** Painel administrativo protegido por PIN com CPU/RAM, cache CBR, explorador de pastas, logs ao vivo e múltiplos perfis de leitor.
* **Proteções para Raspberry Pi 3:**
  * Worker único para geração de capas (`300×450px` JPEG q=82).
  * Cache LRU de CBR em RAM (`/dev/shm` / `/tmp/cbr_cache`, limite de 64 MB).
  * `GOMEMLIMIT=300MiB` e `mem_limit: 320m` no Docker.
* **Metadados Online & PWA:**
  * Proxy backend com cache SQLite para **AniList**, **MangaDex (PT-BR)** e **MyAnimeList (Jikan)** (suporta tags `[al:ID]`, `[mal:ID]` e UUID do MangaDex).
  * Suporta **PWA instalável** e **Screen Wake Lock API** quando servido via HTTPS (ex: `tailscale serve --bg 8080` ou Caddy).

### Atalhos de Teclado (Desktop)
| Tecla | Ação |
| :--- | :--- |
| `←` / `→` | Página anterior / próxima (respeita LTR e Mangá RTL) |
| `Space` / `Shift+Space` | Avançar / voltar página |
| `F` | Tela cheia (Fullscreen) |
| `M` | Alternar Mangá (RTL) ↔ Ocidental (LTR) |
| `W` | Alternar Modo Webtoon Contínuo |
| `C` | Ativar / desativar Auto-Crop de bordas |
| `Ctrl + Scroll` | Zoom in / out |
| `Esc` | Fechar painel ou mostrar/ocultar HUD |

### Como Rodar / Compilar / Fazer Deploy (`sentryweb/`)
* **Docker / CasaOS (Recomendado no Pi 3):**
  ```bash
  cd sentryweb
  docker build -t sentryweb:latest .
  # Importe o docker-compose.yml no CasaOS ajustando o volume da biblioteca (:ro)
  ```
* **Windows (local ou cross-compile para ARMv7 / ARM64):**
  ```powershell
  cd sentryweb
  .\scripts\run-local.ps1 -Port 8080 -Library "D:\Mangas"
  .\scripts\build-pi3.ps1
  ```

---

## 🎮 3. SENTRYps3 (`sentryps3/`) — `v1.7.5.1`

> 📖 Documentação técnica completa dentro da pasta: [`sentryps3/README.md`](./sentryps3/README.md)

Leitor homebrew nativo de alta performance para **PlayStation 3 (CFW e HEN)** escrito em **C** com **PSL1GHT** e **Tiny3D (RSX)**, aproveitando a arquitetura Cell BE (PPU + SPU) com loop a **60 FPS**.

### Arquitetura & Recursos (SENTRYps3)
<p align="center">
  <img src="./docs/screenshots/sentryps3-shelf.png" alt="SENTRYps3 v1.7.3 — Estante" width="90%" />
</p>

* **Motor Gráfico RSX (`renderer.c`):**
  * Pool fixo de **96 MB de VRAM** (com fallback seguro para 48 MB): **6 slots × 16 MB** no modo paginado (`Ocidental`, `Mangá`, `Dupla 16:9`) ou **12 slots × 8 MB** no **Webtoon Streaming** contínuo.
  * Prefetch multi-thread na PPU (`+1`, `+2`, `-1`) e fila segura de liberação de VRAM (`rsxFree` adiado).
* **Formato Nativo `.sent` / `.sentr` (DXT1 + Conversor PC):**
  * Formato próprio para leitura instantânea no PS3 (`sent_loader.c/.h` + conversor nativo Go [`tools/sent_converter_go/`](./sentryps3/tools/sent_converter_go) / `SENTRY_Conversor.exe` e script Python [`tools/convert_to_sent.py`](./sentryps3/tools/convert_to_sent.py)): TOC `O(1)`, imagens pré-fatiadas múltiplas de 4 px e payloads **DXT1/BC1** alinhados a 128 bytes prontos para a VRAM do RSX.
* **Decodificação & Cache (`cbz_loader.c` / `cbz_spu.c` / `sentry_data.c`):**
  * Leitura direta do Central Directory do `.cbz`/`.zip` via `miniz` (zero extração em disco), suporte a **`.epub`**, **JPEG**, **PNG** e **WebP nativo** (`libwebp`), além de auto-crop de margens.
  * Cache LRU de **64 capas na VRAM** (10 MB) + cache persistente em disco `.sntc` (`USRDIR/cache/`).
  * Persistência de progresso e **16 conquistas** (paridade 1:1 com SENTRYdroid, com pop-up estilo Steam e vibração no DualShock 3) em `USRDIR/data/sentry_state.json`.
* **Áudio, Rede & Armazenamento:**
  * **Player MP3 de fundo nativo** (`sentry_audio.c` com `dr_mp3.h`), pré-carregando a faixa em RAM (até 16 MB) para não disputar leitura de HD com as páginas.
  * **Cliente SENTRYweb (HTTP puro porta 80)** + **SMBv2/v3 nativo** (`libsmb2`) + **teclado QWERTY virtual**. *(Nota técnica: o PS3 real congela com bibliotecas SSL/TLS como PolarSSL/mbedTLS, por isso toda a comunicação de rede é HTTP puro).*
  * Suporte opcional (desligado por padrão em Ajustes) a pendrives/HDs **USB NTFS / exFAT / ext2-4** (`ps3ntfs`).
  * **6 Idiomas** (`PT-BR`, `EN`, `ES`, `IT`, `FR`, `DE`) + tradução assíncrona de sinopses.

### Controles (DualShock 3)
<details>
<summary><strong>Ver mapa completo de controles (File Browser e Leitor)</strong></summary>

#### File Browser / Estante
| Botão | Ação |
| :--- | :--- |
| `D-Pad` | Navegar na grade/lista |
| `L1 / R1` | Pular página / alternar abas |
| `X` (Cross) | Abrir pasta, obra ou arquivo `.cbz` / `.zip` |
| `O` (Circle) | Voltar ao diretório pai / tela anterior |
| `Triângulo` | Atualizar diretório (útil após conectar USB) |

#### Leitor
| Botão | Ação |
| :--- | :--- |
| `Analógico Esquerdo` | **Pan** (Paginado com zoom) / **Scroll Vertical Contínuo** (Webtoon) |
| `Analógico Direito` | **Zoom suave** |
| `R1 / L1` (ou `D-Pad Esq/Dir`) | Próxima / Anterior (respeita LTR ou Mangá RTL) |
| `Triângulo` | Alternar direção **Ocidental (LTR)** ↔ **Mangá (RTL)** |
| `Quadrado` | Alternar layout (`Ocidental`, `Mangá`, `Dupla 16:9`, `Webtoon`) |
| `L3 / R3` | Resetar zoom e posição |
| `SELECT` | Mostrar / Ocultar HUD |
| `O` (Circle) | Fechar leitura e voltar |

</details>

### Como Compilar (`sentryps3/`)
Requer `ps3toolchain`, `PSL1GHT` e `Tiny3D` (ex: via container Docker `ps3dev`):
```bash
cd sentryps3
make pkg   # Gera EBOOT.BIN, PARAM.SFO e SENTRYps3_vX.Y.Z.pkg
```

---

## 📦 Builds & Estrutura do Repositório

```text
Sentry/
├── sentrydroid/     # Código-fonte Android (Kotlin / Gradle)
├── sentryweb/       # Código-fonte Servidor Web (Go / SQLite / HTML+JS)
├── sentryps3/       # Código-fonte Homebrew PS3 (C / PSL1GHT / Tiny3D)
├── .gitignore       # Bloqueia keystores, bancos locais, toolchains e builds pesadas
└── README.md        # Esta documentação
```

> **📥 Download das Builds:** Os binários compilados (`.apk`, `.pkg`, executáveis Windows/Linux/ARM) não ficam no histórico do Git — baixe sempre a última versão na aba [**Releases**](../../releases).
