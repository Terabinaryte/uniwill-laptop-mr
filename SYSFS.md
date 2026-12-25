# uniwill-laptop-mr sysfs interface

All attributes live on the platform device node:

```
/sys/bus/platform/devices/INOU0000:00/
```

Reads and writes go straight to EC registers through the kernel regmap.
All switches accept `0`/`1` (also `y`/`n`, `on`/`off` etc., `kstrtobool`).

The register semantics below were reverse-engineered from the OEM
GCUService (JIT-decoded IL + on-device measurements), see
`REPORT_GCUService.md` §4.6.1 in the RE workspace.

---

## Custom mode (MR fork)

Custom mode is the OEM "自定义" profile: the EC runs the fan from the
RamFan1p5 tables (0xF00-0xF5F) instead of its built-in curves. The
full activation chain (measured 2026-08, both Windows A/B and Linux):

```
0x741 bit0  online bit (Set_APExistToEC)   — always set by the driver
0x706 = 0x41  custom master switch (SetCustomModetoEC)  — 0x40 = off
0x726 bit7  auxiliary custom flag (set/cleared with CUME)
0x727 bit6  CUME — custom-mode detection bit (used by the OEM GCU service)
0x7C5 bit7  independent CPU/GPU fan control (SetEcFanControlRespective)
0x7C6 bit2  RamFan1p5 table control
```

> Missing either 0x706=0x41 or 0x7C5 bit7 and the EC ignores the fan
> tables entirely (this was the root cause of "table written, fan does
> not follow" — fixed in commit 8bea69a).

### `custom_mode` — enter / leave custom mode

```
cat custom_mode          # 0/1, 1 = custom mode active (0x727 bit6, CUME)
echo 1 > custom_mode     # enter: full chain + cached settings
echo 0 > custom_mode     # leave: clear all five bits, 0x706=0x40
```

`echo 1` applies the cached custom-mode settings. If no values have been
written yet, the power-limit and fan-table caches are initialized from the
built-in **safe defaults** on that first entry:

- power limits `75 85 85` W (PL1/PL2/PL4 -> EC 0x783/0x784/0x785) and,
  because PL1 >= 75 W, the VRM current limits `65/120` (0x753/0x754) —
  only when `power_limits` has not been written yet;
- a mild default fan curve (CPU starts at 50 °C, full speed at 95 °C;
  GPU a few degrees lower) — only when `fan_tables` has not been written yet.

After that the caches hold either those defaults or the values written by the
daemon, and are reused on later `custom_mode` toggles. `data->pl_valid` /
`data->tables_valid` record that the corresponding cache has been written to
the EC; they are only reset on module unload.

The four custom-mode nodes below return the cached values rather than reading
the EC. This is deliberate: the EC zeroes PL1/PL2/PL4 (0x783-0x785) when custom
mode is left, so the power-limit cache is restored on every re-entry. TCC and
fan-sensitivity caches are seeded from 0x786/0x787 at probe time and written
again on each custom-mode entry. The fan table is written on the first custom
entry (or whenever userspace writes it); the EC keeps the table across
custom-mode exits, so later entries do not rewrite it. The values only take
effect while custom mode is active, so a non-zero readback in standard mode is
not misleading.

`platform_profile` also supports `custom` (same chain), but the legacy
`/sys/firmware/acpi/platform_profile` interface rejects the string with
EINVAL; the class device
`/sys/class/platform-profile/uniwill_acpi_mr/platform_profile` accepts
it. Prefer `custom_mode` for daemon-driven custom profiles.

---

## Performance mode (upstream ABI)

```
/sys/class/platform-profile/uniwill_acpi_mr/platform_profile
```

| profile  | EC 0x751 | meaning |
|----------|----------|---------|
| quiet    | `0xA0`   | 办公 (office) |
| balanced | `0x00`   | 均衡 (balanced) |
| perform. | `0x10`   | 狂暴 (turbo) |
| custom   | (unchanged) | 自定义 (0x727 bit6 CUME + tables) |

Fan boost (0x751 bit6) is an overlay, preserved across switches.

---

## Custom-mode primitives

```
power_limits    "SPL SPPT FPPT" watts -> EC 0x783/0x784/0x785
                (PL1 >= 75 also sets VRM 65/120 on 0x753/0x754)
tcc_offset      TCC target temp °C 0..127 -> EC 0x786 = target|0x80
                (write 0 to disable)
fan_sensitivity fan curve step interval ms (100..12700, step 100)
                -> EC 0x787 = (ms/100)|0x80; 0 = disabled
fan_tables      96 decimals: 48 CPU + 48 GPU, each (up down duty)*16
                -> EC 0xF00-0xF5F (duty is raw, 0..200 = %*2)
```

All four nodes return the driver's cached values. `fan_tables` reads back the
cached raw 0xF00-0xF5F register image (UpT/DownT/Duty blocks); the store path
accepts the interleaved `(up down duty)*16` format documented below.

`fan_tables` write sequence (same as OEM `SetFanTable`):

1. enable independent fan control (0x7C5 bit7)
2. clear table control (0x7C6 bit2)
3. zero the 0xF00-0xF5F region
4. write both tables
5. set table control (0x7C6 bit2)

> The last three bytes of the GPU duty window (0xF5D-0xF5F) are OEM
> `RamFan1p5` status/control registers, **not** duty slots — keep them 0.

Quick tests:

```sh
# fan at 100% (temp >= 30°C)
python3 -c "print(' '.join(['30 20 200']*32))" | sudo tee .../fan_tables
# fan off (0%)
python3 -c "print(' '.join(['30 20 0']*32))" | sudo tee .../fan_tables
```

---

## Switch attributes: naming and meaning

The attributes are named after **what they are**, not after the vendor label of
the EC bit. Earlier versions appended `_toggle_enable` to every switch, which
explained nothing: some switches are plain **levels** (the bit *is* the state),
others keep a **status** bit plus a separate **trigger** bit. The suffix was
dropped upstream in `e013d06` ("Rework keyboard-related functions") and this
fork follows.

| attribute | register / bit | kind | `1` means |
|---|---|---|---|
| `fn_lock` | 0x74E bit4 | level | Fn lock active (Fn row = media keys) |
| `fan_boost` | 0x751 bit6 | level | both fans pinned to 100% (measured) |
| `silent_boost` | 0x728 bit0 | level | fan capped at 80% in turbo |
| `copilot_key_toggle_enable` | 0x728 bit2 | level | Copilot key locked |
| `ac_auto_boot` | 0x726 bit3 | level | auto power-on when AC is connected |
| `usb_powershare_high` | 0x767 bit4 | level ¹ | keep powering USB ports while off/hibernating |
| `super_key_enable` | 0x768 bit0 (**inverted**) + 0x767 bit0 trigger | status + trigger | Win key locked |
| `touchpad_toggle_enable` | 0x7A6 bit6 (inverted) | level | touchpad toggle **enabled** — *not exposed on this machine*, see note |

¹ It sits in the trigger byte (0x767) but behaves as a persistent level —
unlike `super_key_enable`, whose trigger bit self-clears.

> `fan_boost` (0x751 bit6) is an **overlay on the fan mode byte**, not a fourth
> profile: it combines with quiet/balanced/performance/custom, and the driver
> already preserves it across profile switches. Write it as a level — the store
> read-modify-writes that one bit, so it never disturbs the mode bits
> (turbo 0x10 / user 0x80). The EC additionally has a 0x767 bit2 trigger that
> *flips* the bit (that is what the keyboard hotkey uses); this driver does not
> use it, because a level write is idempotent.
> OEM equivalent: `SetFanBoost(status)` → `b | 0x40` / `b & ~0x40`.
>
> Note `fan_boost` (0x751 bit6) and `silent_boost` (0x728 bit0) are two
> different, unrelated features.
>
> **Measured on the reference machine** (on AC, fans near idle), toggling the
> bit and sampling the driver's own hwmon channels:
>
> | `fan_boost` | `pwm1` / `pwm2` | `fan1_input` / `fan2_input` |
> |---|---|---|
> | 0 | 128 / 128 (50%) | 2796 / 2833 rpm |
> | 1 | **255 / 255 (100%)** | **4697 / 4739 rpm** |
>
> So the bit really does pin **both** fans to full speed — this is the
> "FanBoost" switch the OEM console offers. (`EC_FAN_ANALYSIS.md` had labelled
> the 200/255 = 100% duty row "FanBoost" tentatively and attributed it to
> conditions `#17/#07`; the effect was right, the trigger is this bit.)

Read/write with the node that matches the name:

```sh
cat .../ac_auto_boot              # 0/1
echo 1 | sudo tee .../ac_auto_boot
```

These mirror the OEM `SetCopilotKey` / `UserSetAcRecoverySwitch` /
`USB_Charger_ON|OFF` (JIT-decoded IL, tokens 0x06001194 / 0x06001198 /
0x060011C2|C3).

> `ac_auto_boot` (0x726 bit3) lives in the same byte as the custom-mode flag
> (0x726 bit7) — bit operations are independent.
> `usb_powershare_high` (0x767 bit4) shares the trigger byte with the
> super-key lock trigger (bit0) etc.
>
> ⚠️ `ac_auto_boot` and `usb_powershare_high` are **mutually exclusive**
> (upstream ABI: *"Enabling both AC auto boot and USB powershare at the same
> time is not supported"*).
>
> `touchpad_toggle_enable` and `breathing_in_suspend` are implemented but their
> `UNIWILL_FEATURE_*` bits are **off** in this machine's descriptor, so the
> nodes do not exist here (`is_visible`). The touchpad bit does not drive the
> Linux I2C-HID touchpad anyway — see the touchpad note in README.md.
>
> The lightbar rainbow animation is no longer a sysfs attribute; enable it by
> selecting the `uniwill-rainbow` LED trigger, e.g.
> `echo uniwill-rainbow | sudo tee /sys/class/leds/uniwill_acpi_mr:rgb:status/trigger`
> (that LED exists only when the descriptor has the LIGHTBAR feature).

---

## Keyboard backlight (MR fork)

The backlight is a standard LED class device, **not** a sysfs attribute:

```
/sys/class/leds/uniwill_acpi_mr:rgb:kbd_backlight/   # RGB, single zone
    brightness          0..4          overall level (0 = off)
    multi_intensity     "R G B"       per channel, 0..50 (50 = full)
```

`0x000000` is rejected by the EC (it means "restore the factory color"), so the
driver writes `1 1 1` instead — use `brightness = 0` to actually turn the light
off. EC registers: `0x769/0x76A/0x76B` = R/G/B, `0x78C` bit5-7 = brightness,
bit4 = apply, bit1 = power off.

Two effect bits are exposed as attributes (REPORT 4.11):

| attribute | register | values |
|---|---|---|
| `kbd_effect` | `0x767` bit7 (rainbow) + `0x7C5` bits2-0 (breath) | `static`, `rainbow`, `breath` |
| `kbd_breath` | `0x7C5` bits2-0 | `0..4` (0 = off) |

```
echo rainbow > kbd_effect      # firmware rainbow animation
echo breath  > kbd_effect      # breathing, index kept/defaults to 1
echo 3 > kbd_breath            # breathing index 1..4 (0 = off)
echo static  > kbd_effect      # back to the static color, re-latched
```

> `0x7C5` bit7 is the fan-table control bit (`SPLIT_TABLES`), so the driver
> always read-modify-writes bits2-0 and never touches bit7.

---

## Power input: barrel DC + USB-C (MR fork)

Read-only telemetry for the input path. These nodes exist when the descriptor
sets `UNIWILL_FEATURE_POWER_INPUT` (this machine does); nothing here writes
`0x7CC` or the upstream `usb_c_power_priority` bit.

| attribute | source | meaning |
|---|---|---|
| `dc_present` | `0x7CC` bit0 (DC0C) | barrel DC socket has an adapter |
| `adapter_power` | `0x49F` bits3-6 | rated watts of the barrel adapter; `0` when `dc_present` is 0 |
| `usb_c1_power` | `0x7CD` | port 1 negotiated input power, watts |
| `usb_c2_power` | `0x7CE` | port 2 negotiated input power, watts |
| `usb_c1_online` | `0x7CC` bit4 (TC1P) | port 1 accepted as system power |
| `usb_c2_online` | `0x7CC` bit5 (TC2P) | port 2 accepted as system power |

```sh
cd /sys/bus/platform/devices/INOU0000:00
for f in dc_present adapter_power usb_c1_power usb_c2_power usb_c1_online usb_c2_online; do
        printf '%-16s %s\n' "$f" "$(cat $f)"
done
```

Reading these:

- **`usb_c*_power` is negotiated/available wattage, not the actual draw.**
  A 65 W USB-C adapter reads `65` while a meter in series shows 0 A — the EC
  refuses to take power from it. UCSI (`ucsi-source-psy-USBC000:00N`) reports
  the same watts; what it does not report is whether the EC accepted the port.
- **`usb_c*_online` is that acceptance bit.** Measured 2026-09: a 65 W adapter
  leaves it 0, a 100 W one sets it, and re-plugging the 65 W adapter does not
  change that — it follows an EC power threshold between 65 W and 100 W, not
  the PD contract. So UCSI can say `online=1 / Charging` while this reads 0.
- **`dc_present` is the barrel socket only.** Total AC (barrel *or* USB-C) is
  the standard `power_supply` view: `BAT0` / the Mains device.
- **`adapter_power` is a lookup of the EC's code**, not a measurement:
  `0→330 8→230 16→180 24→150 32→120 40→90 48→65 56→40 64→280 72→210 80→250
  88→420 96→240`, unknown codes → 150 (the OEM service's fallback). Code 0
  is also the "no adapter" value on this EC, which is why the node reports 0
  whenever `dc_present` is 0.
- `0x7CC` bits 1/2 (TC1C/TC2C) are **not** exposed: the OEM treats TC1C|TC2C
  as "Type-C charging", but this machine has never been observed setting them
  from a valid source (the one run that did used a self-referential bench
  supply and was discarded). bit7 (TCSA) is maintained by the EC itself.

---

## NVIDIA cTGP / Dynamic Boost

Enabled on this machine (`UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL`):

```
/sys/bus/platform/devices/INOU0000:00/ctgp_offset    # 0..255, watts
```

This is not an absolute GPU power limit. It is the configurable TGP offset
added on top of the GPU's base TGP (EC 0x744). Base TGP, max TGP and therefore
the maximum offset are device/GPU-specific and enforced by the EC/VBIOS; the
driver does not hardcode values such as 115 W (RTX 5060/5070) or 140 W
(RTX 5070 Ti).

Dynamic Boost shares the same max TGP ceiling, so:

```
base TGP + ctgp_offset + Dynamic Boost <= max TGP
```

Writing the maximum offset leaves no window for Dynamic Boost (the GPU is
always prioritized); writing 0 gives Dynamic Boost the full remaining window.
At probe the driver also initialises the internal TPP/DB registers
(`0x745=255`, `0x746=25`) and enables the cTGP/DB control bits (`0x743`
bits 0..2); these are not user-facing.

The same `0x743`-`0x747` range is also `MYFAN2 L1-L5 PWM` in the vendor EC
spec; this fork does not use the MYFAN2 user-PWM interface.

Check the device limits with `nvidia-smi -q -d POWER` (or
`nvidia-smi --query-gpu=power.default_limit,power.max_limit --format=csv`).

---

## Other attributes

```
ctgp_offset                NVIDIA cTGP offset (see above)
breathing_in_suspend       lightbar (feature off on this machine)
```

---

## Module parameters

| param | default | meaning |
|---|---|---|
| `force` | 0 | load without DMI match |
| `perf_key_auto` | 1 | handle the performance hotkey in-driver (cycle profile) |
| `cycle_custom` | 0 | hotkey cycle includes custom: 办公→均衡→狂暴→自定义 |
| `perf_on_battery` | 0 | allow performance/custom on battery |
