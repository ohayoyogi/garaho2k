project('libigi', 'c',
        version: '0.0.0',
        license: 'LGPLv3+',
        meson_version: '>= 0.48.0',
        default_options: [
          'warning_level=2',
          'werror=true',
          'buildtype=debugoptimize',
          'c_std=gnu11',
        ])

c_arguments = [
  '-Wno-unused-parameter',
  '-Wno-error=unused-variable',
  '-Wno-error=unused-but-set-variable',
  '-Wno-error=unused-function',
]

add_project_arguments(c_arguments, language: 'c')

libigi_inc = include_directories('include')

cc = meson.get_compiler('c')

subdir('include')
subdir('src')
subdir('examples')
