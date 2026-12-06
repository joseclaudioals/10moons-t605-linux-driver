#!/usr/bin/env python3
"""Edit the configuration used by the T605 userspace driver."""

import argparse
from collections import deque
import fcntl
import os
from pathlib import Path
import re
import struct
import tempfile
import time

from t605_monitor import ALL_DISPLAYS, MonitorMapping, preference_path, read_preference


BUTTONS = {
    "top-left": (74, 1),
    "top-right": (78, 1),
    "middle-left": (26, 0),
    "middle-right": (27, 0),
    "bottom-left": (15, 0),
    "bottom-right": (57, 0),
    "pen-1": (0, 0),
    "pen-2": (0, 0),
}
AXES = {"swap-axes": 1, "invert-x": 1, "invert-y": 0}
PRESSURE = {"pressure-min": 0, "pressure-max": 2047}
DEFAULTS = {**BUTTONS, **AXES, **PRESSURE}
MODIFIERS = ("Ctrl", "Shift", "Alt", "Super")
INPUT_ABSINFO = struct.Struct("@6i")
ABS_PRESSURE = 0x18
EVIOCGABS_PRESSURE = (2 << 30) | (INPUT_ABSINFO.size << 16) | (ord("E") << 8) | (0x40 + ABS_PRESSURE)
HISTORY_SECONDS = 8


def virtual_pen_nodes(input_sysfs=Path("/sys/class/input"), input_dev=Path("/dev/input")):
    for entry in sorted(input_sysfs.glob("event*")):
        try:
            name = (entry / "device/name").read_text().strip()
        except OSError:
            continue
        if name == "T605 Virtual Pen":
            yield input_dev / entry.name


class PressureMonitor:
    def __init__(self, Gtk, GLib):
        self.fd = None
        self.history = deque()
        self.next_scan = 0
        self.page = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10, margin=16)
        self.status = Gtk.Label(label="Waiting for T605 Virtual Pen.", xalign=0)
        self.page.pack_start(self.status, False, False, 0)
        self.graph = Gtk.DrawingArea()
        self.graph.set_size_request(300, 180)
        self.graph.get_accessible().set_name("Virtual pen pressure over the last eight seconds")
        self.graph.connect("draw", self.draw)
        self.page.pack_start(self.graph, True, True, 0)
        self.update_id = GLib.timeout_add(40, self.update)
        self.page.connect("destroy", self.close, GLib)

    def open_pen(self):
        denied = False
        for path in virtual_pen_nodes():
            try:
                self.fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
            except PermissionError:
                denied = True
                continue
            except OSError:
                continue
            self.history.clear()
            return
        message = ("Pressure access denied. Install the updated udev rule and reconnect the tablet."
                   if denied else "Waiting for T605 Virtual Pen.")
        self.status.set_text(message)

    def update(self):
        now = time.monotonic()
        if self.fd is None and now >= self.next_scan:
            self.next_scan = now + 1
            self.open_pen()
        if self.fd is not None:
            try:
                data = fcntl.ioctl(self.fd, EVIOCGABS_PRESSURE, bytes(INPUT_ABSINFO.size))
                pressure, minimum, maximum, *_ = INPUT_ABSINFO.unpack(data)
            except OSError:
                self.disconnect()
                self.status.set_text("Waiting for T605 Virtual Pen.")
            else:
                if maximum > minimum:
                    fraction = min(1, max(0, (pressure - minimum) / (maximum - minimum)))
                    self.history.append((now, fraction))
                    self.status.set_text(f"Pressure {pressure} of {maximum} ({fraction:.0%})")
        while self.history and now - self.history[0][0] > HISTORY_SECONDS:
            self.history.popleft()
        self.graph.queue_draw()
        return True

    def disconnect(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None
        self.history.clear()

    def close(self, _widget, GLib):
        GLib.source_remove(self.update_id)
        self.disconnect()

    def draw(self, widget, context):
        width = widget.get_allocated_width()
        height = widget.get_allocated_height()
        left, top = 52, 12
        plot_width, plot_height = max(1, width - left - 14), max(1, height - top - 26)
        bottom = top + plot_height
        context.set_source_rgb(0.08, 0.11, 0.15)
        context.paint()
        context.set_font_size(11)
        context.set_line_width(1)
        for level in (0, 0.25, 0.5, 0.75, 1):
            y = top + (1 - level) * plot_height
            context.set_source_rgb(0.21, 0.27, 0.34)
            context.move_to(left, y)
            context.line_to(left + plot_width, y)
            context.stroke()
            context.set_source_rgb(0.77, 0.82, 0.87)
            context.move_to(10, y + 4)
            context.show_text(f"{level:.0%}")
        context.move_to(left, height - 5)
        context.show_text(f"{HISTORY_SECONDS} s ago")
        context.move_to(left + plot_width - 24, height - 5)
        context.show_text("Now")
        context.rectangle(left, top, plot_width, plot_height)
        context.clip()
        context.set_source_rgb(0.37, 0.85, 0.78)
        context.set_line_width(2)
        now = time.monotonic()
        for point, (timestamp, fraction) in enumerate(self.history):
            x = left + (1 - (now - timestamp) / HISTORY_SECONDS) * plot_width
            y = bottom - fraction * plot_height
            if point == 0:
                context.move_to(x, y)
            else:
                context.line_to(x, y)
        context.stroke()
        return False


def validated(name, value):
    if name in BUTTONS:
        key, mask = value
        if not (0 <= key <= 767 and not 256 <= key <= 279 and 0 <= mask <= 15):
            raise ValueError(f"{name} needs a valid Linux key code and modifier mask.")
        if key == 0 and mask:
            raise ValueError(f"{name} cannot have modifiers with key code 0.")
    elif name in AXES and value not in (0, 1):
        raise ValueError(f"{name} must be 0 or 1.")
    elif name in PRESSURE and not 0 <= value <= 2047:
        raise ValueError(f"{name} must be between 0 and 2047.")
    return value


def validate_pressure(values):
    if values["pressure-min"] >= values["pressure-max"]:
        raise ValueError("Minimum pressure must be less than maximum pressure.")


def read_config(path):
    try:
        text = path.read_text(encoding="utf-8")
    except FileNotFoundError:
        return "", DEFAULTS.copy()
    values = DEFAULTS.copy()
    seen = set()
    for number, line in enumerate(text.splitlines(), 1):
        fields = line.split("#", 1)[0].split()
        if not fields:
            continue
        name, *words = fields
        if name not in values or name in seen or len(words) != (2 if name in BUTTONS else 1):
            raise ValueError(f"Line {number} has an invalid or duplicate setting.")
        if any(re.fullmatch(r"[+-]?[0-9]+", word) is None for word in words):
            raise ValueError(f"Line {number} needs integer values.")
        numbers = tuple(map(int, words))
        values[name] = validated(name, numbers if name in BUTTONS else numbers[0])
        seen.add(name)
    validate_pressure(values)
    return text, values


def format_config(original, values):
    validate_pressure(values)
    pending = {}
    for name, value in values.items():
        validated(name, value)
        argument = " ".join(map(str, value)) if name in BUTTONS else str(value)
        pending[name] = f"{name:<14} {argument}"
    lines = []
    for original_line in original.splitlines():
        content, marker, comment = original_line.partition("#")
        fields = content.split()
        if fields and fields[0] in pending:
            line = pending.pop(fields[0])
            lines.append(f"{line}  {marker}{comment}" if marker else line)
        else:
            lines.append(original_line)
    return "\n".join([*lines, *pending.values()]) + "\n"


def save_config(path, text):
    path = path.resolve()
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", dir=path.parent, prefix=".t605-", delete=False
        ) as stream:
            temporary = Path(stream.name)
            stream.write(text)
        if path.exists():
            temporary.chmod(path.stat().st_mode & 0o777)
        os.replace(temporary, path)
    finally:
        if temporary is not None and temporary.exists():
            temporary.unlink()


def key_labels():
    labels = {0: "0 — Default action"}
    header = Path("/usr/include/linux/input-event-codes.h")
    try:
        text = header.read_text(encoding="utf-8")
    except OSError:
        text = ""
    for name, number in re.findall(r"^#define\s+(KEY_\w+)\s+(0x[\da-fA-F]+|\d+)\b", text, re.M):
        key = int(number, 0)
        if 0 < key <= 767 and not 256 <= key <= 279 and name != "KEY_MAX":
            labels.setdefault(key, f"{key} — {name[4:]}")
    return labels


def display_selector(Gtk, GLib, tabs):
    page = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12, margin=16)
    tabs.append_page(page, Gtk.Label(label="Display"))
    page.pack_start(Gtk.Label(label="Map pen to", xalign=0), False, False, 0)
    chooser = Gtk.ComboBoxText()
    page.pack_start(chooser, False, False, 0)
    status = Gtk.Label(xalign=0)
    status.set_line_wrap(True)
    page.pack_start(status, False, False, 0)
    apply = Gtk.Button(label="Apply and save display")
    apply.set_halign(Gtk.Align.START)
    page.pack_start(apply, False, False, 0)

    path = preference_path()
    mapping = MonitorMapping()
    try:
        preference = read_preference(path)
        save_error = None
    except (OSError, UnicodeError) as error:
        preference = None
        save_error = str(error)
    shown = None

    def refresh():
        nonlocal shown
        displays, message = mapping.refresh(preference)
        if shown != (displays, preference):
            previous = chooser.get_active_id() or preference or ALL_DISPLAYS
            chooser.remove_all()
            chooser.append(ALL_DISPLAYS, "All displays")
            for display in displays:
                chooser.append(display.name, f"{display.name} ({display.geometry})")
            if preference not in (None, ALL_DISPLAYS) and all(d.name != preference for d in displays):
                chooser.append(preference, f"{preference} (disconnected)")
            if not chooser.set_active_id(previous):
                chooser.set_active_id(ALL_DISPLAYS)
            shown = displays, preference
        chooser.set_sensitive(bool(displays))
        apply.set_sensitive(bool(displays))
        status.set_text(save_error or message)
        return True

    def on_apply(_button):
        nonlocal preference, save_error
        choice = chooser.get_active_id()
        if choice is None:
            return
        try:
            path.parent.mkdir(parents=True, exist_ok=True)
            save_config(path, choice + "\n")
        except OSError as error:
            save_error = str(error)
        else:
            preference = choice
            save_error = None
        refresh()

    apply.connect("clicked", on_apply)
    refresh()
    timer = GLib.timeout_add_seconds(2, refresh)
    page.connect("destroy", lambda _widget: GLib.source_remove(timer))


def show_editor(Gtk, GLib, path):
    window = Gtk.Window(title="T605 Settings")
    window.set_default_size(660, 580)
    window.connect("destroy", Gtk.main_quit)

    layout = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12, margin=16)
    window.add(layout)
    heading = Gtk.Label(label=str(path), xalign=0, selectable=True)
    layout.pack_start(heading, False, False, 0)

    tabs = Gtk.Notebook()
    layout.pack_start(tabs, True, True, 0)
    shortcuts = Gtk.Grid(column_spacing=14, row_spacing=8, margin=14)
    tabs.append_page(shortcuts, Gtk.Label(label="Buttons"))
    for column, title in enumerate(("Button", "Key code", *MODIFIERS)):
        shortcuts.attach(Gtk.Label(label=title, xalign=0), column, 0, 1, 1)

    labels = key_labels()
    button_controls = {}
    for row, name in enumerate(BUTTONS, 1):
        shortcuts.attach(Gtk.Label(label=name.replace("-", " ").capitalize(), xalign=0), 0, row, 1, 1)
        chooser = Gtk.ComboBoxText.new_with_entry()
        chooser.set_hexpand(True)
        for key in sorted(labels):
            chooser.append_text(labels[key])
        shortcuts.attach(chooser, 1, row, 1, 1)
        checks = [Gtk.CheckButton() for _ in MODIFIERS]
        for column, check in enumerate(checks, 2):
            check.get_accessible().set_name(f"{name} {MODIFIERS[column - 2]}")
            shortcuts.attach(check, column, row, 1, 1)
        button_controls[name] = chooser.get_child(), checks
    hint = Gtk.Label(label="Key code 0 disables a tablet button or restores the pen button’s stylus action.", xalign=0)
    hint.set_line_wrap(True)
    shortcuts.attach(hint, 0, len(BUTTONS) + 1, 6, 1)

    pen = Gtk.Grid(column_spacing=14, row_spacing=8, margin=14)
    tabs.append_page(pen, Gtk.Label(label="Axes and pressure"))
    axis_controls = {}
    for row, (name, label) in enumerate(zip(AXES, ("Swap X and Y", "Invert horizontal direction", "Invert vertical direction"))):
        check = Gtk.CheckButton(label=label)
        pen.attach(check, 0, row, 2, 1)
        axis_controls[name] = check
    pressure_controls = {}
    for row, (name, label) in enumerate(zip(PRESSURE, ("Minimum pressure", "Maximum pressure")), len(AXES)):
        spin = Gtk.SpinButton.new_with_range(0, 2047, 1)
        spin.set_numeric(True)
        pen.attach(Gtk.Label(label=label, xalign=0), 0, row, 1, 1)
        pen.attach(spin, 1, row, 1, 1)
        pressure_controls[name] = spin

    pressure_monitor = PressureMonitor(Gtk, GLib)
    tabs.append_page(pressure_monitor.page, Gtk.Label(label="Live pressure"))
    display_selector(Gtk, GLib, tabs)

    footer = Gtk.Box(spacing=8)
    layout.pack_end(footer, False, False, 0)
    status = Gtk.Label(xalign=0)
    status.set_line_wrap(True)
    footer.pack_start(status, True, True, 0)
    save = Gtk.Button(label="Save")
    footer.pack_end(save, False, False, 0)

    try:
        original, values = read_config(path)
    except (OSError, ValueError) as error:
        status.set_text(str(error))
        save.set_sensitive(False)
        original, values = "", DEFAULTS.copy()

    for name, (entry, checks) in button_controls.items():
        key, mask = values[name]
        entry.set_text(labels.get(key, str(key)))
        for bit, check in enumerate(checks):
            check.set_active(bool(mask & (1 << bit)))
    for name, check in axis_controls.items():
        check.set_active(bool(values[name]))
    for name, spin in pressure_controls.items():
        spin.set_value(values[name])

    def on_save(_button):
        nonlocal original
        try:
            updated = {}
            for name, (entry, checks) in button_controls.items():
                match = re.fullmatch(r"\s*([0-9]+)(?: — .+)?\s*", entry.get_text())
                if match is None:
                    raise ValueError(f"Choose a key or enter a numeric key code for {name}.")
                mask = sum(1 << bit for bit, check in enumerate(checks) if check.get_active())
                updated[name] = int(match.group(1)), mask
            updated.update((name, int(check.get_active())) for name, check in axis_controls.items())
            for name, spin in pressure_controls.items():
                spin.update()
                updated[name] = spin.get_value_as_int()
            text = format_config(original, updated)
            save_config(path, text)
            original = text
        except (OSError, ValueError) as error:
            status.set_text(str(error))
        else:
            status.set_text(f"Saved to {path.name}. Restart the driver to apply changes.")

    save.connect("clicked", on_save)
    window.show_all()
    Gtk.main()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", nargs="?", type=Path, default=Path("settings.conf"))
    args = parser.parse_args()
    try:
        import gi
        gi.require_version("Gtk", "3.0")
        gi.require_foreign("cairo")
        from gi.repository import GLib, Gtk
    except (ImportError, ValueError):
        parser.exit(1, "Install python3-gi, python3-gi-cairo and gir1.2-gtk-3.0 on Linux Mint.\n")
    if not Gtk.init_check()[0]:
        parser.exit(1, "Open the settings editor from your desktop session.\n")
    show_editor(Gtk, GLib, args.config.absolute())


if __name__ == "__main__":
    main()
