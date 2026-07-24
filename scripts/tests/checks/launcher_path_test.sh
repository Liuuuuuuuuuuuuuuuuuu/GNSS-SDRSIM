#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
tmp_dir="$(mktemp -d /tmp/gnss-launcher-test.XXXXXX)"
trap 'rm -rf "$tmp_dir"' EXIT

launcher="$tmp_dir/gnss-sim"
sed \
  -e "s|@BIN_DIR@|$repo_root/bin|g" \
  -e 's|@REBUILD_SCRIPT@|scripts/build/rebuild-local.sh|g' \
  "$repo_root/scripts/launcher/gnss-sim-launcher.sh" > "$launcher"
chmod +x "$launcher"

BDS_WIFI_RID_SKIP_AUTODETECT=1 "$launcher" --help >/dev/null
echo "[launcher-path-test] PASS"
