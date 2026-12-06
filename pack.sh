#!/data/data/com.termux/files/usr/bin/sh
set -e
OUT="$HOME/storage/downloads/pack-turnip.txt"
{
  echo "=== AGENTS.md ==="
  cat "$HOME/turnip-audit/AGENTS.md"
  echo ""
  echo "=== STATE.md ==="
  cat "$HOME/turnip-audit/STATE.md"
} > "$OUT"
ls -lh "$OUT"
