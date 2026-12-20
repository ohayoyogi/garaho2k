project('kyf31-callaudio', 'c', version: '0.1.0', license: 'GPL-3.0-or-later',
  default_options: ['c_std=gnu11', 'warning_level=2', 'werror=true', 'buildtype=debugoptimized'])
add_project_arguments('-D_FILE_OFFSET_BITS=64', '-D_TIME_BITS=64', '-Wno-unused-parameter', language: 'c')
gio = dependency('gio-unix-2.0')
alsa = dependency('alsa')
core = static_library('callaudio-core', ['src/audio.c', 'src/service.c'], dependencies: gio)
daemon = executable('kyf31-callaudio', ['src/main.c', 'src/alsa.c'], link_with: core,
  dependencies: [gio, alsa], install: true)
install_data('de.abscue.obp.CallAudio.conf', install_dir: '/etc/dbus-1/system.d')
fake = executable('test-callaudio', ['tests/bus.c', 'tests/fake.c'], link_with: core, dependencies: gio)
test('callaudio-private-bus', find_program('dbus-run-session'), args: ['--', fake, daemon], timeout: 240)
test('callaudio-rollback', fake, args: ['--rollback-only'])
test('callaudio-mm-private-bus', find_program('dbus-run-session'), args: ['--', fake, daemon, '--mm'], timeout: 240)
