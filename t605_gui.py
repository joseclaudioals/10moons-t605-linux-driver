#!/usr/bin/env python3
"""Edit the configuration used by the T605 userspace driver."""

import argparse
import os
from pathlib import Path
import re
import tempfile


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


def show_editor(Gtk, path):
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
        from gi.repository import Gtk
    except (ImportError, ValueError):
        parser.exit(1, "GTK 3 and PyGObject are required (python3-gi and gir1.2-gtk-3.0 on Linux Mint).\n")
    if not Gtk.init_check()[0]:
        parser.exit(1, "Open the settings editor from your desktop session.\n")
    show_editor(Gtk, args.config.absolute())


if __name__ == "__main__":
    main()
