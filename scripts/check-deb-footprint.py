#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Say what a .deb adds to a desktop PC, and fail if it is more than the program itself.

  scripts/check-deb-footprint.py FILE.deb

The rules are in docs/development/packaging.md. Checked are the package's own files and scripts, and
every package that apt would add with it (Depends and Recommends) to a standard Ubuntu
24.04 desktop. Nothing is installed: apt only simulates it, in a small Ubuntu tree next to
the repository (rootfs-noble-check, made on the first run; needs sudo and mmdebstrap), and
the added packages are downloaded and read.

Exceptions for other packages, each with its reason: scripts/deb-footprint-allow.txt
"""
import fnmatch
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile

G2K = Path(__file__).resolve().parent.parent
WORK = Path(os.environ.get('G2K_WORKSPACE') or G2K.parent)
TREE = WORK / 'rootfs-noble-check'
MIRROR = os.environ.get('UBUNTU_MIRROR', 'http://archive.ubuntu.com/ubuntu')
DESKTOPS = os.environ.get('DESKTOPS', 'ubuntu-desktop-minimal kubuntu-desktop').split()

# What reaches beyond the program itself: (what it is, pattern of the path)
FORBIDDEN = [(what, re.compile(pattern)) for what, pattern in (
    ('login screen session', r'/usr/share/(wayland-sessions|xsessions)/.'),
    ('started at login', r'/(etc/xdg|usr/share/gnome)/autostart/.'),
    ('service', r'(/usr)?/lib/systemd/(system|user)/.|/etc/(systemd|init\.d|cron[^/]*)/.'),
    ('D-Bus service or policy',
     r'/usr/share/dbus-1/(services|system-services|system\.d|session\.d)/.|/etc/dbus-1/.'),
    ('device or kernel setting',
     r'(/usr)?/lib/(udev/(rules|hwdb)|modprobe|modules-load|sysctl)\.?d/.'
     r'|/etc/(udev|modprobe\.d|modules-load\.d|sysctl\.d)/.'),
    ('rights or users', r'/usr/share/polkit-1/.|/usr/lib/sysusers\.d/.'
                        r'|/etc/(polkit-1|pam\.d|sudoers\.d|apparmor\.d)/.'),
    ('desktop portal', r'/usr/share/xdg-desktop-portal/.'),
    ('changed default of other programs', r'/usr/share/glib-2\.0/schemas/.*\.override$'),
    ('setting in /etc', r'/etc/.'),
)]
MENU = re.compile(r'/usr/share/applications/.*\.desktop$')


def out(*cmd, **kwargs):
    return sp.run(cmd, check=True, stdout=sp.PIPE, text=True, **kwargs).stdout


def chroot(command, *args):
    return out(str(G2K / 'tools/scripts/amd64_chroot.sh'), command, *args,
               env=dict(os.environ, AMD64_ROOTFS=str(TREE)))


def contents(deb):
    """Yield (mode, path) of the files in a package."""
    for line in out('dpkg-deb', '-c', str(deb)).splitlines():
        mode, _, _, _, _, path = line.split(None, 5)
        if not mode.startswith('d'):
            yield mode, path.split(' -> ')[0].split(' link to ')[0].lstrip('.')


def in_menu(deb, path):
    """Whether a desktop file is shown in application menus."""
    tar = sp.run(['dpkg-deb', '--fsys-tarfile', str(deb)], check=True, stdout=sp.PIPE).stdout
    text = sp.run(['tar', '-xO', '.' + path], input=tar, stdout=sp.PIPE).stdout.decode()
    return not re.search(r'^(NoDisplay|Hidden)\s*=\s*true', text, re.M)


def reaches(deb):
    """Yield (what, path) for everything in a package that a rule names."""
    for mode, path in contents(deb):
        if 's' in mode[1:].lower():
            yield 'runs with other rights (setuid)', path
        for what, pattern in FORBIDDEN:
            if pattern.match(path):
                yield what, path
                break
        else:
            if MENU.match(path) and in_menu(deb, path):
                yield 'application menu', path


def own_problems(deb, name):
    """The package itself: only its directory, its commands and its documentation."""
    allowed = (f'/usr/lib/{name}/*', f'/usr/share/doc/{name}/*')
    commands = []
    for mode, path in contents(deb):
        if path.startswith('/usr/bin/'):
            commands.append(path)
        elif not any(fnmatch.fnmatchcase(path, a) for a in allowed):
            yield 'outside its own directory', path
        if 's' in mode[1:].lower():
            yield 'runs with other rights (setuid)', path
    print('commands:', ' '.join(commands) or 'none')
    with tempfile.TemporaryDirectory() as t:
        sp.run(['dpkg-deb', '-e', str(deb), t], check=True)
        for f in sorted(os.listdir(t)):
            if f not in ('control', 'md5sums', 'shlibs', 'triggers'):
                yield 'script or setting run by dpkg', f


def allowances():
    result = []
    for line in (G2K / 'scripts/deb-footprint-allow.txt').read_text().splitlines():
        if line.strip() and not line.startswith('#'):
            package, pattern, reason = line.split(None, 2)
            result.append((package, pattern, reason))
    return result


def make_tree():
    if (TREE / '.garaho2k-ready').exists():
        return
    if TREE.exists():
        sys.exit(f'{TREE} is incomplete: remove it and run this again')
    sp.run(['sudo', 'mmdebstrap', '--mode=root', '--variant=apt',
            '--include=ca-certificates', 'noble', str(TREE),
            f'deb {MIRROR} noble main universe', f'deb {MIRROR} noble-updates main universe'],
           check=True)
    sp.run(['sudo', 'touch', str(TREE / '.garaho2k-ready')], check=True)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    deb = Path(sys.argv[1]).resolve()
    name = out('dpkg-deb', '-f', str(deb), 'Package').strip()
    problems = 0
    print(f'== {name} itself')
    for what, path in own_problems(deb, name):
        print(f'  NG {what}: {path}')
        problems += 1

    make_tree()
    allow = allowances()
    share = Path(tempfile.mkdtemp(prefix='.footprint-', dir=WORK))
    os.chmod(share, 0o755)
    try:
        shutil.copy(deb, share / 'new.deb')
        inside = f'/work/{share.name}'
        # The host's resolver, for the trees that have none
        sp.run(['sudo', 'cp', '/etc/resolv.conf', str(TREE / 'etc/resolv.conf')], check=True)
        chroot('apt-get update -qq')
        added = {}
        for desktop in DESKTOPS:
            before, after = (
                set(re.findall(r'^Inst (\S+)', chroot(f'apt-get -s install {packages}'), re.M))
                for packages in (desktop, f'{desktop} {inside}/new.deb'))
            if name not in after:
                sys.exit(f'apt would not install {name} on {desktop}')
            new = sorted(after - before - {name})
            print(f'== added to {desktop}: {len(new)} packages')
            print('  ' + (' '.join(new) or 'none'))
            gone = sorted(before - after)
            if gone:
                print(f'  NG would drop: {" ".join(gone)}')
                problems += 1
            for package in new:
                added.setdefault(package, []).append(desktop)
        if added:
            chroot(f'cd {inside} && apt-get -o APT::Sandbox::User=root download -qq '
                   + ' '.join(sorted(added)))
        for package in sorted(added):
            file, = share.glob(f'{package}_*.deb')
            for what, path in reaches(file):
                reason = next((r for p, pattern, r in allow
                               if p == package and fnmatch.fnmatchcase(path, pattern)), None)
                if reason:
                    print(f'  allowed {package}: {what}: {path} ({reason})')
                else:
                    print(f'  NG {package}: {what}: {path}')
                    problems += 1
    finally:
        sp.run(['sudo', 'rm', '-rf', '--one-file-system', str(share)], check=True)
    print(f'{problems} problems' if problems else 'OK')
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
