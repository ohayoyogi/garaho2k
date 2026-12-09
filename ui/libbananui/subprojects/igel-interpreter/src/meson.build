libigi_sources = [
  'compiler.c',
  'iglex.c',
  'igname.c',
  'igparse.c',
  'igtable.c',
  'igtype.c',
  'vm.c',
]

libigi_deps = [
  # no dependencies!
]

libigi_lib = library(
  'igi',
  libigi_sources,
  soversion: '0',
  dependencies: libigi_deps,
  include_directories: [libigi_inc],
  install: true,
)

libigi = declare_dependency(
  dependencies: libigi_deps,
  include_directories: [libigi_inc],
  link_with: libigi_lib,
)

pkgconfig = import('pkgconfig')
pkgconfig.generate(
  libigi_lib,
  version: meson.project_version(),
  filebase: meson.project_name(),
  name: meson.project_name(),
  description: 'Igel interpreter',
)
