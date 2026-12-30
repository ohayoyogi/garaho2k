# SPDX-License-Identifier: MIT
project('bananui-login1-shim', 'c', version: '0.1.0', license: 'GPL-3.0-or-later',
  default_options: ['c_std=gnu11', 'warning_level=2', 'werror=true'])

gio = dependency('gio-unix-2.0', version: '>= 2.60')
shim = executable('bananui-login1-shim', 'login1-shim.c', dependencies: gio,
  install: true, install_dir: get_option('sbindir'))
net = executable('bananui-mm-net', 'mm-net.c', dependencies: gio,
  install: true, install_dir: get_option('sbindir'))
test_shim = executable('test-login1-shim', 'login1-shim.c', dependencies: gio,
  c_args: ['-DTEST_FIFO_OWNER', '-DINHIBITOR_TIMEOUT_MS=1000'])

install_data('org.freedesktop.ModemManager1.service',
  install_dir: get_option('datadir') / 'dbus-1/system-services')

python = find_program('/usr/bin/python3', 'python3')
test('login1-fifo', python, args: files('test-ipc.py') + ['fifo', shim])
test('login1-inhibitors', python, args: files('test-ipc.py') + ['login1', test_shim])
test('login1-rotation', python, args: files('test-ipc.py') + ['login1-rotation', test_shim])
test('mm-net', python, args: files('test-ipc.py') + ['mm-net', net])
