// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <glib-object.h>

/* 99:59:59 */
#define NOCTE_TIMER_MODEL_TIMER_MAX_DURATION 359999

typedef enum
{
  NOCTE_TIMER_MODEL_TIMER_ERROR_WRONG_STATE,
  NOCTE_TIMER_MODEL_TIMER_ERROR_INVALID_DURATION,
} NocteTimerModelTimerError;

#define NOCTE_TIMER_MODEL_TIMER_ERROR (nocte_timer_model_timer_error_quark ())
GQuark nocte_timer_model_timer_error_quark (void);

typedef enum
{
  NOCTE_TIMER_MODEL_TIMER_STATE_IDLE,
  NOCTE_TIMER_MODEL_TIMER_STATE_RUNNING,
  NOCTE_TIMER_MODEL_TIMER_STATE_PAUSED,
  NOCTE_TIMER_MODEL_TIMER_STATE_FINISHED,
} NocteTimerModelTimerState;

#define NOCTE_TIMER_TYPE_MODEL_TIMER_STATE (nocte_timer_model_timer_state_get_type ())
GType nocte_timer_model_timer_state_get_type (void);

#define NOCTE_TIMER_TYPE_MODEL_TIMER (nocte_timer_model_timer_get_type ())
G_DECLARE_FINAL_TYPE (NocteTimerModelTimer, nocte_timer_model_timer, NOCTE_TIMER, MODEL_TIMER, GObject)

NocteTimerModelTimer *nocte_timer_model_timer_new (void);

guint nocte_timer_model_timer_get_duration (NocteTimerModelTimer *self);
void nocte_timer_model_timer_set_duration (NocteTimerModelTimer *self, guint duration);
guint nocte_timer_model_timer_get_remaining (NocteTimerModelTimer *self);
NocteTimerModelTimerState nocte_timer_model_timer_get_state (NocteTimerModelTimer *self);
gint64 nocte_timer_model_timer_get_deadline_realtime (NocteTimerModelTimer *self);

gboolean nocte_timer_model_timer_start (NocteTimerModelTimer *self, guint duration, GError **error);
gboolean nocte_timer_model_timer_pause (NocteTimerModelTimer *self, GError **error);
gboolean nocte_timer_model_timer_resume (NocteTimerModelTimer *self, GError **error);
void nocte_timer_model_timer_reset (NocteTimerModelTimer *self);
