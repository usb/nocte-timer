// SPDX-License-Identifier: GPL-3.0-or-later

#include "config.h"

#include "nocte-timer-window.h"

struct _NocteTimerWindow
{
  AdwApplicationWindow parent_instance;

  GSettings *settings;

  /* A view of the application's timer: the window never stores state of
   * its own, so it can be destroyed and rebuilt at any time. */
  NocteTimerModelTimer *timer;

  GtkSpinButton *hours_spin;
  GtkSpinButton *minutes_spin;
  GtkSpinButton *seconds_spin;
  GtkWidget *start_button;
};

G_DEFINE_FINAL_TYPE (NocteTimerWindow, nocte_timer_window, ADW_TYPE_APPLICATION_WINDOW)

enum
{
  PROP_0,
  PROP_TIMER,
  N_PROPS
};

static GParamSpec *properties[N_PROPS];

static guint
nocte_timer_window_get_setup_duration (NocteTimerWindow *self)
{
  guint hours;
  guint minutes;
  guint seconds;

  /* Commit text typed but not yet confirmed, e.g. when Enter starts the
   * timer from a spin button. */
  gtk_spin_button_update (self->hours_spin);
  gtk_spin_button_update (self->minutes_spin);
  gtk_spin_button_update (self->seconds_spin);

  hours = (guint) gtk_spin_button_get_value_as_int (self->hours_spin);
  minutes = (guint) gtk_spin_button_get_value_as_int (self->minutes_spin);
  seconds = (guint) gtk_spin_button_get_value_as_int (self->seconds_spin);

  return hours * 3600 + minutes * 60 + seconds;
}

static char *
nocte_timer_window_page_for_state (gpointer this G_GNUC_UNUSED, NocteTimerModelTimerState state)
{
  return g_strdup (state == NOCTE_TIMER_MODEL_TIMER_STATE_IDLE ? "setup" : "countdown");
}

static gboolean
nocte_timer_window_state_equals (gpointer this G_GNUC_UNUSED, NocteTimerModelTimerState state, NocteTimerModelTimerState expected)
{
  return state == expected;
}

static char *
nocte_timer_window_format_remaining (gpointer this G_GNUC_UNUSED, guint seconds)
{
  if (seconds >= 3600)
    return g_strdup_printf ("%u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);

  return g_strdup_printf ("%02u:%02u", seconds / 60, seconds % 60);
}

/* The spin buttons follow the timer's duration, which the application
 * restores from the last timer started. */
static double
nocte_timer_window_hours_of (gpointer this G_GNUC_UNUSED, guint duration)
{
  return duration / 3600;
}

static double
nocte_timer_window_minutes_of (gpointer this G_GNUC_UNUSED, guint duration)
{
  return duration / 60 % 60;
}

static double
nocte_timer_window_seconds_of (gpointer this G_GNUC_UNUSED, guint duration)
{
  return duration % 60;
}

static gboolean
nocte_timer_window_has_duration (gpointer this G_GNUC_UNUSED, double hours, double minutes, double seconds)
{
  return hours + minutes + seconds > 0;
}

static gboolean
nocte_timer_window_on_spin_output (GtkSpinButton *spin, gpointer user_data G_GNUC_UNUSED)
{
  g_autofree char *text = g_strdup_printf ("%02d", gtk_spin_button_get_value_as_int (spin));

  gtk_editable_set_text (GTK_EDITABLE (spin), text);

  return TRUE;
}

static void
nocte_timer_window_on_start_clicked (GtkWidget *widget G_GNUC_UNUSED, NocteTimerWindow *self)
{
  gtk_widget_activate_action (GTK_WIDGET (self), "app.start", "u", nocte_timer_window_get_setup_duration (self));
}

static void
nocte_timer_window_on_page_changed (GtkStack *stack, GParamSpec *pspec G_GNUC_UNUSED, NocteTimerWindow *self)
{
  /* Back on the setup page, after a reset for instance, the focused button
   * has just been hidden: Start takes the focus. */
  if (self->start_button != NULL && g_strcmp0 (gtk_stack_get_visible_child_name (stack), "setup") == 0)
    gtk_widget_grab_focus (self->start_button);
}

static void
nocte_timer_window_on_restart_clicked (GtkButton *button G_GNUC_UNUSED, NocteTimerWindow *self)
{
  gtk_widget_activate_action (GTK_WIDGET (self), "app.start", "u", nocte_timer_model_timer_get_duration (self->timer));
}

static void
nocte_timer_window_dispose (GObject *object)
{
  NocteTimerWindow *self = NOCTE_TIMER_WINDOW (object);

  /* Disposing the template first drops the bindings that watch the timer,
   * then the reference to the timer can go. */
  gtk_widget_dispose_template (GTK_WIDGET (self), NOCTE_TIMER_TYPE_WINDOW);
  g_clear_object (&self->timer);
  g_clear_object (&self->settings);

  G_OBJECT_CLASS (nocte_timer_window_parent_class)->dispose (object);
}

static void
nocte_timer_window_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
  NocteTimerWindow *self = NOCTE_TIMER_WINDOW (object);

  switch (prop_id)
    {
    case PROP_TIMER:
      g_value_set_object (value, self->timer);
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
nocte_timer_window_set_property (GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
  NocteTimerWindow *self = NOCTE_TIMER_WINDOW (object);

  switch (prop_id)
    {
    case PROP_TIMER:
      self->timer = g_value_dup_object (value);
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
nocte_timer_window_class_init (NocteTimerWindowClass *class)
{
  GObjectClass *object_class = G_OBJECT_CLASS (class);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (class);

  object_class->dispose = nocte_timer_window_dispose;
  object_class->get_property = nocte_timer_window_get_property;
  object_class->set_property = nocte_timer_window_set_property;

  /**
   * NocteTimerWindow:timer:
   *
   * The timer the window shows and controls.
   */
  properties[PROP_TIMER] = g_param_spec_object ("timer", NULL, NULL, NOCTE_TIMER_TYPE_MODEL_TIMER, G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_PROPS, properties);

  /* The template names these types: register them before it is parsed. */
  g_type_ensure (NOCTE_TIMER_TYPE_MODEL_TIMER);
  g_type_ensure (NOCTE_TIMER_TYPE_MODEL_TIMER_STATE);

  gtk_widget_class_set_template_from_resource (widget_class, "/org/nocte/Timer/nocte-timer-window.ui");
  gtk_widget_class_bind_template_child (widget_class, NocteTimerWindow, hours_spin);
  gtk_widget_class_bind_template_child (widget_class, NocteTimerWindow, minutes_spin);
  gtk_widget_class_bind_template_child (widget_class, NocteTimerWindow, seconds_spin);
  gtk_widget_class_bind_template_child (widget_class, NocteTimerWindow, start_button);
  gtk_widget_class_bind_template_callback_full (widget_class, "page_for_state", G_CALLBACK (nocte_timer_window_page_for_state));
  gtk_widget_class_bind_template_callback_full (widget_class, "state_equals", G_CALLBACK (nocte_timer_window_state_equals));
  gtk_widget_class_bind_template_callback_full (widget_class, "format_remaining", G_CALLBACK (nocte_timer_window_format_remaining));
  gtk_widget_class_bind_template_callback_full (widget_class, "hours_of", G_CALLBACK (nocte_timer_window_hours_of));
  gtk_widget_class_bind_template_callback_full (widget_class, "minutes_of", G_CALLBACK (nocte_timer_window_minutes_of));
  gtk_widget_class_bind_template_callback_full (widget_class, "seconds_of", G_CALLBACK (nocte_timer_window_seconds_of));
  gtk_widget_class_bind_template_callback_full (widget_class, "has_duration", G_CALLBACK (nocte_timer_window_has_duration));
  gtk_widget_class_bind_template_callback_full (widget_class, "on_spin_output", G_CALLBACK (nocte_timer_window_on_spin_output));
  gtk_widget_class_bind_template_callback_full (widget_class, "on_start_clicked", G_CALLBACK (nocte_timer_window_on_start_clicked));
  gtk_widget_class_bind_template_callback_full (widget_class, "on_page_changed", G_CALLBACK (nocte_timer_window_on_page_changed));
  gtk_widget_class_bind_template_callback_full (widget_class, "on_restart_clicked", G_CALLBACK (nocte_timer_window_on_restart_clicked));
}

static void
nocte_timer_window_init (NocteTimerWindow *self)
{
  gtk_widget_init_template (GTK_WIDGET (self));

  self->settings = g_settings_new (APPLICATION_ID);
  g_settings_bind (self->settings, "window-width", self, "default-width", G_SETTINGS_BIND_DEFAULT);
  g_settings_bind (self->settings, "window-height", self, "default-height", G_SETTINGS_BIND_DEFAULT);
  g_settings_bind (self->settings, "window-maximized", self, "maximized", G_SETTINGS_BIND_DEFAULT);
}

NocteTimerWindow *
nocte_timer_window_new (NocteTimerApplication *app)
{
  NocteTimerWindow *self = g_object_new (NOCTE_TIMER_TYPE_WINDOW, "application", app, "timer", nocte_timer_application_get_timer (app), NULL);

  /* Only now have the bindings set the duration, so Start is sensitive and
   * can take the focus: Enter starts the last duration. While a timer runs
   * Start is hidden and the focus goes elsewhere. The setup page is the
   * stack's first page, so showing it at construction is not a change and
   * on_page_changed does not run. */
  gtk_widget_grab_focus (self->start_button);

  return self;
}
