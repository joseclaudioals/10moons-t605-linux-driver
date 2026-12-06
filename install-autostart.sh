#!/bin/bash
set -euo pipefail

if (( EUID != 0 )) || (( $# != 1 )); then
    echo "Usage: sudo bash install-autostart.sh /absolute/path/to/settings.conf" >&2
    exit 2
fi

config=$(realpath -e -- "$1")
if [[ ! -f "$config" || "$config" == *$'\n'* ]]; then
    echo "Use an existing regular settings file." >&2
    exit 2
fi

cd -- "$(dirname -- "$0")"
if [[ ! -x t605 ]]; then
    echo "Build the driver with make before installing it." >&2
    exit 1
fi

install -D -m 0755 t605 /usr/local/bin/t605
install -D -m 0644 t605_monitor.py /usr/local/lib/t605/t605_monitor.py
install -D -m 0644 systemd/t605-monitor.desktop /etc/xdg/autostart/t605-monitor.desktop
install -D -m 0644 systemd/t605@.service /etc/systemd/system/t605@.service
install -D -m 0644 systemd/70-t605.rules /etc/udev/rules.d/70-t605.rules
install -D -m 0644 systemd/t605.conf /etc/modules-load.d/t605.conf
install -d -m 0755 /etc/t605

# Quote an EnvironmentFile value without changing spaces or shell metacharacters.
quoted=${config//\\/\\\\}
quoted=${quoted//\"/\\\"}
temporary=$(mktemp /etc/t605/service.conf.XXXXXX)
trap 'rm -f -- "$temporary"' EXIT
printf 'T605_CONFIG="%s"\n' "$quoted" > "$temporary"
chmod 0644 "$temporary"
mv -f -- "$temporary" /etc/t605/service.conf

modprobe uinput
systemctl daemon-reload
udevadm control --reload-rules
echo "Installed T605 autostart. Stop any manual driver and reconnect the tablet."
