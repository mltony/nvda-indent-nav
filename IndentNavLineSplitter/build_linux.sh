#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
SRC="${SCRIPT_DIR}/IndentNavLineSplitter/linux_module.cpp"
OUT="${REPO_ROOT}/addon/globalPlugins/indent_nav/IndentNavLineSplitter.abi3.so"

PYTHON_BIN="${PYTHON:-python3}"
PY_INCLUDES="$("${PYTHON_BIN}-config" --includes 2>/dev/null || "${PYTHON_BIN}" -c "import sysconfig; print('-I' + sysconfig.get_path('include'))")"

CXX="${CXX:-g++}"

echo "Building ${OUT} using ${CXX}..."
# shellcheck disable=SC2086
"${CXX}" \
    -std=c++17 \
    -O3 \
    -fPIC \
    -shared \
    -pthread \
    -DPy_LIMITED_API=0x030B0000 \
    -Wall -Wextra \
    ${PY_INCLUDES} \
    -I"${SCRIPT_DIR}/IndentNavLineSplitter" \
    "${SRC}" \
    -o "${OUT}"

echo "Built ${OUT}"
