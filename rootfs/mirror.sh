# SPDX-License-Identifier: MIT
# Sourced by mk-rootfs.sh and mk-feedbackd.sh: the Debian mirror to use.
# SNAPSHOT=YYYYMMDDTHHMMSSZ takes trixie as it was at that time from snapshot.debian.org
# (only to rebuild with the versions the phone was tested with; not needed otherwise).
# Check-Valid-Until is off so that an old snapshot's Release file is accepted; downloads retry.
if [ -n "${SNAPSHOT:-}" ]; then
	MIRROR_URL=http://snapshot.debian.org/archive/debian/$SNAPSHOT
else
	MIRROR_URL=${MIRROR:-http://deb.debian.org/debian}
fi
APTOPT='Acquire::Check-Valid-Until "false"; Acquire::Retries "10";'
