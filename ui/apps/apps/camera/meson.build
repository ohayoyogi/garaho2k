deps = [dependency('bananui2'), dependency('gio-unix-2.0'), dependency('pangocairo'), dependency('gdk-pixbuf-2.0')]
executable('bananui-camera', ['src/main.c', 'src/photos.c', 'src/ppm.c'], dependencies: deps, install: true)
test('ppm', executable('test-ppm', ['tests/test-ppm.c', 'src/ppm.c'], dependencies: [dependency('glib-2.0'), dependency('cairo')]))
test('photos', executable('test-photos', ['tests/test-photos.c', 'src/photos.c'],
  dependencies: [dependency('gio-2.0'), dependency('cairo'), dependency('gdk-pixbuf-2.0')]))
install_data('org.bananui.Camera.desktop', install_dir: get_option('datadir') / 'applications')
