#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
cd "$repo_root"

status=0
while IFS= read -r script; do
  if ! bash -n "$script"; then
    status=1
  fi
done < <(find scripts -type f -name '*.sh' -print | sort)

if ! git diff --check; then
  status=1
fi

if rg -n 'alert\.path_queue_full_max5' src gui >/dev/null; then
  echo "[source-check][fail] obsolete path queue translation key remains" >&2
  status=1
fi

if rg -n 'g_runtime_abort|g_receiver_(lat_deg|lon_deg|valid)' \
    src gui include \
    -g '!src/core/globals.c' >/dev/null; then
  echo "[source-check][fail] raw shared runtime state access remains" >&2
  status=1
fi

if (( status != 0 )); then
  exit "$status"
fi
echo "[source-check] PASS"
