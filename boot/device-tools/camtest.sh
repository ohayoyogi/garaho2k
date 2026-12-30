#!/bin/sh
# SPDX-License-Identifier: MIT
# KYF31 camera stress test: raw captures, then repeated libcamera full-size captures
L=/data/local/linux/tmp/camtest.log
R=/data/local/linux
log() { echo "$(cut -d' ' -f1 /proc/uptime) $*" >> $L; sync; }
: > $L
sed -i "s#F=SBGGR10_1X10/1632x1224#F=SBGGR10_1X10/\${W:-1632}x\${H:-1224}#; s#width=1632,height=1224#width=\${W:-1632},height=\${H:-1224}#" /tmp/kc.sh
log "raw small: $(sh /tmp/kc.sh 10 /tmp/s.raw 2>&1 | grep -o '<' | wc -l)"
log "guard: $(dmesg | grep -c 'camss guard')"
log "raw full: $(W=3264 H=2448 sh /tmp/kc.sh 10 /tmp/full.raw 2>&1 | grep -o '<' | wc -l)"
log "guard: $(dmesg | grep -c 'camss guard')"
for n in 1 2 3 4 5 6; do
	c=$(chroot $R /usr/bin/env -i PATH=/usr/local/bin:/usr/bin:/bin LIBCAMERA_LOG_LEVELS=*:ERROR \
		cam -c1 --capture=8 -s width=3264,height=2448,pixelformat=BGR888 2>&1 | grep -c bytesused)
	log "cam full $n: $c frames, guard $(dmesg | grep -c 'camss guard')"
done
log done
