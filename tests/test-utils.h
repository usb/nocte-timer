// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <glib.h>

/* The tests run on the real clock, so a timer lasts at least a second. The
 * margins leave room for a loaded machine. */
#define MARGIN_USEC (250 * G_TIME_SPAN_MILLISECOND)

#define assert_close(a, b, margin) g_assert_cmpint (ABS ((gint64) (a) - (gint64) (b)), <=, (margin))

typedef gboolean (*Condition) (gpointer data);

static inline gboolean
wake (gpointer user_data G_GNUC_UNUSED)
{
  return G_SOURCE_CONTINUE;
}

/* Runs the main loop until @condition holds; fails after @timeout_ms. */
static inline void
run_until (Condition condition, gpointer data, guint timeout_ms)
{
  gint64 end = g_get_monotonic_time () + timeout_ms * G_TIME_SPAN_MILLISECOND;
  guint wake_id = g_timeout_add (20, wake, NULL);

  while (!condition (data))
    {
      g_assert_cmpint (g_get_monotonic_time (), <=, end);
      g_main_context_iteration (NULL, TRUE);
    }

  g_source_remove (wake_id);
}

static inline gboolean
time_passed (gpointer data)
{
  return g_get_monotonic_time () >= *(gint64 *) data;
}

/* Runs the main loop for @ms milliseconds. */
static inline void
spin (guint ms)
{
  gint64 end = g_get_monotonic_time () + ms * G_TIME_SPAN_MILLISECOND;

  run_until (time_passed, &end, ms + 1000);
}
