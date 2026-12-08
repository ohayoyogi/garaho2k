# SPDX-License-Identifier: GPL-3.0-or-later
resources = gnome.compile_resources('kb-resources', 'keypad-browser.gresource.xml',
  c_name: 'kb')

i18n.merge_file(
  input: 'io.github.keypad_browser.KeypadBrowser.desktop.in',
  output: 'io.github.keypad_browser.KeypadBrowser.desktop',
  type: 'desktop',
  po_dir: meson.project_source_root() / 'po',
  install: true,
  install_dir: get_option('datadir') / 'applications')

install_data('config.ini.example',
  install_dir: get_option('datadir') / 'doc' / meson.project_name())
