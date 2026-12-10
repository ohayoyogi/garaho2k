subdir('dbus')
subdir('monitor')
subdir('settings')

enum_headers = files(
  'bsh_wayland.h',
  'monitor/monitor.h',
  'slot_widget.h',
)

enums = gnome.mkenums('enums',
  h_template: 'enums.h.in',
  c_template: 'enums.c.in',
  sources: enum_headers,
)

shell_sources = files(
  'bsh_wayland.c',
  'battery_policy.c',
  'power_request.c',
  'app_launch.c',
  'call.c',
  'call_counter.c',
  'cellular_manager.c',
  'cellular_icon.c',
  'shell_ini.c',
  'dialer.c',
  'homescreen.c',
  'im_clear.c',
  'im_draw.c',
  'im_kana.c',
  'im_keymap.c',
  'im_mode.c',
  'im_pointer.c',
  'im_shortcuts.c',
  'im_symbols.c',
  'input_method.c',
  'key_forward.c',
  'key_router.c',
  'screen_record.c',
  'touchpad.c',
  'dialog_input_method.c',
  'input_dialog_protocol.c',
  'input_dialog_server.c',
  'input_dialog.c',
  'text_edit.c',
  'launch_context.c',
  'layerwindow.c',
  'list_menu.c',
  'micromidp_ctl.c',
  'monitor_manager.c',
  'notification.c',
  'notification_manager.c',
  'settings.c',
  'standby.c',
  'jp_holiday.c',
  'radio_status.c',
  'shell.c',
  'slot_dialog.c',
  'slot_widget.c',
  'top_panel.c',
  'system_menus.c',
  'system_softkeys.c',
  'softkey_protocol.c',
  'softkey_server.c',
  'util.c',
  'window_manager.c',
) + [
  enums,
  generated_dbus_sources,
  monitor_sources,
  wl_proto_sources,
  settings_sources
]

shell_deps = [
  anthy,
  bananui,
  cairo,
  gdk_pixbuf,
  gio,
  gnome_desktop,
  gobject,
  libcallaudio,
  libfeedback,
  libm,
  librt,
  pangocairo,
  wl_client,
  xkbcommon,
]

executable(
  'bananui-shell',
  shell_sources,
  dependencies: shell_deps,
  install: true,
  install_dir: libexecdir,
)
