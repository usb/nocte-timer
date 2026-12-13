// SPDX-License-Identifier: GPL-3.0-or-later

#include "config.h"

#include "nocte-timer-dbus-generated.h"
#include "nocte-timer-dbus-service.h"

/* The org.nocte.Timer1 API: another view of the model, like the window. It
 * keeps no state of its own; bindings and signal handlers keep the exported
 * objects in step with the timers. */
struct _NocteTimerDBusService
{
  GObject parent_instance;

  GDBusObjectManagerServer *manager;

  /* The single timer for now, at <object path>/timers/1. */
  NocteTimerModelTimer *timer;
  GDBusObjectSkeleton *object;
  NocteTimerDBusTimer *skeleton;
  GBinding *duration_binding;
  GBinding *state_binding;
  gulong state_handler_id;
  gulong finished_handler_id;
};

G_DEFINE_FINAL_TYPE (NocteTimerDBusService, nocte_timer_dbus_service, G_TYPE_OBJECT)

static gboolean
nocte_timer_dbus_service_state_to_string (GBinding *binding G_GNUC_UNUSED, const GValue *from, GValue *to, gpointer user_data G_GNUC_UNUSED)
{
  GEnumClass *enum_class = g_type_class_ref (NOCTE_TIMER_TYPE_MODEL_TIMER_STATE);

  g_value_set_string (to, g_enum_get_value (enum_class, g_value_get_enum (from))->value_nick);
  g_type_class_unref (enum_class);

  return TRUE;
}

static void
nocte_timer_dbus_service_sync_times (NocteTimerDBusService *self)
{
  /* Only on state changes: clients compute the time left from Deadline. */
  nocte_timer_dbus_timer_set_deadline (self->skeleton, (guint64) nocte_timer_model_timer_get_deadline_realtime (self->timer));
  nocte_timer_dbus_timer_set_remaining (self->skeleton, nocte_timer_model_timer_get_remaining (self->timer));
}

static void
nocte_timer_dbus_service_on_finished (NocteTimerDBusService *self)
{
  /* Property changes go out in an idle: send them first, so that a client
   * sees State "finished" before the Finished signal. */
  g_dbus_interface_skeleton_flush (G_DBUS_INTERFACE_SKELETON (self->skeleton));
  nocte_timer_dbus_timer_emit_finished (self->skeleton);
}

static gboolean
nocte_timer_dbus_service_handle_start (NocteTimerDBusTimer *skeleton, GDBusMethodInvocation *invocation, guint duration, NocteTimerDBusService *self)
{
  g_autoptr (GError) error = NULL;

  if (nocte_timer_model_timer_start (self->timer, duration, &error))
    nocte_timer_dbus_timer_complete_start (skeleton, invocation);
  else
    g_dbus_method_invocation_return_gerror (invocation, error);

  return G_DBUS_METHOD_INVOCATION_HANDLED;
}

static gboolean
nocte_timer_dbus_service_handle_pause (NocteTimerDBusTimer *skeleton, GDBusMethodInvocation *invocation, NocteTimerDBusService *self)
{
  g_autoptr (GError) error = NULL;

  if (nocte_timer_model_timer_pause (self->timer, &error))
    nocte_timer_dbus_timer_complete_pause (skeleton, invocation);
  else
    g_dbus_method_invocation_return_gerror (invocation, error);

  return G_DBUS_METHOD_INVOCATION_HANDLED;
}

static gboolean
nocte_timer_dbus_service_handle_resume (NocteTimerDBusTimer *skeleton, GDBusMethodInvocation *invocation, NocteTimerDBusService *self)
{
  g_autoptr (GError) error = NULL;

  if (nocte_timer_model_timer_resume (self->timer, &error))
    nocte_timer_dbus_timer_complete_resume (skeleton, invocation);
  else
    g_dbus_method_invocation_return_gerror (invocation, error);

  return G_DBUS_METHOD_INVOCATION_HANDLED;
}

static gboolean
nocte_timer_dbus_service_handle_reset (NocteTimerDBusTimer *skeleton, GDBusMethodInvocation *invocation, NocteTimerDBusService *self)
{
  nocte_timer_model_timer_reset (self->timer);
  nocte_timer_dbus_timer_complete_reset (skeleton, invocation);

  return G_DBUS_METHOD_INVOCATION_HANDLED;
}

static void
nocte_timer_dbus_service_remove_timer (NocteTimerDBusService *self)
{
  if (self->timer == NULL)
    return;

  /* The timer outlives this view: drop every link to it. */
  g_clear_signal_handler (&self->state_handler_id, self->timer);
  g_clear_signal_handler (&self->finished_handler_id, self->timer);
  g_clear_pointer (&self->duration_binding, g_binding_unbind);
  g_clear_pointer (&self->state_binding, g_binding_unbind);

  if (self->manager != NULL)
    g_dbus_object_manager_server_unexport (self->manager, g_dbus_object_get_object_path (G_DBUS_OBJECT (self->object)));

  g_signal_handlers_disconnect_by_data (self->skeleton, self);
  g_clear_object (&self->object);
  g_clear_object (&self->skeleton);
  g_clear_object (&self->timer);
}

static void
nocte_timer_dbus_service_dispose (GObject *object)
{
  NocteTimerDBusService *self = NOCTE_TIMER_DBUS_SERVICE (object);

  nocte_timer_dbus_service_remove_timer (self);

  /* Unexports the object manager itself. */
  if (self->manager != NULL)
    g_dbus_object_manager_server_set_connection (self->manager, NULL);

  g_clear_object (&self->manager);

  G_OBJECT_CLASS (nocte_timer_dbus_service_parent_class)->dispose (object);
}

static void
nocte_timer_dbus_service_class_init (NocteTimerDBusServiceClass *class)
{
  GObjectClass *object_class = G_OBJECT_CLASS (class);

  object_class->dispose = nocte_timer_dbus_service_dispose;

  /* g_dbus_method_invocation_return_gerror() then sends these names. */
  g_dbus_error_register_error (NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_WRONG_STATE, "org.nocte.Timer1.Error.WrongState");
  g_dbus_error_register_error (NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_INVALID_DURATION, "org.nocte.Timer1.Error.InvalidDuration");
}

static void
nocte_timer_dbus_service_init (NocteTimerDBusService *self G_GNUC_UNUSED)
{
}

/**
 * nocte_timer_dbus_service_new:
 * @object_path: where the object manager goes; the timers go under
 *   @object_path/timers/
 *
 * Exports an object manager, with no timer yet, on @connection.
 */
NocteTimerDBusService *
nocte_timer_dbus_service_new (GDBusConnection *connection, const char *object_path)
{
  NocteTimerDBusService *self;

  g_return_val_if_fail (G_IS_DBUS_CONNECTION (connection), NULL);
  g_return_val_if_fail (g_variant_is_object_path (object_path), NULL);

  self = g_object_new (NOCTE_TIMER_TYPE_DBUS_SERVICE, NULL);
  self->manager = g_dbus_object_manager_server_new (object_path);
  g_dbus_object_manager_server_set_connection (self->manager, connection);

  return self;
}

/**
 * nocte_timer_dbus_service_add_timer:
 *
 * Exports @timer at <object path>/timers/1. There is one timer for now.
 */
void
nocte_timer_dbus_service_add_timer (NocteTimerDBusService *self, NocteTimerModelTimer *timer)
{
  g_autofree char *path = NULL;

  g_return_if_fail (NOCTE_TIMER_IS_DBUS_SERVICE (self));
  g_return_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (timer));
  g_return_if_fail (self->timer == NULL);

  self->timer = g_object_ref (timer);
  self->skeleton = nocte_timer_dbus_timer_skeleton_new ();

  self->duration_binding = g_object_bind_property (timer, "duration", self->skeleton, "duration", G_BINDING_SYNC_CREATE);
  self->state_binding = g_object_bind_property_full (timer, "state", self->skeleton, "state", G_BINDING_SYNC_CREATE, nocte_timer_dbus_service_state_to_string, NULL, NULL, NULL);
  self->state_handler_id = g_signal_connect_swapped (timer, "notify::state", G_CALLBACK (nocte_timer_dbus_service_sync_times), self);
  self->finished_handler_id = g_signal_connect_swapped (timer, "finished", G_CALLBACK (nocte_timer_dbus_service_on_finished), self);
  nocte_timer_dbus_service_sync_times (self);

  g_signal_connect (self->skeleton, "handle-start", G_CALLBACK (nocte_timer_dbus_service_handle_start), self);
  g_signal_connect (self->skeleton, "handle-pause", G_CALLBACK (nocte_timer_dbus_service_handle_pause), self);
  g_signal_connect (self->skeleton, "handle-resume", G_CALLBACK (nocte_timer_dbus_service_handle_resume), self);
  g_signal_connect (self->skeleton, "handle-reset", G_CALLBACK (nocte_timer_dbus_service_handle_reset), self);

  path = g_strconcat (g_dbus_object_manager_get_object_path (G_DBUS_OBJECT_MANAGER (self->manager)), "/timers/1", NULL);
  self->object = g_dbus_object_skeleton_new (path);
  g_dbus_object_skeleton_add_interface (self->object, G_DBUS_INTERFACE_SKELETON (self->skeleton));
  g_dbus_object_manager_server_export (self->manager, self->object);
}
