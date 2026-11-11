#!/bin/sh
# Route playback on the KYF31 (mainline, QDSP6) to one output and set the microphone.
#   kyf31-audio [speaker|earpiece|headphones]     (default speaker)
#   kyf31-audio volume [MASTER MUTED]              re-apply only the volume (MASTER 0..10,
#                                                  MUTED true|false; default: audio.ini)
# Runs on the phone. The card is re-created whenever the modem restarts; kyf31-modem's
# watcher runs this again then, with the output last chosen (/run/kyf31-audio-output).
# The volume is the settings app's [volume] master=0..10 / muted= in the UI rootfs's
# /etc/bananui/audio.ini; without it the digital gain stays at 0 dB (84) as before.
C="chroot $(kyf31-sysroot) /usr/bin/amixer -q -c 0 cset"
set_() { $C name="$1" "$2" || echo "kyf31-audio: cannot set '$1'" >&2; }
ini=${KYF31_AUDIO_INI:-/data/local/trixie/etc/bananui/audio.ini}
ini_get() { sed -n "/^\[volume\]/,/^\[/ s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" "$ini" 2>/dev/null | head -1 | tr -d '\r '; }
# Digital volume: 84 is 0 dB, one step 4 dB down to level 1 (-36 dB); 0 or muted: 0 (-84 dB).
dv() {
	if [ -n "${vol_master:-}" ]; then
		m=$vol_master; mu=${vol_muted:-false}
	else
		[ -f "$ini" ] || { echo 84; return; }
		m=$(ini_get master); mu=$(ini_get muted)
	fi
	case $m in [0-9]|10) ;; *) m=10 ;; esac
	if [ "$mu" = true ] || [ "$m" = 0 ]; then echo 0; else echo $((84 - (10 - m) * 4)); fi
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
cur=$(cat /run/kyf31-audio-output 2>/dev/null || echo speaker)
if [ "${1:-}" = volume ]; then
	vol_master=${2:-}; vol_muted=${3:-}
	apply_volume "$cur"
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
echo "kyf31-audio: $out"
