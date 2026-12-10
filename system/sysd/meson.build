project('bananui-sysd', 'c', version: '0.1.0', license: 'GPL-3.0-or-later',
  default_options: ['c_std=gnu11', 'warning_level=2', 'werror=true'])
add_project_arguments('-D_FILE_OFFSET_BITS=64', '-D_TIME_BITS=64', language: 'c')
sysd = executable('bananui-sysd', 'sysd.c', 'operations.c', 'apn.c',
  install: true, install_dir: get_option('sbindir'))
test('sysd', find_program('python3'), args: files('test-sysd.py') + [sysd], timeout: 45)
