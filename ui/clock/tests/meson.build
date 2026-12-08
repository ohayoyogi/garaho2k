alarm_test = executable('test-alarm', 'test-alarm.c',
  include_directories: include_directories('../src'),
  link_with: alarm_common, dependencies: [glib, gio])
test('alarm-scheduling-persistence', alarm_test)

test('alarm-daemon-ipc', python, args: [files('test-daemon.py'), alarm_daemon], timeout: 180)

fake_feedback = executable('fake-feedback', 'fake-feedback.c', dependencies: [glib, gio])
test('alarm-feedback', python, args: [files('test-feedback.py'), alarm_daemon, fake_feedback], timeout: 90)
