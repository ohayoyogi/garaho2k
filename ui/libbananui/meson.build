project('bananui2', 'c',
        version: '2.0.0',
        license: 'LGPLv3+',
        meson_version: '>= 0.48.0',
        default_options: [
          'warning_level=2',
          'werror=true',
          'buildtype=debugoptimized',
          'c_std=gnu11',
        ])

c_arguments = [
  '-Wno-unused-parameter',
  '-Wno-error=unused-variable',
  '-Wno-error=unused-function',
]

add_project_arguments(c_arguments, language: 'c')

bananui_inc = include_directories('include')

cc = meson.get_compiler('c')

pangocairo = dependency('pangocairo')
rsvg = dependency('librsvg-2.0')
wl_client = dependency('wayland-client')
wl_protocols = dependency('wayland-protocols')
xkbcommon = dependency('xkbcommon')
libigi = subproject(
  'igel-interpreter',
  default_options: [
    'examples=false',
    'tests=false',
    'default_library=static',
  ])
librt = cc.find_library('rt')

wl_scanner = find_program('wayland-scanner')
wl_protocol_dir = wl_protocols.get_pkgconfig_variable('pkgdatadir')

protocol_sources = [
  custom_target('text input protocol client header',
                input: join_paths(wl_protocol_dir,
                                  'unstable/text-input/text-input-unstable-v3.xml'),
                output: 'text-input-client-protocol.h',
                command: [wl_scanner,
                          'client-header',
                          '@INPUT@',
                          '@OUTPUT@']),
  custom_target('text input protocol marshalling code',
                input: join_paths(wl_protocol_dir,
                                  'unstable/text-input/text-input-unstable-v3.xml'),
                output: 'text-input-client-protocol.c',
                command: [wl_scanner,
                          'private-code',
                          '@INPUT@',
                          '@OUTPUT@']),
  custom_target('XDG shell protocol client header',
                input: join_paths(wl_protocol_dir,
                                  'stable/xdg-shell/xdg-shell.xml'),
                output: 'xdg-shell-client-protocol.h',
                command: [wl_scanner,
                          'client-header',
                          '@INPUT@',
                          '@OUTPUT@']),
  custom_target('XDG shell protocol marshalling code',
                input: join_paths(wl_protocol_dir,
                                  'stable/xdg-shell/xdg-shell.xml'),
                output: 'xdg-shell-client-protocol.c',
                command: [wl_scanner,
                          'private-code',
                          '@INPUT@',
                          '@OUTPUT@']),
]

# Render at the output's own (fractional) scale: the buffer is in device
# pixels and a viewport maps it onto the surface.
foreach proto : [['fractional-scale-v1', 'staging/fractional-scale/fractional-scale-v1.xml'],
                 ['viewporter', 'stable/viewporter/viewporter.xml']]
  protocol_sources += custom_target(proto[0] + ' client header',
                input: join_paths(wl_protocol_dir, proto[1]),
                output: proto[0] + '-client-protocol.h',
                command: [wl_scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
  protocol_sources += custom_target(proto[0] + ' marshalling code',
                input: join_paths(wl_protocol_dir, proto[1]),
                output: proto[0] + '-client-protocol.c',
                command: [wl_scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
endforeach

subdir('include')
subdir('src')
if get_option('gtk_doc')
  subdir('docs')
endif
if get_option('examples')
  subdir('examples')
endif
subdir('themes')
subdir('tests')

install_subdir('data/devices', install_dir: join_paths(get_option('datadir'), 'bananui'))
