#!/bin/sh
# SPDX-License-Identifier: MIT
# Exercise request parsing and photo delivery without the camera or a chroot.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
# Not "tmp": the bridge uses that name.
root=$(mktemp -d)
pv_pid=
trap '[ -z "$pv_pid" ] || kill -KILL "$pv_pid" 2>/dev/null; rm -rf "$root"' EXIT
export KYF31_LINUX_ROOT="$root"
export KYF31_APPBRIDGE_LOG="$root/log"
mkdir -p "$root/run/bananui-sys"
cat > "$root/session" <<'SESSION'
UI_ROOT=$root
UI_MODEL=KYF39
UI_HOME=$root/home
UI_SYS_DIR=/run/bananui-sys
ui_exec() { "$@"; }
ui_fifo() { mkfifo -m 0600 "$1"; }
SESSION
# Source the functions and the real initialization, leaving the workers stopped.
sed -e "s|^\. /bin/kyf31-session$|. \"$root/session\"|" \
	-e "s|^\. /bin/kyf31-camera-profile$|. \"$here/../initramfs/kyf31-camera-profile\"|" \
	-e '/^audio_loop &/,$d' \
	"$here/../initramfs/kyf31-appbridge" > "$root/appbridge"
umask 077
. "$root/appbridge"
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

# A shot from a running preview: the preview focuses before it stops (USR1, not TERM), the shot
# starts from its state, and the preview is back before the photo is.
mkdir "$root/bin"
cat > "$root/bin/kyf31-pixcam" <<'PIXCAM'
#!/bin/sh
while [ "$1" != -p ]; do shift; done
for a in "$@"; do [ "$a" != -o ] || snap=1; [ -z "${snap:-}" ] || snap=$a; done
trap 'echo "$snap" > "$snap.tmp"; mv "$snap.tmp" "$snap"' USR2
trap 'echo "exposure_us=1000 gain=128 red=200 blue=180 focus=77 ct=0"; exit' USR1
trap 'echo "exposure_us=1000 gain=128 red=200 blue=180 focus=-1 ct=0"; exit' TERM
echo frame > "$2.tmp" && mv "$2.tmp" "$2"
while :; do sleep 0.05; done
PIXCAM
cat > "$root/bin/kyf31-pixshot" <<'PIXSHOT'
#!/bin/sh
echo "$PIXINIT" > "$KYF31_LINUX_ROOT/init"
echo "exposure_us=1000"
echo captured
sleep 1
echo JPEG > "$KYF31_LINUX_ROOT$1"
PIXSHOT
chmod +x "$root/bin/kyf31-pixcam" "$root/bin/kyf31-pixshot"
PATH=$root/bin:$PATH
usleep() { sleep "$(awk -v us="$1" 'BEGIN { print us / 1000000 }')"; }
mount() { :; }
cam_route() { :; }
lens_hold() { :; }
CAM_SENSOR=stand-in
STATE=$root/state
# The bridge itself runs without -e.
set +e
uptime_ms() { awk '{ print int($1 * 1000) }' /proc/uptime; }
start=$(uptime_ms)
preview_start 240x427
set -e
# It returns with the first picture, not after a fixed second.
test "$(($(uptime_ms) - start))" -lt 800
first=$pv_pid
set +e
shoot one
set -e
test "$pv_pid" != "$first"
kill -0 "$pv_pid"
test "$(cat "$root/init")" = 1000,128,200,180,77
test "$(cut -d' ' -f1,2 "$CAM/status" | tr '\n' ',')" = 'focusing one,shooting one,captured one,done one,'
test "$(cat "$PICS"/KYF39_*.jpg)" = JPEG
set +e
preview_stop
set -e
grep -q 'focus=-1' "$STATE"
echo "A shot focuses in the preview and brings it back"

# Where the preview runs in the photos' mode: the same preview goes on, the shots do not wait
# for the saving, and the photos arrive in order under names of their own.
cam_output_size() { echo 32x16; }
cam_jpeg() { sleep 0.4; echo "$2 $(basename "$1")" > "$3"; }
rm "$PICS"/KYF39_*
: > "$CAM/status"
live=1
last_stamp=
save_dir=$root/save
mkdir "$save_dir"
mkfifo "$save_dir/jobs"
set +e
save_loop < "$save_dir/jobs" &
saver_pid=$!
exec 5> "$save_dir/jobs"
preview_start 240x427
first=$pv_pid
start=$(uptime_ms)
for i in a b c; do shoot $i; done
taken=$(($(uptime_ms) - start))
set -e
test "$taken" -lt 1000
test "$pv_pid" = "$first"
kill -0 "$pv_pid"
exec 5>&-
wait "$saver_pid"
test "$(grep -c '^captured' "$CAM/status")" = 3
test "$(sed -n 's/^done \([^ ]*\) .*/\1/p' "$CAM/status" | tr -d '\n')" = abc
test "$(ls "$PICS" | grep -c '^KYF39_[0-9]*_[0-9]*\(_[0-9]\)*\.jpg$')" = 3
grep -q '^32x16 [0-9_]*$' "$(sed -n 's/^done c //p' "$CAM/status")"
test "$(ls "$save_dir")" = jobs
# The display goes off right after a shot was asked for (the phone is closed): the photo is
# taken and saved, and then the camera is off.
: > "$CAM/status"
mkdir "$root/quit"
(
	pv_pid= save_dir= saver_pid=
	set +e
	read_request() { IFS= read -r line; }	# the real one needs BusyBox
	lens_release() { : > "$root/quit/lens"; }
	mktemp() { mkdir "$root/save2" && echo "$root/save2"; }
	camera_loop
) &
loop=$!
n=0
printf 'preview-start 240 427\nshoot e\npreview-stop\n' > "$RT/camera-request"
while [ ! -e "$root/quit/lens" ] && [ "$n" -lt 100 ]; do sleep 0.05; n=$((n + 1)); done
test -e "$root/quit/lens"
grep -q '^captured e' "$CAM/status"
kill -TERM "$loop"
wait "$loop"
grep -q '^done e ' "$CAM/status"
echo "A stop after a shot waits for the photo"
# a preview that has died: the shot fails instead of waiting for it
kill -KILL "$pv_pid"
set +e
wait "$pv_pid" 2>/dev/null
live_pid=$pv_pid
shoot_live d
set -e
grep -q '^error d ' "$CAM/status"
pv_pid=
echo "Shots from the running preview do not wait for the saving"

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
