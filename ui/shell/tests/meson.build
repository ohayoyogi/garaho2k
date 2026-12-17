standby_dependencies = [gio, gobject, cairo, gdk_pixbuf, pangocairo, libm]
standby_test = executable('test-standby',
  'test-standby.c', '../src/standby.c', '../src/jp_holiday.c',
  include_directories: include_directories('../src'),
  dependencies: standby_dependencies)
test('standby-config-power-render', standby_test)

notifications_test = executable('test-notifications',
  'test-notifications.c', '../src/notification_manager.c', generated_dbus_sources, wl_proto_sources,
  include_directories: include_directories('../src', '../protocols'),
  dependencies: shell_deps)
test('notification-dbus-lifecycle', notifications_test, timeout: 20)

executable('standby-preview', 'standby-preview.c', '../src/standby.c', '../src/jp_holiday.c',
  include_directories: include_directories('../src'),
  dependencies: standby_dependencies)

executable('standby-bench', 'standby-bench.c', '../src/standby.c', '../src/jp_holiday.c',
  include_directories: include_directories('../src'),
  dependencies: standby_dependencies)

executable('test-layer-presentation', 'test-layer-presentation.c',
  '../src/layerwindow.c', '../src/dialog_input_method.c', '../src/util.c', wl_proto_sources,
  include_directories: include_directories('../src', '../protocols'),
  dependencies: shell_deps)

text_edit_test = executable('test-text-edit', 'test-text-edit.c', '../src/text_edit.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('text-edit-phrases-and-hold', text_edit_test)

battery_policy_test = executable('test-battery-policy', 'test-battery-policy.c',
  '../src/battery_policy.c', include_directories: include_directories('../src'),
  dependencies: gio)
test('battery-policy', battery_policy_test)

softkey_protocol_test = executable('test-softkey-protocol', 'test-softkey-protocol.c',
  '../src/softkey_protocol.c', include_directories: include_directories('../src'), dependencies: gio)
test('softkey-protocol', softkey_protocol_test)
softkey_server_test = executable('test-softkey-server', 'test-softkey-server.c',
  '../src/softkey_protocol.c', '../src/softkey_server.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('softkey-server', softkey_server_test)
softkey_layer_policy_test = executable('test-softkey-layer-policy', 'test-softkey-layer-policy.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('softkey-layer-policy', softkey_layer_policy_test)

executable('mock-wroomd-call', 'mock-wroomd-call.c', wroomd_dbus_sources,
  include_directories: include_directories('../src/dbus'), dependencies: gio)
cellular_icon_test = executable('test-cellular-icon', 'test-cellular-icon.c',
  '../src/cellular_icon.c', include_directories: include_directories('../src'), dependencies: gio)
test('cellular-icon', cellular_icon_test)

executable('top-panel-preview', 'top-panel-preview.c', '../src/cellular_icon.c', '../src/dialog_input_method.c',
  '../src/layerwindow.c', '../src/util.c', wl_proto_sources,
  include_directories: include_directories('../src', '../protocols'), dependencies: shell_deps)
input_dialog_protocol_test = executable('test-input-dialog-protocol',
  'test-input-dialog-protocol.c', '../src/input_dialog_protocol.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('input-dialog-protocol', input_dialog_protocol_test)

input_dialog_server_test = executable('test-input-dialog-server',
  'test-input-dialog-server.c', '../src/input_dialog_server.c', '../src/input_dialog_protocol.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('input-dialog-server', input_dialog_server_test, timeout: 30)

missed_call_test = executable('test-missed-call', 'test-missed-call.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('missed-call', missed_call_test)
test('jp-holiday', executable('test-jp-holiday', 'test-jp-holiday.c', '../src/jp_holiday.c',
  dependencies: [gobject]))

quick_audio_test = executable('test-quick-audio', 'test-quick-audio.c',
  '../src/settings/audio.c', include_directories: include_directories('../src'), dependencies: gio)
test('quick-audio', quick_audio_test)

app_launch_timing_test = executable('test-app-launch-timing', 'test-app-launch-timing.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('app-launch-timing', app_launch_timing_test)

im_cycle_test = executable('test-im-cycle', 'test-im-cycle.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('im-cycle-back', im_cycle_test)
key_forward_test = executable('test-key-forward', 'test-key-forward.c', '../src/key_forward.c',
  include_directories: include_directories('../src'), dependencies: [bananui, gio])
test('key-forward-kyf31', key_forward_test, args: ['kyf31'],
  env: ['BANANUI_DEVICE_PROFILE=' + meson.current_source_dir() / 'profiles/kyf31.ini'])
test('key-forward-remapped', key_forward_test, args: ['remapped'],
  env: ['BANANUI_DEVICE_PROFILE=' + meson.current_source_dir() / 'profiles/remapped.ini'])

key_router_test = executable('test-key-router', 'test-key-router.c', '../src/key_router.c', wl_proto_sources,
  include_directories: include_directories('../src', '../protocols'), dependencies: shell_deps)
test('key-router', key_router_test)

list_menu_test = executable('test-list-menu', 'test-list-menu.c', '../src/list_menu.c', wl_proto_sources,
  include_directories: include_directories('../src', '../protocols'), dependencies: shell_deps)
test('list-menu', list_menu_test)

system_menus_test = executable('test-system-menus', 'test-system-menus.c',
  '../src/system_menus.c', '../src/list_menu.c', '../src/key_router.c',
  '../src/im_shortcuts.c', '../src/window_manager.c', wl_proto_sources, enums, generated_dbus_sources,
  include_directories: include_directories('../src', '../src/dbus', '../protocols'), dependencies: shell_deps)
test('system-menus', system_menus_test)

sysd_client_test = executable('test-sysd-client', 'test-sysd-client.c', '../src/sysd_client.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('sysd-client', sysd_client_test)

mm_call_test = executable('mock-mm-call', 'mock-mm-call.c',
  '../src/manner.c', '../src/settings/audio.c',
  '../src/cellular_manager.c', '../src/shell_ini.c', generated_dbus_sources, wl_proto_sources, enums,
  include_directories: include_directories('../src', '../src/dbus', '../protocols'),
  dependencies: shell_deps,
  link_args: ['-Wl,--wrap=geteuid', '-Wl,--wrap=g_get_monotonic_time', '-Wl,--wrap=g_timeout_add_seconds'])
test('mm-cellular-private-bus', mm_call_test, args: ['-p', '/mm/private-bus'], timeout: 30)
test('mm-login1-control', mm_call_test, args: ['-p', '/mm/power-fifo'])
test('mm-login1-control-retry', mm_call_test, args: ['-p', '/mm/power-fifo-retry'])

test('screen-record-recovery', find_program('python3'),
  args: files('test-screen-record.py'), timeout: 60)

test('record-session', executable('test-record', 'test-record.c',
  c_args: ['-DFAKE_DIR="' + meson.current_source_dir() / 'record' + '"'],
  include_directories: include_directories('../src'), dependencies: gio))
