#!/bin/sh
# Exercise request parsing and photo delivery without the camera or a chroot.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export KYF31_LINUX_ROOT="$tmp"
export KYF31_APPBRIDGE_LOG="$tmp/log"
mkdir -p "$tmp/run/bananui-sys"
cat > "$tmp/session" <<'SESSION'
UI_ROOT=$tmp
UI_HOME=$tmp/home
UI_SYS_DIR=/run/bananui-sys
ui_exec() { "$@"; }
ui_fifo() { mkfifo -m 0600 "$1"; }
SESSION
# Source the functions and the real initialization, leaving the workers stopped.
sed -e "s|^\. /bin/kyf31-session$|. \"$tmp/session\"|" \
	-e "s|^\. /bin/kyf31-camera-profile$|. \"$here/../initramfs/kyf31-camera-profile\"|" \
	-e '/^audio_loop &/,$d' \
	"$here/../initramfs/kyf31-appbridge" > "$tmp/appbridge"
umask 077
. "$tmp/appbridge"
test "$(stat -c %a "$CAM/status")" = 644
test "$(umask)" = 0022
for size in 1 240 427 4096; do valid_size "$size"; done
for size in 0 +1 -1 0x20 01 2a 1.2 4097 4294967777 ''; do
	if valid_size "$size"; then exit 1; fi
done
for id in 1234-567 A_z-19 -; do valid_id "$id"; done
for id in '' '/dir' 'has spaces' 'é' "$(printf '%065d' 0)"; do
	if valid_id "$id"; then exit 1; fi
done
printf JPEG | deliver_photo shot.jpg
test "$(cat "$PICS/shot.jpg")" = JPEG
test "$(stat -c %a "$PICS/shot.jpg")" = 600
if printf NEW | deliver_photo shot.jpg 2>/dev/null; then exit 1; fi
test "$(cat "$PICS/shot.jpg")" = JPEG
ln -s "$PICS/shot.jpg" "$PICS/link.jpg"
if printf NEW | deliver_photo link.jpg 2>/dev/null; then exit 1; fi
test "$(cat "$PICS/shot.jpg")" = JPEG
if deliver_photo failed.jpg < "$PICS" 2>/dev/null; then exit 1; fi
test ! -e "$PICS/failed.jpg"
test -z "$(find "$PICS" -name '.kyf31-shot.*' -print)"
echo "Camera validation, public status and exclusive photo delivery passed"

# Send diagnostics through the same pipe as the workers, then wait for the log.
printf '%0270000d\n' 0 >&3
log "after rollover"
exec 3>&-
wait "$log_pid"
test "$(wc -c < "$LOG")" -le 262144
test "$(wc -l < "$LOG")" -eq 1
grep -q 'after rollover$' "$LOG"
printf '%0270000d\n' 0 | log_output
test "$(wc -c < "$LOG")" -eq 262144
echo "Appbridge log size limit and rollover passed"
