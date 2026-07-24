#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT_DIR"

nvcc_bin="${NVCC:-$(command -v nvcc 2>/dev/null || true)}"
if [[ -z "$nvcc_bin" ]]; then
  echo "[check][error] nvcc not found" >&2
  exit 1
fi

gencode_fat="$(make -s print-gencode-fat)"

has_native_code() {
  grep -q "code=sm_$1" <<<"$gencode_fat"
}

report() {
  local series="$1" sm="$2" binary="$3"
  if [[ -x "bin/$binary" ]] && has_native_code "$sm"; then
    printf '%-8s %-10s sm_%s, %s\n' "$series" "direct" "$sm" "$binary"
  else
    printf '%-8s %-10s native binary unavailable\n' "$series" "fallback"
  fi
}

echo "[check] nvcc: $nvcc_bin"
echo "[check] fat gencode: $gencode_fat"
echo
echo "Series   Status     Detail"
echo "-----------------------------------------------"
report "GTX10" 61 "gnss-sim-pascal"
report "RTX20" 75 "gnss-sim-turing"
report "RTX30" 86 "gnss-sim-ampere"
report "RTX40" 89 "gnss-sim-ada"

if grep -Eq 'code=sm_12(0|1)' <<<"$gencode_fat"; then
  report "RTX50" 120 "gnss-sim-blackwell"
else
  printf '%-8s %-10s PTX fallback from fat binary\n' "RTX50" "fallback"
fi
