if get_option('tests') or get_option('examples')
  libigi_rt = executable('libigi-rt',
                         'runtime.c',
                         dependencies: libigi,
                         install: get_option('examples'))
endif
if get_option('tests')
  tests = ['basic', 'advanced']
  foreach test : tests
    file = join_paths(meson.current_source_dir(), '@0@.ipt'.format(test))
    test(test, libigi_rt, args : [file], workdir : meson.current_source_dir())
  endforeach
endif
