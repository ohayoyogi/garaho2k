bananui_sources = [
  'button.c',
  'card.c',
  'display.c',
  'device.c',
  'input.c',
  'input_method.c',
  'menu.c',
  'script.c',
  'settings.c',
  'softkey.c',
  'systemsoftkeys.c',
  'utils.c',
  'widget.c',
  'window.c',
  protocol_sources,
]

bananui_deps = [
  libigi.get_variable('libigi'),
  librt,
  pangocairo,
  rsvg,
  wl_client,
  xkbcommon,
]

bananui_lib = library(
  'bananui2',
  bananui_sources,
  soversion: '0',
  dependencies: bananui_deps,
  include_directories: [bananui_inc],
  install: true,
)

libbananui = declare_dependency(
  dependencies: bananui_deps,
  include_directories: [bananui_inc],
  link_with: bananui_lib,
)

pkgconfig = import('pkgconfig')
pkgconfig.generate(
  bananui_lib,
  version: meson.project_version(),
  filebase: meson.project_name(),
  name: meson.project_name(),
  description: 'Graphical user interface library for feature phones',
)
