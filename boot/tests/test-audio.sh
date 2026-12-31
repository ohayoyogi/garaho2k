#!/bin/sh
# SPDX-License-Identifier: MIT
# Exercise softvol creation, card replacement and the bridge without ALSA.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export tmp
mkdir "$tmp/etc"
cp "$here/../../patches/feedbackd/sound/asound.conf" "$tmp/etc/"
cat > "$tmp/session" <<'SESSION'
UI_ROOT=$tmp
ui_audio_config() { printf '[volume]\nmedia=6\nring=9\n'; }
ui_exec() {
	test "$*" = "/usr/bin/env KYF31_SOUND=media /usr/bin/aplay -q -t raw -f S16_LE -r 48000 -c 2 /dev/null" || exit 10
	echo open >> "$tmp/log"
	[ ! -f "$tmp/offline" ] && touch "$tmp/card"
}
chroot() {
	test "$2" = /usr/bin/amixer || exit 12
	case $7 in
	"name=Media "*) [ -e "$tmp/card" ] || return 1 ;;
	esac
	[ "$6" = cget ] || echo "$7 $8" >> "$tmp/log"
}
SESSION
sed -e "s|^\. /bin/kyf31-session|. \"$tmp/session\"|" -e 's/$(kyf31-sysroot)/fake/' \
	-e "s|/run/kyf31-|$tmp/kyf31-|g" -e '/^mkdir -p \/run$/d' \
	"$here/../kyf31-audio.sh" > "$tmp/audio"
audio() { sh "$tmp/audio" "$@"; }
state=$tmp/kyf31-audio-manner
if audio manner 2 2>/dev/null; then exit 1; fi
test ! -e "$state"
touch "$tmp/offline"
if audio manner 1; then exit 1; fi
test "$(cat "$state")" = 1
rm "$tmp/offline"
: > "$tmp/log"
audio manner 1
test "$(cat "$state")" = 1
audio manner 0
test "$(cat "$state")" = 0
audio manner 1
rm "$tmp/card"
audio level media 4
diff -u - "$tmp/log" <<'LOG'
open
name=Media Manner Playback Switch 0
name=Media Manner Playback Switch 1
name=Media Manner Playback Switch 0
open
name=Media Manner Playback Switch 0
name=Media Playback Volume 24
LOG
rm "$tmp/card"
: > "$tmp/log"
audio speaker
grep -E '^open|Manner|SPK DAC Switch 1|Playback Volume' "$tmp/log" > "$tmp/route"
diff -u - "$tmp/route" <<'LOG'
open
name=Media Manner Playback Switch 0
name=SPK DAC Switch 1
name=Media Playback Volume 26
name=Ring Playback Volume 29
LOG

# Run a single batch through the real FIFO reader (read -n -d needs ash or bash).
sed -n '/^read_request() {/,/^}/p; /^audio_loop() {/,/^}/p' "$here/../initramfs/kyf31-appbridge" |
	sed -e "s|/run/kyf31-audio-manner|$state|g" -e 's|/proc/asound/card0|/nonexistent|' \
	    -e '/done < .*audio-request/a\		return 0' > "$tmp/bridge"
mkfifo "$tmp/audio-request"
printf '%s\n' 'manner 0' 'manner 10' 'manner 1 extra' 'manner  0' 'manner 1' 'mute 1' > "$tmp/audio-request" &
bash -ec '
	. "$tmp/session"
	. "$tmp/bridge"
	RT=$tmp
	log() { echo "$*"; }
	kyf31-audio() { echo "$*"; }
	audio_loop
' > "$tmp/requests"
diff -u - "$tmp/requests" <<'LOG'
manner 1
manner 0
manner 1
volume 10 true
LOG
echo "Media switch and audio requests passed"
