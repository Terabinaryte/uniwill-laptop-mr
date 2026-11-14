#!/bin/bash
# typec-monitor.sh — poll the EC's Type-C registers + battery status.
#
# Read-only. Uses the same ACPI method the driver uses (ECRR on \_SB.INOU);
# it never calls ECRW, so it cannot change any EC state.
#
# Registers (see mechrevo_descriptor comment in uniwill-acpi-mr.c):
#   0x7CC  status bits: DC0C / TC1C / TC2C / - / TC1P / TC2P / - / TCSA
#   0x7CD  Type-C port 1 input power, watts   (0x41 = 65 W measured)
#   0x7CE  Type-C port 2 input power, watts
#
# Usage: sudo ./typec-monitor.sh [count] [interval_seconds]
#        defaults: 30 samples, 2 s apart (1 minute)
#
# Plug the charger in while it runs: the port byte should jump to the
# adapter's rating in watts (0x64 = 100 W) and BAT0/status should go to
# "Charging" if the EC accepts it as a source.

set -u

COUNT=${1:-30}
INTERVAL=${2:-2}
ACPI_CALL=/proc/acpi/call

if [ "$(id -u)" -ne 0 ]; then
    echo "need root: sudo $0 $*" >&2
    exit 1
fi
if [ ! -w "$ACPI_CALL" ]; then
    echo "acpi_call not available; try: sudo modprobe acpi_call" >&2
    exit 1
fi

ecrr() { # ecrr <addr> -> value ("0x..")
    echo "\\_SB.INOU.ECRR $1" > "$ACPI_CALL"
    tr -d '\0' < "$ACPI_CALL"
}

batt() {
    local s p
    s=$(cat /sys/class/power_supply/BAT0/status 2>/dev/null) || s="?"
    p=$(cat /sys/class/power_supply/BAT0/power_now 2>/dev/null) || p=""
    if [ -n "$p" ]; then
        printf '%s %sW' "$s" "$((p / 1000000))"
    else
        printf '%s' "$s"
    fi
}

printf '%-9s %-6s %-6s %-6s  %s\n' time 7CC 7CD 7CE "battery (status watts)"
for _ in $(seq 1 "$COUNT"); do
    printf '%-9s %-6s %-6s %-6s  %s\n' \
        "$(date +%T)" "$(ecrr 0x7CC)" "$(ecrr 0x7CD)" "$(ecrr 0x7CE)" "$(batt)"
    sleep "$INTERVAL"
done
