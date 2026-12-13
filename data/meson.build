po_dir = meson.project_source_root() / 'po'

desktop_file = i18n.merge_file(
  input: application_id + '.desktop.in',
  output: application_id + '.desktop',
  type: 'desktop',
  po_dir: po_dir,
  install: true,
  install_dir: get_option('datadir') / 'applications',
)

desktop_file_validate = find_program('desktop-file-validate', required: false)
if desktop_file_validate.found()
  test('validate-desktop', desktop_file_validate, args: [desktop_file])
endif

metainfo_file = i18n.merge_file(
  input: application_id + '.metainfo.xml.in',
  output: application_id + '.metainfo.xml',
  po_dir: po_dir,
  install: true,
  install_dir: get_option('datadir') / 'metainfo',
)

# D-Bus activation: the desktop entry says DBusActivatable=true.
configure_file(
  input: application_id + '.service.in',
  output: application_id + '.service',
  configuration: {
    'application_id': application_id,
    'bindir': get_option('prefix') / get_option('bindir'),
  },
  install: true,
  install_dir: get_option('datadir') / 'dbus-1' / 'services',
)

# The D-Bus API, for tools and developers: one file per interface, named
# after it.
install_data('org.nocte.Timer1.xml',
  rename: 'org.nocte.Timer1.Timer.xml',
  install_dir: get_option('datadir') / 'dbus-1' / 'interfaces',
)

appstreamcli = find_program('appstreamcli', required: false)
if appstreamcli.found()
  test('validate-metainfo', appstreamcli, args: ['validate', '--no-net', '--explain', metainfo_file])
endif

install_data('icons' / application_id + '.svg',
  install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps',
)

install_data('icons' / application_id + '-symbolic.svg',
  install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'symbolic' / 'apps',
)

install_data(application_id + '.gschema.xml',
  install_dir: get_option('datadir') / 'glib-2.0' / 'schemas',
)

# Compiled into the build directory, so that the app also runs uninstalled with meson devenv.
gnome.compile_schemas(
  build_by_default: true,
  depend_files: 'org.nocte.Timer.gschema.xml',
)

glib_compile_schemas = find_program('glib-compile-schemas', required: false)
if glib_compile_schemas.found()
  test('validate-schemas', glib_compile_schemas, args: ['--strict', '--dry-run', meson.current_source_dir()])
endif
