# T605 Linux tablet support

The SZ PING-IT T605 (`08f2:6811`) advertises two USB HID pen reports. Linux
`hid-generic` creates input devices for both. The C driver reads interface 2 and publishes
a separate virtual pen with X and Y swapped.

The earlier `enable-full-area` command used a feature-report sequence from a
related 10moons tablet. It stopped pen movement on this T605, so the command
now exits without contacting the tablet. If the pen stopped after the mode
switch, unplug and reconnect the tablet before capturing.

## Run the driver

With the tablet connected in its default mode, run these commands from the
project directory in your desktop terminal.

```sh
make
sudo ./t605 run
```

The driver uses `/dev/uinput` to publish **T605 Virtual Pen** with absolute
position, hover, pressure, and pen button events. While running, it grabs the
tablet's existing pointer event devices so the desktop receives a single
pen stream. Press Ctrl+C to release the grab and remove the virtual pen.
If `/dev/uinput` is missing on the host, run `sudo modprobe uinput` and retry.

Test a horizontal stroke, a vertical stroke, and pressure in your drawing app.
The landscape mapping swaps the axes and reverses the horizontal direction.

## Configure tablet and pen buttons

By default, the driver emits the same six shortcuts captured from this tablet.
To customize them, create a text file such as `settings.conf` with one line
per button you want to change. Each line contains the button position, a
Linux input key code, and a modifier mask. Omitted buttons keep their defaults.

```text
# button        key-code  modifier-mask
top-left        44        1   # Ctrl+Z
top-right       44        3   # Ctrl+Shift+Z
middle-left     26        0   # Left bracket
middle-right    27        0   # Right bracket
bottom-left     15        0   # Tab
bottom-right    57        0   # Space
pen-1           44        1   # Ctrl+Z
pen-2           44        3   # Ctrl+Shift+Z
```

Key codes are listed in `/usr/include/linux/input-event-codes.h`. 

Run with:
```sh
sudo ./t605 run --shortcuts settings.conf
```      

The driver loads the file when it starts. Restart it after editing the file.
It sends the configured key presses and releases through **T605 Virtual
Shortcuts**.

## Adjust axes and pressure

You can put these settings in the same file as the button shortcuts. The
values shown here are the defaults.

```text
swap-axes    1
invert-x     1
invert-y     0
pressure-min 0
pressure-max 2047
```

Use `0` or `1` for axis settings. Direction changes apply after the axis
swap. Pressure is scaled linearly between the two limits. Raise the minimum
to ignore light pressure, or lower the maximum to reach full output with
less force. The minimum must be smaller than the maximum.

```sh
sudo ./t605 run --config settings.conf
```

The `--shortcuts` option also accepts these settings.

## Open the settings editor

The GTK 3 editor uses Python 3 and PyGObject. On Linux Mint, the packages
are `python3-gi`, `python3-gi-cairo`, and `gir1.2-gtk-3.0`. Launch the editor from your desktop
terminal without `sudo`.

```sh
/usr/bin/python3 t605_gui.py
```

Use **Buttons** to assign a key and modifiers to any tablet or pen button.
Use **Axes and pressure** to change the coordinate directions or pressure
limits. Choose **Save** to write `settings.conf` in the current directory.
Restart `sudo ./t605 run` from that directory to apply the saved changes.
If the file is missing, both the editor and driver start with the defaults.

To use a different file, pass its path to the editor and use the same path
with `sudo ./t605 run --config FILE`.

## View live pen pressure

Open **Live pressure** in the editor while the driver is running. The
graph shows the pressure delivered to drawing apps over the last eight
seconds, including the pressure scaling loaded by the driver.

The autostart installer also installs the udev rule that grants the active
desktop session access to the virtual pen. If you installed an older
version, rerun the installer and reconnect the tablet. Open the editor
as your regular desktop user.

## Start automatically when the tablet is plugged in

On a systemd desktop, install the driver and its udev rule once:

```sh
make
touch settings.conf
sudo bash install-autostart.sh "$PWD/settings.conf"
```

Stop any manually running driver and reconnect the tablet. The udev rule
starts one service for the T605 pen interface. Unplugging the tablet stops
the service and removes the virtual input devices. The service reads the
configuration file you passed to the installer, so you can keep editing it
in the GUI. Reconnect the tablet after saving to apply your changes.

To check whether the driver started, run:

```sh
systemctl list-units 't605@*.service'
journalctl -b -u 't605@*.service'
```

## Capture pen input

From the project directory in your desktop terminal, run:

```sh
make
sudo ./t605 capture > t605-pen.log
```

This discovers USB HID interface 2 automatically. Hover and move the pen
right across the tablet, then down. Try all four corners and make a short
stroke with light to firm pressure. Press Ctrl+C to end the capture.

To capture either interface explicitly, find its current node:

```sh
for device in /sys/bus/hid/devices/*:08F2:6811.*; do
    [ -d "$device" ] || continue
    sed -n '/^HID_PHYS=/p' "$device/uevent"
    ls "$device/hidraw"
done
```

Pass the displayed node to `sudo ./t605 capture /dev/hidrawN`, replacing
`N` with the number for the interface. A sandbox can expose the tablet in
`/sys` while hiding the device files in `/dev`.

The descriptors declare report `09` on interface 1 with X/Y up to 32767,
pressure up to 2047, and tilt. Report `05` on interface 2 declares X/Y up
to 4096 and pressure up to 2047. The
[T605-specific userspace driver](https://github.com/ghostemeow/10moons-driver-t605)
reads interface 2 and publishes a virtual pen with axis remapping. A capture
from this tablet in its default mode can confirm how much of the physical
surface yields coordinates and which axes need remapping.
