// SPDX-License-Identifier: GPL-3.0-or-later

#include "config.h"

#include <glib/gi18n.h>

#include "nocte-timer-application.h"

int
main (int argc, char *argv[])
{
  g_autoptr (NocteTimerApplication) app = NULL;

  bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);

  app = nocte_timer_application_new ();

  return g_application_run (G_APPLICATION (app), argc, argv);
}
