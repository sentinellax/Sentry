# 🛡️ SENTRYdroid — Documento de Contexto do Agente (`agente.md`)

Este arquivo contém todo o histórico, arquitetura, modificações recentes, regras de build e estado atual do projeto **SENTRYdroid** (antigo CoverDroid). Ele foi criado para que você (ou qualquer instância de IA) possa continuar o desenvolvimento exatamente de onde paramos, sem perder nenhuma decisão de design ou contexto técnico.

---

## 📌 1. Visão Geral do Projeto

- **Nome da Aplicação:** SENTRYdroid (Nome do pacote / app id: `com.michel.coverdroid`)
- **Código-Fonte Base:** `com.cover.reader` em `L:\APK\CoverDroid\app\src\main\java\com\cover\`
- **Versão Atual:** **`v1.8.9.0`** (versionCode: **`118`**)
- **Diretório do Projeto:** `L:\APK\CoverDroid`
- **Ambiente de Desenvolvimento:**
  - **JDK:** OpenJDK 17 em `L:\APK\jdk`
  - **Android SDK:** `L:\APK\android-sdk` (build-tools 34.0.0, platform-tools para adb)
  - **Gradle:** Gradle 8.x em `L:\APK\gradle\bin\gradle.bat`
  - **Keystore de Release:** `L:\APK\CoverDroid\release.keystore` (senha: `coverdroid123`, alias: `coverdroid`)
- **Aparelho Físico de Testes:** Xiaomi Pocophone F1 (ID ADB: `3a96043b` / Wi-Fi: `192.168.0.139:5555`, tela 1080x2246 px, densidade ~2.75x, largura útil ~392dp).
  - **Nota importante de ADB:** O cabo USB oscila sob transferência de APK grande (`Streamed Install`). Sempre ativar `adb -s 3a96043b tcpip 5555` pelo USB (se a porta 5555 estiver fechada) e fazer `adb connect 192.168.0.139:5555` + `adb -s 192.168.0.139:5555 install -r L:\APK\SENTRYdroid.apk` pelo Wi-Fi!
- **Projetos Irmãos no Mesmo PC (NÃO alterar a partir da conversa do SENTRYdroid):**
  - **SENTRYweb (Pi 3 / CasaOS):** `L:\APK\PI3 SENTRYweb` (IP padrão na LAN: `192.168.0.100:8080`).
  - **SENTRYps3 (PS3 Homebrew):** `C:\Users\Michel\.gemini\antigravity\scratch\ps3_cbz_reader`.

---

## 📌 Melhorias das Versões v1.8.8.1 a v1.8.9.0

1. **v1.8.9.0 (Build 118) — Internacionalização Completa em 10 Idiomas (`strings.xml`, `AndroidManifest.xml`, Layouts & Activities):**
   - **10 Idiomas Suportados:** `EN` (padrão/fallback universal em `res/values/`), `PT` (`values-pt`), `ES` (`values-es`), `IT` (`values-it`), `FR` (`values-fr`), `DE` (`values-de`), `TR` (`values-tr`), `RU` (`values-ru`), `KO` (`values-ko`) e `JA` (`values-ja`).
   - **Detecção Automática + Seletor nos Ajustes:** Segue o idioma do aparelho por padrão (caindo para Inglês caso o dispositivo esteja em um idioma fora dos 10), e inclui o seletor **Idioma do Aplicativo** em `📖 LEITURA & FEEDBACK` via `AppCompatDelegate.setApplicationLocales(...)` com persistência em `AppLocalesMetadataHolderService`.
   - **Cobertura Total:** Todas as abas, filtros, barra superior/inferior, modais `SentryDialog`, leitor, tela de detalhes, estatísticas, conquistas, adapters e mensagens de rede/pastas extraídos para `strings.xml`.
2. **v1.8.8.5 (Build 117) — Avanço Automático de Capítulo & Ajustes Agrupados (`AppPrefs.kt`, `MainActivity.kt`, `ReaderActivity.kt`, `activity_main.xml`):**
   - **Avanço Automático de Capítulo (`pref_auto_next_chapter`, ativado por padrão):** Ao avançar na última página do capítulo atual (por toque, swipe horizontal no modo paginado ou overscroll no fim do modo Webtoon), o leitor pula automaticamente para o próximo capítulo da obra (`tryAutoAdvanceNextChapter()`).
   - **Ajustes Reorganizados em Cards Temáticos (Paridade SENTRYweb):**
     - `📖 LEITURA & FEEDBACK`: Modo Mangá por Padrão, Auto-Crop de Margens, Avanço Automático de Capítulo, Brilho do Sistema Android, Resposta Tátil (Vibração) e Pop-up de Conquistas (Estilo Steam).
     - `📚 BIBLIOTECA & INDEXAÇÃO`: Subpastas como Capítulos (CBZ), Capas Individuais por Capítulo, Sinopses e Detalhes Online e Exibir Obras Ocultas.
     - `🌐 SERVIDOR SENTRYWEB (PI 3 / LAN)`, `💾 ARMAZENAMENTO & MANUTENÇÃO` e `📊 ESTATÍSTICAS DE LEITURA`.
2. **v1.8.8.4 (Build 116) — Ocultar Obras Manualmente (Local + SENTRYweb LAN) (`AppPrefs.kt`, `MainActivity.kt`, `ComicAdapter.kt`, `StatsActivity.kt`, `dialog_series_info.xml`, `activity_main.xml`):**
   - **Controle Manual Obra por Obra:** No modal de informações da obra (toque longo no card), adicionado o botão `[ 🙈 Ocultar ]` / `[ 👁️ Exibir ]` na barra inferior.
   - **Compatibilidade Total Local + Pi 3 (LAN):** Usa `series.folderPath` (caminhos locais ou `sentryweb://<id>`), persistido em `pref_hidden_series_ids` no `AppPrefs.kt` sem precisar alterar o servidor SENTRYweb.
   - **Chave Simples nos Ajustes:** Adicionado switch `"Exibir Obras Ocultas"` (`pref_show_hidden_content`, desativado por padrão) com contador dinâmico de obras ocultas.
   - **Ocultação Completa:** Quando desativado, obras ocultas somem da **Estante**, **Busca**, **Carrossel Em Andamento**, **Histórico** e **Meus Favoritos** (`StatsActivity`). Quando ativado, exibem prefixo `🙈` no título para fácil identificação.
2. **v1.8.8.3 (Build 115) — Correção de Nitidez 100% Original em Streaming LAN & IMG (`SentryWebParser.kt` e `ImageFolderParser.kt`):**
   - Removido o downscale automático (`maxDim = 2400` com `||`) que borrou páginas HD e tiras verticais longas de Webtoon/Manhwa vindas do SENTRYweb.
   - Agora `SentryWebParser` e `ImageFolderParser` decodificam em **100% da resolução original** (idêntico a `CbzParser`/`CbrParser` e ao navegador), reduzindo apenas como fallback extremo em `OutOfMemoryError`.
3. **v1.8.8.2 (Build 114) — Modal Nativo OLED para IP/Porta (`SentryDialog.kt` & `MainActivity.kt`):**
   - Criado `SentryDialog.showServerConfig(...)` usando `dialog_sentry_generic.xml` (borda estilizada, ícone `🌐`, botão `✕`, campos escuros e botão `Salvar` em ciano `#00E5FF`), substituindo o `AlertDialog` cinza padrão do sistema.
4. **v1.8.8.1 (Build 113) — Ajuste dos Botões SENTRYweb nos Ajustes (`activity_main.xml`):**
   - Rótulos encurtados e alinhados sem corte: `⚙️ IP / Porta` e `📡 Testar Rede` (`inset=0`, `maxLines=1`, `paddingHorizontal="8dp"`).

---

## 🔜 Assunto em Aberto (Backlog / Próximas Features)

- *Nenhum assunto pendente no momento — recurso de ocultar obras manualmente concluído na v1.8.8.4.*

---

## 📌 Melhorias da Versão v1.8.8.0

1. **Centralização Inicial de Preferências (`AppPrefs.kt`):**
   - Criado `com.cover.reader.data.AppPrefs` tipado para centralizar chaves de `coverdroid_prefs` e configurações de rede do SENTRYweb.
2. **Integração Completa com Servidor SENTRYweb na Rede Local (Pi 3 / LAN):**
   - Liberado tráfego HTTP local em `AndroidManifest.xml` (`android:usesCleartextTraffic="true"`).
   - Criado módulo isolado `SentryWebClient.kt` (100% compatível com as rotas de `PI3 SENTRYweb`: `/api/library`, `/api/series/:id`, `/api/covers/:hash`, `/api/chapters/:id/manifest`, `/api/chapters/:id/page/:idx`, `/api/chapters/:id/raw`, `/api/chapters/:id/progress`).
   - Criado `SentryWebParser.kt` (`IBookParser`) para leitura por streaming página-a-página (CBZ, CBR, IMG) com cache LRU em RAM (~16 MB) e cache local temporário de PDFs remotos para o `PdfParser` nativo.
   - **Misturado na Estante com Selo `LAN`:** Quando conectado à mesma rede Wi-Fi e ativado nos Ajustes, as obras do Pi 3 aparecem integradas na estante com badge esmeralda **`LAN`** no canto inferior esquerdo da capa e somem suavemente se sair de casa/Wi-Fi (timeout curto de 2s para nunca travar a abertura).
   - **Sincronização Bidirecional:** Progresso de leitura, tempo de sessão, favoritos, status (`Vou Ler`, `Lendo`, `✓ Lido`) e carrossel "Em Andamento" sincronizam diretamente com o SENTRYweb (mantendo Android, Web e PS3 em sincronia!).
   - **Card nos Ajustes (`🌐 Servidor SENTRYweb (Pi 3 / LAN)`):** Chave ON/OFF, indicador de status online/offline, botão `⚙️ Configurar IP / Porta` (padrão `192.168.0.100:8080`) e `📡 Testar Conexão`.

---

## 📌 Melhorias da Versão v1.8.7.9

1. **Correção da Contagem Real por Obra nas Conquistas (`ReadingStatsManager.kt`):**
   - Adicionada função `groupIntoSeries()` espelhando exatamente o agrupamento da Estante (`MainActivity`) e Favoritos (`StatsActivity`).
   - **📚 Coleção (`collector`):** Agora conta **obras reais (`totalSeriesCount`)** em vez de arquivos/capítulos, com meta ajustada de 50 para **25 obras catalogadas** (mais viável em armazenamento móvel).
   - **⭐ Curador (`curator`):** Agora conta **obras favoritadas reais (`favoriteSeriesCount`)** em vez de capítulos marcados como favorito.
   - **🎯 Fiel (`finisher`):** Agora conta **obras 100% concluídas (`completedSeriesCount`)** em vez de capítulos individuais concluídos.
   - **Sincronização do Pop-up Steam:** Conquistas que voltaram a ficar bloqueadas após a correção são limpas de `pref_notified_achievements` para dispararem normalmente o pop-up quando a meta real for atingida.

---

## 📌 Melhorias da Versão v1.8.7.8

1. **Simetria Vertical Perfeita do Header Sticky & Inline (`activity_main.xml`):**
   - Corrigida a assimetria apontada entre os chips superiores e o header fixo de Pastas & Séries:
     - Antes: O vão acima do botão `[📁 Formato: Todos ▾]` até os chips era de 10dp (~32px), enquanto o vão abaixo até o card era de apenas 4dp (~16px) — o dobro de espaço em cima.
     - Ajuste: Reduzido o padding inferior de `filterChipsContainer` para **4dp** e calibrado o `stickyHeaderPastasSeries` para `paddingTop="2dp"` e `paddingBottom="6dp"`.
     - Resultado: Espaço acima = **6dp** (4dp + 2dp) e Espaço abaixo = **6dp**. Ambos ficaram 100% simétricos e proporcionais (6dp acima e 6dp abaixo), tanto no header estático quanto no fixo (sticky).

---

## 📌 Melhorias da Versão v1.8.7.7

1. **Espaçamento Simétrico do Header Pastas & Séries (`activity_main.xml`):**
   - Equalizado perfeitamente o vão acima e abaixo da linha `PASTAS & SÉRIES` e seus botões de filtro (`Formato: Todos` / `Ordenar por Nome`):
     - Vão acima (entre o fundo do card de "Em Andamento" e o header): exatos **6dp** (`layout_marginTop="6dp"`).
     - Vão abaixo (entre o header e o topo das capas da grade de obras): exatos **6dp** (`layout_marginBottom="2dp"` + margem superior do card `4dp`).
   - **Resultado:** Simetria milimétrica e harmonia visual impecável, mantendo as 2 linhas inteiras da grade completamente visíveis na tela.

---

## 📌 Melhorias da Versão v1.8.7.6

1. **Ajuste Fino de Enquadramento do Header Pastas & Séries (`activity_main.xml`):**
   - Subida a barra `PASTAS & SÉRIES` em ~10dp (~28px no Pocophone F1):
     - Margem inferior do carrossel reduzida de 8dp para 3dp.
     - Altura do carrossel refinada para 96dp.
     - Espaçamentos verticais de `headerPastasSeries` e `stickyHeaderPastasSeries` otimizados para `paddingBottom="4dp"` e `paddingTop="2dp"`.
   - **Resultado:** Enquadramento mais harmônico, limpo e integrado, diminuindo a área ociosa entre "Em Andamento" e o início da grade de obras.

---

## 📌 Melhorias da Versão v1.8.7.5

1. **Card "Em Andamento" Ultra-Compacto (100dp) (`item_continue_reading_card.xml` & `activity_main.xml`):**
   - Reduzida a altura do carrossel de 150dp para 100dp (ganho vertical de ~70dp).
   - Capa compacta na proporção 3:4 (72dp largura) e linha única de progresso com porcentagem e páginas restantes.
   - Otimizados os espaçamentos superiores e inferiores para liberar espaço visual na tela.
   - **Resultado:** Agora pelo menos duas linhas completas da grade de obras aparecem simultaneamente logo abaixo do card "Em Andamento"!

2. **Header Fixo (Sticky) de Pastas & Séries (`activity_main.xml` & `MainActivity.kt`):**
   - Ao rolar a estante de obras para cima, a linha `PASTAS & SÉRIES` com os botões `[ 📁 Formato: XXX ▾ ]` e `[ 🔤 Ordenar por XXX ]` fica congelada/fixa no topo da tela (logo abaixo das pílulas de status).
   - O usuário pode filtrar formatos ou alterar a ordenação a qualquer momento durante a rolagem, sem precisar rolar de volta até o início.
   - Ao rolar de volta para o topo, o carrossel "Em Andamento" volta a ser revelado suavemente.

---

## 📌 Melhorias da Versão v1.8.7.4

1. **Remoção de "Pausado" e Harmonização Completa dos Status:**
   - Removida a opção redundante/inoperante `"⏸️ Pausado"` do diálogo de alteração de status em Favoritos (`StatsActivity.kt`).
   - Todos os menus e telas agora usam estritamente o trio oficial e padronizado: `[ ⏳ Vou Ler ]`, `[ 📖 Lendo ]` e `[ ✓ Lido ]`.

2. **Sistema de Resposta Tátil Inteligente (`HapticManager.kt`):**
   - Adicionada permissão `android.permission.VIBRATE` no manifesto.
   - Padrão 1: Ao terminar um capítulo -> pulso sutil e curto (~45ms).
   - Padrão 2: Ao terminar todos os capítulos da obra (100% lido) -> pulso duplo comemorativo e firme.
   - Padrão 3: Ao desbloquear uma conquista -> vibração rítmica em 3 pulsos troféu.
   - Chave independente nos Ajustes: `Resposta Tátil (Vibração)` (ativada por padrão).

3. **Pop-up de Conquistas Estilo Steam/Xbox (`AchievementPopupHelper.kt` & `view_achievement_steam_banner.xml`):**
   - Banner animado escuro OLED com borda neon dourada/troféu que desce suavemente do topo da tela.
   - Exibe ícone, tag `🏆 CONQUISTA DESBLOQUEADA`, nome e descrição do feito.
   - Toque no banner: abre diretamente a Central do Leitor com o modal detalhado da conquista!
   - Rastreamento silencioso na primeira execução (`pref_notified_achievements`): nunca re-notifica conquistas antigas; apenas as novas conquistas obtidas a partir de agora dispararão o banner e a vibração.
   - Chave independente nos Ajustes: `Pop-up de Conquistas (Estilo Steam)` (ativada por padrão).

---

## 📌 Melhorias da Versão v1.8.7.3

1. **Correção do Bug de Tempo Acumulado Astronômico em Favoritos (`StatsActivity.kt`):**
   - **Causa Raiz:** O cálculo anterior fazia `favoriteSeriesList.flatMap { it.books }.sumOf { it.lastReadTime }`. Como `it.lastReadTime` armazena o timestamp Unix epoch (em milissegundos desde 1970, aprox. ~1.73 trilhões por item), a soma de vários timestamps dividida por `1000 * 60 * 60` gerava um valor absurdo de quase **6 milhões de horas** (~683 anos).
   - **Correção:** O tempo acumulado agora é calculado a partir das páginas realmente lidas nas obras favoritas (`totalFavPagesRead`), ponderado pelo tempo real rastreado no `ReadingStatsManager` (ou ritmo médio de segundos por página).
   - **Resultado:** A tela exibe tempo realista e proporcional (ex: `1h 15m`, `42m`, etc.).

---

## 📌 Melhorias da Versão v1.8.7.2

1. **Eliminação do Menu Redundante no Rodapé (`dialog_series_info.xml` & `MainActivity.kt`):**
   - Removido o botão inferior `[ 🟢 Marcar Todos Lidos ]`, que se tornou 100% obsoleto com a introdução do botão `[ ✓ Lido ]` com toggle inteligente no topo.
   - O rodapé agora é limpo e equilibrado, com `[ 🔄 Re-escanear Metadados ]` em largura total e o botão de fechar `[ ✕ ]`.

2. **Esquadro Perfeito do Botão de Leitura no Diálogo (`dialog_series_info.xml`):**
   - Removidos insets invisíveis padrão de Material Button em `btnInfoRead` (`insetTop="0dp"`, `insetBottom="0dp"`, `minHeight="0dp"`), eliminando folgas assimétricas e garantindo esquadro e margens perfeitas (10dp) com os cards de dados e o rodapé.

3. **Padronização do Botão de Formato na Estante (`MainActivity.kt`):**
   - Agora, ao selecionar qualquer formato, o botão sempre exibe o prefixo `Formato:` seguido da sigla (ex: `📁 Formato: CBR ▾`, `📁 Formato: CBZ ▾`, `📁 Formato: PDF ▾`, `📁 Formato: Todos ▾`).

---

## 📌 Melhorias da Versão v1.8.7.1

1. **Ajuste Fino de Rótulos do Ciclo de Leitura:**
   - Substituído `Feito` por **`✓ Lido`** (termo natural e padrão em leitores).
   - Substituído `Fila` por **`⏳ Vou Ler`** (100% de consistência com a pílula da Home).
   - Botões com proporção equilibrada: `[ ⏳ Vou Ler ]`, `[ 📖 Lendo ]`, `[ ✓ Lido ]` e `[ ⭐ ]`.

2. **Comportamento Toggle no Botão "✓ Lido" (Marcar / Desmarcar):**
   - Ao tocar em `✓ Lido` quando a obra já estiver concluída, todos os capítulos são automaticamente **desmarcados** (resetados para 0 páginas), voltando a obra para a fila de leitura com aviso claro em Toast.
   - Ao tocar quando não concluída, marca instantaneamente 100% dos capítulos como lidos.

3. **Alinhamento e Esquadro do Banner (`activity_series_detail.xml` & `bg_button_cyan.xml`):**
   - Removidos insets invisíveis do Android Button (`insetTop="0dp"`, `insetBottom="0dp"`, `minHeight="0dp"`).
   - Harmonizado raio de cantos para `8dp` (`bg_button_cyan` e `bg_reader_btn`), alinhando geometricamente a barra ciana `Ler CAP01 ▶` com a régua de botões abaixo.

---

## 📌 Melhorias da Versão v1.8.7.0

1. **Seletor de Status e Favorito em 1 Toque Direto (`SeriesDetailActivity.kt`, `activity_series_detail.xml`, `MainActivity.kt` & `dialog_series_info.xml`):**
   - **Remoção do Dropdown do Topo:** Removido o botão dropdown que espremia o título da obra na barra de ação superior de `SeriesDetailActivity`. O título volta a ocupar a largura total sem cortes.
   - **Régua de 4 Botões no Banner de Detalhes:** Encaixada no espaço livre do card de apresentação logo abaixo do botão ciano `[ Ler CAP01 ▶ ]`:
     - `[ ⏳ Fila ]` (Âmbar com fundo brilhante ao ativar)
     - `[ 📖 Lendo ]` (Ciano com fundo brilhante ao ativar)
     - `[ ✓ Feito ]` (Esmeralda com fundo brilhante ao ativar)
     - `[ ⭐ ]` (Estrela dourada de favorito com 1 toque)
   - **Régua Idêntica no Menu Rápido de Informações (`dialog_series_info.xml`):** Posicionada exatamente na área retangular logo abaixo da capa e badges, permitindo trocar o ciclo de leitura da obra em 1 toque sem nenhum menu suspenso ou atrito.

---

## 📌 Melhorias da Versão v1.8.6.9

1. **Ajuste Fino do Modal de Brilho no Leitor (`activity_reader.xml`):**
   - **Remoção da Caixa/Fundo Azul do Indicador "Sistema":** O indicador "Sistema" no canto superior direito do modal de brilho agora exibe apenas texto limpo em ciano puro (`@color/cyan_accent`), sem caixa sólida, bordas ou fundo azul (`bg_subtab_active`), garantindo estética minimalista e clean.
   - **Modo Manual 100% Limpo:** No modo manual, o indicador fica completamente oculto, liberando o slider com o percentual direto.

2. **Linha Única de Pílulas de Status de Leitura na Home (`activity_main.xml` & `MainActivity.kt`):**
   - **5 Pílulas Essenciais de Ciclo de Leitura:** Organizadas em linha única horizontal de ajuste perfeito na tela do Pocophone F1 (~318dp de largura total com zero barra de rolagem visível):
     - `[ Todos ]`
     - `[ 📖 Lendo ]`
     - `[ ⏳ Vou Ler ]`
     - `[ ✓ Concluídos ]`
     - `[ ⭐ Fav ]`
   - **Filtro Técnico de Formato Desacoplado:** O filtro técnico (`CBZ`, `CBR`, `PDF`, `EPUB`, `IMG`) foi movido para um botão elegante `[ 📁 Formato: Todos ▾ ]` ao lado de `[ Ordenar por Data ]` no sub-header "PASTAS & SÉRIES", abrindo modal com design nativo `SentryDialog`.
   - **Ordenação Individual Preservada:** Cada pílula mantém sua preferência de ordenação independente (ex: `Lendo` por Data, `Todos` e `Vou Ler` por Nome).

3. **Gerenciamento Completo de Status de Leitura em Qualquer Obra:**
   - **Tela de Detalhes da Série (`SeriesDetailActivity.kt` & `activity_series_detail.xml`):** Adicionado botão de status interativo no topo (`[ 📖 Lendo ▾ ]`, `[ ⏳ Vou Ler ▾ ]`, `[ ✓ Concluído ▾ ]`) permitindo alterar o estado ou alternar favorito com 1 toque.
   - **Menu / Diálogo da Home (`MainActivity.kt` & `dialog_series_info.xml`):** O toque longo no card da obra agora disponibiliza o botão interativo para definir se a obra está em "Vou Ler", "Lendo" ou "Concluído".
   - **Sincronização Bidirecional com a Aba do Avatar (`StatsActivity.kt`):** Todas as obras marcadas como "Vou Ler" ou "Lendo" integram-se harmonicamente com as abas de favoritos e estatísticas.
   - **Subtítulos Dinâmicos e Semânticos nos Cards (`ComicAdapter.kt`):** Séries em "Vou Ler" exibem texto em âmbar (`⏳ Vou Ler • X caps`), séries em leitura em ciano e concluídas em esmeralda.

---

## 📌 Melhorias da Versão v1.8.6.8

1. **Eliminação de Badges Redundantes e Desobstrução da Capa na Home (`item_comic_card.xml` & `ComicAdapter.kt`):**
   - **Remoção de Badges de Estado Sobre a Capa:** Removido o badge que aparecia no canto inferior esquerdo da capa (`txtBadgeReadingState`), eliminando o encavalamento/colisão com o badge de quantidade de capítulos (`9 caps`) e a duplicação visual com o texto de status abaixo da capa.
   - **Capa 100% Limpa e Espaçosa:** A capa agora exibe exclusivamente o formato no topo esquerdo, a estrela dourada de favorito no topo direito e a contagem de capítulos (`9 caps`) no canto inferior direito com espaço amplo.

---

## 📌 Melhorias da Versão v1.8.6.7

1. **Arquitetura Desacoplada e Limpa do Controle de Brilho (`ReaderActivity.kt`, `MainActivity.kt` & `activity_reader.xml`):**
   - **Controle Decisório Centralizado nos Ajustes:** A definição entre usar o brilho automático do Android (`pref_reader_use_system_brightness`) ou controle manual por slider agora reside exclusivamente na aba **Ajustes**, eliminando qualquer duplicidade ou conflito de botões.
   - **Sincronização Bidirecional em Tempo Real:** Ao trocar de aba para Ajustes ou ao retornar de outra tela (`onResume`), a chave `"Brilho do Sistema Android"` sincroniza silenciosamente com o valor real do disco sem disparar toasts indesejados.
   - **Painel Flutuante do Leitor Simplificado e Sem Conflitos:**
     - Quando o modo **Sistema** está ativo nos Ajustes: o painel exibe um badge discreto e não clicável `[ Sistema ]`, o slider fica desativado/esmaecido (35% alpha) e o label informa `"Controlado pelo Sistema Android"`.
     - Quando o modo **Manual** está ativo: o badge desaparece por completo (topo limpo), liberando o slider 100% ativo com exibição direta da porcentagem (ex: `70%`). Não há mais alternância acidental ao tocar no slider.

---

## 📌 Melhorias da Versão v1.8.6.6

1. **Sincronização Instantânea do Status de Leitura no Índice do Leitor (`ReaderActivity.kt` & `ReaderChapterAdapter.kt`):**
   - **Atualização em Tempo Real na Gaveta/Índice:** Ao terminar um capítulo e avançar para o próximo (ou ao alternar pelo sumário), o capítulo recém-concluído é imediatamente marcado como `✓ LIDO` (verde) no índice sem que o usuário precise sair e reabrir a obra.
   - **Suporte Total a Subpastas e Formatos Híbridos:** A sincronização utiliza o identificador único (`filePath#subfolder` ou ID de arquivo) consultando o repositório (`BookRepository`) e mantendo as listas em memória sincronizadas em tempo real.
   - **Atualização Instantânea via HUD:** Ao alternar o botão "Marcar como Lido" na barra inferior, a gaveta do índice é imediatamente notificada e atualizada.
   - **Abertura Inteligente da Gaveta:** Ao tocar no botão de Sumário (`btnToc`), o índice realiza uma checagem rápida do status mais recente antes de abrir.

---

## 📌 Melhorias da Versão v1.8.6.5

1. **Memória de Ordenação Independente por Pílula (`MainActivity.kt`):**
   - Cada pílula de filtro na Biblioteca (`[ Todos ]`, `[ ⭐ Fav ]`, `[ Lendo ]`, `[ CBR / CBZ ]`, `[ PDF ]`, `[ EPUB ]`, `[ IMG ]`) possui sua preferência individual gravada no `SharedPreferences` (`pref_sort_filter_<chip>`).
   - Ao trocar de pílula, o botão no topo atualiza na hora entre `Ordenar por Nome` e `Ordenar por Data` refletindo a escolha daquela gaveta.
   - Padrão inteligente: `Lendo` inicia ordenado por Data (obras recentes no topo) e `Todos` inicia ordenado por Nome (alfabético A-Z).
2. **Histórico Cronológico Puro:**
   - Na aba **Histórico**, o botão de ordenar é automaticamente ocultado (`View.GONE`), mantendo o Histórico estritamente como uma linha do tempo pura cronológica do mais recente ao mais antigo.
3. **Quadro Perfeito de 16 Conquistas (Grid 4x4 no Avatar):**
   - Adicionadas 4 novas conquistas em `ReadingStatsManager.kt`:
     - `🌅 Alvorada`: Leituras no início da manhã.
     - `💎 Imersão`: Mais de 10 horas de leitura acumuladas.
     - `🎓 Sábio`: Mais de 2.500 páginas lidas.
     - `🏆 Lenda` (15ª): 30 dias seguidos de sequência ou 24h de leitura.
     - `🛡️ Sentinela` (16ª - Conquista Suprema em homenagem ao usuário): Mais de 50h de leitura ou 5.000 páginas no SENTRYdroid!
   - Enquadramento perfeito de 4 linhas x 4 colunas no card de conquistas na Central do Leitor.

---

## 💡 Backlog / Ideias Futuras Guardadas (Standby)

### 🖼️ Capas Oficiais Online das Obras (Substituição de Capas de Scans)
- **Motivação:** Muitas obras possuem a primeira página com créditos da scan ("Recrutamos editores / Acesse nosso Discord"), poluindo a visualização da estante/biblioteca.
- **Solução Arquitetural Planejada:**
  1. **Fonte das Imagens:** Utilizar as APIs já integradas em `MetadataService.kt` (AniList GraphQL e MangaDex REST), que fornecem a arte de capa oficial da editora em altíssima resolução (`coverImage.extraLarge` / `cover_art`).
  2. **Escopo de Aplicação:** A capa oficial online é aplicada para a **Obra como um todo** (Card na Home/Estante e Banner Hero do Topo de `SeriesDetailActivity`). Os arquivos e miniaturas dos capítulos internos continuam mostrando a primeira página do arquivo original.
  3. **Controle Cirúrgico por Obra (Tela da Obra):** No diálogo de Metadados / Toque longo na capa de `SeriesDetailActivity`, opção `[ 🖼️ Baixar Capa Oficial Online ]` com prévia antes de aplicar, e opção `[ ↺ Restaurar Capa do Arquivo ]` para reverter a qualquer momento. Armazenamento local em `files/covers/custom_{seriesId}.jpg`.
  4. **Automação Opcional nos Ajustes:** Chave nos Ajustes: *"Baixar capa oficial automaticamente ao sincronizar metadados"*.
- **Status:** Ideia aprovada conceitualmente e guardada no backlog. Não alterar código nem compilar até ordem expressa do usuário.

### 🎨 Esquema Semântico de Cores para Status de Obras/Leitura
- **Ideia:** Identidade visual semântica para indicar status e intenção de leitura:
  - **Verde Esmeralda (`#10B981`):** Concluído / Lido (`✓ Concluído`).
  - **Ciano Cyber (`#06B6D4`):** Lendo / Em Progresso Ativo (`Lendo` / Porcentagem).
  - **Âmbar Dourado (`#F59E0B`):** Pretendo Ler / Vou Ler (`⏳ Vou Ler`).
  - **Muted Slate (`#94A3B8` / `#64748B`):** Não iniciado / Padrão.
- **Possíveis Aplicações Futuras:** Detalhes da obra, telas de estatísticas, chips temáticos ou badges contextuais específicos.
- **Status:** Guardado no backlog para futuras aplicações.

### 🧹 Lembrete de Refatoração / Organização Incremental (Antes de Grandes Mudanças)
- **Regra combinada com o usuário:** **Lembrar o usuário** antes de iniciar qualquer nova funcionalidade grande em `MainActivity.kt` (~1.662 linhas) ou `ReaderActivity.kt` (~1.455 linhas), ou quando o agente julgar necessário.
- **Escopo sugerido (incremental, sem mudar 1px do visual):**
  1. Centralizar as 34 chamadas de `SharedPreferences` em um `AppPrefs.kt` único.
  2. Separar as abas de Ajustes e Histórico da `MainActivity` (e quebrar `activity_main.xml` com `<include>`).
  3. Separar HUD/controles da `ReaderActivity` da renderização de páginas.
  4. Limpar warnings de compilação e resquícios antigos.
- **Status:** Em standby (sem urgência; disparar lembrete quando surgir uma demanda grande).

---

## 📌 Melhorias da Versão v1.8.6.4

1. **Remoção do Botão de Favorito no Topo da Obra (`SeriesDetailActivity`):**
   - Eliminado o botão circular de estrela da barra superior de detalhes da série, liberando largura total para o título da obra e estatísticas sem cortes.
   - O controle de favoritos continua disponível nos cards da Home/Estante e na Central do Leitor.
2. **Persistência do Modo de Ordenação:**
   - Salvo em `SharedPreferences` (`pref_sort_by_date`) ao tocar em "Ordenar por Data" ou "Ordenar por Nome".
   - Restaurado automaticamente na abertura do app.
3. **Sincronização Bidirecional dos Favoritos:**
   - `BookRepository.batchUpdateBooks`: Agora insere livros novos no arquivo de progresso quando favoritados, mesmo que ainda não tenham sido abertos.
   - `MainActivity.onResume`: Sincroniza em tempo real `isFavorite` e `favoriteReadingState` de todos os livros em memória.
   - `StatsActivity.buildFavoriteSeries`: Agrupamento unificado por arquivo físico para evitar cards duplicados na contagem de favoritos.

---

## ☀️ Sistema Inteligente de Brilho (Sistema Android vs Manual)

- **Modo Sistema (`BRIGHTNESS_OVERRIDE_NONE = -1.0f`):** O leitor entrega 100% do controle da tela ao Android, respeitando a barra de notificações e o sensor de brilho ambiente automático do aparelho.
- **Modal Flutuante de Brilho (`activity_reader.xml` & `ReaderActivity.kt`):**
  - Chip interativo `[ ✓ Sistema ]` no topo da caixa flutuante.
  - Ao tocar no chip ou arrastar o slider, alterna suavemente entre Sistema e Manual.
  - No modo Sistema, o slider é esmaecido e exibe o label `"Sistema Android (Automático)"`.
  - No modo Manual, libera o slider de 5% a 100% e salva a porcentagem escolhida.
- **Aba de Ajustes (`MainActivity.kt` & `activity_main.xml`):**
  - Switch `"Brilho do Sistema Android"` na seção de preferências de leitura para ativação/desativação global rápida.
- **Persistência Global:** Salvo em `SharedPreferences` (`pref_reader_use_system_brightness` e `pref_reader_manual_brightness`) para todo o app.

---

## ⭐ Vetores Perfeitamente Centralizados de Favorito (`ic_star_filled` e `ic_star_outline`)

- Anteriormente, o ícone de estrela usava caracteres de texto Unicode (`☆` e `⭐`), que nas fontes do Android possuem métricas verticais assimétricas (espaço extra para descendentes de letras), causando um deslocamento visual para cima e para a esquerda dentro do círculo.
- Foi substituído por **Vector Drawables nativos** matematicamente centralizados em coordenadas de viewport 24x24:
  - `ic_star_filled.xml`: Estrela preenchida em Ouro Cyber (`#F59E0B`).
  - `ic_star_outline.xml`: Estrela em contorno Slate suave (`#94A3B8`).
- Renderizados via `ImageView` com `scaleType="fitCenter"` nos cards da biblioteca (`item_comic_card.xml`), no topo da tela de detalhes da obra (`activity_series_detail.xml`) e na lista de favoritos (`item_favorite_manage.xml`), garantindo **100% de precisão de alinhamento e centralização** em qualquer densidade de tela.

---

## 💎 Sistema Universal de Diálogos SENTRYdroid (`SentryDialog.kt`)

Todos os diálogos nativos do sistema (`AlertDialog` cinza quadrado) foram eliminados e padronizados para o design Cyber Dark Glass:
1. **Layout Base (`dialog_sentry_generic.xml`):**
   - Cantos arredondados de 24dp (`CardView` com fundo transparente).
   - Borda ciano com 35% de brilho (`bg_dialog_achievement_border.xml`).
   - Fundo `#0F1626` (Cyber Dark Glass).
   - Botão fechar `✕` no canto superior direito.
   - Ícone central estilizado (`bg_dialog_icon_container.xml`).
   - Itens de lista e opções estilizados com feedback tátil e cantos de 12dp (`bg_dialog_option_item.xml`).
   - Botões de confirmação estilizados em Ciano (`bg_button_cyan.xml`) ou Perigo/Remoção em Vermelho (`bg_button_danger.xml`).
2. **Métodos do Helper:**
   - `SentryDialog.showOptions(context, title, options, icon, message, onSelect)`: Menu de ações em lista (ex: long-press de capítulo com "Marcar como Lido ✓", "Ler este Capítulo", "Marcar Anteriores como Lidos", opções de status de favoritos, troca de foto de avatar).
   - `SentryDialog.showConfirmation(context, title, message, icon, positiveText, negativeText, isDestructive, onConfirm)`: Confirmações seguras com botão destrutivo vermelho ou padrão ciano (ex: remover pasta, zerar estatísticas, restaurar dados de fábrica).
   - `SentryDialog.showInput(context, title, message, icon, hint, currentText, positiveText, onConfirm)`: Entrada de texto com campo Dark Glass e foco automático (ex: buscar sinopse online por ID AniList/MAL/MangaDex).
3. **Diálogo de Detalhes de Conquista (`dialog_achievement_detail.xml`):**
   - Apresenta ícone, título, descrição detalhada, badge de status (`✓ CONQUISTA DESBLOQUEADA` ou `🔒 BLOQUEADA`), progresso atual e botão "Entendido" ciano.

---

## 📚 2. Formatos Suportados e Arquitetura de Parsers (`IBookParser`)

Todos os parsers implementam a interface `IBookParser`:
- `getTotalPages(): Int`
- `getPageBitmap(pageIndex: Int): Bitmap?`
- `extractCover(): Bitmap?`
- `close()`

### Formatos:
1. **`CBZ` (`CbzParser.kt`)**: Arquivos ZIP contendo imagens (`.jpg`, `.png`, `.webp`, `.avif`). Suporta ordenação natural de páginas (`NaturalOrderComparator`) e desmembramento automático de subpastas de capítulos internos.
2. **`CBR` (`CbrParser.kt`)**: Arquivos RAR processados via biblioteca Junrar com suporte a subpastas.
3. **`PDF` (`PdfParser.kt`)**: Renderização página a página via `android.graphics.pdf.PdfRenderer`.
4. **`IMG` (`ImageFolderParser.kt`)**: Pastas comuns contendo imagens soltas. A pasta vira o capítulo/obra automaticamente com cálculo de tamanho recursivo e ordenação natural.
5. **`EPUB` (`EpubParser.kt`)**:
   - **Suporte Dual:** Lê perfeitamente livros de literatura (com tipografia, temas e paginação dinâmica) e mangás/HQs empacotados em EPUB (KCC).
   - **Desmembramento de Volumes em Capítulos:** Detecta se o volume possui múltiplos capítulos em subpastas ou TOC e desmembra na tela da série.

---

## 🎨 3. Interface do Usuário e Design System (Dark Glass)

### A. Home (`MainActivity.kt` & `activity_main.xml`):
- **Barra de Chips de Filtro em Linha Única:**
  - `[ Todos ]  [ Lendo ]  [ CBR / CBZ ]  [ PDF ]  [ EPUB ]  [ IMG ]`
  - Todos os 6 chips cabem em uma linha em telas de 392dp sem corte.
- **Cores dos Badges de Formato:**
  - `CBR`: `#A855F7` (Roxo)
  - `CBZ`: `#06B6D4` (Ciano)
  - `PDF`: `#F43F5E` (Coral)
  - `EPUB`: `#10B981` (Verde Esmeralda)
  - `IMG`: `#EAB308` (Âmbar Dourado)

### B. Leitor (`ReaderActivity.kt` & `activity_reader.xml`):
- **Botão Inteligente no 4º Slot da Barra Superior:**
  - Mangás/PDFs/Pastas: **`[ CROP ]`** (corte de margens brancas).
  - Livros EPUB de literatura: **`[ FONTE ]`** (ajuste de fontes, tamanho e temas).
- **Barra Inferior Integrada:**
  - `[ ‹ ANTER. ]` `[ 5 ]` `──────●──────` `[ 25 ]` `[ PRÓX. › ]`
  - Botões de navegação nas pontas laterais e SeekBar centralizada, eliminando toques falsos.

---

## ⚙️ 4. Comandos e Procedimentos de Manutenção

### Compilar o Release APK:
```cmd
set JAVA_HOME=L:\APK\jdk
cd /d L:\APK\CoverDroid
L:\APK\gradle\bin\gradle.bat assembleRelease
```

### Copiar para a Pasta de Distribuição:
```powershell
Copy-Item L:\APK\CoverDroid\app\build\outputs\apk\release\app-release.apk L:\APK\SENTRYdroid_v1.8.5.0_Release.apk
Copy-Item L:\APK\CoverDroid\app\build\outputs\apk\release\app-release.apk L:\APK\SENTRYdroid.apk
```

### Instalar no Celular via ADB:
```powershell
L:\APK\android-sdk\platform-tools\adb.exe -s 3a96043b install -r L:\APK\SENTRYdroid_v1.8.5.0_Release.apk
L:\APK\android-sdk\platform-tools\adb.exe -s 3a96043b shell am start -n com.michel.coverdroid/com.cover.reader.ui.MainActivity
```

---

## 📝 5. Histórico Recente de Versões (Ordem Cronológica Decrescente)

- **v1.8.6.0 (Build 92):**
  - **Sistema Completo de Favoritos (`isFavorite` & `favoriteReadingState`):**
    - Adicionado o chip `[ ⭐ Fav ]` no topo da estante com destaque âmbar (`bg_chip_fav_selected`), permitindo filtrar instantaneamente apenas as obras favoritadas.
    - Adicionado botão de favoritar estrela `⭐` no canto superior direito de cada card da estante com toggle dinâmico de 1 clique e persistência automática em `library_metadata.json`.
    - Adicionado botão de favoritar estrela `⭐` no topo da tela de detalhes da série (`SeriesDetailActivity`).
    - Badges sutis e elegantes no canto inferior da capa para obras favoritas: `LENDO`, `⏳ VOU LER`, `✓ CONCLUÍDO`.
  - **Central do Leitor no Avatar com Sistema de Abas (`StatsActivity`):**
    - **Aba 1: `[ 📊 Estatísticas Avançadas ]`:**
      - **12 Conquistas do Leitor (Gamificação)** dispostas em uma grade 4x3 compacta, perfeitamente enquadrada na tela do celular (Constante, Devorador, Coruja, Maratona, Coleção, Velocista, Fiel, Centurião, Versátil, Foco, Curador, Lenda).
      - **Popup Flutuante ao Tocar em Qualquer Conquista:** Exibe ícone grande, status (`✓ CONQUISTA DESBLOQUEADA` em verde ou `🔒 BLOQUEADA`), descrição completa e barra com o progresso atual do leitor.
      - **Mapa de Calor de Leitura (Heatmap 30 Dias):** Grade de 30 quadradinhos com níveis dinâmicos de intensidade de leitura.
      - Preservação total do perfil do leitor, grid 2x2, consumo de bateria em mAh, gráficos de gêneros e dia mais ativo.
    - **Aba 2: `[ ⭐ Meus Favoritos ]`:**
      - Resumo da coleção: total de obras favoritadas, tempo acumulado e barra de progresso geral.
      - Barra de filtros de estado: `Todos`, `📖 Lendo`, `⏳ Vou Ler`, `✓ Concluídos`.
      - Lista rica de gerenciamento (`item_favorite_manage.xml`) com miniatura da capa, status, barra de progresso, botão de ação direta (`▶ Continuar`, `⚡ Começar`, `↺ Reler`), seletor de status e botão de desfavoritar rápido.
  - **Cold Boot Time Verificado via ADB:** **390 ms** no Pocophone F1 (abertura praticamente instantânea).
  - **Preservação de Navegação:** Barra inferior nativa (`Biblioteca`, `Histórico`, `Ajustes`) 100% mantida sem nenhuma alteração ou regressão.

- **v1.8.5.0 (Build 91):**
  - **Otimização Extrema de Inicialização e Persistência de Capas (Eliminação da Tela Preta/Spinner e Queda de Cache):**
    - Corrigido o problema onde o app demorava para carregar na abertura, às vezes ficando com tela preta e o indicador de carregamento girando enquanto esperava as capas aparecerem.
    - **Causa Raiz 1 (Perda Periódica de Capas por Limpeza do Sistema):** O diretório `covers` ficava em `context.cacheDir`. O otimizador de memória e limpador profundo da MIUI (Xiaomi) apagava a pasta periodicamente, fazendo o app perder todas as miniaturas e ter que re-extrair tudo do zero.
      - **Solução:** Movido `coversDir` para `context.filesDir/covers`, área interna persistente e protegida do Android onde o sistema NUNCA apaga arquivos. Implementada migração automática e correção de paths antigos no JSON.
    - **Causa Raiz 2 (Abertura Síncrona de Dezenas de Arquivos no Startup):** Em `buildSeriesAndFoldersCache()`, o app chamava `BookParserFactory.getInternalChapters` para cada arquivo físico na biblioteca (60+ arquivos CBZ, CBR, EPUB) toda vez que abria, abrindo zip e rar síncronos na inicialização.
      - **Solução:** Criado `chaptersCache` persistente em `BookParserFactory` (com `chapters_cache.json`), memorizando subcapítulos por assinatura de arquivo (`path + length + lastModified`). Arquivos inalterados respondem em 0ms sem abrir o arquivo compactado no disco.
    - **Causa Raiz 3 (Spinner e Bloqueio Visual Desnecessário):** `loadingIndicator` agora só é exibido se a estante estiver completamente vazia. Se já existirem livros em cache, a estante é desenhada instantaneamente (< 20ms).
    - **Causa Raiz 4 (Duplo Carregamento no Cold Boot):** Corrigida a colisão de ciclo de vida onde `onCreate` e `onResume` chamavam `loadLibrary` concorrentemente ao abrir o app.
    - **Causa Raiz 5 (I/O Massivo no Background):** `startBackgroundCoverExtraction` agora salva metadados em lote (`batchUpdateBooks`) uma única vez ao final, em vez de reescrever o arquivo JSON 30+ vezes durante a extração. O sync de `Download/manga` agora checa `lastModified` do diretório antes de rodar `scanDirectory`.
    - **Causa Raiz 6 (Overhead no RecyclerView):** `ComicAdapter` agora só gera fallback dinâmico se `coverPath` for nulo, poupando a criação de Bitmaps durante a rolagem de itens com capa.

- **v1.8.4.3 (Build 90):**
  - **Suporte a Detecção Automática de Contêineres CBZ / CBR por Magic Bytes (`BookParserFactory.kt`, `MainActivity.kt`, `ReaderActivity.kt`):**
    - Corrigido o problema onde capítulos de *Solo Leveling* (e outros quadrinhos com extensão `.cbr`) não abriam no leitor.
    - Causa: Os arquivos são contêineres ZIP (`50 4B 03 04`) salvos incorretamente com extensão `.cbr`. O parser tentava abri-los via Junrar (RAR) e falhava.
    - `BookParserFactory` agora inspeciona os magic bytes dos arquivos: se um `.cbr` for na verdade um ZIP, utiliza transparentemente o `CbzParser`; se um `.cbz` for um RAR, utiliza o `CbrParser`.
    - Implementado fallback mútuo resiliente para garantir abertura de qualquer variante de arquivo compactado.
    - Unificado o método `BookParserFactory.getInternalChapters(...)` em todo o aplicativo.

- **v1.8.4.2 (Build 89):**
  - **Correção do Indicador 'LENDO' no Índice da Gaveta Lateral e Botão de Leitura da Série (`ReaderActivity.kt`, `SeriesDetailActivity.kt`):**
    - Corrigido o bug onde, ao abrir o CAP01 de uma série (ex: *Itoko no Onee-chan ni Amaechau*), o índice do leitor marcava erroneamente o último capítulo (CAP09) como "LENDO".
    - Causa: em `updatePageIndicator`, a rotina `currentSeriesChapters.lastOrNull { it.startPage <= pageIndex }` (feita para livros de literatura EPUB com TOC de páginas) era executada para séries de mangás/CBZ. Como em quadrinhos todos os capítulos iniciam em `startPage = 0`, a condição pegava o último capítulo da série inteira (`CAP09`) e substituía o ID ativo no adaptador da gaveta.
    - Agora essa rotina só roda estritamente se for um livro de literatura em volume único com capítulos marcados por páginas (`isEpubInternalTocMode`). Em mangás e séries normais, o capítulo ativo é sempre e com precisão o livro atualmente aberto (`comicBook.id`).
    - Alinhado também o botão de ação principal da tela da série (`btnResumeSeries`), garantindo que o clique abra exatamente o capítulo não lido que está escrito no rótulo do botão.

- **v1.8.4.1 (Build 88):**
  - **Correção da Capa Unificada quando 'Capas Individuais' está Desativada (`MainActivity.kt`, `SeriesDetailActivity.kt`):**
    - Corrigido o bug onde *The Breaker* e *Ore Monogatari* ficavam sem capa na estante e na lista de capítulos quando a opção *"Capas Individuais por Capítulo"* era desativada.
    - Causa: Na rotina de extração em background (`startBackgroundCoverExtraction`), quando a opção estava desativada, a verificação retornava `false` para itens com `subfolder != null`, impedindo a extração da capa do volume pai e deixando a capa dos capítulos vazia (`null`).
    - Agora, quando a opção está desativada, o sistema extrai e vincula a capa principal do volume pai (`subfolder = null`) a todos os capítulos desmembrados e atualiza a estante imediatamente.
    - O listener do switch agora dispara a reconstrução do cache, atualização dos filtros e reextração em background imediata para atualização instantânea na interface.

- **v1.8.4 (Build 87):**
  - **Opção de Capas Individuais por Capítulo e Suporte a Volumes EPUB (`activity_main.xml`, `MainActivity.kt`, `EpubParser.kt`, `SeriesDetailActivity.kt`):**
    - Adicionado novo switch nas configurações (**Ajustes ➔ 📖 Leitura**): *"Capas Individuais por Capítulo"* (chave `pref_individual_chapter_covers`, ativada por padrão).
    - **Capas Próprias para Cada Capítulo:** Quando ativado, cada capítulo desmembrado de um volume (CBZ ou EPUB) utiliza como miniatura a 1ª página daquele capítulo específico (ex: Cap 12 com a pág 12, Cap 13 com a pág 13), em vez de repetir a capa geral do volume pai.
    - Se a opção for desativada pelo usuário, todos os capítulos daquele volume compartilham a capa principal do volume.
    - **Suporte no `EpubParser.kt`:** Corrigida a extração de capa em EPUBs desmembrados (`subfolder != null`), ignorando a tag `<meta name="cover">` global do OPF do volume para extrair a primeira imagem real daquele capítulo em segundo plano.
    - **Extração Dinâmica na Tela da Série (`SeriesDetailActivity.kt`):** Se algum capítulo desmembrado não tiver sua capa individual gerada no cache, a tela de detalhes gera automaticamente a miniatura em background sem travar a interface.

- **v1.8.3.3 (Build 86):**
  - **Correção de Mangás EPUB de Capítulo Único e Prevenção de Falsos Capítulos por Página (`EpubParser.kt`, `ReaderActivity.kt`):**
    - Corrigido o problema onde EPUBs de mangá com um único capítulo (gerados pelo KCC, ex: *Kanojo no Tomodachi*) tratavam cada página como um capítulo separado.
    - Causa: o KCC divide mangás gerando um arquivo `.xhtml` para cada imagem. O `EpubParser` criava um `RawChapter` para cada `.xhtml` e adicionava uma entrada no `tableOfContents`, fazendo com que um capítulo de 20 páginas gerasse 20 entradas no TOC (cada uma com 1 página). No `ReaderActivity`, o leitor substituía a lista de capítulos da obra por esse TOC falso de páginas.
    - **Filtro Anti-Falso-TOC em Mangás (`EpubParser.kt`):** Se `isComicOrManga == true`, o parser agora detecta se o TOC é uma lista de páginas gerada pelo KCC (`tableOfContents.size >= totalPages`, todos com 1 página, ou títulos com numeração de página) e limpa o `tableOfContents`.
    - **Proteção no Leitor (`ReaderActivity.kt`):** Em obras de quadrinhos/mangás (`isComicOrManga == true`), o leitor não quebra o livro em capítulos virtuais `#ch_`; mantém estritamente a lista de capítulos reais da série (os arquivos da pasta), navegando as páginas internamente no leitor normalmente.

- **v1.8.3.2 (Build 85):**
  - **Correção da Navegação de Capítulos Próximo / Anterior em Volumes EPUB (`ReaderActivity.kt`):**
    - Corrigido o bug onde clicar em `[ PRÓX. ]` ou `[ ANTER. ]` em mangás EPUB divididos em capítulos por subpastas (KCC) não trocava de capítulo.
    - Causa: o leitor identificava que o arquivo de destino era o mesmo (`targetBook.filePath == book.filePath`) e tentava navegar internamente como se fosse um livro literário em volume único (TOC por páginas `#ch_`), rolando para `startPage = 0` do mesmo capítulo sem trocar o parser.
    - Agora o sistema diferencia perfeitamente os dois tipos de EPUB: se o livro possui `subfolder != null`, o leitor fecha o parser atual, abre o novo `EpubParser` apontando para a subpasta do novo capítulo, zera o índice de página para 0 e carrega a contagem correta de páginas e imagens do próximo capítulo.
    - Correção estendida para a seleção de capítulos na gaveta lateral (`setupDrawer`), garantindo troca instantânea de capítulo também pelo menu lateral.
    - Otimização do método de busca `findCurrentChapterIndex`, priorizando a correspondência exata de `subfolder` e `filePath`.

- **v1.8.3.1 (Build 84):**
  - **Correção Completa do Pipeline de Avatar e Foto de Perfil (`AvatarManager.kt`, `StatsActivity.kt`, `MainActivity.kt`):**
    - Corrigido o problema onde fotos selecionadas não apareciam: o layout do XML mantinha `app:tint` ativo (`imageTintList`), o que cobria a foto do usuário com uma camada de tinta sólida ciano ou cinza.
    - `loadAvatar` agora executa `ImageViewCompat.setImageTintList(imageView, null)`, `imageView.imageTintList = null` e `clearColorFilter()`, garantindo cores vivas e 100% da fidelidade cromática da foto do usuário.
    - **Center-Crop Quadrado Inteligente 1:1:** Qualquer imagem retangular, vertical ou horizontal da galeria é centralizada e recortada automaticamente em formato quadrado perfeito (512x512 px) com corte circular no Coil, sem deformações.
    - **Proteção Anti-OOM:** Subamostragem prévia (`inSampleSize`) com `inJustDecodeBounds`, permitindo selecionar fotos pesadas de câmeras modernas (12MP, 48MP, 108MP) sem estourar a memória RAM do smartphone.
    - **Orientação EXIF:** Corrige automaticamente a rotação da imagem da câmera (90°, 180°, 270°) com `android.media.ExifInterface`, impedindo fotos deitadas ou invertidas.
    - **Processamento Assíncrono:** O salvamento e redimensionamento da foto agora rodam em corrotina de background (`Dispatchers.IO`), mantendo a interface instantânea e fluida.

- **v1.8.3 (Build 83):**
  - **Desmembramento de Volumes em Capítulos Individuais para EPUB (`EpubParser.kt`, `MainActivity.kt`, `ReaderActivity.kt`, `BookParserFactory.kt`, `InternalChapter.kt`):**
    - Suporte completo ao desmembramento automático de volumes e mangás em EPUB com múltiplos capítulos (gerados pelo KCC ou com subpastas internas em `Images/` ou `Text/`).
    - `EpubParser.getInternalChapters(file)` analisa a estrutura interna do arquivo ZIP e extrai os capítulos detectando as subpastas e associando aos títulos oficiais do Sumário (`toc.ncx` / `nav.xhtml`).
    - Cada capítulo vira um item individual na tela da série com título limpo (ex: `Kuro to Shiro_Volume 1 Capítulo 1`, `Kuro to Shiro_Volume 1 Capítulo 2`), contagem de páginas exata (106 pág., 81 pág.) e capa individual da primeira página daquele capítulo.
    - Ordenação sequencial automática: ao colocar múltiplos volumes dentro da pasta da obra (ex: `Vol. 01.epub`, `Vol. 02.epub`), o `NaturalOrderComparator` organiza todos os capítulos de todos os volumes em ordem contínua (1, 2, 3, 4...).
    - `EpubParser(file, subfolder)` passa a filtrar estritamente as páginas e imagens pertencentes àquele capítulo específico, sincronizando leitura, paginação e status de lido de forma isolada por capítulo.

- **v1.8.2.1 (Build 82):**
  - **Correção de Nomes de Pastas com Pontos no Modo IMG (`BookRepository.kt`, `ChapterAdapter.kt`, `SeriesDetailActivity.kt`, `ReaderActivity.kt`, `ReaderChapterAdapter.kt`, `ComicBook.kt`):**
    - Corrigido o truncamento de nomes de pastas no modo `IMG`: antes o título de diretórios era extraído usando `file.nameWithoutExtension`, o que fazia com que pastas como `CAP VOL.5`, `10.5` ou `Vol.1` tivessem tudo após o ponto descartado (exibindo apenas "CAP VOL" ou "10").
    - Diretórios não possuem extensão de arquivo; agora o sistema valida `if (file.isDirectory) file.name else file.nameWithoutExtension`, preservando integralmente números decimais e pontos nos títulos de capítulos e pastas.
    - Sincronização automática de cache em `BookRepository`: ao escanear a biblioteca, entradas já salvas em cache com nomes de pastas truncados têm o campo `title` automaticamente atualizado com o nome completo da pasta.
    - O modelo `ComicBook` agora possui `var title: String`, permitindo que os títulos no cache em disco sejam corrigidos dinamicamente sem necessidade de limpar os dados do app.
    - Fallbacks atualizados em `ChapterAdapter`, `SeriesDetailActivity` (diálogos e botões de leitura), `ReaderActivity` e `ReaderChapterAdapter` para respeitar o nome completo de diretórios.

- **v1.8.1 (Builds 79-80):**
  - **Suporte a Múltiplas Imagens Sequenciais e Ilustrações Intercaladas em EPUBs (`EpubParser.kt`):**
    - Corrigido o descarte de imagens em arquivos XHTML com múltiplas ilustrações: o parser anterior utilizava `if (imgMatcher.find())` capturando apenas a primeira imagem de cada arquivo e descartando todas as subsequentes.
    - No caso de *Sakurasou No Pet Na Kanojo Vol.02*, `Illustrations.xhtml` continha 4 imagens seguidas e `Body.xhtml` continha 9 ilustrações intercaladas no texto. O parser antigo pegava apenas 3 imagens no livro todo (perdendo 11 imagens).
    - Criado o pipeline sequencial `parseChapterContents(chunkHtml, xhtmlDir)` que detecta todas as tags `<img...>` e `<image...>` e divide o documento na ordem natural: imagens viram `EpubPage.ImagePage` e os trechos de texto viram `EpubPage.TextPage`.
    - Resultado: As 5 imagens do início (Capa + 4 ilustrações seguidas) aparecem exatamente como no Google Play Livros, além de todas as outras 9 ilustrações no decorrer dos capítulos.
    - Sanitização de resíduos: adicionada validação `isValidTextContent` e consumo integral de tags SVG `<image...></image>` para impedir páginas de texto vazias ou residuais com `>`.

- **v1.8.1 (Build 78):**
  - **Sincronização da Contagem de Páginas da Barra com o Rodapé da Página (`EpubParser.kt`):**
    - Corrigida a divergência de paginação em livros EPUB: o rodapé da página exibia a contagem interna do capítulo (ex: `Pág. 3 de 15`), enquanto a barra do leitor exibia a contagem global do livro (ex: `38 / 121`).
    - Agora o rodapé direito da página desenha a numeração global idêntica à barra (`$currentGlobalPage / $totalPages`, ex: `38 / 121`), garantindo 100% de paridade.
    - O rodapé esquerdo passa a indicar opcionalmente o progresso daquele capítulo (`Capítulo: pág. X de Y`), mantendo clareza total.

- **v1.8.1 (Builds 74-77):**
  - **Decodificador Nativo AVIF Universal (`ImageDecoderCompat.kt`):**
    - Suporte híbrido automático a imagens `.avif` em todos os formatos (CBZ, CBR, EPUB e pastas IMG).
    - No Android 12+ (API 31+): utiliza o decodificador nativo do sistema operacional (`android.graphics.ImageDecoder`).
    - No Android 11 ou anterior (incluindo o Pocophone F1 no Android 10): utiliza o pipeline JNI embutido com `libavif`, garantindo abertura instantânea de mangás e quadrinhos modernos com compressão AVIF.
    - Zero telemetria, zero conexões externas, 100% offline e seguro.
  - **Cálculo de Tamanho Real em Obras de Pasta IMG (`ComicBook.computeFolderSize`):**
    - Corrigido o cálculo de tamanho no modo `IMG`: antes exibia o tamanho estático de cabeçalho do diretório (4 KB); agora calcula recursivamente o peso total de todas as imagens contidas na pasta e formata dinamicamente em MB/GB.
  - **Decodificação de Entidades HTML/XML em Textos EPUB (`EpubParser.kt`):**
    - Sanitização completa com decodificador abrangente de entidades HTML e caracteres acentuados (`&aacute;`, `&#233;`, `&quot;`, `&nbsp;`, etc.), garantindo que títulos e parágrafos de livros como *Sakurasou* e clássicos da literatura sejam renderizados de forma legível e sem artefatos.
  - **Índice / Sumário Completo de Capítulos em Livros EPUB (`ReaderActivity.kt`, `EpubParser.kt`, `ReaderChapterAdapter.kt`):**
    - O drawer lateral `[ ÍNDICE ]` agora reconhece nativamente a estrutura interna de livros EPUB via `getTableOfContents()`.
    - Cada capítulo/seção do EPUB é listado com seu título original, página inicial (`Página X`) e quantidade de páginas do capítulo (`Y pág.`).
    - Toque no capítulo: salta instantaneamente para a página correspondente (`viewPager.setCurrentItem` ou rolagem suave no Webtoon) sem fechar nem reabrir o parser.
    - Sincronização em tempo real: o leitor destaca com badge `[LENDO]` o capítulo exato em que o leitor está com base na página atual.
    - Navegação pelos botões `[ ANTER. ]` e `[ PRÓX. ]`: avança e retrocede diretamente entre os capítulos internos do EPUB.
  - **Restauração e Limpeza de Dados do Aplicativo (`MainActivity.kt`, `activity_main.xml`):**
    - Adicionado o botão `⚠️ Restaurar Dados e Configurações` na tela de Ajustes, logo abaixo de `🗑️ Limpar Cache de Capas`.
    - Diálogo com aviso explícito de segurança alertando sobre a restauração ao estado limpo de fábrica (sem afetar os arquivos de mangá/livro do usuário no armazenamento).
    - Limpa com 1 clique todos os `SharedPreferences`, `cacheDir` e `filesDir` (histórico de leitura, pastas adicionadas, sinopses offline e capas cacheadas) e reinicia a aplicação de forma limpa.

- **v1.8.0.8 (Build 73):**
  - **Suporte Expandido de Imagens em Arquivos Comprimidos:**
    - Adicionado suporte a extensões `.avif`, `.jfif`, `.bmp` e `.gif` em arquivos `.cbz`, `.cbr`, mangás em `.epub` e pastas `IMG`.

- **v1.8.0.7 (Build 72):**
  - **Limpeza do Menu de Ajustes:**
    - Removido o botão redundante "Forçar Varredura Completa do Dispositivo" de `activity_main.xml` e `MainActivity.kt`.
    - O card "Biblioteca e Armazenamento" agora exibe apenas a ação essencial "Limpar Cache de Capas".

- **v1.8.0.6 (Build 71):**
  - **Separação Nativa entre Mangás em EPUB e Livros de Literatura:**
    - `EpubParser.isComicOrManga`: detecção automática da natureza do EPUB (se for imagens escaneadas, é classificado como mangá; se for texto, classificado como livro de literatura).
    - `EpubParser.getPageBitmap`: para mangás em EPUB, entrega o bitmap na resolução e proporção originais (sem margens artificiais). O `ZoomableImageView` faz o preenchimento nativo na tela, igual ao CBZ/CBR.
    - **Modo Webtoon Contínuo sem Gaps:** no modo Webtoon, páginas de mangá em EPUB encadeiam de forma 100% contínua sem nenhum espaço preto ou claro entre as páginas.

- **v1.8.0.5 (Build 70):**
  - **Suporte Pleno e Reconhecimento Automático de Pastas de Imagens (`IMG`):**
    - Reconhecimento automático de pastas de imagens soltas na estante.
    - Separação inteligente de obras em pastas raiz genéricas (`Download`, `manga`).

- **v1.8.0.4 (Build 69):**
  - **Desativação Total do ForceDark do MIUI / Android (Preservação 100% de Cores):**
    - `android:forceDarkAllowed="false"` impedindo que a MIUI inverta os fundos claros para preto ou transforme o botão Claro em marrom.
    - Renderização em ARGB_8888 para o Leitor EPUB.

- **v1.8.0.3 (Build 68):**
  - Janela de Ajustes de Leitura ancorada na base da tela (`Gravity.BOTTOM`).
  - Cards de Temas com Cores Tipográficas Corretas (OLED, Sépia, Charcoal, Claro).
  - Eliminação Definitiva da Tela Preta em Serif 140%.
  - Recalibração harmônica da escala de fontes (70% a 150%).

- **v1.8.0.1 (Build 66):**
  - Correção da Indexação de Subcapítulos CBZ.
  - Preservação de subcapítulos em `BookRepository.kt` com retenção de entradas de subpastas.

- **v1.8.0 (Build 65):**
  - Reconstrução completa do motor **`EpubParser`** com suporte a texto paginado e mangás em EPUB.
  - Substituição inteligente de `[ CROP ]` por **`[ FONTE ]`** em livros EPUB.
  - Modal Dark Glass de personalização com ajuste de tamanho de fonte, família tipográfica e temas de cores.

- **v1.7.9 (Build 64):**
  - Adicionado suporte nativo a pastas de imagens soltas (**`IMG`**).
  - Chips da Home em linha única apenas com siglas: `Todos`, `Lendo`, `CBR / CBZ`, `PDF`, `EPUB`, `IMG`.

- **v1.7.8 (Build 63):**
  - Diagnóstico e fix inicial da navegação de capítulos e criação dos seletores Dark Glass com contorno.

---
*Documento gerado e sincronizado em 15/11/2026 (v1.8.3.1 - Build 84).*
