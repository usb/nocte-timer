config_h = configuration_data()
config_h.set_quoted('APPLICATION_ID', application_id)
config_h.set_quoted('PACKAGE_VERSION', meson.project_version())
config_h.set_quoted('GETTEXT_PACKAGE', gettext_package)
config_h.set_quoted('LOCALEDIR', get_option('prefix') / get_option('localedir'))
configure_file(output: 'config.h', configuration: config_h)

nocte_timer_sources = [
  'main.c',
  'nocte-timer-application.c',
  'nocte-timer-dbus-service.c',
  'nocte-timer-model-timer.c',
  'nocte-timer-window.c',
]

# The org.nocte.Timer1 interfaces, as NocteTimerDBus* types.
nocte_timer_sources += gnome.gdbus_codegen('nocte-timer-dbus-generated',
  sources: meson.project_source_root() / 'data' / 'org.nocte.Timer1.xml',
  interface_prefix: 'org.nocte.Timer1.',
  namespace: 'NocteTimerDBus',
)

nocte_timer_sources += gnome.compile_resources('nocte-timer-resources',
  'nocte-timer.gresource.xml',
  c_name: 'nocte_timer',
  source_dir: [meson.project_build_root() / 'data', meson.project_source_root() / 'data'],
  dependencies: metainfo_file,
)

nocte_timer_deps = [
  dependency('gtk4', version: '>= 4.20'),
  dependency('libadwaita-1', version: '>= 1.8'),
]

executable('nocte-timer', nocte_timer_sources,
  dependencies: nocte_timer_deps,
  c_args: ['-DG_LOG_DOMAIN="NocteTimer"'],
  install: true,
)
