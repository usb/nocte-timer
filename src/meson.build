config_h = configuration_data()
config_h.set_quoted('APPLICATION_ID', application_id)
config_h.set_quoted('PACKAGE_VERSION', meson.project_version())
config_h.set_quoted('GETTEXT_PACKAGE', gettext_package)
config_h.set_quoted('LOCALEDIR', get_option('prefix') / get_option('localedir'))
configure_file(output: 'config.h', configuration: config_h)

# The part without a user interface: the model and its D-Bus API. The
# application and the tests link it.
nocte_timer_core_sources = [
  'nocte-timer-dbus-service.c',
  'nocte-timer-model-timer.c',
]

# The org.nocte.Timer1 interfaces, as NocteTimerDBus* types.
nocte_timer_core_sources += gnome.gdbus_codegen('nocte-timer-dbus-generated',
  sources: meson.project_source_root() / 'data' / 'org.nocte.Timer1.xml',
  interface_prefix: 'org.nocte.Timer1.',
  namespace: 'NocteTimerDBus',
)

nocte_timer_core_deps = [
  dependency('gio-2.0', version: '>= 2.76'),
]

nocte_timer_core = static_library('nocte-timer-core', nocte_timer_core_sources,
  dependencies: nocte_timer_core_deps,
  c_args: ['-DG_LOG_DOMAIN="NocteTimer"'],
)

nocte_timer_core_dep = declare_dependency(
  link_with: nocte_timer_core,
  include_directories: include_directories('.'),
  dependencies: nocte_timer_core_deps,
)

nocte_timer_sources = [
  'main.c',
  'nocte-timer-application.c',
  'nocte-timer-window.c',
]

nocte_timer_sources += gnome.compile_resources('nocte-timer-resources',
  'nocte-timer.gresource.xml',
  c_name: 'nocte_timer',
  source_dir: [meson.project_build_root() / 'data', meson.project_source_root() / 'data'],
  dependencies: metainfo_file,
)

nocte_timer_deps = [
  nocte_timer_core_dep,
  dependency('gtk4', version: '>= 4.20'),
  dependency('libadwaita-1', version: '>= 1.8'),
]

executable('nocte-timer', nocte_timer_sources,
  dependencies: nocte_timer_deps,
  c_args: ['-DG_LOG_DOMAIN="NocteTimer"'],
  install: true,
)
