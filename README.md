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

## Configure the six tablet buttons

By default, the driver emits the same six shortcuts captured from this tablet.
To customize them, create a text file such as `shortcuts.conf` with one line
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
```

Key codes are listed in `/usr/include/linux/input-event-codes.h`. The modifier
mask adds the values for the modifiers you want: Ctrl (1), Shift (2), Alt (4),
and Super (8). Use a key code and mask of `0 0` to disable a button.

```sh
sudo ./t605 run --shortcuts shortcuts.conf
```

The driver loads the file when it starts. Restart it after editing the file.
It sends the configured key presses and releases through **T605 Virtual
Shortcuts**.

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
