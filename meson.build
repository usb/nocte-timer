project('nocte-timer', 'c',
  version: '0.1.0',
  license: 'GPL-3.0-or-later',
  license_files: 'LICENSE',
  meson_version: '>= 1.1.0',
  default_options: ['warning_level=2', 'c_std=gnu11'],
)

application_id = 'org.nocte.Timer'
gettext_package = meson.project_name()

gnome = import('gnome')
i18n = import('i18n')

subdir('data')
subdir('src')
subdir('tests')
subdir('po')

gnome.post_install(
  glib_compile_schemas: true,
  gtk_update_icon_cache: true,
  update_desktop_database: true,
)
