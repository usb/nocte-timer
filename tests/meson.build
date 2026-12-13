test_env = {
  'G_TEST_SRCDIR': meson.project_source_root() / 'data',
  'G_TEST_BUILDDIR': meson.current_build_dir(),
}

test_model_timer = executable('test-model-timer', 'test-model-timer.c',
  dependencies: nocte_timer_core_dep,
)

test('model-timer', test_model_timer,
  args: ['--tap'],
  env: test_env,
  protocol: 'tap',
  suite: 'unit',
)

# GTestDBus runs a private session bus with dbus-daemon (on Fedora: the
# dbus-daemon package).
if find_program('dbus-daemon', required: false).found()
  test_dbus_service = executable('test-dbus-service', 'test-dbus-service.c',
    dependencies: nocte_timer_core_dep,
  )

  test('dbus-service', test_dbus_service,
    args: ['--tap'],
    env: test_env,
    protocol: 'tap',
    suite: 'unit',
  )
endif
