// SPDX-License-Identifier: GPL-3.0-or-later

#include <dirent.h>

#include "nocte-timer-model-timer.h"
#include "test-utils.h"

static gboolean
is_finished (gpointer data)
{
  return nocte_timer_model_timer_get_state (data) == NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED;
}

static const char *
state_nick (NocteTimerModelTimerState state)
{
  GEnumClass *enum_class = g_type_class_ref (NOCTE_TIMER_TYPE_MODEL_TIMER_STATE);
  const char *nick = g_enum_get_value (enum_class, state)->value_nick;

  /* The class of a static type stays: its strings too. */
  g_type_class_unref (enum_class);

  return nick;
}

static guint
count_fds (void)
{
  DIR *dir = opendir ("/proc/self/fd");
  guint count = 0;

  g_assert_nonnull (dir);

  while (readdir (dir) != NULL)
    count++;

  closedir (dir);

  return count;
}

/* Records what a timer notifies and emits. */
typedef struct
{
  guint duration;
  guint remaining;
  guint state;
  guint finished;

  /* The state of the timer when duration was last notified. */
  NocteTimerModelTimerState state_at_duration;

  /* "state:<nick> " and "finished ", in order. */
  GString *log;

  /* Each remaining value notified, and when, on the monotonic clock. */
  GArray *values;
  GArray *times;
} Recorder;

static void
recorder_on_notify (NocteTimerModelTimer *timer, GParamSpec *pspec, Recorder *recorder)
{
  const char *name = g_param_spec_get_name (pspec);

  if (g_str_equal (name, "duration"))
    {
      recorder->duration++;
      recorder->state_at_duration = nocte_timer_model_timer_get_state (timer);
    }
  else if (g_str_equal (name, "remaining"))
    {
      guint remaining = nocte_timer_model_timer_get_remaining (timer);
      gint64 now = g_get_monotonic_time ();

      recorder->remaining++;
      g_array_append_val (recorder->values, remaining);
      g_array_append_val (recorder->times, now);
    }
  else if (g_str_equal (name, "state"))
    {
      recorder->state++;
      g_string_append_printf (recorder->log, "state:%s ", state_nick (nocte_timer_model_timer_get_state (timer)));
    }
}

static void
recorder_on_finished (NocteTimerModelTimer *timer G_GNUC_UNUSED, Recorder *recorder)
{
  recorder->finished++;
  g_string_append (recorder->log, "finished ");
}

static void
recorder_init (Recorder *recorder, NocteTimerModelTimer *timer)
{
  *recorder = (Recorder) { 0 };
  recorder->log = g_string_new (NULL);
  recorder->values = g_array_new (FALSE, FALSE, sizeof (guint));
  recorder->times = g_array_new (FALSE, FALSE, sizeof (gint64));

  g_signal_connect (timer, "notify", G_CALLBACK (recorder_on_notify), recorder);
  g_signal_connect (timer, "finished", G_CALLBACK (recorder_on_finished), recorder);
}

static void
recorder_reset (Recorder *recorder)
{
  recorder->duration = 0;
  recorder->remaining = 0;
  recorder->state = 0;
  recorder->finished = 0;
  g_string_truncate (recorder->log, 0);
  g_array_set_size (recorder->values, 0);
  g_array_set_size (recorder->times, 0);
}

/* Only once the timer is gone: its handlers point to the recorder. */
static void
recorder_clear (Recorder *recorder)
{
  g_string_free (recorder->log, TRUE);
  g_array_unref (recorder->values);
  g_array_unref (recorder->times);
}

static gboolean
recorder_has_finished (gpointer data)
{
  return ((Recorder *) data)->finished > 0;
}

static void
test_initial (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();

  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE);
  g_assert_cmpuint (nocte_timer_model_timer_get_duration (timer), ==, 300);
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, 300);
  g_assert_cmpint (nocte_timer_model_timer_get_deadline_realtime (timer), ==, 0);

  g_assert_finalize_object (timer);
}

typedef enum
{
  COMMAND_START,
  COMMAND_PAUSE,
  COMMAND_RESUME,
  COMMAND_RESET,
} Command;

static const char * const command_names[] = { "start", "pause", "resume", "reset" };

static gboolean
run_command (NocteTimerModelTimer *timer, Command command, GError **error)
{
  switch (command)
    {
    case COMMAND_START:
      return nocte_timer_model_timer_start (timer, 60, error);

    case COMMAND_PAUSE:
      return nocte_timer_model_timer_pause (timer, error);

    case COMMAND_RESUME:
      return nocte_timer_model_timer_resume (timer, error);

    case COMMAND_RESET:
      nocte_timer_model_timer_reset (timer);
      return TRUE;
    }

  g_assert_not_reached ();
}

/* Every command in every state: the rules of the timer. */
static const struct
{
  NocteTimerModelTimerState from;
  Command command;
  gboolean allowed;
  NocteTimerModelTimerState to;
} transitions[] = {
  { NOCTE_TIMER_MODEL_TIMER_STATE_IDLE, COMMAND_START, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING },
  { NOCTE_TIMER_MODEL_TIMER_STATE_IDLE, COMMAND_PAUSE, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE },
  { NOCTE_TIMER_MODEL_TIMER_STATE_IDLE, COMMAND_RESUME, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE },
  { NOCTE_TIMER_MODEL_TIMER_STATE_IDLE, COMMAND_RESET, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE },
  { NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, COMMAND_START, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING },
  { NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, COMMAND_PAUSE, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED },
  { NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, COMMAND_RESUME, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING },
  { NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING, COMMAND_RESET, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE },
  { NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED, COMMAND_START, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED },
  { NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED, COMMAND_PAUSE, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED },
  { NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED, COMMAND_RESUME, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING },
  { NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED, COMMAND_RESET, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE },
  { NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED, COMMAND_START, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING },
  { NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED, COMMAND_PAUSE, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED },
  { NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED, COMMAND_RESUME, FALSE, NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED },
  { NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED, COMMAND_RESET, TRUE, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE },
};

static gboolean
all_in_start_state (gpointer data)
{
  GPtrArray *timers = data;

  for (guint i = 0; i < timers->len; i++)
    {
      if (nocte_timer_model_timer_get_state (timers->pdata[i]) != transitions[i].from)
        return FALSE;
    }

  return TRUE;
}

static void
test_transitions (void)
{
  g_autoptr (GPtrArray) timers = g_ptr_array_new ();

  /* A timer per transition. The finished ones all start together, so they
   * take a single second to get there. */
  for (guint i = 0; i < G_N_ELEMENTS (transitions); i++)
    {
      NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();

      switch (transitions[i].from)
        {
        case NOCTE_TIMER_MODEL_TIMER_STATE_IDLE:
          break;

        case NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING:
          g_assert_true (nocte_timer_model_timer_start (timer, 60, NULL));
          break;

        case NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED:
          g_assert_true (nocte_timer_model_timer_start (timer, 60, NULL));
          g_assert_true (nocte_timer_model_timer_pause (timer, NULL));
          break;

        case NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED:
          g_assert_true (nocte_timer_model_timer_start (timer, 1, NULL));
          break;
        }

      g_ptr_array_add (timers, timer);
    }

  run_until (all_in_start_state, timers, 3000);

  for (guint i = 0; i < G_N_ELEMENTS (transitions); i++)
    {
      NocteTimerModelTimer *timer = timers->pdata[i];
      g_autoptr (GError) error = NULL;
      gboolean done;

      g_test_message ("%s a timer that is %s", command_names[transitions[i].command], state_nick (transitions[i].from));
      done = run_command (timer, transitions[i].command, &error);

      if (transitions[i].allowed)
        {
          g_assert_no_error (error);
          g_assert_true (done);
        }
      else
        {
          g_autofree char *message = g_strdup_printf ("Cannot %s a timer that is %s", command_names[transitions[i].command], state_nick (transitions[i].from));

          g_assert_error (error, NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_WRONG_STATE);
          g_assert_cmpstr (error->message, ==, message);
          g_assert_false (done);
        }

      g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, transitions[i].to);
    }

  for (guint i = 0; i < timers->len; i++)
    g_assert_finalize_object (timers->pdata[i]);
}

static void
test_duration_limits (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();
  g_autoptr (GError) error = NULL;
  gint64 before;

  g_assert_false (nocte_timer_model_timer_start (timer, 0, &error));
  g_assert_error (error, NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_INVALID_DURATION);
  g_clear_error (&error);

  g_assert_false (nocte_timer_model_timer_start (timer, NOCTE_TIMER_MODEL_TIMER_MAX_DURATION + 1, &error));
  g_assert_error (error, NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_INVALID_DURATION);
  g_clear_error (&error);

  /* Refused durations change nothing. */
  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_IDLE);
  g_assert_cmpuint (nocte_timer_model_timer_get_duration (timer), ==, 300);

  g_assert_true (nocte_timer_model_timer_start (timer, 1, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (nocte_timer_model_timer_get_duration (timer), ==, 1);
  nocte_timer_model_timer_reset (timer);

  before = g_get_real_time ();
  g_assert_true (nocte_timer_model_timer_start (timer, NOCTE_TIMER_MODEL_TIMER_MAX_DURATION, &error));
  g_assert_no_error (error);
  g_assert_cmpuint (nocte_timer_model_timer_get_duration (timer), ==, NOCTE_TIMER_MODEL_TIMER_MAX_DURATION);
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, NOCTE_TIMER_MODEL_TIMER_MAX_DURATION);
  assert_close (nocte_timer_model_timer_get_deadline_realtime (timer), before + NOCTE_TIMER_MODEL_TIMER_MAX_DURATION * G_TIME_SPAN_SECOND, MARGIN_USEC);

  /* The state is checked first. */
  g_assert_false (nocte_timer_model_timer_start (timer, 0, &error));
  g_assert_error (error, NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_WRONG_STATE);

  g_assert_finalize_object (timer);
}

static void
test_notifications (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();
  Recorder recorder;

  recorder_init (&recorder, timer);

  /* Nothing changes, nothing is notified. */
  nocte_timer_model_timer_set_duration (timer, 300);
  nocte_timer_model_timer_reset (timer);
  g_assert_cmpuint (recorder.duration + recorder.remaining + recorder.state, ==, 0);

  nocte_timer_model_timer_set_duration (timer, 60);
  g_assert_cmpuint (recorder.duration, ==, 1);
  g_assert_cmpuint (recorder.remaining, ==, 1);
  g_assert_cmpuint (recorder.state, ==, 0);

  /* Same duration: only the state changes. */
  recorder_reset (&recorder);
  g_assert_true (nocte_timer_model_timer_start (timer, 60, NULL));
  g_assert_cmpuint (recorder.duration, ==, 0);
  g_assert_cmpuint (recorder.remaining, ==, 0);
  g_assert_cmpuint (recorder.state, ==, 1);

  g_assert_true (nocte_timer_model_timer_pause (timer, NULL));
  g_assert_cmpuint (recorder.state, ==, 2);
  g_assert_true (nocte_timer_model_timer_resume (timer, NULL));
  g_assert_cmpuint (recorder.state, ==, 3);
  nocte_timer_model_timer_reset (timer);
  g_assert_cmpuint (recorder.state, ==, 4);
  g_assert_cmpuint (recorder.duration, ==, 0);
  g_assert_cmpstr (recorder.log->str, ==, "state:running state:paused state:running state:idle ");

  /* A new duration: each property once, however many times it was set. */
  recorder_reset (&recorder);
  g_assert_true (nocte_timer_model_timer_start (timer, 90, NULL));
  g_assert_cmpuint (recorder.duration, ==, 1);
  g_assert_cmpuint (recorder.remaining, ==, 1);
  g_assert_cmpuint (recorder.state, ==, 1);

  /* Notified once the start is complete: a handler sees a consistent
   * timer. */
  g_assert_cmpint (recorder.state_at_duration, ==, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING);

  g_assert_finalize_object (timer);
  recorder_clear (&recorder);
}

static void
test_start (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();
  gint64 before = g_get_real_time ();

  g_assert_true (nocte_timer_model_timer_start (timer, 10, NULL));

  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING);
  g_assert_cmpuint (nocte_timer_model_timer_get_duration (timer), ==, 10);

  /* Rounded up: the whole duration, not a second less. */
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, 10);
  assert_close (nocte_timer_model_timer_get_deadline_realtime (timer), before + 10 * G_TIME_SPAN_SECOND, MARGIN_USEC);

  nocte_timer_model_timer_reset (timer);
  g_assert_cmpint (nocte_timer_model_timer_get_deadline_realtime (timer), ==, 0);
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, 10);

  g_assert_finalize_object (timer);
}

static void
test_pause_resume (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();
  gint64 deadline_before;
  gint64 paused_at;
  gint64 paused_for;

  g_assert_true (nocte_timer_model_timer_start (timer, 10, NULL));
  g_usleep (300 * G_TIME_SPAN_MILLISECOND);

  deadline_before = nocte_timer_model_timer_get_deadline_realtime (timer);
  paused_at = g_get_monotonic_time ();
  g_assert_true (nocte_timer_model_timer_pause (timer, NULL));

  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED);
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, 10);
  g_assert_cmpint (nocte_timer_model_timer_get_deadline_realtime (timer), ==, 0);

  /* A paused timer stands still, main loop or not. */
  spin (500);
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, 10);
  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED);

  g_assert_true (nocte_timer_model_timer_resume (timer, NULL));
  paused_for = g_get_monotonic_time () - paused_at;

  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING);
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, 10);

  /* The deadline moves by the time spent paused. */
  assert_close (nocte_timer_model_timer_get_deadline_realtime (timer) - deadline_before, paused_for, 50 * G_TIME_SPAN_MILLISECOND);

  g_assert_finalize_object (timer);
}

static void
test_finish (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();
  Recorder recorder;
  gint64 started;
  gint64 elapsed;

  recorder_init (&recorder, timer);

  started = g_get_monotonic_time ();
  g_assert_true (nocte_timer_model_timer_start (timer, 1, NULL));
  run_until (recorder_has_finished, &recorder, 3000);
  elapsed = g_get_monotonic_time () - started;

  g_assert_cmpint (elapsed, >=, G_TIME_SPAN_SECOND);
  g_assert_cmpint (elapsed, <, G_TIME_SPAN_SECOND + MARGIN_USEC);

  /* The state changes before the signal, so handlers see it finished. */
  g_assert_cmpstr (recorder.log->str, ==, "state:running state:finished finished ");
  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED);
  g_assert_cmpuint (nocte_timer_model_timer_get_remaining (timer), ==, 0);
  g_assert_cmpint (nocte_timer_model_timer_get_deadline_realtime (timer), ==, 0);

  /* Once. */
  spin (300);
  g_assert_cmpuint (recorder.finished, ==, 1);

  g_assert_finalize_object (timer);
  recorder_clear (&recorder);
}

static void
test_pause_after_deadline (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();
  g_autoptr (GError) error = NULL;
  Recorder recorder;

  recorder_init (&recorder, timer);

  /* The deadline passes without the main loop running: the timerfd is
   * ready but not read when Pause comes. */
  g_assert_true (nocte_timer_model_timer_start (timer, 1, NULL));
  g_usleep (1100 * G_TIME_SPAN_MILLISECOND);

  g_assert_false (nocte_timer_model_timer_pause (timer, &error));
  g_assert_error (error, NOCTE_TIMER_MODEL_TIMER_ERROR, NOCTE_TIMER_MODEL_TIMER_ERROR_WRONG_STATE);
  g_assert_cmpstr (error->message, ==, "Cannot pause a timer that is finished");
  g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED);
  g_assert_cmpstr (recorder.log->str, ==, "state:running state:finished finished ");

  /* The timerfd, read later, does not finish it a second time. */
  spin (300);
  g_assert_cmpuint (recorder.finished, ==, 1);

  g_assert_finalize_object (timer);
  recorder_clear (&recorder);
}

static void
test_countdown (void)
{
  NocteTimerModelTimer *timer = nocte_timer_model_timer_new ();
  Recorder recorder;
  gint64 started;

  recorder_init (&recorder, timer);

  started = g_get_monotonic_time ();
  g_assert_true (nocte_timer_model_timer_start (timer, 2, NULL));
  run_until (recorder_has_finished, &recorder, 4000);

  /* One step per second, each when its second begins. */
  g_assert_cmpuint (recorder.values->len, ==, 3);
  g_assert_cmpuint (g_array_index (recorder.values, guint, 0), ==, 2);
  g_assert_cmpuint (g_array_index (recorder.values, guint, 1), ==, 1);
  g_assert_cmpuint (g_array_index (recorder.values, guint, 2), ==, 0);

  for (guint i = 1; i < 3; i++)
    {
      gint64 at = g_array_index (recorder.times, gint64, i) - started;

      g_assert_cmpint (at, >=, i * G_TIME_SPAN_SECOND);
      g_assert_cmpint (at, <, i * G_TIME_SPAN_SECOND + MARGIN_USEC);
    }

  g_assert_finalize_object (timer);
  recorder_clear (&recorder);
}

static void
test_lifecycle (void)
{
  const NocteTimerModelTimerState states[] = {
    NOCTE_TIMER_MODEL_TIMER_STATE_IDLE,
    NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED,
    NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED,
    NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING,
  };

  /* The main context opens its own file descriptor the first time it is
   * used: not one of the timer's. */
  g_main_context_iteration (NULL, FALSE);

  for (guint i = 0; i < G_N_ELEMENTS (states); i++)
    {
      guint fds = count_fds ();
      NocteTimerModelTimer *timer;

      g_test_message ("A timer that is %s", state_nick (states[i]));

      timer = nocte_timer_model_timer_new ();
      g_assert_cmpuint (count_fds (), ==, fds + 1);

      if (states[i] != NOCTE_TIMER_MODEL_TIMER_STATE_IDLE)
        g_assert_true (nocte_timer_model_timer_start (timer, 1, NULL));

      if (states[i] == NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED)
        {
          g_assert_true (nocte_timer_model_timer_pause (timer, NULL));

          /* dispose may run more than once. */
          g_object_run_dispose (G_OBJECT (timer));
        }

      if (states[i] == NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED)
        run_until (is_finished, timer, 3000);

      g_assert_cmpint (nocte_timer_model_timer_get_state (timer), ==, states[i]);
      g_assert_finalize_object (timer);

      /* The timerfd is closed. */
      g_assert_cmpuint (count_fds (), ==, fds);
    }

  /* The running timer was due within a second: a source left behind would
   * now fire on freed memory. */
  spin (1200);
}

int
main (int argc, char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/model-timer/initial", test_initial);
  g_test_add_func ("/model-timer/transitions", test_transitions);
  g_test_add_func ("/model-timer/duration-limits", test_duration_limits);
  g_test_add_func ("/model-timer/notifications", test_notifications);
  g_test_add_func ("/model-timer/start", test_start);
  g_test_add_func ("/model-timer/pause-resume", test_pause_resume);
  g_test_add_func ("/model-timer/finish", test_finish);
  g_test_add_func ("/model-timer/pause-after-deadline", test_pause_after_deadline);
  g_test_add_func ("/model-timer/countdown", test_countdown);
  g_test_add_func ("/model-timer/lifecycle", test_lifecycle);

  return g_test_run ();
}
