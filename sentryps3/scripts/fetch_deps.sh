#!/usr/bin/env bash
# Script auxiliar para baixar ou atualizar as dependencias third-party oficiais
# (ja incluidas em third_party/, use apenas se desejar re-baixar).

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mkdir -p "${ROOT_DIR}/third_party/stb" "${ROOT_DIR}/third_party/miniz"

echo "[1/2] Baixando stb_image.h (nothings/stb)..."
curl -sSL -o "${ROOT_DIR}/third_party/stb/stb_image.h" \
    "https://raw.githubusercontent.com/nothings/stb/master/stb_image.h"

echo "[2/2] Baixando miniz 3.1.2 (richgel999/miniz)..."
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT
curl -sSL -o "${TMP_DIR}/miniz.zip" \
    "https://github.com/richgel999/miniz/releases/download/3.1.2/miniz-3.1.2.zip"
unzip -qo "${TMP_DIR}/miniz.zip" miniz.h miniz.c -d "${ROOT_DIR}/third_party/miniz"

echo "Dependencias atualizadas com sucesso!"
