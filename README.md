# Sentry

Ecossistema multiplataforma de leitura e gerenciamento de mangás/quadrinhos (CBZ, CBR, EPUB, PDF e imagens).

## Módulos

| Pasta | Plataforma | Descrição |
| --- | --- | --- |
| [`sentrydroid/`](./sentrydroid) | Android (Kotlin / Gradle) | Leitor mobile nativo para Android (`SENTRYdroid`). |
| [`sentryweb/`](./sentryweb) | Web / Linux / Windows (Go + HTML/JS) | Servidor web leve para biblioteca e leitura remota, com deploy para Raspberry Pi / Docker (`SENTRYweb`). |
| [`sentryps3/`](./sentryps3) | PlayStation 3 (C / C++ / PSL1GHT) | Leitor homebrew nativo para PS3 (`SENTRYps3`). |

## Builds (Releases)

As builds compiladas (`.apk`, `.pkg`, binários Linux/Windows/ARM) não são versionadas no histórico do Git — baixe a versão mais recente na aba **Releases** do repositório.

## Configuração local (Android Release Signing)

Para assinar builds de release do `sentrydroid`, coloque seu `release.keystore` em `sentrydroid/` (ignorado pelo Git) e defina as variáveis de ambiente ou propriedades Gradle:
- `SENTRYDROID_STORE_PASSWORD`
- `SENTRYDROID_KEY_ALIAS`
- `SENTRYDROID_KEY_PASSWORD`
