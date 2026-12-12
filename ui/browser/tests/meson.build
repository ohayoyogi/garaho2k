# SPDX-License-Identifier: GPL-3.0-or-later
test('keymap', executable('test-keymap', 'test-keymap.c', dependencies: core_dep))
test('store', executable('test-store', 'test-store.c', dependencies: core_dep))
test('flash', executable('test-flash', 'test-flash.c', dependencies: core_dep))
test('linkorder', executable('test-linkorder', 'test-linkorder.c',
  dependencies: [jsc, glib],
  c_args: [
    '-DNAV_JS="@0@"'.format(meson.project_source_root() / 'data' / 'nav.js'),
    '-DCASES_JS="@0@"'.format(meson.current_source_dir() / 'linkorder-cases.js'),
    '-DFLASH_CASES_JS="@0@"'.format(meson.current_source_dir() / 'flash-detection-cases.js'),
  ]))

# Runs the real browser on a local page under a headless Wayland compositor
# (weston), pressing keys through --run-actions. Skipped without weston.
smoke = find_program('smoke-test.sh')
test('smoke', smoke,
  args: [browser_exe, meson.current_source_dir() / 'data' / 'nav-test.html'],
  depends: browser_exe,
  timeout: 300, suite: 'slow')
test('softkeys', executable('test-softkeys', 'test-softkeys.c', dependencies: core_dep))
test('site-ua', executable('test-site-ua', 'test-site-ua.c', dependencies: core_dep))
