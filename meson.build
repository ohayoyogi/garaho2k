project('bananui-emulator', 'c', version: '0.1.0', default_options: ['c_std=c11', 'warning_level=2'])
gio = dependency('gio-2.0')
gnome = import('gnome')
dbus = gnome.gdbus_codegen('mock-wroomd', 'wroomd.xml', interface_prefix: 'de.abscue.obp.', namespace: 'Mock', object_manager: true)
executable('bananui-emu-modem', 'modem.c', dbus, dependencies: gio, install: true)
install_data('bananui-emu-modem-ctl', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
test('private-bus', find_program('tests/bus.sh'), args: [meson.current_build_dir() / 'bananui-emu-modem', meson.current_source_dir() / 'bananui-emu-modem-ctl'], timeout: 180)
install_data('bananui-emu', install_dir: get_option('bindir'), install_mode: 'rwxr-xr-x')
emu_data = get_option('datadir') / 'bananui-emu'
install_data('data/emulator.ini', 'data/shell.ini', 'data/home.ini', install_dir: emu_data)
install_data('data/xkb/symbols/bananui-emu', install_dir: emu_data / 'xkb' / 'symbols')

scanner = find_program('wayland-scanner')
protocol = files('virtual-keyboard-unstable-v1.xml')
vk_header = custom_target('virtual-keyboard-header', input: protocol, output: 'virtual-keyboard-client.h', command: [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
vk_code = custom_target('virtual-keyboard-code', input: protocol, output: 'virtual-keyboard-protocol.c', command: [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
executable('bananui-emu-keypad', 'keypad.c', vk_header, vk_code,
  dependencies: [dependency('gtk4'), dependency('wayland-client'), dependency('xkbcommon'), meson.get_compiler('c').find_library('m')], install: true)
