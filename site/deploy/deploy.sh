#!/usr/bin/env bash
# Builds dist/ and swaps it onto the server in one rename, so no visitor sees a half-updated site.
# The previous site stays beside it as <root>.old for a quick roll-back.
#   MOONBOW_SSH=user@host [MOONBOW_SSH_PORT=22] [MOONBOW_SSH_KEY=~/.ssh/key] site/deploy/deploy.sh
set -euo pipefail
cd "$(dirname "$0")/.."
: "${MOONBOW_SSH:?set MOONBOW_SSH=user@host}"
ROOT=${MOONBOW_ROOT:-/var/www/moonbow.angleford.co}
ssh_opts=(-p "${MOONBOW_SSH_PORT:-22}")
[ -n "${MOONBOW_SSH_KEY:-}" ] && ssh_opts+=(-i "$MOONBOW_SSH_KEY")
py -3.12 build.py --dist 2>/dev/null || python build.py --dist
tar -C dist -czf - . | ssh "${ssh_opts[@]}" "$MOONBOW_SSH" "set -e
  rm -rf '$ROOT.new' && mkdir '$ROOT.new' && tar -C '$ROOT.new' -xzf -
  rm -rf '$ROOT.old'; [ -d '$ROOT' ] && mv '$ROOT' '$ROOT.old'; mv '$ROOT.new' '$ROOT'"
echo "deployed to $ROOT"
