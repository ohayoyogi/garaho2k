dbus_inc = include_directories('.')

# DBus client interfaces
generated_dbus_sources = []

generated_dbus_sources += gnome.gdbus_codegen('bsh-display-dbus',
                                              'org.gnome.Mutter.DisplayConfig.xml',
                                              interface_prefix: 'org.gnome.Mutter',
                                              namespace: 'BshDBus')
