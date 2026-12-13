// SPDX-License-Identifier: GPL-3.0-or-later

#include <gio/gio.h>

#include "nocte-timer-dbus-service.h"
#include "test-utils.h"

#define MANAGER_PATH "/org/nocte/Timer"
#define TIMER_PATH "/org/nocte/Timer/timers/1"
#define TIMER_INTERFACE "org.nocte.Timer1.Timer"
#define PROPERTIES_INTERFACE "org.freedesktop.DBus.Properties"

/* The service on a private bus, as a client sees it: the tests send raw
 * method calls and read raw replies and signals, so they check the names
 * and types on the wire, not the generated code. */
typedef struct
{
  GTestDBus *bus;
  GDBusConnection *server;
  GDBusConnection *client;
  NocteTimerModelTimer *timer;
  NocteTimerDBusService *service;

  /* The signals of the timer object, as (member, parameters). */
  guint subscription_id;
  GPtrArray *signals;
} Fixture;

static gboolean
have_pointer (gpointer data)
{
  return *(gpointer *) data != NULL;
}

static void
on_reply (GObject *source, GAsyncResult *result, gpointer user_data)
{
  GDBusMessage **reply = user_data;
  g_autoptr (GError) error = NULL;

  *reply = g_dbus_connection_send_message_with_reply_finish (G_DBUS_CONNECTION (source), result, &error);
  g_assert_no_error (error);
}

/* Sends a method call to the service and returns the reply, which may be an
 * error. The call is asynchronous: the service answers from the same main
 * loop. */
static GDBusMessage *
call (Fixture *f, const char *path, const char *interface, const char *method, GVariant *parameters)
{
  g_autoptr (GDBusMessage) message = g_dbus_message_new_method_call (g_dbus_connection_get_unique_name (f->server), path, interface, method);
  GDBusMessage *reply = NULL;

  if (parameters != NULL)
    g_dbus_message_set_body (message, parameters);

  g_dbus_connection_send_message_with_reply (f->client, message, G_DBUS_SEND_MESSAGE_FLAGS_NONE, -1, NULL, NULL, on_reply, &reply);
  run_until (have_pointer, &reply, 5000);

  return reply;
}

/* Returns the body of a successful reply. */
static GVariant *
call_ok (Fixture *f, const char *path, const char *interface, const char *method, GVariant *parameters)
{
  g_autoptr (GDBusMessage) reply = call (f, path, interface, method, parameters);
  GVariant *body;

  g_assert_cmpstr (g_dbus_message_get_error_name (reply), ==, NULL);
  body = g_dbus_message_get_body (reply);

  return body != NULL ? g_variant_ref (body) : g_variant_ref_sink (g_variant_new ("()"));
}

static void
assert_call_error (Fixture *f, const char *method, GVariant *parameters, const char *error_name)
{
  g_autoptr (GDBusMessage) reply = call (f, TIMER_PATH, TIMER_INTERFACE, method, parameters);

  g_test_message ("%s -> %s: %s", method, g_dbus_message_get_error_name (reply), g_dbus_message_get_arg0 (reply));
  g_assert_cmpstr (g_dbus_message_get_error_name (reply), ==, error_name);
}

static GVariant *
get_all (Fixture *f)
{
  g_autoptr (GVariant) body = call_ok (f, TIMER_PATH, PROPERTIES_INTERFACE, "GetAll", g_variant_new ("(s)", TIMER_INTERFACE));

  return g_variant_get_child_value (body, 0);
}

static guint32
lookup_uint (GVariant *properties, const char *name)
{
  guint32 value;

  g_assert_true (g_variant_lookup (properties, name, "u", &value));

  return value;
}

static guint64
lookup_uint64 (GVariant *properties, const char *name)
{
  guint64 value;

  g_assert_true (g_variant_lookup (properties, name, "t", &value));

  return value;
}

static const char *
lookup_string (GVariant *properties, const char *name)
{
  const char *value;

  g_assert_true (g_variant_lookup (properties, name, "&s", &value));

  return value;
}

static const char *
signal_member (Fixture *f, guint index)
{
  const char *member;

  g_variant_get_child (f->signals->pdata[index], 0, "&s", &member);

  return member;
}

/* The properties a PropertiesChanged signal reports changed. */
static GVariant *
signal_changed (Fixture *f, guint index)
{
  g_autoptr (GVariant) parameters = NULL;
  const char *interface;

  g_assert_cmpstr (signal_member (f, index), ==, "PropertiesChanged");
  g_variant_get_child (f->signals->pdata[index], 1, "v", &parameters);
  g_variant_get_child (parameters, 0, "&s", &interface);
  g_assert_cmpstr (interface, ==, TIMER_INTERFACE);

  return g_variant_get_child_value (parameters, 1);
}

typedef struct
{
  Fixture *f;
  guint count;
} SignalCount;

static gboolean
have_signals (gpointer data)
{
  SignalCount *wanted = data;

  return wanted->f->signals->len >= wanted->count;
}

static void
wait_for_signals (Fixture *f, guint count)
{
  SignalCount wanted = { f, count };

  run_until (have_signals, &wanted, 5000);
}

static gboolean
have_finished (gpointer data)
{
  Fixture *f = data;

  for (guint i = 0; i < f->signals->len; i++)
    {
      if (g_str_equal (signal_member (f, i), "Finished"))
        return TRUE;
    }

  return FALSE;
}

static void
on_signal (GDBusConnection *connection G_GNUC_UNUSED, const char *sender G_GNUC_UNUSED, const char *path G_GNUC_UNUSED, const char *interface G_GNUC_UNUSED, const char *member, GVariant *parameters, gpointer user_data)
{
  Fixture *f = user_data;

  g_ptr_array_add (f->signals, g_variant_ref_sink (g_variant_new ("(sv)", member, parameters)));
}

static GDBusConnection *
connect_to_bus (Fixture *f)
{
  g_autoptr (GError) error = NULL;
  GDBusConnection *connection;

  connection = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (f->bus), G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &error);
  g_assert_no_error (error);

  return connection;
}

static void
fixture_setup (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  f->bus = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_test_dbus_up (f->bus);
  f->server = connect_to_bus (f);
  f->client = connect_to_bus (f);

  f->timer = nocte_timer_model_timer_new ();
  f->service = nocte_timer_dbus_service_new (f->server, MANAGER_PATH);
  nocte_timer_dbus_service_add_timer (f->service, f->timer);

  f->signals = g_ptr_array_new_with_free_func ((GDestroyNotify) g_variant_unref);
  f->subscription_id = g_dbus_connection_signal_subscribe (f->client, g_dbus_connection_get_unique_name (f->server), NULL, NULL, TIMER_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_signal, f, NULL);

  /* A round trip: the match rule is in place before a test changes
   * anything. */
  g_variant_unref (get_all (f));
}

static void
fixture_teardown (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  g_dbus_connection_signal_unsubscribe (f->client, f->subscription_id);
  g_clear_object (&f->service);

  /* The service keeps nothing of the timer. */
  g_assert_finalize_object (f->timer);

  g_ptr_array_unref (f->signals);
  g_dbus_connection_close_sync (f->client, NULL, NULL);
  g_dbus_connection_close_sync (f->server, NULL, NULL);
  g_object_unref (f->client);
  g_object_unref (f->server);
  g_test_dbus_down (f->bus);
  g_object_unref (f->bus);
}

static void
test_export (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  g_autoptr (GVariant) body = call_ok (f, MANAGER_PATH, "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL);
  g_autoptr (GVariant) objects = g_variant_get_child_value (body, 0);
  g_autoptr (GVariant) interfaces = NULL;
  g_autoptr (GVariant) properties = NULL;

  g_assert_cmpuint (g_variant_n_children (objects), ==, 1);
  g_assert_true (g_variant_lookup (objects, TIMER_PATH, "@a{sa{sv}}", &interfaces));
  g_assert_true (g_variant_lookup (interfaces, TIMER_INTERFACE, "@a{sv}", &properties));

  g_assert_cmpuint (g_variant_n_children (properties), ==, 4);
  g_assert_cmpuint (lookup_uint (properties, "Duration"), ==, 300);
  g_assert_cmpstr (lookup_string (properties, "State"), ==, "idle");
  g_assert_cmpuint (lookup_uint64 (properties, "Deadline"), ==, 0);
  g_assert_cmpuint (lookup_uint (properties, "Remaining"), ==, 300);
}

static char *
describe_args (GDBusArgInfo **args)
{
  g_autoptr (GString) text = g_string_new (NULL);

  for (guint i = 0; args != NULL && args[i] != NULL; i++)
    g_string_append_printf (text, "%s%s %s", i > 0 ? ", " : "", args[i]->signature, args[i]->name);

  return g_string_free_and_steal (g_steal_pointer (&text));
}

/* A sorted line per method, property and signal, with names and types:
 * what a client relies on. */
static char *
describe_interface (GDBusInterfaceInfo *info)
{
  g_autoptr (GPtrArray) lines = g_ptr_array_new_with_free_func (g_free);

  for (guint i = 0; info->methods != NULL && info->methods[i] != NULL; i++)
    {
      g_autofree char *in = describe_args (info->methods[i]->in_args);
      g_autofree char *out = describe_args (info->methods[i]->out_args);

      g_ptr_array_add (lines, g_strdup_printf ("method %s (%s) -> (%s)", info->methods[i]->name, in, out));
    }

  for (guint i = 0; info->properties != NULL && info->properties[i] != NULL; i++)
    {
      GDBusPropertyInfoFlags flags = info->properties[i]->flags;

      g_ptr_array_add (lines, g_strdup_printf ("property %s %s %s%s", info->properties[i]->name, info->properties[i]->signature, flags & G_DBUS_PROPERTY_INFO_FLAGS_READABLE ? "r" : "", flags & G_DBUS_PROPERTY_INFO_FLAGS_WRITABLE ? "w" : ""));
    }

  for (guint i = 0; info->signals != NULL && info->signals[i] != NULL; i++)
    {
      g_autofree char *args = describe_args (info->signals[i]->args);

      g_ptr_array_add (lines, g_strdup_printf ("signal %s (%s)", info->signals[i]->name, args));
    }

  g_ptr_array_sort_values (lines, (GCompareFunc) g_strcmp0);
  g_ptr_array_add (lines, NULL);

  return g_strjoinv ("\n", (char **) lines->pdata);
}

static void
test_introspection (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  g_autoptr (GVariant) body = call_ok (f, TIMER_PATH, "org.freedesktop.DBus.Introspectable", "Introspect", NULL);
  g_autoptr (GDBusNodeInfo) exported = NULL;
  g_autoptr (GDBusNodeInfo) documented = NULL;
  g_autofree char *xml = NULL;
  g_autofree char *exported_text = NULL;
  g_autofree char *documented_text = NULL;
  g_autoptr (GError) error = NULL;
  GDBusInterfaceInfo *interface;
  const char *introspection;

  g_variant_get (body, "(&s)", &introspection);
  exported = g_dbus_node_info_new_for_xml (introspection, &error);
  g_assert_no_error (error);

  /* The interface as data/org.nocte.Timer1.xml documents it. */
  g_file_get_contents (g_test_get_filename (G_TEST_DIST, "org.nocte.Timer1.xml", NULL), &xml, NULL, &error);
  g_assert_no_error (error);
  documented = g_dbus_node_info_new_for_xml (xml, &error);
  g_assert_no_error (error);

  interface = g_dbus_node_info_lookup_interface (exported, TIMER_INTERFACE);
  g_assert_nonnull (interface);
  exported_text = describe_interface (interface);

  interface = g_dbus_node_info_lookup_interface (documented, TIMER_INTERFACE);
  g_assert_nonnull (interface);
  documented_text = describe_interface (interface);

  g_test_message ("%s", exported_text);
  g_assert_cmpstr (exported_text, ==, documented_text);
}

static void
test_methods (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  g_variant_unref (call_ok (f, TIMER_PATH, TIMER_INTERFACE, "Start", g_variant_new ("(u)", 60)));
  g_assert_cmpint (nocte_timer_model_timer_get_state (f->timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING);
  g_assert_cmpuint (nocte_timer_model_timer_get_duration (f->timer), ==, 60);

  g_variant_unref (call_ok (f, TIMER_PATH, TIMER_INTERFACE, "Pause", NULL));
  g_assert_cmpint (nocte_timer_model_timer_get_state (f->timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED);

  g_variant_unref (call_ok (f, TIMER_PATH, TIMER_INTERFACE, "Resume", NULL));
  g_assert_cmpint (nocte_timer_model_timer_get_state (f->timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING);

  g_variant_unref (call_ok (f, TIMER_PATH, TIMER_INTERFACE, "Reset", NULL));
  g_assert_cmpint (nocte_timer_model_timer_get_state (f->timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE);
}

static void
test_errors (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  g_autoptr (GDBusMessage) reply = NULL;
  g_autoptr (GVariant) properties = NULL;

  /* The message says why. */
  reply = call (f, TIMER_PATH, TIMER_INTERFACE, "Pause", NULL);
  g_assert_cmpstr (g_dbus_message_get_error_name (reply), ==, "org.nocte.Timer1.Error.WrongState");
  g_assert_cmpstr (g_dbus_message_get_arg0 (reply), ==, "Cannot pause a timer that is idle");

  assert_call_error (f, "Resume", NULL, "org.nocte.Timer1.Error.WrongState");
  assert_call_error (f, "Start", g_variant_new ("(u)", 0), "org.nocte.Timer1.Error.InvalidDuration");
  assert_call_error (f, "Start", g_variant_new ("(u)", 360000), "org.nocte.Timer1.Error.InvalidDuration");
  assert_call_error (f, "Start", g_variant_new ("(s)", "60"), "org.freedesktop.DBus.Error.InvalidArgs");
  assert_call_error (f, "Stop", NULL, "org.freedesktop.DBus.Error.UnknownMethod");

  /* The properties are read-only. */
  g_clear_object (&reply);
  reply = call (f, TIMER_PATH, PROPERTIES_INTERFACE, "Set", g_variant_new ("(ssv)", TIMER_INTERFACE, "State", g_variant_new_string ("running")));
  g_assert_cmpstr (g_dbus_message_get_error_name (reply), ==, "org.freedesktop.DBus.Error.InvalidArgs");

  /* The errors changed nothing. */
  properties = get_all (f);
  g_assert_cmpstr (lookup_string (properties, "State"), ==, "idle");
  g_assert_cmpuint (lookup_uint (properties, "Duration"), ==, 300);
  g_assert_cmpint (nocte_timer_model_timer_get_state (f->timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE);

  g_variant_unref (call_ok (f, TIMER_PATH, TIMER_INTERFACE, "Start", g_variant_new ("(u)", 60)));
  assert_call_error (f, "Start", g_variant_new ("(u)", 60), "org.nocte.Timer1.Error.WrongState");
  g_variant_unref (call_ok (f, TIMER_PATH, TIMER_INTERFACE, "Pause", NULL));
  assert_call_error (f, "Pause", NULL, "org.nocte.Timer1.Error.WrongState");
}

/* Changes made on the model, as the window makes them, reach the bus. */
static void
test_properties (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  g_autoptr (GVariant) changed = NULL;
  g_autoptr (GVariant) properties = NULL;
  gint64 before = g_get_real_time ();

  g_assert_true (nocte_timer_model_timer_start (f->timer, 10, NULL));
  wait_for_signals (f, 1);
  changed = signal_changed (f, 0);
  g_assert_cmpstr (lookup_string (changed, "State"), ==, "running");

  properties = get_all (f);
  g_assert_cmpstr (lookup_string (properties, "State"), ==, "running");
  g_assert_cmpuint (lookup_uint (properties, "Duration"), ==, 10);
  g_assert_cmpuint (lookup_uint (properties, "Remaining"), ==, 10);
  assert_close (lookup_uint64 (properties, "Deadline"), before + 10 * G_TIME_SPAN_SECOND, MARGIN_USEC);

  g_assert_true (nocte_timer_model_timer_pause (f->timer, NULL));
  wait_for_signals (f, 2);
  g_clear_pointer (&properties, g_variant_unref);
  properties = get_all (f);
  g_assert_cmpstr (lookup_string (properties, "State"), ==, "paused");
  g_assert_cmpuint (lookup_uint64 (properties, "Deadline"), ==, 0);
  g_assert_cmpuint (lookup_uint (properties, "Remaining"), ==, 10);

  before = g_get_real_time ();
  g_assert_true (nocte_timer_model_timer_resume (f->timer, NULL));
  wait_for_signals (f, 3);
  g_clear_pointer (&properties, g_variant_unref);
  properties = get_all (f);
  g_assert_cmpstr (lookup_string (properties, "State"), ==, "running");
  assert_close (lookup_uint64 (properties, "Deadline"), before + 10 * G_TIME_SPAN_SECOND, MARGIN_USEC);

  nocte_timer_model_timer_reset (f->timer);
  wait_for_signals (f, 4);
  g_clear_pointer (&properties, g_variant_unref);
  properties = get_all (f);
  g_assert_cmpstr (lookup_string (properties, "State"), ==, "idle");
  g_assert_cmpuint (lookup_uint64 (properties, "Deadline"), ==, 0);
  g_assert_cmpuint (lookup_uint (properties, "Remaining"), ==, 10);
}

static void
test_finished (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  g_autoptr (GVariant) started = NULL;
  g_autoptr (GVariant) finished = NULL;

  g_variant_unref (call_ok (f, TIMER_PATH, TIMER_INTERFACE, "Start", g_variant_new ("(u)", 3)));
  run_until (have_finished, f, 6000);
  spin (300);

  /* Three seconds with nothing in between: neither Remaining nor Deadline
   * is published every second. State "finished" comes before Finished. */
  g_assert_cmpuint (f->signals->len, ==, 3);

  started = signal_changed (f, 0);
  g_assert_cmpstr (lookup_string (started, "State"), ==, "running");

  finished = signal_changed (f, 1);
  g_assert_cmpstr (lookup_string (finished, "State"), ==, "finished");
  g_assert_cmpuint (lookup_uint (finished, "Remaining"), ==, 0);
  g_assert_cmpuint (lookup_uint64 (finished, "Deadline"), ==, 0);

  g_assert_cmpstr (signal_member (f, 2), ==, "Finished");
}

static void
test_lifecycle (Fixture *f, gconstpointer data G_GNUC_UNUSED)
{
  NocteTimerDBusService *service = g_steal_pointer (&f->service);
  gpointer old_service = service;
  g_autoptr (GDBusMessage) reply = NULL;
  const char *error_name;
  guint signals;

  g_assert_true (nocte_timer_model_timer_start (f->timer, 60, NULL));
  wait_for_signals (f, 1);
  signals = f->signals->len;

  g_assert_finalize_object (service);

  /* Nothing of the service is left on the timer. */
  g_assert_cmpuint (g_signal_handler_find (f->timer, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, old_service), ==, 0);
  g_assert_cmpuint (g_signal_handler_find (f->timer, G_SIGNAL_MATCH_ID, g_signal_lookup ("notify", G_TYPE_OBJECT), 0, NULL, NULL, NULL), ==, 0);
  g_assert_cmpuint (g_signal_handler_find (f->timer, G_SIGNAL_MATCH_ID, g_signal_lookup ("finished", NOCTE_TIMER_TYPE_MODEL_TIMER), 0, NULL, NULL, NULL), ==, 0);

  /* The objects have left the bus. */
  reply = call (f, TIMER_PATH, PROPERTIES_INTERFACE, "GetAll", g_variant_new ("(s)", TIMER_INTERFACE));
  error_name = g_dbus_message_get_error_name (reply);
  g_assert_true (g_strcmp0 (error_name, "org.freedesktop.DBus.Error.UnknownMethod") == 0 || g_strcmp0 (error_name, "org.freedesktop.DBus.Error.UnknownObject") == 0);

  g_clear_object (&reply);
  reply = call (f, MANAGER_PATH, "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL);
  error_name = g_dbus_message_get_error_name (reply);
  g_assert_true (g_strcmp0 (error_name, "org.freedesktop.DBus.Error.UnknownMethod") == 0 || g_strcmp0 (error_name, "org.freedesktop.DBus.Error.UnknownObject") == 0);

  /* The timer goes on alone, and nothing more is sent. */
  g_assert_true (nocte_timer_model_timer_pause (f->timer, NULL));
  g_assert_true (nocte_timer_model_timer_resume (f->timer, NULL));
  nocte_timer_model_timer_reset (f->timer);
  spin (300);
  g_assert_cmpuint (f->signals->len, ==, signals);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add ("/dbus-service/export", Fixture, NULL, fixture_setup, test_export, fixture_teardown);
  g_test_add ("/dbus-service/introspection", Fixture, NULL, fixture_setup, test_introspection, fixture_teardown);
  g_test_add ("/dbus-service/methods", Fixture, NULL, fixture_setup, test_methods, fixture_teardown);
  g_test_add ("/dbus-service/errors", Fixture, NULL, fixture_setup, test_errors, fixture_teardown);
  g_test_add ("/dbus-service/properties", Fixture, NULL, fixture_setup, test_properties, fixture_teardown);
  g_test_add ("/dbus-service/finished", Fixture, NULL, fixture_setup, test_finished, fixture_teardown);
  g_test_add ("/dbus-service/lifecycle", Fixture, NULL, fixture_setup, test_lifecycle, fixture_teardown);

  return g_test_run ();
}
