# uniwill-laptop-mr

[![Made with DeepSeek Harness](https://img.shields.io/badge/Made%20with-DeepSeek%20Harness-4D6BFE?logo=deepseek&logoColor=white)](https://deepseek-harness.github.io/deepseek-harness/guide/quickstart)

Mechanical Revolution (Mechrevo / 机械革命) fork of the Uniwill laptop kernel driver.
Forked to run alongside the mainline `uniwill-laptop` without module-name clashes.

Mainline upstream: https://github.com/Wer-Wolf/uniwill-laptop
(kernel wiki docs: https://docs.kernel.org/next/wmi/devices/uniwill-laptop.html)

**Full sysfs reference: [SYSFS.md](SYSFS.md)** (custom mode, fan tables,
power limits, system switches).

## Differences vs upstream

- Module renamed: `uniwill-laptop.ko` -> **`uniwill-laptop-mr.ko`**
  (load with `modprobe uniwill-laptop-mr` / `insmod uniwill-laptop-mr.ko`)
- Driver names: `uniwill_acpi_mr` / `uniwill-wmi-mr` (avoid clashing with mainline)
- Added DMI entry/descriptor for Mechrevo JIAOLONG Series-X6xR55xK
  (model X6DR57TK, Uniwill ODM)
  - Verified on-device (2026-08): vendor `MECHREVO` + board `JIAOLONG Series-X6xR55xK`;
    model code X6DR57TK, BIOS `X6DR5xxKN` N.1.49MRO58
    (sysfs: sys_vendor=MECHREVO, product=JIAOLONG Series)
  - Exact match (vendor + board) so other Mechrevo models need their own entry/descriptor
- Added DMI entry/descriptor for Mechrevo KUANGSHI-JIGUANG Series-X6xx55xW-B2
  (issue #1, BIOS N.1.25MRO33, project 0x1A)
  - Custom-mode detection follows the OEM GCU service (`0x727` bit6, CUME);
    `0x726` bit7 is still set/cleared alongside it
  - Battery charge modes are enabled for testing; charge limit, silent turbo,
    read-only power input and UFME (`0x751` bit7) remain under test/disabled
- Default JIAOLONG Series-X6xR55xK descriptor enables HWMON + battery +
  platform_profile + silent turbo + FN/super-key lock + fan boost + keyboard
  backlight + NVIDIA cTGP + AC auto boot / USB powershare / charge limit +
  read-only power-input telemetry (custom-mode primitives always exposed);
  TOUCHPAD and LIGHTBAR remain disabled (see touchpad note below)
- WMI GUID / ACPI ID unchanged (`ABBC0F72-...` / `INOU0000`) — hardware matching untouched

## Touchpad note (important)

The EC touchpad toggle bit (0x7A6 bit6) does **not** control the Linux
I2C-HID touchpad device — writing it changes nothing on this machine (verified
2026-08; TUXEDO's own control center hits the same wall). Touchpad enabling/
disabling on Linux is a desktop-layer feature:

- Wayland/GNOME: `gsettings set org.gnome.desktop.peripherals.touchpad send-events 'disabled'`
- X11: `xinput disable <id>` (what TCC uses; works because X filters device events)
- KDE Wayland: system settings touchpad toggle

So the driver does not implement touchpad control at all.

## Build & install

```sh
make
sudo modprobe uniwill-laptop-mr        # DMI entry matches this machine now
# if your machine is not in the table yet: sudo modprobe uniwill-laptop-mr force=1
```

Needs a recent kernel (>= 7.2, matching the upstream this fork now tracks) with headers
installed; build out-of-tree with the standalone Makefile (this repo).
The lightbar rainbow trigger needs `CONFIG_LEDS_TRIGGERS`; the out-of-tree build
does not `select` it, so enable it in your kernel config.

## MR fork features: performance mode (EC 0x751)

`platform_profile` (kernel ABI, picked up by GNOME/KDE power-profiles-daemon):

```
/sys/class/platform-profile/uniwill_acpi_mr/platform_profile   # or legacy /sys/firmware/acpi/platform_profile
```

| profile  | EC 0x751 | meaning |
|----------|----------|---------|
| quiet    | `0xA0`   | 办公 (office) |
| balanced | `0x00`   | 均衡 (balanced) |
| perform. | `0x10`   | 狂暴 (turbo) |
| custom   | (0x00)   | 自定义（0x727 bit6 CUME + 0x726 bit7 + 0x7C6 bit2 表控，0x751 不变）|

- Reading decodes the current EC state; when CUME (0x727 bit6) is
  set the profile reads back as `custom` (measured 2026-08, REPORT 4.6.1).
- Fan boost bit (`0x40`) is an overlay: preserved on both reads and writes when
  switching profiles (measured 2026-08).
- On battery the hotkey never enters `performance` or `custom` (same as Windows).

Silent turbo sub-mode (EC 0x728 bit0, fan capped at 80% in turbo; needs the
console online bit which the driver sets itself):

```
/sys/bus/platform/devices/INOU0000:00/silent_boost     # 0/1, read-write
```

Custom-mode switch (MR fork; full activation chain = 0x706=0x41 master
switch + 0x726 bit7 + 0x727 bit6 + 0x7C5 bit7 independent fan control +
0x7C6 bit2 table control — missing 0x706/0x7C5 makes the EC ignore the
tables):

```
/sys/bus/platform/devices/INOU0000:00/custom_mode      # 0/1, read-write
```

`echo 1 > custom_mode` enters custom mode and applies the cached custom-mode
settings. Until the userspace daemon writes its own `power_limits` /
`fan_tables`, the caches are filled from the built-in safe defaults (PL
75/85/85 W + a mild default fan curve); `echo 0` leaves custom mode and
restores normal fan control.

All four custom-mode nodes below return the driver's in-memory caches, not the
EC registers. The EC clears 0x783-0x785 when custom mode is left, so the power
limits are restored from the cache on every re-entry. TCC and fan sensitivity
are cached from the EC at probe time and written again on each custom-mode
entry; the fan table is written on first entry (or whenever userspace writes
it) and the EC keeps it across custom-mode exits. The values only take effect
while custom mode is active, so reading the cached values in standard mode is
intended. Once they have been written, a hotkey cycle into custom mode does not
need the daemon to re-apply them.

Custom-mode primitives (the fan tables themselves are written by the userspace
daemon; the driver caches and exposes them):

```
/sys/bus/platform/devices/INOU0000:00/power_limits    # "SPL SPPT FPPT" watts -> EC 0x783/784/785 (PL1>=75 also sets VRM 65/120)
/sys/bus/platform/devices/INOU0000:00/tcc_offset      # TCC target temp in °C, 0..127 (bit7=enable) -> EC 0x786; write 0 to disable
/sys/bus/platform/devices/INOU0000:00/fan_sensitivity  # fan curve step interval in ms (100..12700, step 100; bit7=enable) -> EC 0x787
/sys/bus/platform/devices/INOU0000:00/fan_tables      # write: 96 decimals: 48 CPU (up/down/duty*16) + 48 GPU; read: cached raw 0xF00-0xF5F image
```

`fan_sensitivity` mirrors the OEM `ADDR_TimAP_FanSwitchSpeedT100mSec`
(0x787): each unit is 100 ms of settling between duty-curve steps, bit7
enables it, `0` = disabled (OEM safe state). 300 ms = `echo 300 > fan_sensitivity`.

`fan_tables` write format: `up down duty` repeated 16 times for the CPU table,
then 16 times for the GPU table (duty is the raw register value, 0..200 =
percent*2; the driver handles the EC layout: UpT[15]=0xFF sentinel, DownT
shifted by one). Reads return the cached raw 0xF00-0xF5F register image
(UpT/DownT/Duty blocks), not the interleaved write format. The driver clears
the region with the table control bit off, writes both tables and re-enables
the control bit. Note the last three bytes
of the GPU duty window (0xF5D-0xF5F) are the OEM `RamFan1p5` status/control
registers, not duty slots — keep them 0. Quick tests:

```sh
# fan at 100% (temp >= 30°C): 16x(30 20 200) CPU + 16x(30 20 200) GPU
python3 -c "print(' '.join(['30 20 200']*32))" | sudo tee /sys/bus/platform/devices/INOU0000:00/fan_tables
# fan off (0%)：
python3 -c "print(' '.join(['30 20 0']*32))" | sudo tee /sys/bus/platform/devices/INOU0000:00/fan_tables
```

Performance hotkey (WMI event `0xB0`, the physical key next to the power button):

- The driver cycles the profile itself (`quiet -> balanced -> performance`)
  and emits `KEY_F14` for userspace OSDs.
- With `cycle_custom=1` the cycle becomes `quiet -> balanced -> performance ->
  custom` (OEM order: 办公→均衡→狂暴→自定义). It starts disabled so userspace
  can write its own fan tables / power limits first; after that the driver
  applies its cached values on every custom entry:
  ```
  sudo modprobe uniwill-laptop-mr cycle_custom=1     # or echo 1 > /sys/module/uniwill_laptop_mr/parameters/cycle_custom
  ```
- Disable in-driver cycling entirely with `modprobe uniwill-laptop-mr perf_key_auto=0`;
  then only `KEY_F14` is emitted and userspace is expected to write the profile.
- On battery: cycle is limited to `quiet <-> balanced`; `perf_on_battery=1`
  also unlocks performance/custom for the hotkey.

## License

GPL-2.0-or-later, copyright (C) 2025 Armin Wolf. Based on qc71_laptop and tuxedo-drivers.

## Acknowledgements

This project was built with [DeepSeek Harness](https://deepseek-harness.github.io/deepseek-harness/guide/quickstart). The EC
protocol reverse engineering (interop, register semantics, hotkey/light
behavior) and the Linux driver implementation were carried out interactively
with the DeepSeek Harness coding agent; on-device register measurements and
feature validation were performed on the target machine itself.
