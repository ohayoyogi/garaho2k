standby_dependencies = [gio, gobject, cairo, gdk_pixbuf, pangocairo, libm]
standby_test = executable('test-standby',
  'test-standby.c', '../src/standby.c',
  include_directories: include_directories('../src'),
  dependencies: standby_dependencies)
test('standby-config-power-render', standby_test)

notifications_test = executable('test-notifications',
  'test-notifications.c', '../src/notification_manager.c', generated_dbus_sources, wl_proto_sources,
  include_directories: include_directories('../src', '../protocols'),
  dependencies: shell_deps)
test('notification-dbus-lifecycle', notifications_test, timeout: 20)

executable('standby-preview', 'standby-preview.c', '../src/standby.c',
  include_directories: include_directories('../src'),
  dependencies: standby_dependencies)

executable('test-layer-presentation', 'test-layer-presentation.c',
  '../src/layerwindow.c', '../src/util.c', wl_proto_sources,
  include_directories: include_directories('../src', '../protocols'),
  dependencies: shell_deps)

text_edit_test = executable('test-text-edit', 'test-text-edit.c', '../src/text_edit.c',
  include_directories: include_directories('../src'), dependencies: gio)
test('text-edit-phrases-and-hold', text_edit_test)

battery_policy_test = executable('test-battery-policy', 'test-battery-policy.c',
  '../src/battery_policy.c', include_directories: include_directories('../src'),
  dependencies: gio)
test('battery-policy', battery_policy_test)
