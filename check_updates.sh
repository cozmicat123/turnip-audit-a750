#!/data/data/com.termux/files/usr/bin/sh
set -e
SINCE="${1:-2026-12-05}"
echo "=== BUILDER HEADS & TAGS ==="
for spec in \
  "Banners-Turnip https://github.com/The412Banner/Banners-Turnip.git" \
  "Adreno-Tools-Drivers https://github.com/StevenMXZ/Adreno-Tools-Drivers.git" \
  "AdrenoToolsDrivers https://github.com/whitebelyash/AdrenoToolsDrivers.git"; do
  set -- $spec; name=$1; url=$2; d="$HOME/turnip-audit/repos/$name"
  if [ -d "$d/.git" ]; then git -C "$d" fetch --depth=20 --tags origin HEAD >/dev/null 2>&1 && git -C "$d" reset --hard FETCH_HEAD >/dev/null
  else git clone --depth=20 "$url" "$d" >/dev/null 2>&1; fi
  echo "--- $name @ $(git -C "$d" rev-parse --short HEAD) | latest tags: $(git -C "$d" tag --sort=-creatordate | head -n 3 | tr '\n' ' ') ---"
  git -C "$d" log --since="$SINCE" --oneline | grep -vE "chore: update tracked hashes|docs: update build info" | head -n 10 || true
done
echo "=== MR 39751 STATUS ==="
curl -sSL "https://gitlab.freedesktop.org/api/v4/projects/176/merge_requests/39751" | python3 -c 'import sys,json; m=json.load(sys.stdin); print("state:",m.get("state"),"draft:",m.get("draft"),"updated:",m.get("updated_at"),"sha:",m.get("sha"))'
echo "=== UPSTREAM MESA TU & IR3 SINCE $SINCE ==="
for p in "TU:src/freedreno/vulkan" "IR3:src/freedreno/ir3"; do
  lbl="${p%%:*}"; path="${p#*:}"
  curl -sSL "https://gitlab.freedesktop.org/api/v4/projects/176/repository/commits?path=${path}&since=${SINCE}T00:00:00Z&per_page=50" | python3 -c "
import sys,json; arr=json.load(sys.stdin); print(f'--- ${lbl}: {len(arr)} commits ---')
for c in arr[:20]: print(c['short_id'], c['committed_date'][:10], c['title'])
"
done
