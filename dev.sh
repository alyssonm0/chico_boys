#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")"
if command -v node >/dev/null 2>&1; then
  rover_node="$(command -v node)"
elif [[ -x /home/alysson/.cache/codex-runtimes/codex-primary-runtime/dependencies/node/bin/node ]]; then
  rover_node=/home/alysson/.cache/codex-runtimes/codex-primary-runtime/dependencies/node/bin/node
else
  echo 'Instale Node.js 22.12+ e execute npm install.' >&2
  exit 1
fi
exec "$rover_node" scripts/lab.mjs "$@"
