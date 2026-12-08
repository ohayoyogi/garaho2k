# SPDX-License-Identifier: GPL-3.0-or-later
project('keypad-browser', 'c',
  version: '0.1.0',
  license: 'GPL-3.0-or-later',
  meson_version: '>= 0.63',
  default_options: ['c_std=gnu11', 'warning_level=2', 'buildtype=debugoptimized'])

cc = meson.get_compiler('c')
gnome = import('gnome')
i18n = import('i18n')

gtk = dependency('gtk4', version: '>= 4.12')
webkit = dependency('webkitgtk-6.0', version: '>= 2.44')
jsc = dependency('javascriptcoregtk-6.0')
glib = dependency('glib-2.0', version: '>= 2.76')
# GDK has no names for newer XF86 keysyms such as XF86NumericStar.
xkbcommon = dependency('xkbcommon')
libm = cc.find_library('m', required: false)


add_project_arguments(cc.get_supported_arguments([
  '-Wno-unused-parameter',
  '-Wno-missing-field-initializers',
  '-Wno-sign-compare',
]), language: 'c')

conf = configuration_data()
conf.set_quoted('GETTEXT_PACKAGE', meson.project_name())
conf.set_quoted('LOCALEDIR', get_option('prefix') / get_option('localedir'))
conf.set_quoted('PACKAGE_VERSION', meson.project_version())
configure_file(output: 'config.h', configuration: conf)

subdir('data')
subdir('src')
subdir('po')
if get_option('tests')
  subdir('tests')
endif
