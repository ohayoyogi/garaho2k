#!/bin/sh
# SPDX-License-Identifier: MIT
# Route playback on the KYF31 (mainline, QDSP6) to one output and set the microphone.
#   kyf31-audio [speaker|earpiece|headphones]     (default speaker)
#   kyf31-audio volume [MASTER MUTED]              re-apply only the volume (MASTER 0..10,
#                                                  MUTED true|false; default: audio.ini)
#   kyf31-audio level media|ring N                 set one use's software volume (0..10)
#   kyf31-audio manner 1|0                        silence media (1) or resume (0)
# Runs on the phone. The card is re-created whenever the modem restarts; kyf31-modem's
# watcher runs this again then, with the output last chosen (/run/kyf31-audio-output).
# The volume is the settings app's [volume] master=0..10 / muted= in the UI rootfs's
# /etc/bananui/audio.ini; without it the digital gain stays at 0 dB (84) as before.
# The UI rootfs's /etc/asound.conf mixes all playback (dmix) through one software volume per
# use (softvol "Media/Ring Playback Volume", 31 steps; media= and ring= 0..10, default 10).
# A softvol control only exists once its PCM has been opened, and goes with the card.
C="chroot $(kyf31-sysroot) /usr/bin/amixer -q -c 0 cset"
set_() { $C name="$1" "$2" || echo "kyf31-audio: cannot set '$1'" >&2; }
. /bin/kyf31-session
UI=$UI_ROOT
ini_get() { printf '%s\n' "$ini" | sed -n "/^\[volume\]/,/^\[/ s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" | head -1 | tr -d '\r '; }
# Digital volume: 84 is 0 dB, one step 4 dB down to level 1 (-36 dB); 0 or muted: 0 (-84 dB).
dv() {
	if [ -n "${vol_master:-}" ]; then
		m=$vol_master; mu=${vol_muted:-false}
	else
		m=$(ini_get master); mu=$(ini_get muted)
	fi
	case $m in [0-9]|10) ;; *) m=10 ;; esac
	if [ "$mu" = true ] || [ "$m" = 0 ]; then echo 0; else echo $((84 - (10 - m) * 4)); fi
}
open_pcm() {
	# No samples: opening the PCM creates its softvol controls.
	ui_exec /usr/bin/env KYF31_SOUND=$1 /usr/bin/aplay -q -t raw -f S16_LE -r 48000 \
		-c 2 /dev/null 2>/dev/null
}
state=/run/kyf31-audio-manner
switch="Media Manner Playback Switch"
apply_manner() {
	[ -f "$state" ] || return 0
	# The modem watcher and appbridge can run concurrently.
	while read -r manner < "$state"; do
		case $manner in 1) play=0 ;; 0) play=1 ;; *) return 2 ;; esac
		chroot "$UI" /usr/bin/amixer -q -c 0 cset name="$switch" "$play" || return 1
		read -r latest < "$state" && [ "$latest" = "$manner" ] && return 0
	done
}
restore_manner() {
	[ -f "$state" ] || return 0
	grep -q "$switch" "$UI/etc/asound.conf" 2>/dev/null || return 1
	apply_manner 2>/dev/null && return 0
	open_pcm media
	apply_manner
}
# level USE N: the softvol control of USE (media|ring) to N (0..10)
level() {
	grep -q "kyf31_$1_vol" "$UI/etc/asound.conf" 2>/dev/null || return 0
	case $1 in media) c="Media Playback Volume" ;; ring) c="Ring Playback Volume" ;; *) return 2 ;; esac
	case $2 in [0-9]|10) ;; *) return 2 ;; esac
	if ! chroot "$UI" /usr/bin/amixer -q -c 0 cget name="$c" >/dev/null 2>&1; then
		open_pcm "$1"
		if [ "$1" = media ]; then apply_manner; fi
	fi
	# 0 is the lowest softvol step (-90 dB: silent); 1..10 are the top ten 3 dB steps
	if [ "$2" = 0 ]; then raw=0; else raw=$(($2 + 20)); fi
	chroot "$UI" /usr/bin/amixer -q -c 0 cset name="$c" "$raw" ||
		echo "kyf31-audio: cannot set '$c'" >&2
}
apply_levels() {
	for u in media ring; do
		n=$(ini_get $u)
		case $n in [0-9]|10) ;; *) n=10 ;; esac
		level $u $n
	done
}
apply_volume() {
	v=$(dv)
	case $1 in
	speaker) set_ "RX3 Digital Volume" $v ;;
	earpiece) set_ "RX1 Digital Volume" $v ;;
	headphones) set_ "RX1 Digital Volume" $v; set_ "RX2 Digital Volume" $v ;;
	esac
	echo "kyf31-audio: $1 volume $v"
}
if [ "${1:-}" = manner ]; then
	case $#:${2:-} in 2:0|2:1) ;; *) echo "usage: kyf31-audio manner 1|0" >&2; exit 2 ;; esac
	echo "$2" > "$state.$$" && mv -f "$state.$$" "$state" || exit 1
	restore_manner
	exit $?
fi
ini=$(ui_audio_config 2>/dev/null) || ini=
cur=$(cat /run/kyf31-audio-output 2>/dev/null || echo speaker)
if [ "${1:-}" = volume ]; then
	vol_master=${2:-}; vol_muted=${3:-}
	apply_volume "$cur"
	exit 0
fi
if [ "${1:-}" = level ]; then
	level "${2:-}" "${3:-}" || { echo "usage: kyf31-audio level media|ring 0..10" >&2; exit 2; }
	echo "kyf31-audio: $2 level $3"
	exit 0
fi
out=${1:-$cur}

# MultiMedia1 (playback) -> Primary MI2S -> the codec's RX1 (left) and RX2 (right)
set_ "PRI_MI2S_RX Audio Mixer MultiMedia1" 1
set_ "RX1 MIX1 INP1" RX1
set_ "RX2 MIX1 INP1" RX2

# Everything off, then the chosen output on
set_ "RX3 MIX1 INP1" ZERO
set_ "RX3 MIX1 INP2" ZERO
set_ "SPK DAC Switch" 0
set_ "EAR_S" ZERO
set_ "HPHL" ZERO
set_ "HPHR" ZERO
# Restore the switch before enabling the output on a newly created card.
restore_manner
case $out in
speaker)
	set_ "RX3 MIX1 INP1" RX1          # the loudspeaker is mono: left + right
	set_ "RX3 MIX1 INP2" RX2
	set_ "SPK DAC Switch" 1
	;;
earpiece)
	set_ "RDAC2 MUX" RX1              # EAR takes both DACs: feed them the same
	set_ "EAR_S" Switch
	;;
headphones)
	set_ "RDAC2 MUX" RX2
	set_ "HPHL" Switch
	set_ "HPHR" Switch
	;;
*)
	echo "usage: kyf31-audio [speaker|earpiece|headphones]" >&2; exit 2 ;;
esac

# Capture: the main microphone (AMIC1) -> Tertiary MI2S -> MultiMedia2
set_ "MultiMedia2 Mixer TERT_MI2S_TX" 1
set_ "DEC1 MUX" ADC1
set_ "CIC1 MUX" AMIC
set_ "ADC1 Volume" 6

mkdir -p /run
echo $out > /run/kyf31-audio-output
apply_volume $out
apply_levels
echo "kyf31-audio: $out"
