// SPDX-License-Identifier: GPL-3.0-or-later

#include "config.h"

#include <errno.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#include "nocte-timer-model-timer.h"

#define DEFAULT_DURATION 300

struct _NocteTimerModelTimer
{
  GObject parent_instance;

  guint duration;
  NocteTimerModelTimerState state;

  /* While running, the end time on CLOCK_BOOTTIME, in microseconds: this
   * clock keeps counting during suspend. */
  gint64 deadline;

  /* Microseconds left: exact when not running, the last snapshot otherwise.
   * remaining is derived from it and notified on change. */
  gint64 left;
  guint remaining;

  /* The expiry: a timerfd on CLOCK_BOOTTIME, armed only while running. */
  int timer_fd;
  guint timer_fd_source_id;

  /* Display only: fires when the displayed second changes. */
  guint tick_source_id;
};

G_DEFINE_FINAL_TYPE (NocteTimerModelTimer, nocte_timer_model_timer, G_TYPE_OBJECT)

G_DEFINE_QUARK (nocte-timer-model-timer-error-quark, nocte_timer_model_timer_error)

G_DEFINE_ENUM_TYPE (NocteTimerModelTimerState, nocte_timer_model_timer_state, G_DEFINE_ENUM_VALUE (NOCTE_TIMER_MODEL_TIMER_STATE_IDLE, "idle"), G_DEFINE_ENUM_VALUE (NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, "running"), G_DEFINE_ENUM_VALUE (NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED, "paused"), G_DEFINE_ENUM_VALUE (NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED, "finished"))

enum
{
  PROP_0,
  PROP_DURATION,
  PROP_REMAINING,
  PROP_STATE,
  N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
  FINISHED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

static void nocte_timer_model_timer_update (NocteTimerModelTimer *self);

static gint64
nocte_timer_model_timer_now (void)
{
  struct timespec ts;

  clock_gettime (CLOCK_BOOTTIME, &ts);

  return (gint64) ts.tv_sec * G_USEC_PER_SEC + ts.tv_nsec / 1000;
}

static gint64
nocte_timer_model_timer_total (NocteTimerModelTimer *self)
{
  return (gint64) self->duration * G_USEC_PER_SEC;
}

static void
nocte_timer_model_timer_set_state (NocteTimerModelTimer *self, NocteTimerModelTimerState state)
{
  if (self->state == state)
    return;

  self->state = state;
  g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_STATE]);
}

static void
nocte_timer_model_timer_set_left (NocteTimerModelTimer *self, gint64 left)
{
  guint remaining;

  self->left = CLAMP (left, 0, nocte_timer_model_timer_total (self));

  /* Round up: a 5-minute timer shows 05:00 when it starts and 00:00 only
   * when it has finished. */
  remaining = (guint) ((self->left + G_USEC_PER_SEC - 1) / G_USEC_PER_SEC);

  if (self->remaining != remaining)
    {
      self->remaining = remaining;
      g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_REMAINING]);
    }
}

static void
nocte_timer_model_timer_sync_timer_fd (NocteTimerModelTimer *self)
{
  struct itimerspec spec = { 0 };

  if (self->timer_fd < 0)
    return;

  /* A zero it_value disarms the timer. */
  if (self->state == NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING)
    {
      spec.it_value.tv_sec = self->deadline / G_USEC_PER_SEC;
      spec.it_value.tv_nsec = (self->deadline % G_USEC_PER_SEC) * 1000;
    }

  if (timerfd_settime (self->timer_fd, TFD_TIMER_ABSTIME, &spec, NULL) < 0)
    g_warning ("Could not set the timer: %s", g_strerror (errno));
}

static void
nocte_timer_model_timer_tick (gpointer user_data)
{
  NocteTimerModelTimer *self = NOCTE_TIMER_MODEL_TIMER (user_data);

  self->tick_source_id = 0;
  nocte_timer_model_timer_update (self);
}

static void
nocte_timer_model_timer_schedule_tick (NocteTimerModelTimer *self)
{
  gint64 until_next;

  g_clear_handle_id (&self->tick_source_id, g_source_remove);

  if (self->state != NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING)
    return;

  /* Wake up when the displayed second changes, not every second from an
   * arbitrary phase, so the display never skips or lags. */
  until_next = self->left - (gint64) (self->remaining - 1) * G_USEC_PER_SEC;
  self->tick_source_id = g_timeout_add_once ((guint) ((until_next + 999) / 1000), nocte_timer_model_timer_tick, self);
}

static void
nocte_timer_model_timer_transition (NocteTimerModelTimer *self, NocteTimerModelTimerState state, gint64 left)
{
  g_object_freeze_notify (G_OBJECT (self));
  nocte_timer_model_timer_set_state (self, state);
  nocte_timer_model_timer_set_left (self, left);
  g_object_thaw_notify (G_OBJECT (self));

  nocte_timer_model_timer_sync_timer_fd (self);
  nocte_timer_model_timer_schedule_tick (self);
}

static void
nocte_timer_model_timer_finish (NocteTimerModelTimer *self)
{
  nocte_timer_model_timer_transition (self, NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED, 0);
  g_signal_emit (self, signals[FINISHED], 0);
}

static void
nocte_timer_model_timer_update (NocteTimerModelTimer *self)
{
  gint64 left;

  if (self->state != NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING)
    return;

  left = self->deadline - nocte_timer_model_timer_now ();

  if (left <= 0)
    {
      nocte_timer_model_timer_finish (self);
      return;
    }

  nocte_timer_model_timer_set_left (self, left);
  nocte_timer_model_timer_schedule_tick (self);
}

static gboolean
nocte_timer_model_timer_on_timer_fd (int fd, GIOCondition condition G_GNUC_UNUSED, gpointer user_data)
{
  NocteTimerModelTimer *self = NOCTE_TIMER_MODEL_TIMER (user_data);
  guint64 expirations;

  /* Reading clears the readiness. EAGAIN means the timer was re-armed
   * after it fired, which resets it. */
  if (read (fd, &expirations, sizeof expirations) < 0 && errno != EAGAIN)
    g_warning ("Could not read the timer: %s", g_strerror (errno));

  nocte_timer_model_timer_update (self);

  return G_SOURCE_CONTINUE;
}

static void
nocte_timer_model_timer_dispose (GObject *object)
{
  NocteTimerModelTimer *self = NOCTE_TIMER_MODEL_TIMER (object);

  /* Both sources point to self without holding a reference: remove them
   * first. dispose can run more than once, so everything here is cleared. */
  g_clear_handle_id (&self->tick_source_id, g_source_remove);
  g_clear_handle_id (&self->timer_fd_source_id, g_source_remove);

  G_OBJECT_CLASS (nocte_timer_model_timer_parent_class)->dispose (object);
}

static void
nocte_timer_model_timer_finalize (GObject *object)
{
  NocteTimerModelTimer *self = NOCTE_TIMER_MODEL_TIMER (object);

  g_clear_fd (&self->timer_fd, NULL);

  G_OBJECT_CLASS (nocte_timer_model_timer_parent_class)->finalize (object);
}

static void
nocte_timer_model_timer_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
  NocteTimerModelTimer *self = NOCTE_TIMER_MODEL_TIMER (object);

  switch (prop_id)
    {
    case PROP_DURATION:
      g_value_set_uint (value, self->duration);
      break;

    case PROP_REMAINING:
      g_value_set_uint (value, self->remaining);
      break;

    case PROP_STATE:
      g_value_set_enum (value, self->state);
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
nocte_timer_model_timer_set_property (GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
  NocteTimerModelTimer *self = NOCTE_TIMER_MODEL_TIMER (object);

  switch (prop_id)
    {
    case PROP_DURATION:
      nocte_timer_model_timer_set_duration (self, g_value_get_uint (value));
      break;

    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
nocte_timer_model_timer_class_init (NocteTimerModelTimerClass *class)
{
  GObjectClass *object_class = G_OBJECT_CLASS (class);

  object_class->dispose = nocte_timer_model_timer_dispose;
  object_class->finalize = nocte_timer_model_timer_finalize;
  object_class->get_property = nocte_timer_model_timer_get_property;
  object_class->set_property = nocte_timer_model_timer_set_property;

  /**
   * NocteTimerModelTimer:duration:
   *
   * The length of the timer, in seconds, up to 99:59:59. It can change only
   * while the timer is idle or finished.
   */
  properties[PROP_DURATION] = g_param_spec_uint ("duration", NULL, NULL, 1, NOCTE_TIMER_MODEL_TIMER_MAX_DURATION, DEFAULT_DURATION, G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

  /**
   * NocteTimerModelTimer:remaining:
   *
   * The seconds left, rounded up.
   */
  properties[PROP_REMAINING] = g_param_spec_uint ("remaining", NULL, NULL, 0, NOCTE_TIMER_MODEL_TIMER_MAX_DURATION, DEFAULT_DURATION, G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

  /**
   * NocteTimerModelTimer:state:
   *
   * Whether the timer is idle, running, paused or finished.
   */
  properties[PROP_STATE] = g_param_spec_enum ("state", NULL, NULL, NOCTE_TIMER_TYPE_MODEL_TIMER_STATE, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE, G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

  g_object_class_install_properties (object_class, N_PROPS, properties);

  /**
   * NocteTimerModelTimer::finished:
   *
   * Emitted once when a running timer reaches its deadline.
   */
  signals[FINISHED] = g_signal_new ("finished", G_TYPE_FROM_CLASS (class), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
nocte_timer_model_timer_init (NocteTimerModelTimer *self)
{
  self->duration = DEFAULT_DURATION;
  self->state = NOCTE_TIMER_MODEL_TIMER_STATE_IDLE;
  self->left = nocte_timer_model_timer_total (self);
  self->remaining = DEFAULT_DURATION;

  self->timer_fd = timerfd_create (CLOCK_BOOTTIME, TFD_CLOEXEC | TFD_NONBLOCK);

  if (self->timer_fd < 0)
    g_warning ("Could not create the timer, the display tick will detect the expiry: %s", g_strerror (errno));
  else
    self->timer_fd_source_id = g_unix_fd_add (self->timer_fd, G_IO_IN, nocte_timer_model_timer_on_timer_fd, self);
}

NocteTimerModelTimer *
nocte_timer_model_timer_new (void)
{
  return g_object_new (NOCTE_TIMER_TYPE_MODEL_TIMER, NULL);
}

guint
nocte_timer_model_timer_get_duration (NocteTimerModelTimer *self)
{
  g_return_val_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self), 0);

  return self->duration;
}

void
nocte_timer_model_timer_set_duration (NocteTimerModelTimer *self, guint duration)
{
  g_return_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self));
  g_return_if_fail (self->state == NOCTE_TIMER_MODEL_TIMER_STATE_IDLE || self->state == NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED);
  g_return_if_fail (duration >= 1 && duration <= NOCTE_TIMER_MODEL_TIMER_MAX_DURATION);

  if (self->duration == duration)
    return;

  g_object_freeze_notify (G_OBJECT (self));

  self->duration = duration;
  g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DURATION]);

  /* An idle timer has its whole duration left, a finished one nothing. */
  nocte_timer_model_timer_set_left (self, self->state == NOCTE_TIMER_MODEL_TIMER_STATE_IDLE ? nocte_timer_model_timer_total (self) : 0);

  g_object_thaw_notify (G_OBJECT (self));
}

guint
nocte_timer_model_timer_get_remaining (NocteTimerModelTimer *self)
{
  g_return_val_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self), 0);

  return self->remaining;
}

NocteTimerModelTimerState
nocte_timer_model_timer_get_state (NocteTimerModelTimer *self)
{
  g_return_val_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self), NOCTE_TIMER_MODEL_TIMER_STATE_IDLE);

  return self->state;
}

/**
 * nocte_timer_model_timer_get_deadline_realtime:
 *
 * Returns: while the timer runs, its end time on the wall clock, in
 *   microseconds since the Unix epoch, as g_get_real_time() counts; 0
 *   otherwise.
 */
gint64
nocte_timer_model_timer_get_deadline_realtime (NocteTimerModelTimer *self)
{
  g_return_val_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self), 0);

  if (self->state != NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING)
    return 0;

  return g_get_real_time () + (self->deadline - nocte_timer_model_timer_now ());
}

/* Commands can come from outside the application (D-Bus), so a command in
 * the wrong state is an error to report, not a programming error. */
static gboolean
nocte_timer_model_timer_check_state (NocteTimerModelTimer *self, gboolean allowed, const char *command, GError **error)
{
  GEnumClass *enum_class;

  if (allowed)
    return TRUE;

  enum_class = g_type_class_ref (NOCTE_TIMER_TYPE_MODEL_TIMER_STATE);
  g_set_error (error, NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_WRONG_STATE, "Cannot %s a timer that is %s", command, g_enum_get_value (enum_class, self->state)->value_nick);
  g_type_class_unref (enum_class);

  return FALSE;
}

/**
 * nocte_timer_model_timer_start:
 * @duration: the length of the timer, in seconds, from 1 to 359999
 *
 * Sets the duration and starts an idle or finished timer.
 */
gboolean
nocte_timer_model_timer_start (NocteTimerModelTimer *self, guint duration, GError **error)
{
  gint64 total;

  g_return_val_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self), FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  if (!nocte_timer_model_timer_check_state (self, self->state == NOCTE_TIMER_MODEL_TIMER_STATE_IDLE || self->state == NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED, "start", error))
    return FALSE;

  if (duration < 1 || duration > NOCTE_TIMER_MODEL_TIMER_MAX_DURATION)
    {
      g_set_error (error, NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_INVALID_DURATION, "The duration must be from 1 to %u seconds, not %u", NOCTE_TIMER_MODEL_TIMER_MAX_DURATION, duration);
      return FALSE;
    }

  g_object_freeze_notify (G_OBJECT (self));

  nocte_timer_model_timer_set_duration (self, duration);
  total = nocte_timer_model_timer_total (self);
  self->deadline = nocte_timer_model_timer_now () + total;
  nocte_timer_model_timer_transition (self, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, total);

  g_object_thaw_notify (G_OBJECT (self));

  return TRUE;
}

gboolean
nocte_timer_model_timer_pause (NocteTimerModelTimer *self, GError **error)
{
  gint64 left;

  g_return_val_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self), FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  if (!nocte_timer_model_timer_check_state (self, self->state == NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, "pause", error))
    return FALSE;

  left = self->deadline - nocte_timer_model_timer_now ();

  /* The deadline has passed but the timerfd has not been read yet. */
  if (left <= 0)
    {
      nocte_timer_model_timer_finish (self);
      return nocte_timer_model_timer_check_state (self, FALSE, "pause", error);
    }

  nocte_timer_model_timer_transition (self, NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED, left);

  return TRUE;
}

gboolean
nocte_timer_model_timer_resume (NocteTimerModelTimer *self, GError **error)
{
  g_return_val_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self), FALSE);
  g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

  if (!nocte_timer_model_timer_check_state (self, self->state == NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED, "resume", error))
    return FALSE;

  self->deadline = nocte_timer_model_timer_now () + self->left;
  nocte_timer_model_timer_transition (self, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, self->left);

  return TRUE;
}

/**
 * nocte_timer_model_timer_reset:
 *
 * Stops the timer and makes it idle, whatever its state: it cannot fail.
 */
void
nocte_timer_model_timer_reset (NocteTimerModelTimer *self)
{
  g_return_if_fail (NOCTE_TIMER_IS_MODEL_TIMER (self));

  nocte_timer_model_timer_transition (self, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE, nocte_timer_model_timer_total (self));
}
