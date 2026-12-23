project('bananui-sysd', 'c', version: '0.1.0', license: 'GPL-3.0-or-later',
  default_options: ['c_std=gnu11', 'warning_level=2', 'werror=true'])
add_project_arguments('-D_FILE_OFFSET_BITS=64', '-D_TIME_BITS=64', language: 'c')
sysd = executable('bananui-sysd', 'sysd.c', 'wifi.c', 'operations.c', 'apn.c',
  install: true, install_dir: get_option('sbindir'))
test('sysd', find_program('python3'), args: files('test-sysd.py') + [sysd], timeout: 80)
# The fixture needs uid 0 over its scratch directory: a user namespace gives it
# without root. Skipped (77) where user namespaces are not available.
test_apn = executable('test-apn', 'test-apn.c', 'apn.c', 'operations.c')
test('apn', find_program('sh'), args: ['-c',
  'unshare -Ur true 2>/dev/null || exit 77; d=$(mktemp -d) || exit 1; ' +
  'unshare -Ur "$1" "$d"; rc=$?; rm -rf "$d"; exit $rc', 'sh', test_apn])
test('record-lock', executable('test-record', 'test-record.c', 'wifi.c', 'operations.c', 'apn.c',
  link_args: ['-Wl,--wrap=wake_write']))
