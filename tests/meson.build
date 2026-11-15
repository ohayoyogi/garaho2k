alarm_test = executable('test-alarm', 'test-alarm.c',
  include_directories: include_directories('../src'),
  link_with: alarm_common, dependencies: [glib, gio])
test('alarm-scheduling-persistence', alarm_test)

test('alarm-daemon-ipc', python, args: [files('test-daemon.py'), alarm_daemon], timeout: 180)
