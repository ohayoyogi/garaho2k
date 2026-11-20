dbus_inc = include_directories('.')

# DBus client interfaces
generated_dbus_sources = []

generated_dbus_sources += gnome.gdbus_codegen('bsh-display-dbus',
                                              'org.gnome.Mutter.DisplayConfig.xml',
                                              interface_prefix: 'org.gnome.Mutter',
                                              namespace: 'BshDBus')

generated_dbus_sources += gnome.gdbus_codegen('bsh-end-session-dialog-dbus',
                                              'org.gnome.SessionManager.EndSessionDialog.xml',
                                              interface_prefix: 'org.gnome.SessionManager',
                                              namespace: 'BshDBus')

generated_dbus_sources += gnome.gdbus_codegen('gnome-session-dbus',
                                              'org.gnome.SessionManager.xml',
                                              interface_prefix: 'org.gnome',
                                              namespace: 'BshDBus')

generated_dbus_sources += gnome.gdbus_codegen('gnome-session-client-private-dbus',
                                              'org.gnome.SessionManager.ClientPrivate.xml',
                                              interface_prefix: 'org.gnome.SessionManager',
                                              namespace: 'BshSessionClientPrivateDBus')

generated_dbus_sources += gnome.gdbus_codegen('modem-dbus',
                                              'de.abscue.obp.Bananui.Modem.xml',
                                              object_manager: true,
                                              interface_prefix: 'de.abscue.obp.Bananui',
                                              namespace: 'BModemDBus')

generated_dbus_sources += gnome.gdbus_codegen('notify-dbus',
                                              'org.freedesktop.Notifications.xml',
                                              interface_prefix: 'org.freedesktop',
                                              namespace: 'BshNotifyDBus')

wroomd_dbus_sources = gnome.gdbus_codegen('wroomd-dbus',
                                              'de.abscue.obp.Wroomd.xml',
                                              object_manager: true,
                                              interface_prefix: 'de.abscue.obp',
                                              namespace: 'WroomdDBus')

generated_dbus_sources += wroomd_dbus_sources
