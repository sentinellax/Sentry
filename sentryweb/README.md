# 🛡️ SENTRYweb

Versão **servidor web self-hosted** do **SENTRYdroid**, construída em **Go (binário único + frontend embutido via `//go:embed`) + SQLite WAL**, projetada para rodar tranquilamente em hardware modesto como um **Raspberry Pi 3 (1 GB RAM + Cartão SD / CasaOS)** jogando toda a renderização pesada (PDF, EPUB, MOBI, Webtoon, Auto-Crop, Zoom/Pan) para o navegador do cliente.

<p align="center">
  <img src="../docs/screenshots/sentryweb-shelf.png" alt="SENTRYweb — Estante OLED" width="90%" />
</p>

---

## ✨ Destaques (Paridade 1:1 com SENTRYdroid)

- **Identidade Visual OLED:** Paleta `#000000` / `#0F1115` / Ciano `#00E5FF` idêntica ao SENTRYdroid, 3 colunas no mobile e grade fluida no desktop.
- **Biblioteca & Estante:** 5 pílulas de status (`Todos`, `Lendo`, `Vou Ler`, `Concluídos`, `Fav`), carrossel compacto `EM ANDAMENTO`, header `PASTAS & SÉRIES` sticky simétrico, filtro de formato (`Formato: <sigla>`) e ordenação independente por pílula.
- **Leitor Multi-Formato Client-Side:**
  - **CBZ / CBR / IMG:** Paginado LTR, Mangá RTL, Webtoon virtualizado com liberação de memória, pinça/duplo-toque zoom, Auto-Crop em `<canvas>`, Grade de Miniaturas, Sumário sincronizado em tempo real (`✓ LIDO`).
  - **PDF:** `pdf.js` 100% offline em `web/vendor/` usando HTTP Byte-Range (`206 Partial Content`) + geração automática de capa na primeira abertura.
  - **EPUB & MOBI:** Renderização HTML/CSS nativa isolada (`epub.go` / `mobi.go`) com temas OLED, Escuro, Sépia e Claro, troca de fonte, tamanho, margens e avanço automático de capítulo.
  - **SENTRYmanager & Perfis:** Painel administrativo protegido por PIN (`manager.go`) com CPU/RAM, cache CBR, explorador de pastas, logs ao vivo, QR Code de acesso e múltiplos perfis de leitor.
  - **Dimmer OLED & Wake Lock:** Modo Sistema/Manual controlado nos Ajustes + Screen Wake Lock API.
- **Central do Leitor:** Estatísticas reais (sessões em `reading_sessions`), mapa de calor de 30 dias, **16 Conquistas em grid 4×4**, **Pop-up estilo Steam**, resposta tátil (`navigator.vibrate`) e **Meus Favoritos** com tempo real acumulado.
- **Metadados Online:** Proxy backend para **AniList**, **MangaDex (PT-BR)** e **MyAnimeList (Jikan)** com cache SQLite e suporte a tags `[al:ID]`, `[mal:ID]` e UUID do MangaDex.
- **Proteção para Raspberry Pi 3:**
  - Zero CGO (`modernc.org/sqlite`), SQLite `WAL` + `synchronous=NORMAL`
  - 1 único worker de capas (`300×450px` JPEG q=82)
  - Cache LRU de CBR em RAM (`/tmp/cbr_cache` / `/dev/shm`, teto de 64 MB)
  - `GOMEMLIMIT=300MiB` e `mem_limit: 320m`

---

## 🐳 Deploy no CasaOS (Raspberry Pi 3) — Recomendado

### Opção A: Build direto no Raspberry Pi 3 e Import no CasaOS

1. Copie a pasta `PI3 SENTRYweb` (sem `.toolchain/` e sem `dist/`) para o Pi 3 (ex: `/opt/sentryweb-src`).
2. Construa a imagem leve (~20–25 MB):
   ```bash
   cd /opt/sentryweb-src
   docker build -t sentryweb:latest .
   ```
3. No painel do **CasaOS**:
   - Clique no **+** → **Install a customized app** → **Import** (canto superior direito).
   - Cole ou importe o conteúdo do arquivo `docker-compose.yml`.
   - Ajuste o caminho do volume `/DATA/Media/Mangas` se sua biblioteca estiver em outro HD/pasta (mantendo `:ro` somente leitura).
   - Clique em **Install** e acesse `http://<ip-do-pi>:8080`.

---

## 💻 Executar Localmente no Windows

Todo o compilador Go portátil está isolado dentro de `.toolchain/go`:

```powershell
# Rodar localmente na porta 8080
.\scripts\run-local.ps1

# Ou já apontando uma pasta inicial da biblioteca
.\scripts\run-local.ps1 -Port 8080 -Library "D:\Mangas"
```

Para gerar os binários de Windows + Raspberry Pi 3 (ARMv7 32-bit e ARM64 64-bit):

```powershell
.\scripts\build-pi3.ps1
```

Os binários ficarão em `dist/`:
- `dist/sentryweb-windows-amd64.exe`
- `dist/sentryweb-linux-armv7` (Raspberry Pi OS 32-bit)
- `dist/sentryweb-linux-arm64` (Raspberry Pi OS 64-bit)

---

## ⚙️ Alternativa sem Docker (`systemd` no Pi 3)

```bash
sudo mkdir -p /opt/sentryweb/data
sudo cp sentryweb-linux-armv7 /opt/sentryweb/sentryweb
sudo chmod +x /opt/sentryweb/sentryweb
sudo apt-get update && sudo apt-get install -y unrar-free p7zip-full
sudo cp scripts/sentryweb.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now sentryweb
```

---

## 🔒 Ativando HTTPS (PWA Instalável + Screen Wake Lock)

Em `http://<ip-do-pi>:8080` todos os recursos funcionam normalmente, mas navegadores só liberam **Instalar PWA** e **Screen Wake Lock API** em `https://` ou `localhost`.

### Opção 1: Tailscale Serve (1 comando, HTTPS automático com certificado válido)
```bash
tailscale serve --bg 8080
```
Acesse pela URL `https://<nome-do-pi>.<sua-tailnet>.ts.net` no celular ou PC!

### Opção 2: Caddy local na LAN
```caddyfile
sentry.local {
    tls internal
    reverse_proxy 127.0.0.1:8080
}
```

---

## ⌨️ Atalhos de Teclado no Leitor (Desktop)

| Tecla | Ação |
| :--- | :--- |
| `←` / `→` | Página anterior / próxima (respeita LTR e Mangá RTL) |
| `Space` / `Shift+Space` | Avançar / voltar página |
| `F` | Alternar Tela Cheia (Fullscreen) |
| `M` | Alternar Modo Mangá (RTL) / Ocidental (LTR) |
| `W` | Alternar Modo Webtoon Contínuo |
| `C` | Ativar / desativar Auto-Crop de bordas |
| `Ctrl + Scroll` | Zoom in / out |
| `Esc` | Fechar gaveta/painel ou mostrar/ocultar HUD |
