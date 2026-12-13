# Timer

A timer for GNOME written in C (GTK 4 + libadwaita), built with Meson and
packaged with Flatpak. App ID: `org.nocte.Timer`.

## Build with Flatpak

```sh
flatpak install flathub org.flatpak.Builder org.gnome.Sdk//51 org.gnome.Platform//51
flatpak run org.flatpak.Builder --user --install --force-clean build-dir org.nocte.Timer.json
flatpak run org.nocte.Timer
```

## Build natively

Needs the development packages of GTK 4.20 or later and libadwaita 1.8 or later.

```sh
meson setup _build
ninja -C _build
meson devenv -C _build ./src/nocte-timer
```

`meson devenv` points GSettings to the schema compiled in the build
directory, so the app runs without being installed.

## Tests

The unit tests, in `tests/`, cover the timer model and the D-Bus API: the
rules of the commands, the countdown, the notifications, the expiry, and that
every object is released. The D-Bus tests check the names and types a client
sees on a private session bus, against `data/org.nocte.Timer1.xml`. They run on
the real clock and take about 15 seconds.

Other tests validate the desktop entry, the AppStream metainfo and the
GSettings schema. They need `desktop-file-validate`, `appstreamcli` and
`glib-compile-schemas` (on Fedora: the `desktop-file-utils`, `appstream` and
`glib2` packages). The D-Bus tests need `dbus-daemon` (the `dbus-daemon`
package). When a tool is missing, its test is left out.

```sh
meson test -C _build
meson test -C _build --suite unit   # only the unit tests
```

## Translations

Translations use gettext and live in `po/`; Italian (`it`) is available. To add
a language, for example German (`de`):

```sh
echo de >> po/LINGUAS
ninja -C _build nocte-timer-pot
msginit --input=po/nocte-timer.pot --output-file=po/de.po --locale=de
```

Check that the header of `po/de.po` says `charset=UTF-8` (`msginit` may write
`ASCII`), then translate the strings.

Meson reads `po/LINGUAS` only when configuring, and it does not regenerate the
translated desktop entry and metainfo when a `.po` file changes. After adding a
language or changing a translation, reconfigure and do a clean build:

```sh
meson setup --reconfigure _build
ninja -C _build clean
ninja -C _build
```

After changing translatable strings in the sources, refresh the template and
every `.po` file with:

```sh
ninja -C _build nocte-timer-pot nocte-timer-update-po
```

Files with translatable strings are listed in `po/POTFILES.in`.

## D-Bus API

Scripts and other programs can control and watch the timer over the session
bus. The interface is `org.nocte.Timer1.Timer`, described in
[`data/org.nocte.Timer1.xml`](data/org.nocte.Timer1.xml). The application
exports an `org.freedesktop.DBus.ObjectManager` at `/org/nocte/Timer` on the
bus name `org.nocte.Timer`, with one object per timer under
`/org/nocte/Timer/timers/`; today there is a single timer,
`/org/nocte/Timer/timers/1`.

| Member | | |
| --- | --- | --- |
| `Start(u duration)` | method | Sets the duration, in seconds (1 to 359999), and starts an idle or finished timer |
| `Pause()` | method | Pauses a running timer |
| `Resume()` | method | Resumes a paused timer |
| `Reset()` | method | Stops the timer and makes it idle |
| `Duration` (`u`) | property | The length of the timer, in seconds |
| `State` (`s`) | property | `idle`, `running`, `paused` or `finished` |
| `Deadline` (`t`) | property | While running, the end time in microseconds since the Unix epoch; 0 otherwise |
| `Remaining` (`u`) | property | The seconds left, updated only when the state changes |
| `Finished` | signal | Emitted when a running timer reaches its deadline |

The time left is not published every second: while the timer runs, compute
it from `Deadline`. A command that does not apply to the current state fails
with `org.nocte.Timer1.Error.WrongState`, a duration out of range with
`org.nocte.Timer1.Error.InvalidDuration`.

The `1` is the version of the API: compatible additions stay in
`org.nocte.Timer1`, an incompatible change would create `org.nocte.Timer2`.

```sh
# Start a 5-minute timer, then read its state
gdbus call --session --dest org.nocte.Timer --object-path /org/nocte/Timer/timers/1 \
  --method org.nocte.Timer1.Timer.Start 300
gdbus call --session --dest org.nocte.Timer --object-path /org/nocte/Timer/timers/1 \
  --method org.freedesktop.DBus.Properties.GetAll org.nocte.Timer1.Timer

# Watch property changes and the Finished signal
busctl --user monitor org.nocte.Timer
```

When installed, the application is D-Bus activatable: a call starts it in the
background, without a window, if it is not running. It then stays alive while
a timer runs or is paused, or has finished and has not been seen yet. Clicking
the notification of a finished timer opens the window, even after the
application has quit.

Inside Flatpak the application owns `org.nocte.Timer`, so programs on the host
can call it; other sandboxed applications need `--talk-name=org.nocte.Timer`.

## License

Timer is licensed under the GNU General Public License v3.0 or later.
See [LICENSE](LICENSE) for the full text.
