// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <adwaita.h>

#include "nocte-timer-application.h"

#define NOCTE_TIMER_TYPE_WINDOW (nocte_timer_window_get_type ())
G_DECLARE_FINAL_TYPE (NocteTimerWindow, nocte_timer_window, NOCTE_TIMER, WINDOW, AdwApplicationWindow)

NocteTimerWindow *nocte_timer_window_new (NocteTimerApplication *app);
