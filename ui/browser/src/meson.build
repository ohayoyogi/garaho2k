# SPDX-License-Identifier: GPL-3.0-or-later
core_sources = files('kb-keymap.c', 'kb-store.c', 'kb-site-ua.c', 'kb-config.c', 'kb-softkeys.c',
  'kb-flash.c')
core_lib = static_library('kbcore', core_sources,
  dependencies: [gtk, glib, xkbcommon],
  include_directories: include_directories('..'))
core_dep = declare_dependency(link_with: core_lib,
  include_directories: include_directories('.', '..'),
  dependencies: [gtk, glib])

browser_exe = executable('keypad-browser',
  'main.c', 'kb-window.c', 'kb-pages.c', resources,
  dependencies: [core_dep, webkit, jsc, libm],
  include_directories: include_directories('..'),
  install: true)
