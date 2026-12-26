# PS3 CBZ Reader (PSL1GHT + Tiny3D)

Leitor nativo de alta performance para quadrinhos, mangás e Webtoons (`.cbz` / `.zip`) no **PlayStation 3** (HEN e CFW), empacotado em `.pkg`.

## Status das Etapas
- [x] **Etapa 1 (Setup):** Estrutura de pastas, `Makefile` para PSL1GHT (`EBOOT.BIN` + `.pkg`), `miniz` (v3.1.2) e `stb_image.h` configurados para Big-Endian (Cell BE PPU).
- [x] **Etapa 2 (Core Loader & Slicer):** `cbz_loader.h` / `cbz_loader.c` com leitura exclusiva do Central Directory (zero extração em disco), Natural Sort, thread-safety via `sysMutex`, downscaler Box/Area-Filter de segurança e fatiador horizontal de Webtoons (`<= largura x 1024px`) com conversão direta para RSX `ARGB8888`.
- [x] **Etapa 3 (Renderer & Threading):** `renderer.h` / `renderer.c` usando Tiny3D (RSX), Ring Buffer de 3 slots na VRAM (`[Anterior, Atual, Próxima]`), streaming dinâmico de fatias Webtoon (visíveis + 1 acima + 1 abaixo), fila segura de liberação de VRAM (`rsxFree` adiado) e thread de prefetch na PPU (`sysThreadCreate` + `sysMutex` + `sysCond`).
- [x] **Etapa 4 (Main & File Browser):** `main.c` + `ui_font.h` / `ui_font.c` com File Browser para `/dev_hdd0/` e `/dev_usb000/`, DualShock 3 via `ioPad` e loop principal a 60 FPS.

## Estrutura de Pastas
```text
ps3_cbz_reader/
├── Makefile                  # Build PSL1GHT (all -> EBOOT.BIN, pkg -> ps3_cbz_reader.pkg)
├── include/
│   ├── cbz_config.h          # Constantes PS3 (RAM/VRAM, RSX, Big-Endian, alinhamentos)
│   ├── cbz_loader.h          # API do Core Loader, Natural Sort e Webtoon Slicer
│   ├── renderer.h            # API do Renderer Tiny3D, Ring Buffer, Webtoon e Prefetch
│   └── ui_font.h             # API da fonte bitmap 8x8 embarcada (32 KB VRAM)
├── source/
│   ├── third_party_impl.c    # Instanciacao isolada de miniz e stb_image (Big-Endian safe)
│   ├── cbz_loader.c          # Implementacao da Etapa 2
│   ├── renderer.c            # Implementacao da Etapa 3
│   ├── ui_font.c             # Atlas de fonte bitmap 8x8 ASCII/UTF-8 PT-BR
│   └── main.c                # Implementacao da Etapa 4 (File Browser + DualShock 3 + 60 FPS)
├── third_party/
│   ├── miniz/                # miniz 3.1.2 (miniz.h + miniz.c)
│   └── stb/                  # stb_image.h
├── pkg/
│   └── ICON0.PNG             # Icone XMB (320x176) para o .pkg
├── data/                     # Recursos binarios embutidos (futuro)
└── scripts/
    └── fetch_deps.sh         # Script auxiliar para atualizar miniz/stb_image
```

## Controles (DualShock 3)

### File Browser
| Botão | Ação |
|---|---|
| `D-Pad Cima / Baixo` | Navegar na lista (com auto-repeat) |
| `L1 / R1` | Pular página da lista |
| `X` (Cross) | Abrir pasta ou arquivo `.cbz` / `.zip` |
| `O` (Circle) | Voltar ao diretório pai / dispositivos |
| `Triângulo` | Atualizar diretório (útil após conectar USB) |

### Leitor (Quadrinho / Mangá / Webtoon)
| Botão | Ação |
|---|---|
| `Analógico Esquerdo` | **Pan** (Paginado com zoom) / **Scroll Vertical Contínuo** (Webtoon) |
| `Analógico Direito` | **Zoom suave** (`1.0x` a `4.0x` Paginado / `0.6x` a `2.5x` Webtoon) |
| `R1 / L1` (ou `D-Pad Esq/Dir`) | Próxima / Anterior (respeitando direção LTR ou Mangá RTL) |
| `Triângulo` | Alternar direção **Ocidental (LTR)** ↔ **Mangá (RTL)** |
| `Quadrado` | Alternar modo de layout: `AUTO` → `PAGINADO` → `WEBTOON` |
| `L3 / R3` | Resetar zoom e posição |
| `SELECT` | Mostrar / Ocultar HUD |
| `O` (Circle) | Fechar arquivo e voltar ao File Browser |

## Compilação (Ambiente PSL1GHT / ps3toolchain)
Requer `ps3toolchain`, `PSL1GHT` e `Tiny3D` instalados em `$PS3DEV` (Linux, WSL ou Docker com `ps3dev`).

```bash
export PS3DEV=/usr/local/ps3dev
export PSL1GHT=$PS3DEV/psl1ght
export PORTLIBS=$PS3DEV/portlibs/ppu
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin:$PSL1GHT/host/bin

# Gerar EBOOT.BIN
make

# Gerar pacote instalavel .pkg para HEN / CFW
make pkg

# Limpar build
make clean
```
