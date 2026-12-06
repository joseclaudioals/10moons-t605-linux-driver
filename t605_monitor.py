#!/usr/bin/env python3
"""Apply the saved T605 monitor choice in an X11 desktop session."""

from dataclasses import dataclass
import os
from pathlib import Path
import re
import subprocess
import time


ALL_DISPLAYS = "all"
PEN_NAME = "T605 Virtual Pen"
OUTPUT_LINE = re.compile(
    r"^(\S+) connected (?:primary )?(\d+x\d+[+-]\d+[+-]\d+)(?=\s|$)"
)
PEN_POINTER_LINE = re.compile(
    rf"(?:↳\s*)?{re.escape(PEN_NAME)}(?: Pen \([^)]*\))?\s+"
    r"id=(\d+)\s+\[slave\s+pointer\b"
)


@dataclass(frozen=True)
class Display:
    name: str
    geometry: str


def preference_path():
    config_home = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    return config_home / "t605" / "monitor"


def read_preference(path):
    try:
        return path.read_text(encoding="utf-8").strip() or None
    except FileNotFoundError:
        return None


def x11_session():
    return bool(os.environ.get("DISPLAY")) and os.environ.get("XDG_SESSION_TYPE") != "wayland"


def xcommand(*args):
    result = subprocess.run(
        args, check=False, capture_output=True, text=True, timeout=2,
        env={**os.environ, "LC_ALL": "C"},
    )
    if result.returncode != 0:
        raise RuntimeError(result.stderr.strip() or f"{args[0]} could not query the desktop.")
    return result.stdout


def parse_displays(output):
    return tuple(
        Display(*match.groups())
        for line in output.splitlines()
        if (match := OUTPUT_LINE.match(line)) is not None
    )


class MonitorMapping:
    def __init__(self):
        self.applied = None

    def refresh(self, preference):
        if not x11_session():
            return (), "Display selection requires an X11 session."
        try:
            layout = xcommand("xrandr", "--current")
        except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
            self.applied = None
            return (), str(error)
        displays = parse_displays(layout)
        if preference is None:
            return displays, "Choose the display the pen should map to."

        target = preference
        missing = target != ALL_DISPLAYS and not any(display.name == target for display in displays)
        if missing:
            target = ALL_DISPLAYS

        try:
            devices = PEN_POINTER_LINE.findall(xcommand("xinput", "--list", "--short"))
            if len(devices) != 1:
                self.applied = None
                return displays, "Waiting for one T605 Virtual Pen."
            device = devices[0]
            props = xcommand("xinput", "--list-props", device)
            matrix = next((line.strip() for line in props.splitlines()
                           if line.lstrip().startswith("Coordinate Transformation Matrix (")), None)
            if matrix is None:
                self.applied = None
                return displays, "Waiting for the virtual pen’s coordinate property."
            if self.applied != (device, layout, target, matrix):
                if target == ALL_DISPLAYS:
                    xcommand("xinput", "--set-prop", "--type=float", device, "Coordinate Transformation Matrix",
                             "1", "0", "0", "0", "1", "0", "0", "0", "1")
                else:
                    xcommand("xinput", "--map-to-output", device, target)
                props = xcommand("xinput", "--list-props", device)
                matrix = next((line.strip() for line in props.splitlines()
                               if line.lstrip().startswith("Coordinate Transformation Matrix (")), None)
                self.applied = (device, layout, target, matrix)
        except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
            self.applied = None
            return displays, str(error)

        if missing:
            return displays, f"{preference} is disconnected. Using all displays until it returns."
        return displays, "Mapped to all displays." if target == ALL_DISPLAYS else f"Mapped to {target}."


def main():
    if not x11_session():
        return
    mapping = MonitorMapping()
    path = preference_path()
    while True:
        try:
            preference = read_preference(path)
        except (OSError, UnicodeError):
            preference = None
        if preference is not None:
            mapping.refresh(preference)
        time.sleep(2)


if __name__ == "__main__":
    main()
