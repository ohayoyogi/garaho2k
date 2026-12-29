project('bananui-emulator', 'c', version: '0.1.0', default_options: ['c_std=c11', 'warning_level=2'])
gio = dependency('gio-2.0')
gnome = import('gnome')
dbus = gnome.gdbus_codegen('mock-wroomd', 'wroomd.xml', interface_prefix: 'de.abscue.obp.', namespace: 'Mock', object_manager: true)
modem = executable('bananui-emu-modem', 'modem.c', dbus, dependencies: gio, install: true)
mm_dbus = gnome.gdbus_codegen('mock-mm', 'modemmanager.xml', interface_prefix: 'org.freedesktop.ModemManager1.', namespace: 'MockMm')
mm = executable('bananui-emu-modem-mm', 'modem-mm.c', mm_dbus, dependencies: gio, install: true)
confine = executable('bananui-emu-confine', 'confine.c', install: true)
test('confine', find_program('tests/confine.sh'), args: [confine])
test('exit', find_program('tests/exit.sh'), args: [confine], timeout: 120)
install_data('bananui-emu-modem-ctl', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
bus_test = find_program('tests/bus.sh')
ctl = meson.current_source_dir() / 'bananui-emu-modem-ctl'
test('private-bus', bus_test, args: [modem, ctl], timeout: 180)
test('private-bus-mm', bus_test, args: [mm, ctl, 'mm'], timeout: 180)
install_data('bananui-emu', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
emu_data = get_option('datadir') / 'bananui-emu'
install_data('data/emulator.ini', 'data/shell.ini', 'data/merge-settings.awk', install_dir: emu_data)
test('settings', find_program('tests/settings.sh'))
# The phone's own settings; data/shell.ini has only what differs on a PC.
install_data('../devices/common/config-pkg/etc/bananui/home.ini',
  '../devices/common/config-pkg/etc/bananui/input-method.ini',
  '../devices/kyocera-kyf31/config-pkg/etc/bananui/shell.ini',
  install_dir: emu_data / 'phone')
install_data('data/xkb/symbols/bananui-emu', install_dir: emu_data / 'xkb' / 'symbols')

scanner = find_program('wayland-scanner')
protocol = files('virtual-keyboard-unstable-v1.xml')
vk_header = custom_target('virtual-keyboard-header', input: protocol, output: 'virtual-keyboard-client.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
vk_code = custom_target('virtual-keyboard-code', input: protocol, output: 'virtual-keyboard-protocol.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
sc_protocol = files('wlr-screencopy-unstable-v1.xml')
sc_header = custom_target('screencopy-header', input: sc_protocol, output: 'screencopy-client.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
sc_code = custom_target('screencopy-code', input: sc_protocol, output: 'screencopy-protocol.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
executable('bananui-emu-keypad', 'keypad.c', vk_header, vk_code, sc_header, sc_code,
  dependencies: [dependency('gtk4'), dependency('wayland-client'), dependency('xkbcommon'), meson.get_compiler('c').find_library('m')], install: true)
