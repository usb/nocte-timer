// SPDX-License-Identifier: GPL-3.0-or-later

#include "config.h"

#include <glib/gi18n.h>

#include "nocte-timer-application.h"
#include "nocte-timer-dbus-service.h"
#include "nocte-timer-window.h"

#define FINISHED_NOTIFICATION_ID "timer-finished"

/* Once nothing holds the application, it quits after this delay rather than
 * at once. GLib gives a D-Bus-activated application 10 seconds, but the first
 * hold cancels that, and without a delay a Reset over D-Bus would quit while
 * its client may still be calling: the object would already be gone. */
#define INACTIVITY_TIMEOUT 10000

#define PORTAL_BUS_NAME "org.freedesktop.portal.Desktop"
#define PORTAL_OBJECT_PATH "/org/freedesktop/portal/desktop"
#define PORTAL_BACKGROUND_INTERFACE "org.freedesktop.portal.Background"
#define PORTAL_REQUEST_INTERFACE "org.freedesktop.portal.Request"

struct _NocteTimerApplication
{
  AdwApplication parent_instance;

  GSettings *settings;

  /* The model: created in dbus_register or startup, it outlives any
   * window. */
  NocteTimerModelTimer *timer;
  gulong state_handler_id;
  gulong finished_handler_id;

  /* The org.nocte.Timer1 API: from dbus_register to dbus_unregister. */
  NocteTimerDBusService *dbus_service;

  gboolean finished_notification_sent;

  /* Running without a window: the hold, the suspend inhibitor and the
   * Background portal request. */
  gboolean held;
  guint inhibit_cookie;
  gboolean background_requested;
  gboolean background_denied;
  guint background_response_id;
};

G_DEFINE_FINAL_TYPE (NocteTimerApplication, nocte_timer_application, ADW_TYPE_APPLICATION)

static void
nocte_timer_application_about (GSimpleAction *action G_GNUC_UNUSED, GVariant *parameter G_GNUC_UNUSED, gpointer user_data)
{
  GtkWindow *window = gtk_application_get_active_window (GTK_APPLICATION (user_data));
  AdwDialog *dialog = adw_about_dialog_new_from_appdata ("/org/nocte/Timer/" APPLICATION_ID ".metainfo.xml", PACKAGE_VERSION);

  adw_about_dialog_set_developers (ADW_ABOUT_DIALOG (dialog), (const char *[]) { "Boban Spiroski <boban.spiroski@nocte.org>", NULL });
  adw_about_dialog_set_translator_credits (ADW_ABOUT_DIALOG (dialog), _("translator-credits"));
  adw_dialog_present (dialog, GTK_WIDGET (window));
}

static void
nocte_timer_application_quit (GSimpleAction *action G_GNUC_UNUSED, GVariant *parameter G_GNUC_UNUSED, gpointer user_data)
{
  g_application_quit (G_APPLICATION (user_data));
}

/* The actions are enabled only in the states where they apply, but they can
 * also come from outside (`gapplication action`) with a duration out of
 * range: such errors are logged, not shown. */
static void
nocte_timer_application_start (GSimpleAction *action G_GNUC_UNUSED, GVariant *parameter, gpointer user_data)
{
  g_autoptr (GError) error = NULL;

  if (!nocte_timer_model_timer_start (NOCTE_TIMER_APPLICATION (user_data)->timer, g_variant_get_uint32 (parameter), &error))
    g_debug ("Could not start the timer: %s", error->message);
}

static void
nocte_timer_application_pause (GSimpleAction *action G_GNUC_UNUSED, GVariant *parameter G_GNUC_UNUSED, gpointer user_data)
{
  g_autoptr (GError) error = NULL;

  if (!nocte_timer_model_timer_pause (NOCTE_TIMER_APPLICATION (user_data)->timer, &error))
    g_debug ("Could not pause the timer: %s", error->message);
}

static void
nocte_timer_application_resume (GSimpleAction *action G_GNUC_UNUSED, GVariant *parameter G_GNUC_UNUSED, gpointer user_data)
{
  g_autoptr (GError) error = NULL;

  if (!nocte_timer_model_timer_resume (NOCTE_TIMER_APPLICATION (user_data)->timer, &error))
    g_debug ("Could not resume the timer: %s", error->message);
}

static void
nocte_timer_application_reset (GSimpleAction *action G_GNUC_UNUSED, GVariant *parameter G_GNUC_UNUSED, gpointer user_data)
{
  nocte_timer_model_timer_reset (NOCTE_TIMER_APPLICATION (user_data)->timer);
}

static const GActionEntry app_actions[] = {
  { .name = "about", .activate = nocte_timer_application_about },
  { .name = "quit", .activate = nocte_timer_application_quit },
  { .name = "start", .activate = nocte_timer_application_start, .parameter_type = "u" },
  { .name = "pause", .activate = nocte_timer_application_pause },
  { .name = "resume", .activate = nocte_timer_application_resume },
  { .name = "reset", .activate = nocte_timer_application_reset },
};

static void
nocte_timer_application_set_action_enabled (NocteTimerApplication *self, const char *name, gboolean enabled)
{
  GAction *action = g_action_map_lookup_action (G_ACTION_MAP (self), name);

  g_simple_action_set_enabled (G_SIMPLE_ACTION (action), enabled);
}

static void
nocte_timer_application_withdraw_finished_notification (NocteTimerApplication *self)
{
  if (!self->finished_notification_sent)
    return;

  g_application_withdraw_notification (G_APPLICATION (self), FINISHED_NOTIFICATION_ID);
  self->finished_notification_sent = FALSE;
}

static void nocte_timer_application_update_background (NocteTimerApplication *self);

static void
nocte_timer_application_unsubscribe_background_response (NocteTimerApplication *self)
{
  GDBusConnection *connection = g_application_get_dbus_connection (G_APPLICATION (self));

  if (self->background_response_id == 0)
    return;

  if (connection != NULL)
    g_dbus_connection_signal_unsubscribe (connection, self->background_response_id);

  self->background_response_id = 0;
}

static void
nocte_timer_application_on_background_response (GDBusConnection *connection G_GNUC_UNUSED, const char *sender_name G_GNUC_UNUSED, const char *object_path G_GNUC_UNUSED, const char *interface_name G_GNUC_UNUSED, const char *signal_name G_GNUC_UNUSED, GVariant *parameters, gpointer user_data)
{
  NocteTimerApplication *self = NOCTE_TIMER_APPLICATION (user_data);
  g_autoptr (GVariant) results = NULL;
  guint32 response;
  gboolean background = FALSE;

  nocte_timer_application_unsubscribe_background_response (self);

  g_variant_get (parameters, "(u@a{sv})", &response, &results);
  g_variant_lookup (results, "background", "b", &background);

  if (response == 0 && background)
    return;

  /* The portal would stop the application anyway once it has no window:
   * closing the window quits instead of leaving a timer that gets killed. */
  g_warning ("Not allowed to run in the background: closing the window stops the timer");
  self->background_denied = TRUE;
  nocte_timer_application_update_background (self);
}

static void
nocte_timer_application_on_background_requested (GObject *source, GAsyncResult *result, gpointer user_data)
{
  g_autoptr (NocteTimerApplication) self = user_data;
  g_autoptr (GVariant) reply = NULL;
  g_autoptr (GError) error = NULL;

  reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, &error);

  if (reply != NULL)
    return;

  /* Without the portal nothing restricts running in the background. */
  g_debug ("Could not request to run in the background: %s", error->message);
  nocte_timer_application_unsubscribe_background_response (self);
}

static void
nocte_timer_application_request_background (NocteTimerApplication *self)
{
  GDBusConnection *connection = g_application_get_dbus_connection (G_APPLICATION (self));
  g_autofree char *token = NULL;
  g_autofree char *sender = NULL;
  g_autofree char *request_path = NULL;
  GVariantBuilder options;

  if (self->background_requested || connection == NULL)
    return;

  self->background_requested = TRUE;

  /* Subscribe before calling, on the request path that the handle token
   * determines, so the response cannot arrive before the subscription. */
  token = g_strdup_printf ("nocte_timer_%u", g_random_int ());
  sender = g_strdelimit (g_strdup (g_dbus_connection_get_unique_name (connection) + 1), ".", '_');
  request_path = g_strconcat (PORTAL_OBJECT_PATH "/request/", sender, "/", token, NULL);
  self->background_response_id = g_dbus_connection_signal_subscribe (connection, PORTAL_BUS_NAME, PORTAL_REQUEST_INTERFACE, "Response", request_path, NULL, G_DBUS_SIGNAL_FLAGS_NONE, nocte_timer_application_on_background_response, self, NULL);

  g_variant_builder_init (&options, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add (&options, "{sv}", "handle_token", g_variant_new_string (token));
  g_variant_builder_add (&options, "{sv}", "reason", g_variant_new_string (_("Timers keep running after the window is closed")));
  g_dbus_connection_call (connection, PORTAL_BUS_NAME, PORTAL_OBJECT_PATH, PORTAL_BACKGROUND_INTERFACE, "RequestBackground", g_variant_new ("(sa{sv})", "", &options), G_VARIANT_TYPE ("(o)"), G_DBUS_CALL_FLAGS_NONE, -1, NULL, nocte_timer_application_on_background_requested, g_object_ref (self));
}

static void
nocte_timer_application_set_background_status (NocteTimerApplication *self, const char *message)
{
  GDBusConnection *connection = g_application_get_dbus_connection (G_APPLICATION (self));
  GVariantBuilder options;

  if (connection == NULL)
    return;

  /* Shown in the list of background apps. Only sandboxed applications can
   * set it, so errors are ignored. */
  g_variant_builder_init (&options, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add (&options, "{sv}", "message", g_variant_new_string (message));
  g_dbus_connection_call (connection, PORTAL_BUS_NAME, PORTAL_OBJECT_PATH, PORTAL_BACKGROUND_INTERFACE, "SetStatus", g_variant_new ("(a{sv})", &options), NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

static void
nocte_timer_application_update_background (NocteTimerApplication *self)
{
  NocteTimerModelTimerState state = nocte_timer_model_timer_get_state (self->timer);
  gboolean needed;

  /* A running or paused timer keeps the application alive without a window,
   * and so does a finished one until the user has seen it. Otherwise closing
   * the window quits the application. */
  needed = !self->background_denied && (state == NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING || state == NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED || (state == NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED && self->finished_notification_sent));

  if (needed && !self->held)
    {
      g_application_hold (G_APPLICATION (self));
      self->held = TRUE;
      nocte_timer_application_request_background (self);
    }
  else if (!needed && self->held)
    {
      g_application_release (G_APPLICATION (self));
      self->held = FALSE;
    }

  /* Automatic suspend would delay the notification. */
  if (state == NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING && self->inhibit_cookie == 0)
    self->inhibit_cookie = gtk_application_inhibit (GTK_APPLICATION (self), NULL, GTK_APPLICATION_INHIBIT_SUSPEND, _("A timer is running"));
  else if (state != NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING && self->inhibit_cookie != 0)
    {
      gtk_application_uninhibit (GTK_APPLICATION (self), self->inhibit_cookie);
      self->inhibit_cookie = 0;
    }

  if (self->held)
    nocte_timer_application_set_background_status (self, state == NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING ? _("Timer running") : state == NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED ? _("Timer paused") : _("Timer finished"));
}

static void
nocte_timer_application_acknowledge_finished (NocteTimerApplication *self)
{
  /* The user has seen the finished timer in the window: the notification and
   * the reason to stay in the background are gone. */
  if (self->timer == NULL || nocte_timer_model_timer_get_state (self->timer) != NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED)
    return;

  nocte_timer_application_withdraw_finished_notification (self);
  nocte_timer_application_update_background (self);
}

static void
nocte_timer_application_on_state_changed (NocteTimerApplication *self)
{
  NocteTimerModelTimerState state = nocte_timer_model_timer_get_state (self->timer);

  nocte_timer_application_set_action_enabled (self, "start", state == NOCTE_TIMER_MODEL_TIMER_STATE_IDLE || state == NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED);
  nocte_timer_application_set_action_enabled (self, "pause", state == NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING);
  nocte_timer_application_set_action_enabled (self, "resume", state == NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED);
  nocte_timer_application_set_action_enabled (self, "reset", state != NOCTE_TIMER_MODEL_TIMER_STATE_IDLE);

  /* Entering the finished state is followed by the finished signal, which
   * sends the notification and updates the background state: doing it here
   * would release the hold just before taking it again. */
  if (state == NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED)
    return;

  /* The notification is about a finished timer: it goes once the timer
   * restarts or is reset. */
  nocte_timer_application_withdraw_finished_notification (self);
  nocte_timer_application_update_background (self);
}

static void
nocte_timer_application_on_finished (NocteTimerApplication *self)
{
  g_autoptr (GNotification) notification = g_notification_new (_("Time’s Up"));

  /* No default action: clicking the notification activates the application,
   * which opens the window. */
  g_notification_set_body (notification, _("The timer has finished"));
  g_notification_set_priority (notification, G_NOTIFICATION_PRIORITY_HIGH);
  g_application_send_notification (G_APPLICATION (self), FINISHED_NOTIFICATION_ID, notification);
  self->finished_notification_sent = TRUE;

  nocte_timer_application_update_background (self);
}

static void
nocte_timer_application_release_timer (NocteTimerApplication *self)
{
  if (self->timer != NULL)
    {
      g_settings_unbind (self->timer, "duration");
      g_clear_signal_handler (&self->state_handler_id, self->timer);
      g_clear_signal_handler (&self->finished_handler_id, self->timer);
      g_clear_object (&self->timer);
    }

  g_clear_object (&self->settings);
}

/* The model has to exist by dbus_register, which runs before startup: GDBus
 * looks up the target object of an incoming call as soon as the bus name is
 * owned, so the call that D-Bus-activated the application would otherwise
 * find no timer. Without a bus, startup creates it. */
static void
nocte_timer_application_ensure_model (NocteTimerApplication *self)
{
  if (self->timer != NULL)
    return;

  self->settings = g_settings_new (APPLICATION_ID);
  self->timer = nocte_timer_model_timer_new ();

  /* Start from the duration of the last timer started, and remember every
   * new one. Only the timer writes the setting: a change made elsewhere must
   * not touch a running timer. */
  nocte_timer_model_timer_set_duration (self->timer, g_settings_get_uint (self->settings, "last-duration"));
  g_settings_bind (self->settings, "last-duration", self->timer, "duration", G_SETTINGS_BIND_SET);

  self->state_handler_id = g_signal_connect_swapped (self->timer, "notify::state", G_CALLBACK (nocte_timer_application_on_state_changed), self);
  self->finished_handler_id = g_signal_connect_swapped (self->timer, "finished", G_CALLBACK (nocte_timer_application_on_finished), self);
  nocte_timer_application_on_state_changed (self);
}

static void
nocte_timer_application_startup (GApplication *app)
{
  G_APPLICATION_CLASS (nocte_timer_application_parent_class)->startup (app);

  nocte_timer_application_ensure_model (NOCTE_TIMER_APPLICATION (app));
}

static gboolean
nocte_timer_application_dbus_register (GApplication *app, GDBusConnection *connection, const char *object_path, GError **error)
{
  NocteTimerApplication *self = NOCTE_TIMER_APPLICATION (app);

  if (!G_APPLICATION_CLASS (nocte_timer_application_parent_class)->dbus_register (app, connection, object_path, error))
    return FALSE;

  /* Exported, with the timer, before the bus name is owned, so that it is
   * there for the first call, including the one that D-Bus-activated the
   * application. Method calls themselves run in the main loop, after
   * startup. */
  nocte_timer_application_ensure_model (self);
  self->dbus_service = nocte_timer_dbus_service_new (connection, object_path);
  nocte_timer_dbus_service_add_timer (self->dbus_service, self->timer);

  return TRUE;
}

static void
nocte_timer_application_dbus_unregister (GApplication *app, GDBusConnection *connection, const char *object_path)
{
  g_clear_object (&NOCTE_TIMER_APPLICATION (app)->dbus_service);

  G_APPLICATION_CLASS (nocte_timer_application_parent_class)->dbus_unregister (app, connection, object_path);
}

static void
nocte_timer_application_activate (GApplication *app)
{
  GtkWindow *window = gtk_application_get_active_window (GTK_APPLICATION (app));

  if (window == NULL)
    window = GTK_WINDOW (nocte_timer_window_new (NOCTE_TIMER_APPLICATION (app)));

  gtk_window_present (window);
  nocte_timer_application_acknowledge_finished (NOCTE_TIMER_APPLICATION (app));
}

static void
nocte_timer_application_window_removed (GtkApplication *app, GtkWindow *window)
{
  GTK_APPLICATION_CLASS (nocte_timer_application_parent_class)->window_removed (app, window);

  /* Closing the window showing a finished timer dismisses it. */
  nocte_timer_application_acknowledge_finished (NOCTE_TIMER_APPLICATION (app));
}

static void
nocte_timer_application_shutdown (GApplication *app)
{
  NocteTimerApplication *self = NOCTE_TIMER_APPLICATION (app);

  nocte_timer_application_unsubscribe_background_response (self);

  if (self->inhibit_cookie != 0)
    {
      gtk_application_uninhibit (GTK_APPLICATION (self), self->inhibit_cookie);
      self->inhibit_cookie = 0;
    }

  nocte_timer_application_release_timer (self);

  G_APPLICATION_CLASS (nocte_timer_application_parent_class)->shutdown (app);
}

static void
nocte_timer_application_dispose (GObject *object)
{
  NocteTimerApplication *self = NOCTE_TIMER_APPLICATION (object);

  /* Normally shutdown and dbus_unregister have already released these. */
  g_clear_object (&self->dbus_service);
  nocte_timer_application_release_timer (self);

  G_OBJECT_CLASS (nocte_timer_application_parent_class)->dispose (object);
}

static void
nocte_timer_application_class_init (NocteTimerApplicationClass *class)
{
  GObjectClass *object_class = G_OBJECT_CLASS (class);
  GApplicationClass *app_class = G_APPLICATION_CLASS (class);
  GtkApplicationClass *gtk_app_class = GTK_APPLICATION_CLASS (class);

  object_class->dispose = nocte_timer_application_dispose;

  app_class->startup = nocte_timer_application_startup;
  app_class->activate = nocte_timer_application_activate;
  app_class->shutdown = nocte_timer_application_shutdown;
  app_class->dbus_register = nocte_timer_application_dbus_register;
  app_class->dbus_unregister = nocte_timer_application_dbus_unregister;

  gtk_app_class->window_removed = nocte_timer_application_window_removed;
}

static void
nocte_timer_application_init (NocteTimerApplication *self)
{
  g_application_set_inactivity_timeout (G_APPLICATION (self), INACTIVITY_TIMEOUT);
  g_action_map_add_action_entries (G_ACTION_MAP (self), app_actions, G_N_ELEMENTS (app_actions), self);
  gtk_application_set_accels_for_action (GTK_APPLICATION (self), "app.quit", (const char *[]) { "<Control>q", NULL });
  gtk_application_set_accels_for_action (GTK_APPLICATION (self), "window.close", (const char *[]) { "<Control>w", NULL });
}

NocteTimerApplication *
nocte_timer_application_new (void)
{
  return g_object_new (NOCTE_TIMER_TYPE_APPLICATION, "application-id", APPLICATION_ID, "flags", G_APPLICATION_DEFAULT_FLAGS, NULL);
}

NocteTimerModelTimer *
nocte_timer_application_get_timer (NocteTimerApplication *self)
{
  g_return_val_if_fail (NOCTE_TIMER_IS_APPLICATION (self), NULL);

  return self->timer;
}
