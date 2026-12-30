#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Capture the bananui Wayland session, or fb0 when no session is running."""
import argparse
from pathlib import Path
import shlex
import subprocess
import sys
import uuid

SCRIPTS = Path(__file__).resolve().parent
ROOT = '/data/local/trixie'


def capture_command(remote):
    """Return a phone shell command; 42 means no Wayland socket exists."""
    return f'''set -eu
R={shlex.quote(ROOT)}
found=0
for socket in "$R"/run/bananui/wayland-*; do
    [ -S "$socket" ] || continue
    found=1
    display=${{socket##*/}}
    chroot "$R" /usr/bin/env XDG_RUNTIME_DIR=/run/bananui WAYLAND_DISPLAY="$display" /usr/bin/grim {shlex.quote(remote)} && exit 0
done
[ "$found" -eq 0 ] && exit 42
exit 1'''


def capture(out, run=subprocess.run):
    remote = '/tmp/kyf31-bshot-' + uuid.uuid4().hex + '.png'
    mlsh = [sys.executable, str(SCRIPTS / 'kyf31_mlsh.py')]
    # mlsh does not propagate remote exit status. Use an explicit sentinel.
    marker = 'KYF31_BSHOT_STATUS='
    command = '(\n' + capture_command(remote) + '\n)\nrc=$?; echo ' + marker + '$rc'
    result = run(mlsh + [command], check=True, capture_output=True, text=True)
    statuses = [line[len(marker):].strip() for line in result.stdout.splitlines()
                if line.startswith(marker)]
    if not statuses:
        raise RuntimeError('missing remote screenshot status')
    if statuses[-1] == '42':
        run([sys.executable, str(SCRIPTS / 'kyf31_mlshot.py'), str(out)], check=True)
        return
    try:
        if statuses[-1] != '0':
            raise RuntimeError('Wayland capture failed; refusing stale fb0 fallback')
        run(mlsh + ['--pull', ROOT + remote, str(out)], check=True)
    finally:
        original_error = sys.exc_info()[1]
        try:
            run(mlsh + ['rm -f ' + shlex.quote(ROOT + remote)], check=True)
        except Exception as cleanup_error:
            if original_error is None:
                raise
            original_error.add_note(f'screenshot cleanup failed: {cleanup_error}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    capture(args.output)


if __name__ == '__main__':
    main()
