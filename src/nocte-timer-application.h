// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <adwaita.h>

#include "nocte-timer-model-timer.h"

#define NOCTE_TIMER_TYPE_APPLICATION (nocte_timer_application_get_type ())
G_DECLARE_FINAL_TYPE (NocteTimerApplication, nocte_timer_application, NOCTE_TIMER, APPLICATION, AdwApplication)

NocteTimerApplication *nocte_timer_application_new (void);

NocteTimerModelTimer *nocte_timer_application_get_timer (NocteTimerApplication *self);
