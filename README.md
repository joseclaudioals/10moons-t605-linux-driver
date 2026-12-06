# T605 Linux graphics tablet driver

A userspace driver for the SZ PING-IT T605 graphics tablet (USB `08f2:6811`).
It creates **T605 Virtual Pen** for position, hover, and pressure, and
**T605 Virtual Shortcuts** for the six tablet buttons and two pen buttons.
The GTK editor configures shortcuts, axes, and pressure, and shows live
pressure and monitor selection.

## 1. Install prerequisites and build

These commands are for Linux Mint and other Debian-based desktops. USB
autostart uses systemd and udev. The monitor selector requires an X11 session.

```sh
sudo apt install build-essential python3-gi python3-gi-cairo gir1.2-gtk-3.0 xinput x11-xserver-utils
```

Open a terminal in the repository directory and build:

```sh
make
```

If `make` says “Nothing to be done for 'all'” or “Nada a ser feito para 'all'”,
the binary is already up to date.

## 2. Install USB autostart

From the same directory, run:

```sh
touch settings.conf
sudo bash install-autostart.sh "$PWD/settings.conf"
```

The installer copies the driver and desktop helper into `/usr/local`,
installs the systemd and udev configuration, and loads `uinput`. The
service keeps using the configuration file at the path you passed to the
installer. Keep that file in place or rerun the installer with its new path.

Stop any manually started copy of the driver with Ctrl+C, then disconnect
and reconnect the tablet. The service starts when the tablet is plugged in
and stops when it is unplugged. Check the service with:

```sh
systemctl list-units 't605@*.service'
```

After updating the source, rerun `make` and the installer, then reconnect
the tablet so the service uses the new binary. Sign out and back in after
installing the desktop helper if you want monitor mapping to work while
the GUI is closed.

### Run manually for testing

If you haven't installed autostart, or have stopped its service, you can run
the driver in the foreground:

```sh
sudo modprobe uinput
sudo ./t605 run
```

Press Ctrl+C to stop it. Run only one driver instance per tablet. The
driver reads `settings.conf` from the current directory by default. To
use a different file, run `sudo ./t605 run --config /path/to/settings.conf`.

## 3. Configure the driver

Open the editor from the repository directory as your regular desktop user:

```sh
/usr/bin/python3 t605_gui.py
```

If you gave the installer a different configuration file, pass that same
path to the editor with `/usr/bin/python3 t605_gui.py /path/to/settings.conf`.

- **Buttons** assigns a key and any combination of Ctrl, Shift, Alt, and
  Super to each tablet or pen button. Key code `0` disables a tablet button
  or restores a pen button's normal stylus action. Clear its modifiers when
  using `0`.
- **Axes and pressure** lets you swap axes, invert either direction, and set
  the pressure range. The landscape defaults swap X and Y and invert
  horizontal movement. Raise the pressure minimum to ignore light pressure,
  or lower the maximum to reach full pressure with less force.

Click **Save**. Reconnect the tablet to reload the settings with autostart,
or stop and relaunch a manually started driver.

### Create an applications-menu launcher

Create a launcher for your desktop user:

```sh
mkdir -p "${XDG_DATA_HOME:-$HOME/.local/share}/applications"
nano "${XDG_DATA_HOME:-$HOME/.local/share}/applications/t605-settings.desktop"
```

Paste the following entry. Replace both example paths on the `Exec` line
with the full paths to `t605_gui.py` and the settings file you gave the
installer. Keep the quotes so paths with spaces work.

```ini
[Desktop Entry]
Type=Application
Name=T605 Settings
Exec=/usr/bin/python3 "/home/your-user/Projects/T605/t605_gui.py" "/home/your-user/Projects/T605/settings.conf"
Icon=preferences-system
Terminal=false
Categories=Settings;HardwareSettings;
```

Save and close the file, then search for **T605 Settings** in the
applications menu. The editor runs as your regular user.

### Edit the configuration by hand

The bundled [settings.conf](settings.conf) is an editable example. Button
rows contain the physical button name, a Linux input key code, and a modifier
mask. The six tablet names run from `top-left` and `top-right` through
`middle-left`, `middle-right`, `bottom-left`, and `bottom-right`. The two pen
buttons are `pen-1` and `pen-2`.

Linux key codes are listed in `/usr/include/linux/input-event-codes.h`. Add
the mask values for the modifiers you want: Ctrl (`1`), Shift (`2`), Alt
(`4`), and Super (`8`). For example, `pen-1 44 1` assigns Ctrl+Z, and
`pen-2 44 3` assigns Ctrl+Shift+Z. To set no modifiers, use mask `0`.

The axis switches accept `0` or `1`. Direction changes apply after the
axis swap. Pressure limits must be in the range `0` to `2047`, with the
minimum below the maximum. The driver scales the interval linearly to
the full output range. These are the built-in axis and pressure defaults:

```text
swap-axes    1
invert-x     1
invert-y     0
pressure-min 0
pressure-max 2047
```

## 4. Check pressure and choose a monitor

With the driver running, open **Live pressure** to see the last eight
seconds of pressure sent to drawing apps, including pressure scaling.
To test, draw a stroke with light-to-firm pressure. If the graph reports
an access error, rerun the installer to update the virtual-pen access rule
and reconnect the tablet.

On X11, open **Display**. The editor lists active monitors by connector
and geometry. Choose a monitor, or **All displays**, then click **Apply
and save display**. The setting applies immediately to **T605 Virtual
Pen**, independently of the button and axis settings. When the selected
monitor disconnects, the pen uses all displays until that monitor returns.

The display choice is saved per desktop user in `~/.config/t605/monitor`
(or under `XDG_CONFIG_HOME`). The installed desktop helper restores it
after login and when the tablet or display reconnects.

## Troubleshooting

- **The tablet does not start on plug-in.** Reconnect it after installation.
  Check `systemctl list-units 't605@*.service'` and inspect the logs with
  `sudo journalctl -b -u 't605@*.service'`.
- **The pen moves on the wrong axis.** Check the settings in **Axes and
  pressure**, save, and reconnect the tablet. The **Display** tab controls
  which screen receives the pen, while the axis settings control direction.
- **The virtual pen is missing while testing manually.** Run the driver in
  the desktop terminal on the computer with the tablet attached. Check that
  `/dev/uinput` and the tablet's `/dev/hidraw*` nodes are available.
- **Pen input stopped after using an older build's full-area command.**
  Reconnect the tablet to restore its default mode. Current builds use
  the tablet's default mode for normal operation.

### Capture reports for debugging

Run these from a desktop terminal. Press Ctrl+C to finish each capture.

```sh
sudo ./t605 capture > t605-pen.log
sudo ./t605 capture-buttons > t605-buttons.log
sudo ./t605 capture-raw > t605-raw.log
```

`capture` decodes pen position and pressure. `capture-buttons` records
keyboard, consumer, and vendor button reports. `capture-raw` records every
report from the selected HID interface. These commands discover the pen
interface automatically, or accept an explicit `/dev/hidrawN` argument.

## License

This project is licensed under the [GNU General Public License, version 3](LICENSE).
