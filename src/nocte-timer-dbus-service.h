// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <gio/gio.h>

#include "nocte-timer-model-timer.h"

#define NOCTE_TIMER_TYPE_DBUS_SERVICE (nocte_timer_dbus_service_get_type ())
G_DECLARE_FINAL_TYPE (NocteTimerDBusService, nocte_timer_dbus_service, NOCTE_TIMER, DBUS_SERVICE, GObject)

NocteTimerDBusService *nocte_timer_dbus_service_new (GDBusConnection *connection, const char *object_path);

void nocte_timer_dbus_service_add_timer (NocteTimerDBusService *self, NocteTimerModelTimer *timer);
