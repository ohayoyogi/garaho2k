#!/bin/sh
# Isolated host-only regression: an opaque layer must hide a repainting red client.
set -eu
if [ "${1:-}" != --inside ]; then exec dbus-run-session -- sh "$0" --inside; fi
task_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
prefix=${BSH_TEST_PREFIX:-$HOME/.local}
binary=${BSH_LAYER_TEST_BINARY:-$task_dir/build/tests/test-layer-presentation}
evidence=${BSH_LAYER_EVIDENCE:-$task_dir/build/layer-presentation-evidence}
mkdir -p "$evidence"
task_runtime=$(mktemp -d /tmp/bananui-layer-test.XXXXXX)
compositor_pid= overlay_pid= underlay_pid= keyboard_pid=
cleanup() {
  [ -z "$overlay_pid" ] || kill "$overlay_pid" 2>/dev/null || true
  [ -z "$underlay_pid" ] || kill "$underlay_pid" 2>/dev/null || true
  [ -z "$keyboard_pid" ] || kill "$keyboard_pid" 2>/dev/null || true
  if [ -n "$compositor_pid" ]; then kill "$compositor_pid" 2>/dev/null || true; wait "$compositor_pid" 2>/dev/null || true; fi
  case "$task_runtime" in /tmp/bananui-layer-test.*) rm -rf -- "$task_runtime" ;; esac
}
trap cleanup EXIT HUP INT TERM
chmod 700 "$task_runtime"
export XDG_RUNTIME_DIR="$task_runtime" WAYLAND_DISPLAY=wayland-0
export LD_LIBRARY_PATH="$prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1
printf '#!/bin/sh\nexec sleep 600\n' > "$task_runtime/no-shell"
chmod +x "$task_runtime/no-shell"
BANANUI_LABWC_OUTPUT=HEADLESS-1 BANANUI_LABWC_SCALE=1 BANANUI_LABWC_CUSTOM_MODE=320x480 \
BANANUI_LABWC_SHELL="$task_runtime/no-shell" "$task_dir/data/labwc/run.sh" > "$evidence/labwc.log" 2>&1 &
compositor_pid=$!
for attempt in $(seq 1 50); do [ ! -S "$task_runtime/wayland-0" ] || break; sleep .1; done
wtype -s 30000 > "$evidence/keyboard.log" 2>&1 &
keyboard_pid=$!
sleep .3
"$binary" --underlay > "$evidence/underlay.log" 2>&1 &
underlay_pid=$!
sleep .5
"$binary" > "$evidence/layer.log" 2>&1 &
overlay_pid=$!
sleep 2
for frame in $(seq -w 0 39); do
  grim -t ppm -o HEADLESS-1 "$evidence/frame-$frame.ppm"
  sleep .015
done
python3 - "$evidence" <<'PY'
from pathlib import Path
import sys
root = Path(sys.argv[1])
bad = []
frames = sorted(root.glob('frame-*.ppm'))
assert len(frames) == 40
for path in frames:
    magic, dims, depth, pixels = path.read_bytes().split(b'\n', 3)
    assert magic == b'P6' and depth == b'255'
    width, height = map(int, dims.split())
    offset = (height // 2 * width + width // 2) * 3
    color = tuple(pixels[offset:offset+3])
    if color != (0, 255, 0):
        bad.append((path.name, color))
report = f'{40-len(bad)}/40 opaque frames; unexpected pixels: {bad}\n'
(root / 'result.txt').write_text(report)
print(report)
assert not bad, 'the layer revealed the client below while repainting'
PY
