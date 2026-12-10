test('input-feature-phone', executable('test-input', 'input.c', dependencies: libbananui))
test('system-softkeys', executable('test-system-softkeys', 'systemsoftkeys.c', dependencies: libbananui))
test('device-profile', executable('test-device', 'device.c', include_directories: bananui_inc, dependencies: dependency('glib-2.0')))
test('key-repeat', executable('test-key-repeat', 'key-repeat.c', dependencies: libbananui))
