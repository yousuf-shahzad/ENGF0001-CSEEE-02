#!/usr/bin/env bash
# Rasterise the figure SVGs to PNG for pasting into Word, at 3x (roughly 300 dpi at 16 cm wide).
# The SVGs are the source of truth; edit make_figures.py and re-run, not the PNGs.
set -euo pipefail
cd "$(dirname "$0")"

CHROME=${CHROME:-/usr/sbin/google-chrome}
SCALE=3

python3 make_figures.py

shoot() {  # shoot <svg> <width> <height>
  local f=$1 w=$2 h=$3 out="${1%.svg}.png"
  "$CHROME" --headless=new --disable-gpu --hide-scrollbars --no-sandbox \
    --force-device-scale-factor="$SCALE" \
    --window-size="$w,$h" \
    --screenshot="$PWD/$out" "file://$PWD/$f" >/dev/null 2>&1
  printf '%-26s %sx%s -> %s\n' "$f" "$w" "$h" "$out"
}

shoot f1_comms_slice.svg   1100 470
shoot f2_frame_format.svg  1000 545
shoot f3_command_path.svg  1000 545
shoot f4_link_loss_fsm.svg 1000 560
shoot f5_wiring.svg        1000 490

ls -la ./*.png
