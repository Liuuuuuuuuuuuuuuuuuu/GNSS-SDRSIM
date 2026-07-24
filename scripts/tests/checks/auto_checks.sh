#!/usr/bin/env bash
set -euo pipefail

run_auto_checks() {
  print_section "Auto Checks"
  echo "[check] make -j1 build/src/apps/cli/main.o"
  make -j1 build/src/apps/cli/main.o >/dev/null

  echo "[check] make -j1 build/src/apps/gui/main_gui.o"
  make -j1 build/src/apps/gui/main_gui.o >/dev/null

  echo "[check] path model unit test"
  make -j1 test-path-model >/dev/null

  echo "[check] Remote ID runtime validation"
  make -j1 test-rid-runtime >/dev/null

  echo "[check] shared runtime state"
  make -j1 test-global-state >/dev/null

  echo "[check] source consistency"
  make -j1 source-check >/dev/null

  echo "[check] launcher help"
  BDS_WIFI_RID_USE_SUDO=0 \
  BDS_BLE_RID_USE_SUDO=0 \
  ./gnss-sim --help >/dev/null

  echo "[check] launcher absolute BIN_DIR"
  bash scripts/tests/checks/launcher_path_test.sh >/dev/null

  echo "[ok] core C/C++ checks passed"
}
