# 📱 SENTRYdroid (`v1.8.9.6` • Build `124`)

Leitor nativo de mangás, quadrinhos, webtoons e e-books para **Android (5.0+ / API 21–34)** escrito em **Kotlin**, com interface **OLED Dark** (`#000000` / `#0F1115` / Ciano `#00E5FF`), suporte a biblioteca local e streaming integrado com o servidor **SENTRYweb** na rede local (**LAN**).

<p align="center">
  <img src="../docs/screenshots/sentrydroid-home.png" alt="Estante OLED" width="19%" />
  <img src="../docs/screenshots/sentrydroid-modal.png" alt="Modal de Informações" width="19%" />
  <img src="../docs/screenshots/sentrydroid-reader.png" alt="Leitor com Controles" width="19%" />
  <img src="../docs/screenshots/sentrydroid-stats.png" alt="Central do Leitor e Conquistas" width="19%" />
  <img src="../docs/screenshots/sentrydroid-settings.png" alt="Ajustes e Biblioteca" width="19%" />
</p>

---

## 📚 Formatos Suportados

| Formato | Parser | Recursos |
| :--- | :--- | :--- |
| **CBZ / ZIP** | `CbzParser.kt` | Leitura direta sem extrair em disco, suporte a subpastas como capítulos |
| **CBR (RAR4 / RAR5)** | `CbrParser.kt` | Descompressão via `junrar` (v8.1.2) |
| **EPUB** | `EpubParser.kt` | Extração de texto/imagens estruturadas |
| **MOBI** | `MobiParser.kt` | Leitor nativo para livros e mangás em formato `.mobi` |
| **PDF** | `PdfParser.kt` | Renderização nativa via `PdfRenderer` + suporte a streaming/cache do SENTRYweb |
| **Pastas de Imagens** | `ImageFolderParser.kt` | JPG, PNG, WebP e **AVIF** (com decoder nativo AOMedia para Android 10/11 e anteriores) |
| **SENTRYweb (LAN)** | `SentryWebParser.kt` | Streaming página-a-página em **100% da resolução original** com cache LRU em RAM (~16 MB) |

---

## ✨ Funcionalidades

### Estante & Organização
* **5 Pílulas de Status:** `Todos`, `Lendo`, `Vou Ler`, `Concluídos` e `Fav`, com ordenação independente por pílula e filtro de formato (`CBZ`, `CBR`, `EPUB`, `MOBI`, `PDF`, `IMG`).
* **Carrossel "Em Andamento":** Cartões compactos para retomar instantaneamente a última leitura.
* **Header Fixo (*Sticky*):** Barra `PASTAS & SÉRIES` com filtros sempre acessíveis durante a rolagem.
* **Ocultar Obras Manualmente:** Controle obra a obra (local e LAN) via toque longo no card (`[ 🙈 Ocultar ]` / `[ 👁️ Exibir ]`), com chave global nos Ajustes.
* **Metadados & Capas:** Busca de sinopses/gêneros online (`MetadataService.kt`) e geração automática de capas estilizadas (`CoverGenerator.kt`) quando não há imagem embutida.

### Leitor Multi-Modo
* **Modos de Leitura:** **Ocidental (LTR)**, **Mangá (RTL)** e **Webtoon Contínuo** (`WebtoonAdapter.kt` + `ZoomRecyclerView.kt` + `ZoomableImageView.kt`).
* **Auto-Crop de Margens (`ImageCropper.kt`):** Remove bordas brancas/pretas automaticamente para aproveitar melhor a tela.
* **Avanço Automático de Capítulo:** Ao avançar na última página (toque, swipe ou overscroll no Webtoon), passa automaticamente para o próximo capítulo da obra.
* **Controle de Brilho & HUD:** Slider de brilho independente ou sincronizado com o sistema Android, sumário de capítulos/páginas e marcação rápida de capítulo lido.

### Rede Local (SENTRYweb LAN)
* **Integração Transparente (`SentryWebClient.kt`):** Obras do servidor **SENTRYweb** aparecem na mesma estante com o selo esmeralda **`LAN`** (com timeout curto de 2s para não travar fora do Wi-Fi).
* **Sincronização Bidirecional:** Progresso de leitura, tempo de sessão, favoritos e status (`Vou Ler`, `Lendo`, `✓ Lido`) sincronizam com o servidor.

### Central do Leitor, Conquistas & Idiomas
* **Estatísticas Reais (`ReadingStatsManager.kt`):** Tempo total, páginas lidas, capítulos concluídos, sequência de dias e perfil dinâmico de leitor.
* **16 Conquistas (4×4) + Pop-up Estilo Steam (`AchievementPopupHelper.kt`):** Banner animado no topo da tela ao desbloquear conquistas.
* **Resposta Tátil (`HapticManager.kt`):** Padrões de vibração distintos ao concluir capítulo, finalizar obra e desbloquear conquista.
* **10 Idiomas:** `EN`, `PT`, `ES`, `IT`, `FR`, `DE`, `TR`, `RU`, `KO` e `JA` com detecção automática e seletor nos Ajustes.

---

## 🗂️ Arquitetura (`app/src/main/java/com/cover/reader/`)

| Pacote | Principais Arquivos | Responsabilidade |
| :--- | :--- | :--- |
| `data/` | `AppPrefs`, `BookRepository`, `SentryWebClient`, `MetadataService`, `ReadingStatsManager`, `AvatarManager`, `HapticManager` | Persistência, indexação local/LAN, estatísticas, metadados e haptics |
| `model/` | `ComicBook`, `ComicSeries`, `BookFormat`, `InternalChapter`, `NaturalOrderComparator`, `SynopsisMetadata` | Modelos de dados e ordenação natural de capítulos |
| `parser/` | `BookParserFactory`, `CbzParser`, `CbrParser`, `EpubParser`, `MobiParser`, `PdfParser`, `ImageFolderParser`, `SentryWebParser`, `ImageCropper`, `ImageDecoderCompat` | Decodificação de arquivos, streaming LAN, AVIF e auto-crop |
| `ui/` | `MainActivity`, `ReaderActivity`, `SeriesDetailActivity`, `StatsActivity`, `ManageFoldersActivity`, `SentryDialog`, `CoverGenerator`, Adapters | Telas, leitor paginado/webtoon, modais OLED e gerenciador de pastas |

---

## 🛠️ Como Compilar

Requer **JDK 17**, **Android SDK (API 34)** e **Gradle 8.x**:

```bash
cd sentrydroid
# Opcional: configure a assinatura de release via variáveis de ambiente
# export SENTRYDROID_STORE_PASSWORD=...
# export SENTRYDROID_KEY_ALIAS=...
# export SENTRYDROID_KEY_PASSWORD=...
gradle assembleRelease
```
