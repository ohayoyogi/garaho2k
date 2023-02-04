shell_sources = [
  'homescreen.c',
  'launch_context.c',
  'layerwindow.c',
  'keybinding_manager.c',
  'registry.c',
  'shell.c',
  'top_panel.c',
  'window_manager.c',
  protocol_sources,
]

shell_deps = [
  bananui,
  cairo,
  gio,
  gnome_desktop,
  gobject,
  librt,
  libsystemd,
  wl_client,
  xkbcommon,
]

executable('bananui-shell', shell_sources, dependencies: shell_deps, install: true)
