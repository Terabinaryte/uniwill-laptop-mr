// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Linux driver for Uniwill notebooks.
 *
 * Special thanks go to Pőcze Barnabás, Christoffer Sandberg and Werner Sembach
 * for supporting the development of this driver either through prior work or
 * by answering questions regarding the underlying ACPI and WMI interfaces.
 *
 * Copyright (C) 2025 Armin Wolf <W_Armin@gmx.de>
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/acpi.h>
#include <linux/array_size.h>
#include <linux/bits.h>
#include <linux/bitfield.h>
#include <linux/cleanup.h>
#include <linux/ctype.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/device/driver.h>
#include <linux/dmi.h>
#include <linux/errno.h>
#include <linux/fixp-arith.h>
#include <linux/hwmon.h>
#include <linux/hwmon-sysfs.h>
#include <linux/init.h>
#include <linux/input.h>
#include <linux/input/sparse-keymap.h>
#include <linux/kernel.h>
#include <linux/kstrtox.h>
#include <linux/leds.h>
#include <linux/led-class-multicolor.h>
#include <linux/limits.h>
#include <linux/list.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/platform_device.h>
#include <linux/platform_profile.h>
#include <linux/pm.h>
#include <linux/power_supply.h>
#include <linux/printk.h>
#include <linux/regmap.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/types.h>
#include <linux/units.h>

#include <acpi/battery.h>

#include "uniwill-wmi-mr.h"

#define EC_ADDR_BAT_POWER_UNIT_1	0x0400

#define EC_ADDR_BAT_POWER_UNIT_2	0x0401

#define EC_ADDR_BAT_DESIGN_CAPACITY_1	0x0402

#define EC_ADDR_BAT_DESIGN_CAPACITY_2	0x0403

#define EC_ADDR_BAT_FULL_CAPACITY_1	0x0404

#define EC_ADDR_BAT_FULL_CAPACITY_2	0x0405

#define EC_ADDR_BAT_DESIGN_VOLTAGE_1	0x0408

#define EC_ADDR_BAT_DESIGN_VOLTAGE_2	0x0409

#define EC_ADDR_BAT_STATUS_1		0x0432
#define BAT_DISCHARGING			BIT(0)

#define EC_ADDR_BAT_STATUS_2		0x0433

#define EC_ADDR_BAT_CURRENT_1		0x0434

#define EC_ADDR_BAT_CURRENT_2		0x0435

#define EC_ADDR_BAT_REMAIN_CAPACITY_1	0x0436

#define EC_ADDR_BAT_REMAIN_CAPACITY_2	0x0437

#define EC_ADDR_BAT_VOLTAGE_1		0x0438

#define EC_ADDR_BAT_VOLTAGE_2		0x0439

#define EC_ADDR_CPU_TEMP		0x043E

#define EC_ADDR_GPU_TEMP		0x044F

#define EC_ADDR_SYSTEM_ID		0x0456
#define HAS_GPU				BIT(7)

#define EC_ADDR_MAIN_FAN_RPM_1		0x0464

#define EC_ADDR_MAIN_FAN_RPM_2		0x0465

#define EC_ADDR_SCREEN_STATUS		0x0466
#define SCREEN_SUSPENDED		BIT(6)

#define EC_ADDR_SECOND_FAN_RPM_1	0x046C

#define EC_ADDR_SECOND_FAN_RPM_2	0x046D

#define EC_ADDR_DEVICE_STATUS		0x047B
#define WIFI_STATUS_ON			BIT(7)
/* BIT(5) is also unset depending on the rfkill state (bluetooth?) */

#define EC_ADDR_BAT_ALERT		0x0494

#define EC_ADDR_BAT_CYCLE_COUNT_1	0x04A6

#define EC_ADDR_BAT_CYCLE_COUNT_2	0x04A7

#define EC_ADDR_OEM_9			0x0726
#define AC_AUTO_BOOT_ENABLE		BIT(3)

#define EC_ADDR_PROJECT_ID		0x0740
#define PROJECT_ID_NONE			0x00
#define PROJECT_ID_GI			0x01
#define PROJECT_ID_GJ			0x02
#define PROJECT_ID_GK			0x03
#define PROJECT_ID_GICN			0x04
#define PROJECT_ID_GJCN			0x05
#define PROJECT_ID_GK5CN_X		0x06
#define PROJECT_ID_GK7CN_S		0x07
#define PROJECT_ID_GK7CPCS_GK5CQ7Z	0x08
#define PROJECT_ID_PF			0x09
#define PROJECT_ID_GK5CP_4X_5X_6X	0x0A
#define PROJECT_ID_IDP			0x0B
#define PROJECT_ID_IDY_6Y		0x0C
#define PROJECT_ID_IDY_7Y		0x0D
#define PROJECT_ID_PF4MU_PF4MN_PF5MU	0x0E
#define PROJECT_ID_CML_GAMING		0x0F
#define PROJECT_ID_GK7NXXR		0x10
#define PROJECT_ID_GM5MU1Y		0x11
#define PROJECT_ID_PH4TRX1		0x12
#define PROJECT_ID_PH4TUX1		0x13
#define PROJECT_ID_PH4TQX1		0x14
#define PROJECT_ID_PH6TRX1		0x15
#define PROJECT_ID_PH6TQXX		0x16
#define PROJECT_ID_PHXAXXX		0x17
#define PROJECT_ID_PHXPXXX		0x18

#define EC_ADDR_AP_OEM			0x0741
#define	ENABLE_MANUAL_CTRL		BIT(0)
#define ITE_KBD_EFFECT_REACTIVE		BIT(3)
#define FAN_ABNORMAL			BIT(5)

#define EC_ADDR_SUPPORT_5		0x0742
#define FAN_TURBO_SUPPORTED		BIT(4)
#define FAN_SUPPORT			BIT(5)

#define EC_ADDR_CTGP_DB_CTRL		0x0743
#define CTGP_DB_GENERAL_ENABLE		BIT(0)
#define CTGP_DB_DB_ENABLE		BIT(1)
#define CTGP_DB_CTGP_ENABLE		BIT(2)

#define EC_ADDR_CTGP_DB_CTGP_OFFSET	0x0744

#define EC_ADDR_CTGP_DB_TPP_OFFSET	0x0745

#define EC_ADDR_CTGP_DB_DB_OFFSET	0x0746

#define EC_ADDR_LIGHTBAR_AC_CTRL	0x0748
#define LIGHTBAR_APP_EXISTS		BIT(0)
#define LIGHTBAR_POWER_SAVE		BIT(1)
#define LIGHTBAR_S0_OFF			BIT(2)	/* Also disables animations */
#define LIGHTBAR_S3_OFF			BIT(3)	/* No breathing animation when in s2ram */
#define LIGHTBAR_MODERN_STANDBY_ON	BIT(6)	/* Breathing animation when in s2idle */
#define LIGHTBAR_WELCOME		BIT(7)	/* Rainbow animation */

#define EC_ADDR_LIGHTBAR_AC_RED		0x0749

#define EC_ADDR_LIGHTBAR_AC_GREEN	0x074A

#define EC_ADDR_LIGHTBAR_AC_BLUE	0x074B

#define EC_ADDR_BIOS_OEM		0x074E
#define FN_LOCK_STATUS			BIT(4)

#define EC_ADDR_MANUAL_FAN_CTRL		0x0751
#define FAN_LEVEL_MASK			GENMASK(2, 0)
#define FAN_MODE_TURBO			BIT(4)
#define FAN_MODE_HIGH			BIT(5)
#define FAN_MODE_BOOST			BIT(6)
#define FAN_MODE_USER			BIT(7)

/* Silient/Turbo sub-mode: 1 = silent turbo (fan capped at 80%), 0 = full power.
 * Only honored when the console is online (EC_ADDR_AP_OEM ENABLE_MANUAL_CTRL). */
#define EC_ADDR_SILENT_TURBO		0x0728
#define SILENT_TURBO_ENABLE		BIT(0)
/* MR fork: Copilot key lock (SetCopilotKey, REPORT 4.6.1): 1 = locked. */
#define COPILOT_KEY_LOCK		BIT(2)

/* MR fork: custom mode (measured 2026-08, see REPORT 4.6.1).
 * The OEM GCU service detects custom mode from 0x727 bit6 (CUME); its
 * SetFanMode() also sets/clears 0x726 bit7 alongside it. Use 0x727 bit6 for
 * detection and keep 0x726 bit7 in sync when entering/leaving custom mode.
 */
#define EC_CUSTOM_MODE_ENABLE		BIT(7)
/* MR fork: power-on after AC re-insert (UserSetAcRecoverySwitch, REPORT
 * 4.6.1): 1 = auto power-on when AC is connected. */
#define AC_RECOVERY_ENABLE		BIT(3)
#define EC_ADDR_AP_CUSTOM_LIGHT		0x0727
#define AP_CUSTOM_LIGHT_ENABLE		BIT(6)

/* MR fork: custom-mode master switch (SetCustomModetoEC, JIT-decoded IL).
 * Whole-byte write: 0x41 enables custom mode, 0x40 disables (0x40 base +
 * bit0 = custom on). Used together with the 0x726/0x727 flags and the
 * fan tables; without it the EC ignores the RamFan1p5 tables. */
#define EC_ADDR_AP_BIOS_CONTROL		0x0706
#define AP_BIOS_CUSTOM_MODE_ON		0x41
#define AP_BIOS_CUSTOM_MODE_OFF		0x40

/* MR fork: VRM current limits (SetCpuVrmCurrentLimit): written once when
 * PL1 >= 75 W, NOT reverted when leaving custom mode (measured 2026-08). */
#define EC_ADDR_VRM_SPL			0x0753
#define EC_ADDR_VRM_SPPT		0x0754

#define EC_ADDR_PWM_1			0x075B

#define EC_ADDR_PWM_2			0x075C

/* Unreliable */
#define EC_ADDR_SUPPORT_1		0x0765
#define AIRPLANE_MODE			BIT(0)
#define GPS_SWITCH			BIT(1)
#define OVERCLOCK			BIT(2)
#define MACRO_KEY			BIT(3)
#define SHORTCUT_KEY			BIT(4)
#define SUPER_KEY_LOCK			BIT(5)
#define LIGHTBAR			BIT(6)
#define FAN_BOOST			BIT(7)

#define EC_ADDR_SUPPORT_2		0x0766
#define SILENT_MODE			BIT(0)
#define USB_CHARGING			BIT(1)
#define RGB_KEYBOARD			BIT(2)
#define CHINA_MODE			BIT(5)
#define MY_BATTERY			BIT(6)

#define EC_ADDR_TRIGGER			0x0767
#define TRIGGER_SUPER_KEY_LOCK		BIT(0)
#define TRIGGER_LIGHTBAR		BIT(1)
#define TRIGGER_FAN_BOOST		BIT(2)
#define TRIGGER_SILENT_MODE		BIT(3)
#define TRIGGER_USB_CHARGING		BIT(4)
/* MR fork: charge USB ports while the system is off (USB_Charger_ON/OFF,
 * REPORT 4.6.1): 1 = charging enabled in S5. */
#define USB_CHARGE_S5_ENABLE		BIT(4)
#define RGB_APPLY_COLOR			BIT(5)
#define RGB_LOGO_EFFECT			BIT(6)
#define RGB_RAINBOW_EFFECT		BIT(7)

#define EC_ADDR_SWITCH_STATUS		0x0768
#define SUPER_KEY_LOCK_STATUS		BIT(0)
#define LIGHTBAR_STATUS			BIT(1)
#define FAN_BOOST_STATUS		BIT(2)
#define MACRO_KEY_STATUS		BIT(3)
#define MY_BAT_POWER_BAT_STATUS		BIT(4)

#define EC_ADDR_RGB_RED			0x0769

#define EC_ADDR_RGB_GREEN		0x076A

#define EC_ADDR_RGB_BLUE		0x076B

#define EC_ADDR_ROMID_START		0x0770
#define ROMID_LENGTH			14

#define EC_ADDR_ROMID_EXTRA_1		0x077E

#define EC_ADDR_ROMID_EXTRA_2		0x077F

#define EC_ADDR_BIOS_OEM_2		0x0782
#define FAN_V2_NEW			BIT(0)
#define FAN_QKEY			BIT(1)
#define FAN_TABLE_OFFICE_MODE		BIT(2)
#define FAN_V3				BIT(3)
#define DEFAULT_MODE			BIT(4)
#define ENABLE_CHINA_MODE		BIT(6)

#define EC_ADDR_PL1_SETTING		0x0783

#define EC_ADDR_PL2_SETTING		0x0784

#define EC_ADDR_PL4_SETTING		0x0785

#define EC_ADDR_FAN_DEFAULT		0x0786
#define FAN_CURVE_LENGTH		5

/* RamFan1p5: fan switching speed / sensitivity
 * (ADDR_TimAP_FanSwitchSpeedT100mSec in the OEM ECSpec, 0x787):
 * low 7 bits = step interval n x 100 ms (n = 1..127), bit7 = enable;
 * 0x00 = disabled (safe state). Same bit7-enable design as EC_ADDR_FAN_DEFAULT.
 * Measured 2026-08: 300 ms -> 0x83 is honored by the EC. */
#define EC_ADDR_FAN_SWITCH_SPEED		0x0787
#define FAN_SWITCH_SPEED_ENABLE			BIT(7)
#define FAN_SWITCH_SPEED_MASK			GENMASK(6, 0)

#define EC_ADDR_KBD_STATUS		0x078C
/* Unreliable on some models, use the device descriptor instead. */
#define KBD_WHITE_ONLY			BIT(0)
#define KBD_POWER_OFF			BIT(1)
#define KBD_TURBO_LEVEL_MASK		GENMASK(3, 2)
#define KBD_APPLY			BIT(4)
#define KBD_BRIGHTNESS_MASK		GENMASK(7, 5)

#define EC_ADDR_FAN_CTRL		0x078E
#define FAN3P5				BIT(1)
#define CHARGING_PROFILE		BIT(3)
#define UNIVERSAL_FAN_CTRL		BIT(6)

#define EC_ADDR_BIOS_OEM_3		0x07A3
#define FAN_REDUCED_DURY_CYCLE		BIT(5)
#define FAN_ALWAYS_ON			BIT(6)

#define EC_ADDR_BIOS_BYTE		0x07A4
#define FN_LOCK_SWITCH			BIT(3)

#define EC_ADDR_OEM_3			0x07A5
#define POWER_LED_MASK			GENMASK(1, 0)
#define POWER_LED_LEFT			0x00
#define POWER_LED_BOTH			0x01
#define POWER_LED_NONE			0x02
#define FAN_QUIET			BIT(2)
#define OVERBOOST			BIT(4)
#define HIGH_POWER			BIT(7)

#define EC_ADDR_OEM_4			0x07A6
#define OVERBOOST_DYN_TEMP_OFF		BIT(1)
#define CHARGING_PROFILE_MASK		GENMASK(5, 4)
#define CHARGING_PROFILE_HIGH_CAPACITY	0x00
#define CHARGING_PROFILE_BALANCED	0x01
#define CHARGING_PROFILE_STATIONARY	0x02
#define TOUCHPAD_TOGGLE_OFF		BIT(6)

#define EC_ADDR_CHARGE_CTRL		0x07B9
#define CHARGE_CTRL_MASK		GENMASK(6, 0)
#define CHARGE_CTRL_REACHED		BIT(7)

/* MR fork: fan independent control (SetEcFanControlRespective, JIT-decoded IL):
 * bit7 = separate CPU/GPU fan tables ("FanControlRespective" in the table
 * JSON). Missing bit => the EC ignores the RamFan1p5 tables entirely
 * (measured 2026-08: with 0x7C6 + 96 table bytes but no 0x7C5 bit7 the fan
 * does not follow the table; setting 0x7C5 bit7 makes it work immediately).
 * Write sequence: read-modify-write, preserve low 7 bits. */
#define EC_ADDR_UNIVERSAL_FAN_CTRL	0x07C5
#define SPLIT_TABLES			BIT(7)
/* MR fork: bits 2..0 of 0x7C5 hold the keyboard breathing index (1..4,
 * 0 = off). The register is shared with the fan-table control bit above,
 * so every write is a read-modify-write. */
#define KBD_BREATH_MASK			GENMASK(2, 0)

#define EC_ADDR_AP_OEM_6		0x07C6
#define ENABLE_UNIVERSAL_FAN_CTRL	BIT(2)
#define BATTERY_CHARGE_FULL_OVER_24H	BIT(3)
#define BATTERY_ERM_STATUS_REACHED	BIT(4)

#define EC_ADDR_USB_C_POWER_PRIORITY	0x07CC
#define USB_C_POWER_PRIORITY		BIT(7)

/* MR fork: on this firmware the same byte is the Type-C / DC status register
 * (DSDT \_SB.INOU field layout, offset 0x7CC):
 *   bit0 DC0C   barrel DC present
 *   bit1 TC1C   port 1 "charging" (OEM code tests TC1C|TC2C, unverified here)
 *   bit2 TC2C   port 2 "charging"
 *   bit4 TC1P   port 1 accepted as system power (measured 2026-09: a 65 W
 *               adapter does not set it, a 100 W one does; it follows an EC
 *               power threshold, not the PD contract)
 *   bit5 TC2P   port 2 accepted as system power
 *   bit7 TCSA   set by the EC itself (099E2: ORL A,#80)
 * 0x7CD/0x7CE are the negotiated (not actual) input power of port 1/2 in
 * watts; 0x49F bits 3..6 are the barrel adapter's wattage code. */
#define EC_ADDR_TYPEC_STATUS		EC_ADDR_USB_C_POWER_PRIORITY
#define TYPEC_DC_PRESENT		BIT(0)
#define TYPEC_PORT1_SOURCE		BIT(4)
#define TYPEC_PORT2_SOURCE		BIT(5)

#define EC_ADDR_USB_C1_POWER		0x07CD
#define EC_ADDR_USB_C2_POWER		0x07CE

#define EC_ADDR_ADAPTER_WATT		0x049F
#define ADAPTER_WATT_MASK		GENMASK(6, 3)

/* Same bits as EC_ADDR_LIGHTBAR_AC_CTRL except LIGHTBAR_S3_OFF and LIGHTBAR_MODERN_STANDBY_ON */
#define EC_ADDR_LIGHTBAR_BAT_CTRL	0x07E2

#define EC_ADDR_LIGHTBAR_BAT_RED	0x07E3

#define EC_ADDR_LIGHTBAR_BAT_GREEN	0x07E4

#define EC_ADDR_LIGHTBAR_BAT_BLUE	0x07E5

#define EC_ADDR_CPU_TEMP_END_TABLE	0x0F00

#define EC_ADDR_CPU_TEMP_START_TABLE	0x0F10

#define EC_ADDR_CPU_FAN_SPEED_TABLE	0x0F20

#define EC_ADDR_GPU_TEMP_END_TABLE	0x0F30

#define EC_ADDR_GPU_TEMP_START_TABLE	0x0F40

#define EC_ADDR_GPU_FAN_SPEED_TABLE	0x0F50

/* RamFan1p5 table status/control tail: the last three bytes of the GPU duty
 * window (0xF50-0xF5F) are NOT duty slots. OEM RefreshDefaultFanTable writes
 * 0xF5D=0xFD + 0xF5E=0xC9 (+0xF5F) to make the EC reload the factory table
 * back into 0xF00-0xF5C. Do not clobber them with GPU duty values. */
#define EC_ADDR_RAMFAN1P5_TABLE_STATUS1	0x0F5D
#define EC_ADDR_RAMFAN1P5_TABLE_STATUS2	0x0F5E
#define EC_ADDR_RAMFAN1P5_TABLE_CTRL	0x0F5F

/*
 * Those two registers technically allow for manual fan control,
 * but are unstable on some models and are likely not meant to
 * be used by applications as they are only accessible when using
 * the WMI interface.
 */
#define EC_ADDR_PWM_1_WRITEABLE		0x1804

#define EC_ADDR_PWM_2_WRITEABLE		0x1809

#define DRIVER_NAME	"uniwill_acpi_mr"

/*
 * The OEM software always sleeps up to 6 ms after reading/writing EC
 * registers, so we emulate this behaviour for maximum compatibility.
 */
#define UNIWILL_EC_DELAY_US	6000

#define PWM_MAX			200
#define FAN_TABLE_LENGTH	16

#define LED_CHANNELS		3

#define KBD_LED_CHANNELS	3
#define KBD_LED_MAX_INTENSITY	50

#define UNIWILL_FEATURE_FN_LOCK			BIT(0)
#define UNIWILL_FEATURE_SUPER_KEY		BIT(1)
#define UNIWILL_FEATURE_TOUCHPAD_TOGGLE		BIT(2)
#define UNIWILL_FEATURE_LIGHTBAR		BIT(3)
#define UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT	BIT(4)
/* Mutually exclusive with the charge limit feature */
#define UNIWILL_FEATURE_BATTERY_CHARGE_MODES	BIT(5)
#define UNIWILL_FEATURE_CPU_TEMP		BIT(6)
#define UNIWILL_FEATURE_GPU_TEMP		BIT(7)
#define UNIWILL_FEATURE_PRIMARY_FAN		BIT(8)
#define UNIWILL_FEATURE_SECONDARY_FAN		BIT(9)
#define UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL	BIT(10)
#define UNIWILL_FEATURE_USB_C_POWER_PRIORITY	BIT(11)
#define UNIWILL_FEATURE_KEYBOARD_BACKLIGHT	BIT(12)
#define UNIWILL_FEATURE_AC_AUTO_BOOT		BIT(13)
#define UNIWILL_FEATURE_USB_POWERSHARE		BIT(14)
/* MR fork: additions on top of the upstream set */
#define UNIWILL_FEATURE_PLATFORM_PROFILE	BIT(15)
#define UNIWILL_FEATURE_SILENT_TURBO		BIT(16)
#define UNIWILL_FEATURE_FAN_BOOST		BIT(17)
#define UNIWILL_FEATURE_POWER_INPUT		BIT(18)

enum usb_c_power_priority_options {
	USB_C_POWER_PRIORITY_CHARGING = 0,
	USB_C_POWER_PRIORITY_PERFORMANCE,
};

struct uniwill_data {
	struct device *dev;
	acpi_handle handle;
	struct regmap *regmap;
	unsigned int features;
	u8 project_id;
	struct acpi_battery_hook hook;
	struct mutex battery_lock;	/* Protects the list of currently registered batteries */
	union {
		struct {
			/* Protects writes to last_charge_type */
			struct mutex charge_type_lock;
			enum power_supply_charge_type last_charge_type;
		};
		unsigned int last_charge_ctrl;
	};
	bool last_fn_lock_state;
	bool last_super_key_enable_state;
	bool last_touchpad_toggle_enable_state;
	bool last_usb_powershare_high_state;
	struct mutex super_key_lock;	/* Protects the toggling of the super key lock state */
	struct list_head batteries;
	struct mutex led_lock;		/* Protects writes to the lightbar registers */
	u8 lightbar_max_intensity;
	struct led_classdev_mc led_mc_cdev;
	struct mc_subled led_mc_subled_info[LED_CHANNELS];
	bool kbd_led_single_color;
	u8 kbd_led_max_brightness;
	unsigned int last_kbd_status;
	struct mutex kbd_effect_lock;	/* Protects the keyboard effect bits */
	union {
		struct {
			/* Protects writes to the RGB keyboard backlight registers */
			struct mutex kbd_rgb_led_lock;
			struct led_classdev_mc kbd_led_mc_cdev;
			struct mc_subled kbd_led_mc_subled_info[KBD_LED_CHANNELS];
		};
		struct led_classdev kbd_led_cdev;
	};
	struct mutex input_lock;	/* Protects input sequence during notify */
	struct input_dev *input_device;
	struct device *profile_dev;	/* platform profile class device (MR fork) */
	struct notifier_block nb;
	/* MR fork: cached custom-mode values. The sysfs attributes below return
	 * these caches instead of reading the EC: the EC clears PL1/2/4 when
	 * custom mode is left, and the values are only applied while custom
	 * mode is active. pl_valid/tables_valid are set once the cache contains
	 * values that were actually written to the EC.
	 */
	bool pl_valid;
	bool tables_valid;
	u8 pl1, pl2, pl4;
	u8 tcc_offset;		/* raw 0x786 value, bit7 = enable */
	u8 fan_sensitivity;	/* raw 0x787 value, bit7 = enable */
	u8 fan_tables[96];	/* cached raw 0xF00-0xF5F register image */
	struct mutex custom_lock; /* Protects cached custom-mode values */
	struct mutex usb_c_power_priority_lock; /* Protects dependent bit write and state safe */
	enum usb_c_power_priority_options last_usb_c_power_priority_option;
};

struct uniwill_battery_entry {
	struct list_head head;
	struct power_supply *battery;
};

struct uniwill_device_descriptor {
	unsigned int features;
	bool kbd_led_single_color;
	u8 kbd_led_max_brightness;
	u8 lightbar_max_intensity;
	/* Executed during driver probing */
	int (*probe)(struct uniwill_data *data);
};

static bool force;
module_param_unsafe(force, bool, 0);
MODULE_PARM_DESC(force, "Force loading without checking for supported devices\n");

/* MR fork: if set, the performance hotkey (WMI event 0xB0) is handled inside the
 * driver by cycling the platform profile (quiet -> balanced -> performance).
 * If unset, only the KEY_F14 input event is emitted and userspace is expected
 * to write the platform profile itself. */
static bool perf_key_auto = true;
module_param(perf_key_auto, bool, 0644);
MODULE_PARM_DESC(perf_key_auto, "Handle the performance hotkey inside the driver by cycling the platform profile\n");

/* MR fork: allow entering the performance profile while running on battery.
 * Defaults to off: both the hotkey and userspace writes are rejected on battery. */
static bool perf_on_battery;
module_param(perf_on_battery, bool, 0644);
MODULE_PARM_DESC(perf_on_battery, "Allow the performance profile while on battery (default: disabled)\n");

/* MR fork: include the custom-mode level in the hotkey cycle
 * (quiet -> balanced -> performance -> custom). Disabled by default: the
 * userspace daemon must write the power limits and fan tables first, then
 * enable this. */
static bool cycle_custom;
module_param(cycle_custom, bool, 0644);
MODULE_PARM_DESC(cycle_custom, "Include the custom-mode level in the hotkey cycle (enable only after the userspace daemon wrote the power limits and fan tables)\n");

/*
 * Contains device specific data like the feature bitmap since
 * the associated registers are not always reliable.
 */
static struct uniwill_device_descriptor device_descriptor __ro_after_init;

static const char * const uniwill_temp_labels[] = {
	"CPU",
	"GPU",
};

static const char * const uniwill_fan_labels[] = {
	"Main",
	"Secondary",
};

static const struct key_entry uniwill_keymap[] = {
	/* Reported via keyboard controller */
	{ KE_IGNORE,    UNIWILL_OSD_CAPSLOCK,                   { KEY_CAPSLOCK }},
	{ KE_IGNORE,    UNIWILL_OSD_NUMLOCK,                    { KEY_NUMLOCK }},

	/*
	 * Reported when the user enables/disables the super key.
	 * Those events might even be reported when the change was done
	 * using the sysfs attribute!
	 */
	{ KE_IGNORE,    UNIWILL_OSD_SUPER_KEY_DISABLE,		{ KEY_UNKNOWN }},
	{ KE_IGNORE,    UNIWILL_OSD_SUPER_KEY_ENABLE,		{ KEY_UNKNOWN }},
	/* Optional, might not be reported by all devices */
	{ KE_IGNORE,	UNIWILL_OSD_SUPER_KEY_STATE_CHANGED,	{ KEY_UNKNOWN }},

	/* Reported in manual mode when toggling the airplane mode status */
	{ KE_KEY,       UNIWILL_OSD_RFKILL,                     { KEY_RFKILL }},
	{ KE_IGNORE,    UNIWILL_OSD_RADIOON,                    { KEY_UNKNOWN }},
	{ KE_IGNORE,    UNIWILL_OSD_RADIOOFF,                   { KEY_UNKNOWN }},

	/* Reported when user wants to cycle the platform profile */
	{ KE_KEY,       UNIWILL_OSD_PERFORMANCE_MODE_TOGGLE,    { KEY_F14 }},

	/* Reported when the user wants to adjust the brightness of the keyboard */
	{ KE_KEY,       UNIWILL_OSD_KBDILLUMDOWN,               { KEY_KBDILLUMDOWN }},
	{ KE_KEY,       UNIWILL_OSD_KBDILLUMUP,                 { KEY_KBDILLUMUP }},

	/* Reported when the EC changed the keyboard backlight brightness */
	{ KE_IGNORE,	UNIWILL_OSD_BACKLIGHT_LEVEL_CHANGE,	{ KEY_UNKNOWN }},

	/* Reported when the user wants to toggle the microphone mute status */
	{ KE_KEY,       UNIWILL_OSD_MIC_MUTE,                   { KEY_MICMUTE }},

	/* Reported when the user wants to toggle the mute status */
	{ KE_IGNORE,    UNIWILL_OSD_MUTE,                       { KEY_MUTE }},

	/* Reported when the user wants to toggle the brightness of the keyboard */
	{ KE_KEY,       UNIWILL_OSD_KBDILLUMTOGGLE,             { KEY_KBDILLUMTOGGLE }},

	/* FIXME: find out the exact meaning of those events */
	{ KE_IGNORE,    UNIWILL_OSD_BAT_CHARGE_FULL_24_H,       { KEY_UNKNOWN }},
	{ KE_IGNORE,    UNIWILL_OSD_BAT_ERM_UPDATE,             { KEY_UNKNOWN }},

	/* Reported when the user wants to toggle the benchmark mode status */
	{ KE_IGNORE,    UNIWILL_OSD_BENCHMARK_MODE_TOGGLE,      { KEY_UNKNOWN }},

	/* Reported when the screen is enabled/disabled during resume/suspend */
	{ KE_IGNORE,	UNIWILL_OSD_SCREEN_STATE_CHANGED,	{ KEY_UNKNOWN }},

	/* Reported when the user wants to toggle the webcam */
	{ KE_IGNORE,    UNIWILL_OSD_WEBCAM_TOGGLE,              { KEY_UNKNOWN }},

	/* Reported when the user wants to rotate the (lay-flat) screen by 180 degrees */
	{ KE_KEY,       UNIWILL_OSD_ROTATE_SCREEN,              { KEY_ROTATE_DISPLAY }},

	{ KE_END }
};

static inline bool uniwill_device_supports(const struct uniwill_data *data,
					   unsigned int features)
{
	return (data->features & features) == features;
}

static inline bool uniwill_device_supports_any(const struct uniwill_data *data,
					       unsigned int features)
{
	return data->features & features;
}

static int uniwill_ec_reg_write(void *context, unsigned int reg, unsigned int val)
{
	union acpi_object params[2] = {
		{
			.integer = {
				.type = ACPI_TYPE_INTEGER,
				.value = reg,
			},
		},
		{
			.integer = {
				.type = ACPI_TYPE_INTEGER,
				.value = val,
			},
		},
	};
	struct uniwill_data *data = context;
	struct acpi_object_list input = {
		.count = ARRAY_SIZE(params),
		.pointer = params,
	};
	acpi_status status;

	status = acpi_evaluate_object(data->handle, "ECRW", &input, NULL);
	if (ACPI_FAILURE(status))
		return -EIO;

	usleep_range(UNIWILL_EC_DELAY_US, UNIWILL_EC_DELAY_US * 2);

	return 0;
}

static int uniwill_ec_reg_read(void *context, unsigned int reg, unsigned int *val)
{
	union acpi_object params[1] = {
		{
			.integer = {
				.type = ACPI_TYPE_INTEGER,
				.value = reg,
			},
		},
	};
	struct uniwill_data *data = context;
	struct acpi_object_list input = {
		.count = ARRAY_SIZE(params),
		.pointer = params,
	};
	unsigned long long output;
	acpi_status status;

	status = acpi_evaluate_integer(data->handle, "ECRR", &input, &output);
	if (ACPI_FAILURE(status))
		return -EIO;

	if (output > U8_MAX)
		return -ENXIO;

	usleep_range(UNIWILL_EC_DELAY_US, UNIWILL_EC_DELAY_US * 2);

	*val = output;

	return 0;
}

static const struct regmap_bus uniwill_ec_bus = {
	.reg_write = uniwill_ec_reg_write,
	.reg_read = uniwill_ec_reg_read,
	.reg_format_endian_default = REGMAP_ENDIAN_LITTLE,
	.val_format_endian_default = REGMAP_ENDIAN_LITTLE,
};

/* MR fork: custom-mode fan tables span 0xF00-0xF5F (six 16-byte regions). */
static bool uniwill_in_fan_table_range(unsigned int reg)
{
	return reg >= EC_ADDR_CPU_TEMP_END_TABLE &&
	       reg <= (EC_ADDR_GPU_FAN_SPEED_TABLE + 0x0F);
}

static bool uniwill_writeable_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case EC_ADDR_OEM_9:
	case EC_ADDR_AP_OEM:
	case EC_ADDR_LIGHTBAR_AC_CTRL:
	case EC_ADDR_LIGHTBAR_AC_RED:
	case EC_ADDR_LIGHTBAR_AC_GREEN:
	case EC_ADDR_LIGHTBAR_AC_BLUE:
	case EC_ADDR_BIOS_OEM:
	case EC_ADDR_TRIGGER:
	case EC_ADDR_RGB_RED:
	case EC_ADDR_RGB_GREEN:
	case EC_ADDR_RGB_BLUE:
	case EC_ADDR_BIOS_OEM_2:
	case EC_ADDR_KBD_STATUS:
	case EC_ADDR_OEM_4:
	case EC_ADDR_CHARGE_CTRL:
	case EC_ADDR_LIGHTBAR_BAT_CTRL:
	case EC_ADDR_LIGHTBAR_BAT_RED:
	case EC_ADDR_LIGHTBAR_BAT_GREEN:
	case EC_ADDR_LIGHTBAR_BAT_BLUE:
	case EC_ADDR_CTGP_DB_CTRL:
	case EC_ADDR_CTGP_DB_CTGP_OFFSET:
	case EC_ADDR_CTGP_DB_TPP_OFFSET:
	case EC_ADDR_CTGP_DB_DB_OFFSET:
	case EC_ADDR_MANUAL_FAN_CTRL:
	case EC_ADDR_SILENT_TURBO:
	case EC_ADDR_AP_CUSTOM_LIGHT:
	case EC_ADDR_AP_BIOS_CONTROL:
	case EC_ADDR_UNIVERSAL_FAN_CTRL:
	case EC_ADDR_AP_OEM_6:
	case EC_ADDR_PL1_SETTING:
	case EC_ADDR_PL2_SETTING:
	case EC_ADDR_PL4_SETTING:
	case EC_ADDR_FAN_DEFAULT:
	case EC_ADDR_FAN_SWITCH_SPEED:
	case EC_ADDR_VRM_SPL:
	case EC_ADDR_VRM_SPPT:
	case EC_ADDR_USB_C_POWER_PRIORITY:
		return true;
	default:
		return uniwill_in_fan_table_range(reg);
	}
}

static bool uniwill_readable_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case EC_ADDR_CPU_TEMP:
	case EC_ADDR_GPU_TEMP:
	case EC_ADDR_MAIN_FAN_RPM_1:
	case EC_ADDR_MAIN_FAN_RPM_2:
	case EC_ADDR_SECOND_FAN_RPM_1:
	case EC_ADDR_SECOND_FAN_RPM_2:
	case EC_ADDR_BAT_ALERT:
	case EC_ADDR_OEM_9:
	case EC_ADDR_PROJECT_ID:
	case EC_ADDR_AP_OEM:
	case EC_ADDR_LIGHTBAR_AC_CTRL:
	case EC_ADDR_LIGHTBAR_AC_RED:
	case EC_ADDR_LIGHTBAR_AC_GREEN:
	case EC_ADDR_LIGHTBAR_AC_BLUE:
	case EC_ADDR_BIOS_OEM:
	case EC_ADDR_PWM_1:
	case EC_ADDR_PWM_2:
	case EC_ADDR_SUPPORT_1:
	case EC_ADDR_SUPPORT_2:
	case EC_ADDR_TRIGGER:
	case EC_ADDR_SWITCH_STATUS:
	case EC_ADDR_RGB_RED:
	case EC_ADDR_RGB_GREEN:
	case EC_ADDR_RGB_BLUE:
	case EC_ADDR_BIOS_OEM_2:
	case EC_ADDR_KBD_STATUS:
	case EC_ADDR_OEM_4:
	case EC_ADDR_CHARGE_CTRL:
	case EC_ADDR_LIGHTBAR_BAT_CTRL:
	case EC_ADDR_LIGHTBAR_BAT_RED:
	case EC_ADDR_LIGHTBAR_BAT_GREEN:
	case EC_ADDR_LIGHTBAR_BAT_BLUE:
	case EC_ADDR_SYSTEM_ID:
	case EC_ADDR_CTGP_DB_CTRL:
	case EC_ADDR_CTGP_DB_CTGP_OFFSET:
	case EC_ADDR_CTGP_DB_TPP_OFFSET:
	case EC_ADDR_CTGP_DB_DB_OFFSET:
	case EC_ADDR_MANUAL_FAN_CTRL:
	case EC_ADDR_SILENT_TURBO:
	case EC_ADDR_AP_CUSTOM_LIGHT:
	case EC_ADDR_AP_BIOS_CONTROL:
	case EC_ADDR_UNIVERSAL_FAN_CTRL:
	case EC_ADDR_AP_OEM_6:
	case EC_ADDR_PL1_SETTING:
	case EC_ADDR_PL2_SETTING:
	case EC_ADDR_PL4_SETTING:
	case EC_ADDR_FAN_DEFAULT:
	case EC_ADDR_FAN_SWITCH_SPEED:
	case EC_ADDR_VRM_SPL:
	case EC_ADDR_VRM_SPPT:
	case EC_ADDR_USB_C_POWER_PRIORITY:
	case EC_ADDR_USB_C1_POWER:
	case EC_ADDR_USB_C2_POWER:
	case EC_ADDR_ADAPTER_WATT:
		return true;
	default:
		return uniwill_in_fan_table_range(reg);
	}
}

static bool uniwill_volatile_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case EC_ADDR_CPU_TEMP:
	case EC_ADDR_GPU_TEMP:
	case EC_ADDR_MAIN_FAN_RPM_1:
	case EC_ADDR_MAIN_FAN_RPM_2:
	case EC_ADDR_SECOND_FAN_RPM_1:
	case EC_ADDR_SECOND_FAN_RPM_2:
	case EC_ADDR_BAT_ALERT:
	case EC_ADDR_BIOS_OEM:
	case EC_ADDR_PWM_1:
	case EC_ADDR_PWM_2:
	case EC_ADDR_SUPPORT_1:
	case EC_ADDR_SUPPORT_2:
	case EC_ADDR_TRIGGER:
	case EC_ADDR_SWITCH_STATUS:
	case EC_ADDR_KBD_STATUS:
	case EC_ADDR_OEM_4:
	case EC_ADDR_CHARGE_CTRL:
	case EC_ADDR_MANUAL_FAN_CTRL:
	case EC_ADDR_SILENT_TURBO:
	case EC_ADDR_OEM_9:
	case EC_ADDR_AP_CUSTOM_LIGHT:
	case EC_ADDR_AP_BIOS_CONTROL:
	case EC_ADDR_UNIVERSAL_FAN_CTRL:
	case EC_ADDR_AP_OEM_6:
	case EC_ADDR_PL1_SETTING:
	case EC_ADDR_PL2_SETTING:
	case EC_ADDR_PL4_SETTING:
	case EC_ADDR_FAN_DEFAULT:
	case EC_ADDR_FAN_SWITCH_SPEED:
	case EC_ADDR_VRM_SPL:
	case EC_ADDR_VRM_SPPT:
	case EC_ADDR_USB_C_POWER_PRIORITY:
	case EC_ADDR_USB_C1_POWER:
	case EC_ADDR_USB_C2_POWER:
	case EC_ADDR_ADAPTER_WATT:
		return true;
	default:
		return uniwill_in_fan_table_range(reg);
	}
}

static const struct regmap_config uniwill_ec_config = {
	.reg_bits = 16,
	.val_bits = 8,
	.writeable_reg = uniwill_writeable_reg,
	.readable_reg = uniwill_readable_reg,
	.volatile_reg = uniwill_volatile_reg,
	.can_sleep = true,
	.max_register = 0xFFF,
	.cache_type = REGCACHE_MAPLE,
	.use_single_read = true,
	.use_single_write = true,
};

static int uniwill_write_fn_lock(struct uniwill_data *data, bool status)
{
	unsigned int value;

	if (status)
		value = FN_LOCK_STATUS;
	else
		value = 0;

	return regmap_update_bits(data->regmap, EC_ADDR_BIOS_OEM, FN_LOCK_STATUS, value);
}

static ssize_t fn_lock_store(struct device *dev, struct device_attribute *attr, const char *buf,
			     size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	ret = uniwill_write_fn_lock(data, enable);
	if (ret < 0)
		return ret;

	return count;
}

static int uniwill_read_fn_lock(struct uniwill_data *data, bool *status)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_BIOS_OEM, &value);
	if (ret < 0)
		return ret;

	*status = !!(value & FN_LOCK_STATUS);

	return 0;
}

static ssize_t fn_lock_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool status;
	int ret;

	ret = uniwill_read_fn_lock(data, &status);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", status);
}

static DEVICE_ATTR_RW(fn_lock);

static int uniwill_write_super_key_enable(struct uniwill_data *data, bool status)
{
	unsigned int value;
	int ret;

	guard(mutex)(&data->super_key_lock);

	ret = regmap_read(data->regmap, EC_ADDR_SWITCH_STATUS, &value);
	if (ret < 0)
		return ret;

	/*
	 * We can only toggle the super key lock, so we return early if the setting
	 * is already in the correct state.
	 */
	if (status == !(value & SUPER_KEY_LOCK_STATUS))
		return 0;

	return regmap_write_bits(data->regmap, EC_ADDR_TRIGGER, TRIGGER_SUPER_KEY_LOCK,
				 TRIGGER_SUPER_KEY_LOCK);
}

static ssize_t super_key_enable_store(struct device *dev, struct device_attribute *attr,
				      const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	ret = uniwill_write_super_key_enable(data, enable);
	if (ret < 0)
		return ret;

	return count;
}

static int uniwill_read_super_key_enable(struct uniwill_data *data, bool *status)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_SWITCH_STATUS, &value);
	if (ret < 0)
		return ret;

	*status = !(value & SUPER_KEY_LOCK_STATUS);

	return 0;
}

static ssize_t super_key_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool status;
	int ret;

	ret = uniwill_read_super_key_enable(data, &status);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", status);
}

static DEVICE_ATTR_RW(super_key_enable);

static int uniwill_write_touchpad_toggle_enable(struct uniwill_data *data, bool status)
{
	unsigned int value;

	if (status)
		value = 0;
	else
		value = TOUCHPAD_TOGGLE_OFF;

	return regmap_update_bits(data->regmap, EC_ADDR_OEM_4, TOUCHPAD_TOGGLE_OFF, value);
}

static ssize_t touchpad_toggle_enable_store(struct device *dev, struct device_attribute *attr,
					    const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	ret = uniwill_write_touchpad_toggle_enable(data, enable);
	if (ret < 0)
		return ret;

	return count;
}

static int uniwill_read_touchpad_toggle_enable(struct uniwill_data *data, bool *status)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_OEM_4, &value);
	if (ret < 0)
		return ret;

	*status = !(value & TOUCHPAD_TOGGLE_OFF);

	return 0;
}

static ssize_t touchpad_toggle_enable_show(struct device *dev, struct device_attribute *attr,
					   char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool status;
	int ret;

	ret = uniwill_read_touchpad_toggle_enable(data, &status);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", status);
}

static DEVICE_ATTR_RW(touchpad_toggle_enable);

/* MR fork: Copilot key lock (SetCopilotKey, REPORT 4.6.1): 0x728 bit2,
 * 1 = Copilot key locked. Same bit7-enable design family as silent turbo. */
static ssize_t copilot_key_toggle_enable_show(struct device *dev, struct device_attribute *attr,
					      char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_SILENT_TURBO, &value);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", !!(value & COPILOT_KEY_LOCK));
}

static ssize_t copilot_key_toggle_enable_store(struct device *dev, struct device_attribute *attr,
					       const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	ret = regmap_update_bits(data->regmap, EC_ADDR_SILENT_TURBO, COPILOT_KEY_LOCK,
				 enable ? COPILOT_KEY_LOCK : 0);
	if (ret < 0)
		return ret;

	return count;
}
static DEVICE_ATTR_RW(copilot_key_toggle_enable);


static ssize_t breathing_in_suspend_store(struct device *dev, struct device_attribute *attr,
					  const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	if (enable)
		value = LIGHTBAR_MODERN_STANDBY_ON;
	else
		value = LIGHTBAR_S3_OFF;

	/* We only access a single register here, so we do not need to use data->led_lock */
	ret = regmap_update_bits(data->regmap, EC_ADDR_LIGHTBAR_AC_CTRL,
				 LIGHTBAR_S3_OFF | LIGHTBAR_MODERN_STANDBY_ON, value);
	if (ret < 0)
		return ret;

	return count;
}

static ssize_t breathing_in_suspend_show(struct device *dev, struct device_attribute *attr,
					 char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_LIGHTBAR_AC_CTRL, &value);
	if (ret < 0)
		return ret;

	/*
	 * We only test LIGHTBAR_S3_OFF here, because LIGHTBAR_MODERN_STANDBY_ON
	 * should have the exact opposite value.
	 */
	return sysfs_emit(buf, "%d\n", !(value & LIGHTBAR_S3_OFF));
}

static DEVICE_ATTR_RW(breathing_in_suspend);

static ssize_t ctgp_offset_store(struct device *dev, struct device_attribute *attr,
				 const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = kstrtouint(buf, 0, &value);
	if (ret < 0)
		return ret;

	if (value > U8_MAX)
		return -EINVAL;

	ret = regmap_write(data->regmap, EC_ADDR_CTGP_DB_CTGP_OFFSET, value);
	if (ret < 0)
		return ret;

	return count;
}

static ssize_t ctgp_offset_show(struct device *dev, struct device_attribute *attr,
				char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_CTGP_DB_CTGP_OFFSET, &value);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%u\n", value);
}

static DEVICE_ATTR_RW(ctgp_offset);

/* MR fork: dGPU/MSHybrid is handled in userspace via the NVRAM
 * OemDisplayMode (UEFI var OemMagicVariable off98, reboot-applied) —
 * see mr-linux-console nvswitch_linux / gpu-mode. The AML IGPS/DGPS
 * runtime path is intentionally NOT exposed (REPORT 4.8.1: MUX switch
 * is decided at BIOS POST from off98; runtime IGPS semantics are
 * confusing and were never fully validated). */

static int uniwill_nvidia_ctgp_init(struct uniwill_data *data)
{
	int ret;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL))
		return 0;

	ret = regmap_write(data->regmap, EC_ADDR_CTGP_DB_CTGP_OFFSET, 0);
	if (ret < 0)
		return ret;

	ret = regmap_write(data->regmap, EC_ADDR_CTGP_DB_TPP_OFFSET, 255);
	if (ret < 0)
		return ret;

	ret = regmap_write(data->regmap, EC_ADDR_CTGP_DB_DB_OFFSET, 25);
	if (ret < 0)
		return ret;

	ret = regmap_set_bits(data->regmap, EC_ADDR_CTGP_DB_CTRL,
			      CTGP_DB_GENERAL_ENABLE | CTGP_DB_DB_ENABLE | CTGP_DB_CTGP_ENABLE);
	if (ret < 0)
		return ret;

	return 0;
}

/* MR fork: platform profile (performance mode) support.
 *
 * EC 0x751 (EC_ADDR_MANUAL_FAN_CTRL) mode byte:
 *   0x00                 = balanced (均衡)
 *   0xA0 (USER | HIGH)   = office / quiet (办公)
 *   0x10 (TURBO)         = turbo / performance (狂暴)
 *   0x40 (BOOST)         = fan boost overlay, preserved on reads AND writes
 * Custom mode is NOT encoded in 0x751 (stays 0x00): it is the combination of
 *   0x726 bit7 (EC flag) + 0x727 bit6 (light/detection) + 0x7C6 bit2 (table
 *   control), with the fan tables written by the userspace daemon.
 */
static int uniwill_profile_probe(void *drvdata, unsigned long *choices)
{
	*choices = BIT(PLATFORM_PROFILE_QUIET) |
		   BIT(PLATFORM_PROFILE_BALANCED) |
		   BIT(PLATFORM_PROFILE_PERFORMANCE);

	return 0;
}

/* Decode the current EC state into a platform profile option.
 * Custom mode (0x727 bit6, CUME) takes priority over the 0x751 mode byte:
 * measured 2026-08 shows custom mode keeps 0x751 = 0x00, the distinction
 * lives entirely in the 0x726/0x727/0x7C6 flags (REPORT 4.6.1). */
static enum platform_profile_option uniwill_decode_mode(struct uniwill_data *data)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_AP_CUSTOM_LIGHT, &value);
	if (ret == 0 && (value & AP_CUSTOM_LIGHT_ENABLE))
		return PLATFORM_PROFILE_CUSTOM;

	ret = regmap_read(data->regmap, EC_ADDR_MANUAL_FAN_CTRL, &value);
	if (ret < 0)
		return PLATFORM_PROFILE_BALANCED;

	/* Fan boost (0x40) is an overlay, not a mode */
	value &= ~FAN_MODE_BOOST;

	switch (value & (FAN_MODE_USER | FAN_MODE_HIGH | FAN_MODE_TURBO)) {
	case FAN_MODE_USER | FAN_MODE_HIGH:	/* 0xA0 office/quiet */
		return PLATFORM_PROFILE_QUIET;
	case FAN_MODE_TURBO:			/* 0x10 */
		return PLATFORM_PROFILE_PERFORMANCE;
	default:
		return PLATFORM_PROFILE_BALANCED; /* 0x00/unknown */
	}
}

/* MR fork: are we running on AC power? Used to forbid the hotkey from entering
 * performance mode on battery. Fall back to "on battery" when the AC class
 * device cannot be found, so performance mode stays locked out by default. */
static bool uniwill_on_ac(void)
{
	static const char *const ac_names[] = { "AC0", "AC" };
	union power_supply_propval val;
	struct power_supply *psy;
	int ret, i;

	for (i = 0; i < ARRAY_SIZE(ac_names); i++) {
		psy = power_supply_get_by_name(ac_names[i]);
		if (!psy)
			continue;

		ret = power_supply_get_property(psy, POWER_SUPPLY_PROP_ONLINE, &val);
		power_supply_put(psy);
		if (ret == 0 && val.intval)
			return true;
	}

	return false;
}

/* MR fork: is entering performance mode currently allowed? Both the hotkey
 * cycle and direct userspace writes are gated on this. */
static bool uniwill_performance_allowed(void)
{
	return uniwill_on_ac() || perf_on_battery;
}

static int uniwill_profile_get(struct device *dev, enum platform_profile_option *profile)
{
	struct uniwill_data *data = dev_get_drvdata(dev);

	*profile = uniwill_decode_mode(data);

	return 0;
}

/* MR fork: enter custom mode = master switch (0x706=0x41) + EC flag
 * (0x726 bit7) + light (0x727 bit6) + independent fan control (0x7C5 bit7)
 * + fan-table control (0x7C6 bit2) (measured 2026-08, REPORT 4.6.1;
 * SetCustomModetoEC/SetEcFanControlRespective IL). Then apply the cached
 * custom-mode settings (the built-in safe defaults until the userspace daemon
 * writes its own values).
 *
 * Order matters for the mode LED: the 0x751 mode byte must be set to the
 * custom base value (0x00, same as balanced) *before* the custom light bit
 * (0x727 bit6) is raised, otherwise the LED briefly shows the previous
 * mode's color (REPORT 4.6.1: custom mode keeps 0x751 at its base 0x00;
 * Windows ApplyEcFanTable.cs writes 0x751 first, then the flags). */
static int uniwill_custom_apply_settings(struct uniwill_data *data);
static int uniwill_custom_enter(struct uniwill_data *data)
{
	unsigned int cur;
	int ret;

	guard(mutex)(&data->custom_lock);

	/* Custom base value: 0x00, preserving the independent FanBoost bit
	 * (0x40) — same as the OEM service (REPORT 4.6.1, ApplyEcFanTable.cs). */
	ret = regmap_read(data->regmap, EC_ADDR_MANUAL_FAN_CTRL, &cur);
	if (ret < 0)
		return ret;
	ret = regmap_write(data->regmap, EC_ADDR_MANUAL_FAN_CTRL, cur & FAN_MODE_BOOST);
	if (ret < 0)
		return ret;

	ret = regmap_write(data->regmap, EC_ADDR_AP_BIOS_CONTROL, AP_BIOS_CUSTOM_MODE_ON);
	if (ret < 0)
		return ret;
	ret = regmap_set_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL, SPLIT_TABLES);
	if (ret < 0)
		return ret;
	ret = regmap_set_bits(data->regmap, EC_ADDR_OEM_9, EC_CUSTOM_MODE_ENABLE);
	if (ret < 0)
		return ret;
	ret = regmap_set_bits(data->regmap, EC_ADDR_AP_CUSTOM_LIGHT, AP_CUSTOM_LIGHT_ENABLE);
	if (ret < 0)
		return ret;
	ret = regmap_set_bits(data->regmap, EC_ADDR_AP_OEM_6, ENABLE_UNIVERSAL_FAN_CTRL);
	if (ret < 0)
		return ret;

	return uniwill_custom_apply_settings(data);
}

/* MR fork: leave custom mode = clear the flag, the light, the independent
 * fan control, the fan-table control and the master switch (0x706=0x40). */
static int uniwill_custom_leave(struct uniwill_data *data)
{
	int ret;

	guard(mutex)(&data->custom_lock);

	ret = regmap_clear_bits(data->regmap, EC_ADDR_OEM_9, EC_CUSTOM_MODE_ENABLE);
	if (ret < 0)
		return ret;
	ret = regmap_clear_bits(data->regmap, EC_ADDR_AP_CUSTOM_LIGHT, AP_CUSTOM_LIGHT_ENABLE);
	if (ret < 0)
		return ret;
	ret = regmap_clear_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL, SPLIT_TABLES);
	if (ret < 0)
		return ret;
	ret = regmap_clear_bits(data->regmap, EC_ADDR_AP_OEM_6, ENABLE_UNIVERSAL_FAN_CTRL);
	if (ret < 0)
		return ret;

	return regmap_write(data->regmap, EC_ADDR_AP_BIOS_CONTROL, AP_BIOS_CUSTOM_MODE_OFF);
}

static int uniwill_profile_set(struct device *dev, enum platform_profile_option profile)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value, cur;
	int ret;

	switch (profile) {
	case PLATFORM_PROFILE_QUIET:
		value = FAN_MODE_USER | FAN_MODE_HIGH;	/* 0xA0 */
		break;
	case PLATFORM_PROFILE_BALANCED:
		value = 0x00;
		break;
	case PLATFORM_PROFILE_PERFORMANCE:
		/* MR fork: never enter performance mode on battery unless explicitly
		 * allowed via the perf_on_battery module parameter. */
		if (!uniwill_performance_allowed()) {
			dev_dbg(data->dev, "performance mode not allowed while on battery\n");
			return -EPERM;
		}
		value = FAN_MODE_TURBO;			/* 0x10 */
		break;
	case PLATFORM_PROFILE_CUSTOM:
		/* MR fork: full custom chain (master switch, flags, independent
		 * fan control, table control) + built-in defaults until the
		 * userspace daemon writes its own values (REPORT 4.6.1). */
		return uniwill_custom_enter(data);
	default:
		return -EOPNOTSUPP;
	}

	/* Leaving custom mode: switch the 0x751 mode byte to the new profile
	 * *before* clearing the custom light bit (0x727 bit6). Clearing the
	 * light first would briefly show the previous mode's LED color, because
	 * custom mode keeps 0x751 at the balanced base 0x00 (REPORT 4.6.1,
	 * user-observed flicker 2026-08). */
	/* Preserve the FanBoost bit (0x40): it is managed independently and must
	 * survive profile switches (measured 2026-08, REPORT 4.6.1). */
	ret = regmap_read(data->regmap, EC_ADDR_MANUAL_FAN_CTRL, &cur);
	if (ret < 0)
		return ret;
	value |= cur & FAN_MODE_BOOST;

	ret = regmap_write(data->regmap, EC_ADDR_MANUAL_FAN_CTRL, value);
	if (ret < 0)
		return ret;

	/* Now leave custom mode (clears the flag, the light, the independent
	 * fan control, the table control and the master switch). */
	ret = regmap_read(data->regmap, EC_ADDR_AP_CUSTOM_LIGHT, &cur);
	if (ret == 0 && (cur & AP_CUSTOM_LIGHT_ENABLE))
		ret = uniwill_custom_leave(data);
	if (ret < 0)
		return ret;

	return 0;
}

static void uniwill_profile_cycle(struct uniwill_data *data)
{
	enum platform_profile_option cur, next;

	cur = uniwill_decode_mode(data);

	if (!uniwill_performance_allowed()) {
		/* On battery: never enter performance or custom mode. The key
		 * only cycles between quiet and balanced, dropping back to
		 * balanced from any other state (REPORT 4.6.1: Windows also
		 * disables both modes on battery). */
		if (cur == PLATFORM_PROFILE_QUIET)
			next = PLATFORM_PROFILE_BALANCED;
		else
			next = PLATFORM_PROFILE_QUIET;
	} else if (cycle_custom) {
		/* Same cycle order as the OEM service: 办公->均衡->狂暴->自定义 */
		switch (cur) {
		case PLATFORM_PROFILE_QUIET:
			next = PLATFORM_PROFILE_BALANCED;
			break;
		case PLATFORM_PROFILE_BALANCED:
			next = PLATFORM_PROFILE_PERFORMANCE;
			break;
		case PLATFORM_PROFILE_PERFORMANCE:
			next = PLATFORM_PROFILE_CUSTOM;
			break;
		default: /* CUSTOM */
			next = PLATFORM_PROFILE_QUIET;
			break;
		}
	} else {
		/* Without custom mode in the cycle, the key still cycles
		 * 办公(0)->均衡(1)->狂暴(2)->办公(0). Custom mode is encoded as
		 * 3 (REPORT 4.6.1: PowerMode 0=办公 1=均衡 2=狂暴 3=自定义,
		 * cycle = (mode+1)%4), so pressing from custom mode wraps to
		 * quiet (3->0) exactly like the OEM key behavior. */
		switch (cur) {
		case PLATFORM_PROFILE_QUIET:
			next = PLATFORM_PROFILE_BALANCED;
			break;
		case PLATFORM_PROFILE_BALANCED:
			next = PLATFORM_PROFILE_PERFORMANCE;
			break;
		case PLATFORM_PROFILE_CUSTOM:
		default: /* PERFORMANCE */
			next = PLATFORM_PROFILE_QUIET;
			break;
		}
	}

	uniwill_profile_set(data->dev, next);
}

static void uniwill_profile_init(struct uniwill_data *data)
{
	static const struct platform_profile_ops ops = {
		.probe = uniwill_profile_probe,
		.profile_get = uniwill_profile_get,
		.profile_set = uniwill_profile_set,
	};
	struct device *dev;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_PLATFORM_PROFILE))
		return;

	dev = devm_platform_profile_register(data->dev, DRIVER_NAME, data, &ops);
	if (IS_ERR(dev)) {
		dev_warn(data->dev, "Unable to register platform profile: %pe\n", dev);
		return;
	}

	data->profile_dev = dev;
}

/* Silent turbo sub-mode (EC 0x728 bit0): caps the fan at 80% in turbo mode.
 * Only honored while the console is online (EC_ADDR_AP_OEM ENABLE_MANUAL_CTRL). */
static ssize_t silent_boost_show(struct device *dev, struct device_attribute *attr,
				 char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_SILENT_TURBO, &value);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", !!(value & SILENT_TURBO_ENABLE));
}

static ssize_t silent_boost_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	ret = regmap_update_bits(data->regmap, EC_ADDR_SILENT_TURBO, SILENT_TURBO_ENABLE,
				 enable ? SILENT_TURBO_ENABLE : 0);
	if (ret < 0)
		return ret;

	return count;
}
static DEVICE_ATTR_RW(silent_boost);

/* MR fork: fan boost overlay (EC 0x751 bit6).
 *
 * 0x751 is the fan mode byte (bit4 = turbo, bit5 = high, bit6 = boost,
 * bit7 = user). Boost is an overlay orthogonal to the profile: the driver
 * already preserves it across profile switches, and this switch must not
 * disturb the mode bits. The OEM service toggles it with a read-modify-write
 * (SetFanBoost: b = status ? (b | 0x40) : (b & ~0x40)), which is what we do
 * here - idempotent, unlike the EC's 0x767 bit2 trigger, which flips the bit
 * and self-clears.
 *
 * NB: writing the byte wholesale (e.g. echoing 0x40 through a raw tool) clears
 * turbo/user and silently drops the machine out of its profile;
 * regmap_update_bits keeps them. */
static ssize_t fan_boost_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_MANUAL_FAN_CTRL, &value);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", !!(value & FAN_MODE_BOOST));
}

static ssize_t fan_boost_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	ret = regmap_update_bits(data->regmap, EC_ADDR_MANUAL_FAN_CTRL, FAN_MODE_BOOST,
				 enable ? FAN_MODE_BOOST : 0);
	if (ret < 0)
		return ret;

	return count;
}
static DEVICE_ATTR_RW(fan_boost);

/* MR fork: power-limit primitives (measured 2026-08, REPORT 4.6.1).
 * 0x783/0x784/0x785 hold SPL/SPPT/FPPT in watts, no conversion. The sysfs
 * show path returns the cached triplet.
 */
static ssize_t power_limits_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);

	guard(mutex)(&data->custom_lock);

	return sysfs_emit(buf, "%u %u %u\n", data->pl1, data->pl2, data->pl4);
}

/* Write and cache a user-requested SPL/SPPT/FPPT triplet. The EC zeroes
 * 0x783-0x785 when custom mode is left, so the same helper is used to
 * restore the last user values on the next custom-mode entry (REPORT 4.6). */
static int uniwill_write_power_limits(struct uniwill_data *data,
				      u8 spl, u8 sppt, u8 fppt)
{
	int ret;

	ret = regmap_write(data->regmap, EC_ADDR_PL1_SETTING, spl);
	if (ret < 0)
		return ret;
	ret = regmap_write(data->regmap, EC_ADDR_PL2_SETTING, sppt);
	if (ret < 0)
		return ret;
	ret = regmap_write(data->regmap, EC_ADDR_PL4_SETTING, fppt);
	if (ret < 0)
		return ret;

	/* Same as the OEM service (SetCpuVrmCurrentLimit): PL1 >= 75 W also
	 * raises the VRM current limits to 65/120. Applied once and NOT reverted
	 * when leaving custom mode (measured 2026-08). */
	if (spl >= 75) {
		ret = regmap_write(data->regmap, EC_ADDR_VRM_SPL, 65);
		if (ret < 0)
			return ret;
		ret = regmap_write(data->regmap, EC_ADDR_VRM_SPPT, 120);
		if (ret < 0)
			return ret;
	}

	return 0;
}

static ssize_t power_limits_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int spl, sppt, fppt;
	int ret;

	ret = sscanf(buf, "%u %u %u", &spl, &sppt, &fppt);
	if (ret != 3)
		return -EINVAL;
	if (spl > U8_MAX || sppt > U8_MAX || fppt > U8_MAX)
		return -ERANGE;

	guard(mutex)(&data->custom_lock);

	ret = uniwill_write_power_limits(data, spl, sppt, fppt);
	if (ret < 0)
		return ret;

	data->pl1 = spl;
	data->pl2 = sppt;
	data->pl4 = fppt;
	data->pl_valid = true;

	return count;
}
static DEVICE_ATTR_RW(power_limits);

/* MR fork: TCC target temperature (0x786) in degrees Celsius, bit7 = enable
 * (measured 2026-08: TJ Max 94 -> 0xDE = 94|0x80; "offset" is a misnomer).
 * Writing 0 disables the TCC limit. The show path uses the cached value.
 */
static ssize_t tcc_offset_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;

	guard(mutex)(&data->custom_lock);

	value = data->tcc_offset;

	if (!(value & 0x80))
		return sysfs_emit(buf, "off\n");

	return sysfs_emit(buf, "%u\n", value & 0x7F);
}

static ssize_t tcc_offset_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int target;
	int ret;

	ret = kstrtouint(buf, 10, &target);
	if (ret < 0)
		return ret;
	if (target > 0x7F)
		return -ERANGE;

	guard(mutex)(&data->custom_lock);

	/* Must return count, not the regmap result (0) — kernfs treats a short
	 * write as "failed to write whole buffer" and echo/tee hang. */
	ret = regmap_write(data->regmap, EC_ADDR_FAN_DEFAULT, target ? (target | 0x80) : 0);
	if (ret < 0)
		return ret;
	data->tcc_offset = target ? (target | 0x80) : 0;
	return count;
}
static DEVICE_ATTR_RW(tcc_offset);

/* MR fork: fan switching speed / sensitivity (0x787). Each unit is 100 ms of
 * settling between steps of the fan duty curve; bit7 enables the smoothing.
 * Writing 0 disables it (OEM safe state). Mirrors the TCC register layout;
 * the show path uses the cached value.
 */
static ssize_t fan_sensitivity_show(struct device *dev, struct device_attribute *attr,
				    char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;

	guard(mutex)(&data->custom_lock);

	value = data->fan_sensitivity;

	if (!(value & FAN_SWITCH_SPEED_ENABLE))
		return sysfs_emit(buf, "off\n");

	/* GENMASK()/BIT() expand to unsigned long; fold into a plain u32
	 * before formatting so %u matches the actual type on every arch. */
	return sysfs_emit(buf, "%u\n", (u32)(value & FAN_SWITCH_SPEED_MASK) * 100);
}

static ssize_t fan_sensitivity_store(struct device *dev, struct device_attribute *attr,
				     const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int ms;
	u8 regval;
	int ret;

	ret = kstrtouint(buf, 10, &ms);
	if (ret < 0)
		return ret;
	if (ms == 0) {
		regval = 0;
	} else {
		if (ms % 100 || ms / 100 > FAN_SWITCH_SPEED_MASK)
			return -EINVAL;
		regval = (u8)(ms / 100) | FAN_SWITCH_SPEED_ENABLE;
	}

	guard(mutex)(&data->custom_lock);

	ret = regmap_write(data->regmap, EC_ADDR_FAN_SWITCH_SPEED, regval);
	if (ret < 0)
		return ret;
	data->fan_sensitivity = regval;
	return count;
}
static DEVICE_ATTR_RW(fan_sensitivity);

/* MR fork: custom-mode fan tables (measured 2026-08, REPORT 4.6.1).
 *
 * Layout (same as the OEM FanTable_Manager1p5, GCUCLI "custom" command):
 *   CPU: 0xF00 UpT[0..15] (UpT[15]=0xFF sentinel), 0xF10 DownT[1..15]
 *        (shifted: DownT[i+1] = point i), 0xF20 Duty[0..15] (0..200 = %*2)
 *   GPU: 0xF30 / 0xF40 / 0xF50, same layout
 * Write format: 96 decimal numbers (0..255), whitespace separated: the first
 * 48 = CPU points repeated as up/down/duty*16, the last 48 = GPU points.
 * 0x7C6 bit2 (table control) is cleared first, then the whole 0xF00-0xF5F
 * region is zeroed, then the tables are written and the control bit is set
 * again. The show path returns the cached raw 0xF00-0xF5F image.
 */
static int uniwill_parse_u8_list(const char *buf, u8 *out, size_t expect)
{
	size_t n = 0;
	const char *p = buf;

	while (n < expect) {
		char *endp;
		unsigned long v;

		while (isspace(*p))
			p++;
		if (!*p)
			break;
		v = simple_strtoul(p, &endp, 10);
		if (endp == p || v > U8_MAX)
			return -EINVAL;
		out[n++] = v;
		p = endp;
	}

	return n == expect ? 0 : -EINVAL;
}

static int uniwill_write_fan_table(struct uniwill_data *data, const u8 *tbl, bool cpu)
{
	unsigned int base_up = cpu ? EC_ADDR_CPU_TEMP_END_TABLE   : EC_ADDR_GPU_TEMP_END_TABLE;
	unsigned int base_dn = cpu ? EC_ADDR_CPU_TEMP_START_TABLE : EC_ADDR_GPU_TEMP_START_TABLE;
	unsigned int base_du = cpu ? EC_ADDR_CPU_FAN_SPEED_TABLE  : EC_ADDR_GPU_FAN_SPEED_TABLE;
	int i, ret;

	for (i = 0; i < 16; i++) {
		ret = regmap_write(data->regmap, base_up + i, i < 15 ? tbl[(i + 1) * 3] : 0xFF);
		if (ret < 0)
			return ret;
	}
	for (i = 0; i < 15; i++) {
		ret = regmap_write(data->regmap, base_dn + 1 + i, tbl[i * 3 + 1]);
		if (ret < 0)
			return ret;
	}
	for (i = 0; i < 16; i++) {
		ret = regmap_write(data->regmap, base_du + i, tbl[i * 3 + 2]);
		if (ret < 0)
			return ret;
	}

	return 0;
}

/* Convert the 48-value (up, down, duty) list for one fan into the 48-byte
 * register window layout used by the EC. This mirrors uniwill_write_fan_table()
 * so the cache holds exactly the image the driver writes.
 */
static void uniwill_pack_fan_table(const u8 *tbl, u8 *regs)
{
	int i;

	memset(regs, 0, 48);
	for (i = 0; i < 15; i++)
		regs[i] = tbl[(i + 1) * 3];
	regs[15] = 0xFF;
	for (i = 0; i < 15; i++)
		regs[16 + 1 + i] = tbl[i * 3 + 1];
	for (i = 0; i < 16; i++)
		regs[32 + i] = tbl[i * 3 + 2];
}

static void uniwill_pack_fan_tables(const u8 *tbl, u8 *regs)
{
	uniwill_pack_fan_table(tbl, regs);
	uniwill_pack_fan_table(tbl + 48, regs + 48);
}

/* Full write sequence (same as the OEM SetFanTable, REPORT 4.6.1):
 * 1. enable independent CPU/GPU fan control (0x7C5 bit7) — without it
 *    the EC ignores the tables entirely;
 * 2. disable table control (0x7C6 bit2);
 * 3. zero the whole 0xF00-0xF5F region;
 * 4. write both tables;
 * 5. re-enable table control.
 */
static int uniwill_write_fan_tables(struct uniwill_data *data, const u8 *tbl)
{
	int ret, i;

	ret = regmap_set_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL, SPLIT_TABLES);
	if (ret < 0)
		return ret;

	ret = regmap_clear_bits(data->regmap, EC_ADDR_AP_OEM_6, ENABLE_UNIVERSAL_FAN_CTRL);
	if (ret < 0)
		return ret;

	for (i = 0; i < 0x60; i++) {
		ret = regmap_write(data->regmap, EC_ADDR_CPU_TEMP_END_TABLE + i, 0);
		if (ret < 0)
			return ret;
	}

	ret = uniwill_write_fan_table(data, tbl, true);
	if (ret < 0)
		return ret;
	ret = uniwill_write_fan_table(data, tbl + 48, false);
	if (ret < 0)
		return ret;

	return regmap_set_bits(data->regmap, EC_ADDR_AP_OEM_6, ENABLE_UNIVERSAL_FAN_CTRL);
}

static ssize_t fan_tables_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	char *p = buf;
	char *end = buf + PAGE_SIZE;
	int i;

	guard(mutex)(&data->custom_lock);

	for (i = 0; i < 0x60; i++) {
		if (p >= end - 8)
			return -E2BIG;
		p += scnprintf(p, end - p, "%u ", data->fan_tables[i]);
	}

	return p - buf;
}

static ssize_t fan_tables_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	u8 values[96];
	int ret;

	ret = uniwill_parse_u8_list(buf, values, ARRAY_SIZE(values));
	if (ret < 0)
		return ret;

	guard(mutex)(&data->custom_lock);

	ret = uniwill_write_fan_tables(data, values);
	if (ret < 0)
		return ret;

	uniwill_pack_fan_tables(values, data->fan_tables);
	data->tables_valid = true;

	return count;
}
static DEVICE_ATTR_RW(fan_tables);

/* MR fork: built-in safe defaults for custom mode, applied when the
 * userspace daemon has not written its own values yet. Interleaved (up, down,
 * duty) x 16 per fan, CPU then GPU, same format as fan_tables_store
 * (REPORT 4.6.1).
 *
 * Default curve: fan starts ramping at ~50 C and reaches 100 % at ~75 C;
 * GPU tracks a few degrees lower. Duty is the raw register value (0-200,
 * 100 % = 200). */
static const u8 uniwill_default_fan_tables[96] = {
	/* CPU: ID0..15 (up, down, duty) */
	0,  46, 0,	/* ID0: no up slot (UpT starts at ID1) */
	50, 48, 40,	/* ID1 */
	54, 52, 80,	/* ID2 */
	58, 56, 120,	/* ID3 */
	62, 60, 160,	/* ID4 */
	66, 64, 180,	/* ID5 */
	70, 68, 200,	/* ID6 */
	74, 72, 200,	/* ID7 */
	78, 76, 200,	/* ID8 */
	82, 80, 200,	/* ID9 */
	86, 84, 200,	/* ID10 */
	90, 88, 200,	/* ID11 */
	95, 92, 200,	/* ID12 */
	0xFF, 0xFF, 200, /* ID13 */
	0xFF, 0xFF, 200, /* ID14 */
	0xFF, 0xFF, 200, /* ID15 */
	/* GPU */
	0,  44, 0,	/* ID0 */
	48, 46, 40,	/* ID1 */
	52, 50, 80,	/* ID2 */
	56, 54, 120,	/* ID3 */
	60, 58, 160,	/* ID4 */
	64, 62, 180,	/* ID5 */
	68, 66, 200,	/* ID6 */
	72, 70, 200,	/* ID7 */
	76, 74, 200,	/* ID8 */
	80, 78, 200,	/* ID9 */
	84, 82, 200,	/* ID10 */
	88, 86, 200,	/* ID11 */
	92, 90, 200,	/* ID12 */
	0xFF, 0xFF, 200, /* ID13 */
	0xFF, 0xFF, 200, /* ID14 */
	0xFF, 0xFF, 200, /* ID15 */
};

/* The EC keeps TCC and fan-sensitivity settings across custom-mode exits, so
 * their caches are seeded from the registers at probe time. Power limits and
 * fan tables start out unset and are filled from the built-in defaults on
 * the first custom-mode entry, or by userspace writes.
 */
static int uniwill_custom_cache_init(struct uniwill_data *data)
{
	unsigned int value;
	int ret;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_PLATFORM_PROFILE))
		return 0;

	guard(mutex)(&data->custom_lock);

	ret = regmap_read(data->regmap, EC_ADDR_FAN_DEFAULT, &value);
	if (ret < 0)
		return ret;
	data->tcc_offset = value;

	ret = regmap_read(data->regmap, EC_ADDR_FAN_SWITCH_SPEED, &value);
	if (ret < 0)
		return ret;
	data->fan_sensitivity = value;

	return 0;
}

/* Apply the cached custom-mode settings. The EC clears PL1/2/4 when custom
 * mode is left, so they are always written here; TCC and fan sensitivity are
 * written as well so the cache stays authoritative. The fan table only needs
 * to be written once, or after userspace changed it, because the EC keeps it
 * across custom-mode exits.
 */
static int uniwill_custom_apply_settings(struct uniwill_data *data)
{
	u8 pl1 = data->pl1;
	u8 pl2 = data->pl2;
	u8 pl4 = data->pl4;
	int ret;

	if (!data->pl_valid) {
		pl1 = 75;
		pl2 = 85;
		pl4 = 85;
	}

	ret = uniwill_write_power_limits(data, pl1, pl2, pl4);
	if (ret < 0)
		return ret;
	if (!data->pl_valid) {
		data->pl1 = pl1;
		data->pl2 = pl2;
		data->pl4 = pl4;
		data->pl_valid = true;
	}

	ret = regmap_write(data->regmap, EC_ADDR_FAN_DEFAULT, data->tcc_offset);
	if (ret < 0)
		return ret;
	ret = regmap_write(data->regmap, EC_ADDR_FAN_SWITCH_SPEED, data->fan_sensitivity);
	if (ret < 0)
		return ret;

	if (!data->tables_valid) {
		ret = uniwill_write_fan_tables(data, uniwill_default_fan_tables);
		if (ret < 0)
			return ret;
		uniwill_pack_fan_tables(uniwill_default_fan_tables, data->fan_tables);
		data->tables_valid = true;
	}

	return 0;
}

/* MR fork: custom-mode switch, on the same shelf as the super-key toggle.
 * echo 1 > custom_mode enters the full custom chain (master switch, flags,
 * independent fan control, table control) and applies the cached custom-mode
 * settings, using the built-in defaults until userspace writes its own power
 * limits / fan tables.
 * echo 0 > custom_mode leaves custom mode and restores the normal fan
 * behavior (REPORT 4.6.1). */
static ssize_t custom_mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_AP_CUSTOM_LIGHT, &value);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", !!(value & AP_CUSTOM_LIGHT_ENABLE));
}

static ssize_t custom_mode_store(struct device *dev, struct device_attribute *attr,
				 const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	/* NB: must return count (bytes written), not the helper's 0 — kernfs
	 * treats a short return as "failed to write whole buffer" and echo/tee
	 * then hang waiting for the rest. */
	if (enable) {
		ret = uniwill_custom_enter(data);
		if (ret < 0)
			return ret;
		return count;
	}

	/* Leave custom mode: clear everything, restore the AP BIOS control
	 * byte, let the EC fall back to its own fan control. */
	ret = uniwill_custom_leave(data);
	if (ret < 0)
		return ret;
	return count;
}
static DEVICE_ATTR_RW(custom_mode);

static const char * const usb_c_power_priority_text[] = {
	[USB_C_POWER_PRIORITY_CHARGING]		= "charging",
	[USB_C_POWER_PRIORITY_PERFORMANCE]	= "performance",
};

static const u8 usb_c_power_priority_value[] = {
	[USB_C_POWER_PRIORITY_CHARGING]		= 0,
	[USB_C_POWER_PRIORITY_PERFORMANCE]	= USB_C_POWER_PRIORITY,
};

static ssize_t usb_c_power_priority_store(struct device *dev,
					  struct device_attribute *attr,
					  const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	enum usb_c_power_priority_options option;
	unsigned int value;
	int ret;

	ret = sysfs_match_string(usb_c_power_priority_text, buf);
	if (ret < 0)
		return ret;

	option = ret;
	value = usb_c_power_priority_value[option];

	guard(mutex)(&data->usb_c_power_priority_lock);

	ret = regmap_update_bits(data->regmap, EC_ADDR_USB_C_POWER_PRIORITY,
				 USB_C_POWER_PRIORITY, value);
	if (ret < 0)
		return ret;

	data->last_usb_c_power_priority_option = option;

	return count;
}

static ssize_t usb_c_power_priority_show(struct device *dev,
					 struct device_attribute *attr,
					 char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_USB_C_POWER_PRIORITY, &value);
	if (ret < 0)
		return ret;

	value &= USB_C_POWER_PRIORITY;

	if (usb_c_power_priority_value[USB_C_POWER_PRIORITY_PERFORMANCE] == value)
		return sysfs_emit(buf, "%s\n",
				  usb_c_power_priority_text[USB_C_POWER_PRIORITY_PERFORMANCE]);

	return sysfs_emit(buf, "%s\n", usb_c_power_priority_text[USB_C_POWER_PRIORITY_CHARGING]);
}

static DEVICE_ATTR_RW(usb_c_power_priority);

static int usb_c_power_priority_restore(struct uniwill_data *data)
{
	unsigned int value;

	value = usb_c_power_priority_value[data->last_usb_c_power_priority_option];

	guard(mutex)(&data->usb_c_power_priority_lock);

	return regmap_update_bits(data->regmap, EC_ADDR_USB_C_POWER_PRIORITY,
				  USB_C_POWER_PRIORITY, value);
}

static int usb_c_power_priority_init(struct uniwill_data *data)
{
	unsigned int value;
	int ret;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_USB_C_POWER_PRIORITY))
		return 0;

	ret = devm_mutex_init(data->dev, &data->usb_c_power_priority_lock);
	if (ret < 0)
		return ret;

	ret = regmap_read(data->regmap, EC_ADDR_USB_C_POWER_PRIORITY, &value);
	if (ret < 0)
		return ret;

	value &= USB_C_POWER_PRIORITY;

	data->last_usb_c_power_priority_option =
		usb_c_power_priority_value[USB_C_POWER_PRIORITY_PERFORMANCE] == value ?
			USB_C_POWER_PRIORITY_PERFORMANCE :
			USB_C_POWER_PRIORITY_CHARGING;

	return 0;
}

/*
 * MR fork: read-only power-input telemetry (barrel DC + both USB-C ports).
 *
 * Everything below is the EC's view of the input path, not a measurement of
 * the actual draw: 0x7CD/0x7CE carry the negotiated (available) watts, so a
 * 65 W USB-C adapter reads 0x41 while a meter in series shows 0 A because the
 * EC refuses to take power from it. UCSI reports the same wattage, but not
 * whether the EC accepts the port as a source - that is TC1P/TC2P.
 */

/* Wattage codes the EC puts in 0x49F bits 3..6, as mapped by the OEM service
 * (GetAdapterWattFromEC, 1183 = 0x49F, v & 0x78); 150 W is its fallback. */
static unsigned int uniwill_adapter_watt(unsigned int code)
{
	switch (code) {
	case 0:		return 330;
	case 8:		return 230;
	case 16:	return 180;
	case 24:	return 150;
	case 32:	return 120;
	case 40:	return 90;
	case 48:	return 65;
	case 56:	return 40;
	case 64:	return 280;
	case 72:	return 210;
	case 80:	return 250;
	case 88:	return 420;
	case 96:	return 240;
	default:	return 150;
	}
}

static ssize_t dc_present_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int status;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_TYPEC_STATUS, &status);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%u\n", !!(status & TYPEC_DC_PRESENT));
}

static DEVICE_ATTR_RO(dc_present);

/*
 * The rated wattage of the barrel adapter the EC identified. Without a barrel
 * adapter the code is meaningless (0 maps to 330 W), so report 0 instead;
 * a USB-C source is described by usb_c*_power/usb_c*_online.
 */
static ssize_t adapter_power_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int status, code;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_TYPEC_STATUS, &status);
	if (ret < 0)
		return ret;

	if (!(status & TYPEC_DC_PRESENT))
		return sysfs_emit(buf, "0\n");

	ret = regmap_read(data->regmap, EC_ADDR_ADAPTER_WATT, &code);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%u\n", uniwill_adapter_watt(code & ADAPTER_WATT_MASK));
}

static DEVICE_ATTR_RO(adapter_power);

static ssize_t uniwill_usb_c_online_show(struct device *dev, unsigned int bit, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int status;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_TYPEC_STATUS, &status);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%u\n", !!(status & bit));
}

static ssize_t usb_c1_online_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return uniwill_usb_c_online_show(dev, TYPEC_PORT1_SOURCE, buf);
}

static DEVICE_ATTR_RO(usb_c1_online);

static ssize_t usb_c2_online_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return uniwill_usb_c_online_show(dev, TYPEC_PORT2_SOURCE, buf);
}

static DEVICE_ATTR_RO(usb_c2_online);

static ssize_t uniwill_usb_c_power_show(struct device *dev, unsigned int reg, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, reg, &value);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%u\n", value);
}

static ssize_t usb_c1_power_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return uniwill_usb_c_power_show(dev, EC_ADDR_USB_C1_POWER, buf);
}

static DEVICE_ATTR_RO(usb_c1_power);

static ssize_t usb_c2_power_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return uniwill_usb_c_power_show(dev, EC_ADDR_USB_C2_POWER, buf);
}

static DEVICE_ATTR_RO(usb_c2_power);

static ssize_t ac_auto_boot_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int regval;
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	if (enable)
		regval = AC_AUTO_BOOT_ENABLE;
	else
		regval = 0;

	ret = regmap_update_bits(data->regmap, EC_ADDR_OEM_9, AC_AUTO_BOOT_ENABLE, regval);
	if (ret < 0)
		return ret;

	return count;
}

static ssize_t ac_auto_boot_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int regval;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_OEM_9, &regval);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", !!(regval & AC_AUTO_BOOT_ENABLE));
}

static DEVICE_ATTR_RW(ac_auto_boot);

static int uniwill_write_usb_powershare_high(struct uniwill_data *data, bool status)
{
	unsigned int value;

	if (status)
		value = TRIGGER_USB_CHARGING;
	else
		value = 0;

	/*
	 * Normaly this RMW-sequence could also trigger the super key toggle,
	 * but the EC seems to take care that those bits are always read as 0.
	 */
	return regmap_update_bits(data->regmap, EC_ADDR_TRIGGER, TRIGGER_USB_CHARGING, value);
}

static ssize_t usb_powershare_high_store(struct device *dev, struct device_attribute *attr,
					 const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret < 0)
		return ret;

	ret = uniwill_write_usb_powershare_high(data, enable);
	if (ret < 0)
		return ret;

	return count;
}

static int uniwill_read_usb_powershare_high(struct uniwill_data *data, bool *status)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_TRIGGER, &value);
	if (ret < 0)
		return ret;

	*status = !!(value & TRIGGER_USB_CHARGING);

	return 0;
}

static ssize_t usb_powershare_high_show(struct device *dev, struct device_attribute *attr,
					char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	bool status;
	int ret;

	ret = uniwill_read_usb_powershare_high(data, &status);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%d\n", status);
}

static DEVICE_ATTR_RW(usb_powershare_high);

/*
 * MR fork: keyboard backlight effect control.
 *
 * EC 0x767 bit7 (RGB_RAINBOW_EFFECT, OEM "RGBKeybaordWelcome_Trigger") makes
 * the EC play its firmware rainbow animation, EC 0x7C5 bits 2..0 select the
 * breathing index (1..4, 0 = off). Both are independent of the static color
 * programmed through the LED class device.
 */
static ssize_t kbd_effect_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int trigger, fan_ctrl;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_TRIGGER, &trigger);
	if (ret < 0)
		return ret;

	ret = regmap_read(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL, &fan_ctrl);
	if (ret < 0)
		return ret;

	if (trigger & RGB_RAINBOW_EFFECT)
		return sysfs_emit(buf, "rainbow\n");
	if (fan_ctrl & KBD_BREATH_MASK)
		return sysfs_emit(buf, "breath\n");

	return sysfs_emit(buf, "static\n");
}

static ssize_t kbd_effect_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int fan_ctrl;
	int ret;

	guard(mutex)(&data->kbd_effect_lock);

	if (sysfs_streq(buf, "static")) {
		ret = regmap_update_bits(data->regmap, EC_ADDR_TRIGGER,
					 RGB_RAINBOW_EFFECT, 0);
		if (ret < 0)
			return ret;

		ret = regmap_update_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL,
					 KBD_BREATH_MASK, 0);
		if (ret < 0)
			return ret;

		/*
		 * Re-latch the static color, otherwise the EC keeps the last
		 * frame of the animation on screen.
		 */
		ret = regmap_write_bits(data->regmap, EC_ADDR_TRIGGER,
					RGB_APPLY_COLOR, RGB_APPLY_COLOR);
		if (ret < 0)
			return ret;
	} else if (sysfs_streq(buf, "rainbow")) {
		ret = regmap_update_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL,
					 KBD_BREATH_MASK, 0);
		if (ret < 0)
			return ret;

		ret = regmap_update_bits(data->regmap, EC_ADDR_TRIGGER,
					 RGB_RAINBOW_EFFECT, RGB_RAINBOW_EFFECT);
		if (ret < 0)
			return ret;
	} else if (sysfs_streq(buf, "breath")) {
		ret = regmap_update_bits(data->regmap, EC_ADDR_TRIGGER,
					 RGB_RAINBOW_EFFECT, 0);
		if (ret < 0)
			return ret;

		ret = regmap_read(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL, &fan_ctrl);
		if (ret < 0)
			return ret;

		/* A zero index would disable breathing, so start at 1. */
		if (!(fan_ctrl & KBD_BREATH_MASK))
			ret = regmap_update_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL,
						 KBD_BREATH_MASK, 1);
		if (ret < 0)
			return ret;
	} else {
		return -EINVAL;
	}

	return count;
}

static DEVICE_ATTR_RW(kbd_effect);

static ssize_t kbd_breath_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int fan_ctrl;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL, &fan_ctrl);
	if (ret < 0)
		return ret;

	return sysfs_emit(buf, "%u\n", (unsigned int)(fan_ctrl & KBD_BREATH_MASK));
}

static ssize_t kbd_breath_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	int ret;

	ret = kstrtouint(buf, 0, &value);
	if (ret < 0)
		return ret;

	if (value > 4)
		return -EINVAL;

	guard(mutex)(&data->kbd_effect_lock);

	/* Breathing replaces the rainbow animation. */
	if (value) {
		ret = regmap_update_bits(data->regmap, EC_ADDR_TRIGGER,
					 RGB_RAINBOW_EFFECT, 0);
		if (ret < 0)
			return ret;
	}

	ret = regmap_update_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL,
				 KBD_BREATH_MASK, FIELD_PREP(KBD_BREATH_MASK, value));
	if (ret < 0)
		return ret;

	return count;
}

static DEVICE_ATTR_RW(kbd_breath);

static struct attribute *uniwill_attrs[] = {
	/* Keyboard-related */
	&dev_attr_fn_lock.attr,
	&dev_attr_super_key_enable.attr,
	&dev_attr_touchpad_toggle_enable.attr,
	/* MR fork: system setting switches (REPORT 4.6.1) */
	&dev_attr_copilot_key_toggle_enable.attr,
	&dev_attr_ac_auto_boot.attr,
	&dev_attr_usb_powershare_high.attr,
	/* MR fork: custom-mode switch (same shelf as the super-key toggle) */
	&dev_attr_custom_mode.attr,
	/* MR fork: keyboard backlight effect bits */
	&dev_attr_kbd_effect.attr,
	&dev_attr_kbd_breath.attr,
	/* Lightbar-related */
	&dev_attr_breathing_in_suspend.attr,
	/* Power-management-related */
	&dev_attr_ctgp_offset.attr,
	/* MR fork: performance mode sub-options */
	&dev_attr_silent_boost.attr,
	&dev_attr_fan_boost.attr,
	&dev_attr_power_limits.attr,
	&dev_attr_tcc_offset.attr,
	&dev_attr_fan_sensitivity.attr,
	&dev_attr_fan_tables.attr,
	/* Upstream: USB-C power distribution profile */
	&dev_attr_usb_c_power_priority.attr,
	/* MR fork: USB-C / DC power-input telemetry (read-only) */
	&dev_attr_dc_present.attr,
	&dev_attr_adapter_power.attr,
	&dev_attr_usb_c1_power.attr,
	&dev_attr_usb_c2_power.attr,
	&dev_attr_usb_c1_online.attr,
	&dev_attr_usb_c2_online.attr,
	NULL
};

static umode_t uniwill_attr_is_visible(struct kobject *kobj, struct attribute *attr, int n)
{
	struct device *dev = kobj_to_dev(kobj);
	struct uniwill_data *data = dev_get_drvdata(dev);

	if (attr == &dev_attr_fn_lock.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_FN_LOCK))
			return attr->mode;
	}

	if (attr == &dev_attr_super_key_enable.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_SUPER_KEY))
			return attr->mode;
	}

	if (attr == &dev_attr_touchpad_toggle_enable.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_TOUCHPAD_TOGGLE))
			return attr->mode;
	}

	if (attr == &dev_attr_copilot_key_toggle_enable.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_PLATFORM_PROFILE))
			return attr->mode;
	}

	if (attr == &dev_attr_breathing_in_suspend.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_LIGHTBAR))
			return attr->mode;
	}

	if (attr == &dev_attr_ctgp_offset.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL))
			return attr->mode;
	}

	if (attr == &dev_attr_kbd_effect.attr || attr == &dev_attr_kbd_breath.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
			return attr->mode;
	}

	if (attr == &dev_attr_silent_boost.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_SILENT_TURBO))
			return attr->mode;
	}

	if (attr == &dev_attr_fan_boost.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_FAN_BOOST))
			return attr->mode;
	}

	if (attr == &dev_attr_power_limits.attr ||
	    attr == &dev_attr_tcc_offset.attr ||
	    attr == &dev_attr_fan_sensitivity.attr ||
	    attr == &dev_attr_fan_tables.attr ||
	    attr == &dev_attr_custom_mode.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_PLATFORM_PROFILE))
			return attr->mode;
	}

	if (attr == &dev_attr_usb_c_power_priority.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_USB_C_POWER_PRIORITY))
			return attr->mode;
	}

	if (attr == &dev_attr_dc_present.attr ||
	    attr == &dev_attr_adapter_power.attr ||
	    attr == &dev_attr_usb_c1_power.attr ||
	    attr == &dev_attr_usb_c2_power.attr ||
	    attr == &dev_attr_usb_c1_online.attr ||
	    attr == &dev_attr_usb_c2_online.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_POWER_INPUT))
			return attr->mode;
	}

	if (attr == &dev_attr_ac_auto_boot.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_AC_AUTO_BOOT))
			return attr->mode;
	}

	if (attr == &dev_attr_usb_powershare_high.attr) {
		if (uniwill_device_supports(data, UNIWILL_FEATURE_USB_POWERSHARE))
			return attr->mode;
	}

	return 0;
}

static const struct attribute_group uniwill_group = {
	.is_visible = uniwill_attr_is_visible,
	.attrs = uniwill_attrs,
};

static const struct attribute_group *uniwill_groups[] = {
	&uniwill_group,
	NULL
};

static umode_t uniwill_is_visible(const void *drvdata, enum hwmon_sensor_types type, u32 attr,
				  int channel)
{
	const struct uniwill_data *data = drvdata;
	unsigned int feature;

	switch (type) {
	case hwmon_temp:
		switch (channel) {
		case 0:
			feature = UNIWILL_FEATURE_CPU_TEMP;
			break;
		case 1:
			feature = UNIWILL_FEATURE_GPU_TEMP;
			break;
		default:
			return 0;
		}
		break;
	case hwmon_fan:
	case hwmon_pwm:
		switch (channel) {
		case 0:
			feature = UNIWILL_FEATURE_PRIMARY_FAN;
			break;
		case 1:
			feature = UNIWILL_FEATURE_SECONDARY_FAN;
			break;
		default:
			return 0;
		}
		break;
	default:
		return 0;
	}

	if (uniwill_device_supports(data, feature))
		return 0444;

	return 0;
}

static int uniwill_read(struct device *dev, enum hwmon_sensor_types type, u32 attr, int channel,
			long *val)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	unsigned int value;
	__be16 rpm;
	int ret;

	switch (type) {
	case hwmon_temp:
		switch (channel) {
		case 0:
			ret = regmap_read(data->regmap, EC_ADDR_CPU_TEMP, &value);
			break;
		case 1:
			ret = regmap_read(data->regmap, EC_ADDR_GPU_TEMP, &value);
			break;
		default:
			return -EOPNOTSUPP;
		}

		if (ret < 0)
			return ret;

		*val = value * MILLIDEGREE_PER_DEGREE;
		return 0;
	case hwmon_fan:
		switch (channel) {
		case 0:
			ret = regmap_bulk_read(data->regmap, EC_ADDR_MAIN_FAN_RPM_1, &rpm,
					       sizeof(rpm));
			break;
		case 1:
			ret = regmap_bulk_read(data->regmap, EC_ADDR_SECOND_FAN_RPM_1, &rpm,
					       sizeof(rpm));
			break;
		default:
			return -EOPNOTSUPP;
		}

		if (ret < 0)
			return ret;

		*val = be16_to_cpu(rpm);
		return 0;
	case hwmon_pwm:
		switch (channel) {
		case 0:
			ret = regmap_read(data->regmap, EC_ADDR_PWM_1, &value);
			break;
		case 1:
			ret = regmap_read(data->regmap, EC_ADDR_PWM_2, &value);
			break;
		default:
			return -EOPNOTSUPP;
		}

		if (ret < 0)
			return ret;

		*val = fixp_linear_interpolate(0, 0, PWM_MAX, U8_MAX, value);
		return 0;
	default:
		return -EOPNOTSUPP;
	}
}

static int uniwill_read_string(struct device *dev, enum hwmon_sensor_types type, u32 attr,
			       int channel, const char **str)
{
	switch (type) {
	case hwmon_temp:
		*str = uniwill_temp_labels[channel];
		return 0;
	case hwmon_fan:
		*str = uniwill_fan_labels[channel];
		return 0;
	default:
		return -EOPNOTSUPP;
	}
}

static const struct hwmon_ops uniwill_ops = {
	.is_visible = uniwill_is_visible,
	.read = uniwill_read,
	.read_string = uniwill_read_string,
};

static const struct hwmon_channel_info * const uniwill_info[] = {
	HWMON_CHANNEL_INFO(chip, HWMON_C_REGISTER_TZ),
	HWMON_CHANNEL_INFO(temp,
			   HWMON_T_INPUT | HWMON_T_LABEL,
			   HWMON_T_INPUT | HWMON_T_LABEL),
	HWMON_CHANNEL_INFO(fan,
			   HWMON_F_INPUT | HWMON_F_LABEL,
			   HWMON_F_INPUT | HWMON_F_LABEL),
	HWMON_CHANNEL_INFO(pwm,
			   HWMON_PWM_INPUT,
			   HWMON_PWM_INPUT),
	NULL
};

static const struct hwmon_chip_info uniwill_chip_info = {
	.ops = &uniwill_ops,
	.info = uniwill_info,
};

static int uniwill_hwmon_init(struct uniwill_data *data)
{
	struct device *hdev;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_CPU_TEMP) &&
	    !uniwill_device_supports(data, UNIWILL_FEATURE_GPU_TEMP) &&
	    !uniwill_device_supports(data, UNIWILL_FEATURE_PRIMARY_FAN) &&
	    !uniwill_device_supports(data, UNIWILL_FEATURE_SECONDARY_FAN))
		return 0;

	hdev = devm_hwmon_device_register_with_info(data->dev, "uniwill", data,
						    &uniwill_chip_info, NULL);

	return PTR_ERR_OR_ZERO(hdev);
}

static const unsigned int uniwill_led_channel_to_bat_reg[LED_CHANNELS] = {
	EC_ADDR_LIGHTBAR_BAT_RED,
	EC_ADDR_LIGHTBAR_BAT_GREEN,
	EC_ADDR_LIGHTBAR_BAT_BLUE,
};

static const unsigned int uniwill_led_channel_to_ac_reg[LED_CHANNELS] = {
	EC_ADDR_LIGHTBAR_AC_RED,
	EC_ADDR_LIGHTBAR_AC_GREEN,
	EC_ADDR_LIGHTBAR_AC_BLUE,
};

static int uniwill_led_brightness_set(struct led_classdev *led_cdev, enum led_brightness brightness)
{
	struct led_classdev_mc *led_mc_cdev = lcdev_to_mccdev(led_cdev);
	struct uniwill_data *data = container_of(led_mc_cdev, struct uniwill_data, led_mc_cdev);
	unsigned int value;
	int ret;

	guard(mutex)(&data->led_lock);

	for (int i = 0; i < LED_CHANNELS; i++) {
		ret = regmap_write(data->regmap, uniwill_led_channel_to_ac_reg[i],
				   data->led_mc_subled_info[i].intensity);
		if (ret < 0)
			return ret;

		ret = regmap_write(data->regmap, uniwill_led_channel_to_bat_reg[i],
				   data->led_mc_subled_info[i].intensity);
		if (ret < 0)
			return ret;
	}

	if (brightness)
		value = 0;
	else
		value = LIGHTBAR_S0_OFF;

	ret = regmap_update_bits(data->regmap, EC_ADDR_LIGHTBAR_AC_CTRL, LIGHTBAR_S0_OFF, value);
	if (ret < 0)
		return ret;

	return regmap_update_bits(data->regmap, EC_ADDR_LIGHTBAR_BAT_CTRL, LIGHTBAR_S0_OFF, value);
}

static int uniwill_led_hw_control_set(struct led_classdev *led_cdev, unsigned long flags)
{
	struct led_classdev_mc *led_mc_cdev = lcdev_to_mccdev(led_cdev);
	struct uniwill_data *data = container_of(led_mc_cdev, struct uniwill_data, led_mc_cdev);
	unsigned int value;
	int ret;

	guard(mutex)(&data->led_lock);

	if (flags)
		value = LIGHTBAR_WELCOME;
	else
		value = LIGHTBAR_S0_OFF;

	ret = regmap_update_bits(data->regmap, EC_ADDR_LIGHTBAR_AC_CTRL,
				 LIGHTBAR_S0_OFF | LIGHTBAR_WELCOME, value);
	if (ret < 0)
		return ret;

	ret = regmap_update_bits(data->regmap, EC_ADDR_LIGHTBAR_BAT_CTRL,
				 LIGHTBAR_S0_OFF | LIGHTBAR_WELCOME, value);
	if (ret < 0)
		return ret;

	/* The LED is always on during hw control */
	led_cdev->brightness = flags;

	return 0;
}

static int uniwill_lightbar_trigger_activate(struct led_classdev *led_cdev)
{
	return led_cdev->hw_control_set(led_cdev, 1);
}

static void uniwill_lightbar_trigger_deactivate(struct led_classdev *led_cdev)
{
	int ret;

	ret = led_cdev->hw_control_set(led_cdev, 0);
	if (ret < 0)
		dev_err(led_cdev->dev, "Failed to stop rainbow animation: %d\n", ret);
}

static struct led_hw_trigger_type uniwill_lightbar_trigger_type;

static struct led_trigger uniwill_lightbar_trigger = {
	.name = "uniwill-rainbow",
	.activate = uniwill_lightbar_trigger_activate,
	.deactivate = uniwill_lightbar_trigger_deactivate,
	.trigger_type = &uniwill_lightbar_trigger_type,
};

#define LIGHTBAR_MASK	(LIGHTBAR_APP_EXISTS | LIGHTBAR_S0_OFF | LIGHTBAR_S3_OFF | \
			 LIGHTBAR_MODERN_STANDBY_ON | LIGHTBAR_WELCOME)

static int uniwill_led_init(struct uniwill_data *data)
{
	struct led_init_data init_data = {
		.devicename = DRIVER_NAME,
		.default_label = "rgb:" LED_FUNCTION_STATUS,
		.devname_mandatory = true,
	};
	unsigned int color_indices[3] = {
		LED_COLOR_ID_RED,
		LED_COLOR_ID_GREEN,
		LED_COLOR_ID_BLUE,
	};
	unsigned int value;
	int ret;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_LIGHTBAR))
		return 0;

	ret = devm_mutex_init(data->dev, &data->led_lock);
	if (ret < 0)
		return ret;

	/*
	 * The EC has separate lightbar settings for AC and battery mode,
	 * so we have to ensure that both settings are the same.
	 */
	ret = regmap_read(data->regmap, EC_ADDR_LIGHTBAR_AC_CTRL, &value);
	if (ret < 0)
		return ret;

	value |= LIGHTBAR_APP_EXISTS;
	if (value & LIGHTBAR_S3_OFF)
		value &= ~LIGHTBAR_MODERN_STANDBY_ON;
	else
		value |= LIGHTBAR_MODERN_STANDBY_ON;

	ret = regmap_write(data->regmap, EC_ADDR_LIGHTBAR_AC_CTRL, value);
	if (ret < 0)
		return ret;

	/*
	 * The breathing animation during suspend is not supported when
	 * running on battery power.
	 */
	value |= LIGHTBAR_S3_OFF;
	value &= ~LIGHTBAR_MODERN_STANDBY_ON;
	ret = regmap_update_bits(data->regmap, EC_ADDR_LIGHTBAR_BAT_CTRL, LIGHTBAR_MASK, value);
	if (ret < 0)
		return ret;

	data->led_mc_cdev.led_cdev.color = LED_COLOR_ID_RGB;
	data->led_mc_cdev.led_cdev.max_brightness = 1;
	data->led_mc_cdev.led_cdev.flags = LED_REJECT_NAME_CONFLICT;
	data->led_mc_cdev.led_cdev.brightness_set_blocking = uniwill_led_brightness_set;
	data->led_mc_cdev.led_cdev.trigger_type = &uniwill_lightbar_trigger_type;
	data->led_mc_cdev.led_cdev.hw_control_trigger = uniwill_lightbar_trigger.name;
	data->led_mc_cdev.led_cdev.hw_control_set = uniwill_led_hw_control_set;

	if (value & LIGHTBAR_S0_OFF)
		data->led_mc_cdev.led_cdev.brightness = 0;
	else
		data->led_mc_cdev.led_cdev.brightness = 1;

	if (value & LIGHTBAR_WELCOME)
		data->led_mc_cdev.led_cdev.default_trigger = uniwill_lightbar_trigger.name;

	for (int i = 0; i < LED_CHANNELS; i++) {
		data->led_mc_subled_info[i].color_index = color_indices[i];

		ret = regmap_read(data->regmap, uniwill_led_channel_to_ac_reg[i], &value);
		if (ret < 0)
			return ret;

		/*
		 * Make sure that the initial intensity value is not greater than
		 * the maximum intensity.
		 */
		value = min(data->lightbar_max_intensity, value);
		ret = regmap_write(data->regmap, uniwill_led_channel_to_ac_reg[i], value);
		if (ret < 0)
			return ret;

		ret = regmap_write(data->regmap, uniwill_led_channel_to_bat_reg[i], value);
		if (ret < 0)
			return ret;

		data->led_mc_subled_info[i].intensity = value;
		data->led_mc_subled_info[i].max_intensity = data->lightbar_max_intensity;
		data->led_mc_subled_info[i].channel = i;
	}

	data->led_mc_cdev.subled_info = data->led_mc_subled_info;
	data->led_mc_cdev.num_colors = LED_CHANNELS;

	return devm_led_classdev_multicolor_register_ext(data->dev, &data->led_mc_cdev,
							 &init_data);
}

static int uniwill_notify_kbd_led(struct uniwill_data *data, int brightness)
{
	struct led_classdev *led_cdev;
	int ret;

	/*
	 * The devices with 3 brightness level keyboards send
	 * UNIWILL_OSD_KB_LED_LEVEL0, UNIWILL_OSD_KB_LED_LEVEL2, and
	 * UNIWILL_OSD_KB_LED_LEVEL4 which need to be mapped to 0, 1, and 2.
	 */
	switch (data->kbd_led_max_brightness) {
	case 4:
		break;
	case 2:
		switch (brightness) {
		case 0:
			break;
		case 2:
			brightness = 1;
			break;
		case 4:
			brightness = 2;
			break;
		default:
			return -EINVAL;
		}
		break;
	default:
		return -EINVAL;
	}

	if (data->kbd_led_single_color)
		led_cdev = &data->kbd_led_cdev;
	else
		led_cdev = &data->kbd_led_mc_cdev.led_cdev;

	guard(mutex)(&led_cdev->led_access);

	/* Sync the LED brightness with the actual hardware state */
	ret = led_update_brightness(led_cdev);
	if (ret < 0)
		return ret;

	led_classdev_notify_brightness_hw_changed(led_cdev, brightness);

	return 0;
}

#define KBD_LED_MASK	(KBD_BRIGHTNESS_MASK | KBD_APPLY | KBD_POWER_OFF)

static int uniwill_kbd_led_write_brightness(struct uniwill_data *data, int brightness)
{
	/* KBD_POWER_OFF is always implicitly cleared */
	unsigned int regval = FIELD_PREP(KBD_BRIGHTNESS_MASK, brightness) | KBD_APPLY;

	/* We must ensure that the "apply" bit is always written */
	return regmap_write_bits(data->regmap, EC_ADDR_KBD_STATUS, KBD_LED_MASK, regval);
}

static int uniwill_kbd_led_read_brightness(struct uniwill_data *data)
{
	unsigned int regval;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_KBD_STATUS, &regval);
	if (ret < 0)
		return ret;

	return min(FIELD_GET(KBD_BRIGHTNESS_MASK, regval), data->kbd_led_max_brightness);
}

static int uniwill_kbd_led_brightness_set(struct led_classdev *led_cdev,
					  enum led_brightness brightness)
{
	struct uniwill_data *data = container_of(led_cdev, struct uniwill_data, kbd_led_cdev);

	return uniwill_kbd_led_write_brightness(data, brightness);
}

static enum led_brightness uniwill_kbd_led_brightness_get(struct led_classdev *led_cdev)
{
	struct uniwill_data *data = container_of(led_cdev, struct uniwill_data, kbd_led_cdev);

	return uniwill_kbd_led_read_brightness(data);
}

static const unsigned int uniwill_kbd_led_channel_to_reg[KBD_LED_CHANNELS] = {
	EC_ADDR_RGB_RED,
	EC_ADDR_RGB_GREEN,
	EC_ADDR_RGB_BLUE,
};

static int uniwill_kbd_led_mc_brightness_set(struct led_classdev *led_cdev,
					     enum led_brightness brightness)
{
	struct led_classdev_mc *led_mc_cdev = lcdev_to_mccdev(led_cdev);
	struct uniwill_data *data = container_of(led_mc_cdev, struct uniwill_data, kbd_led_mc_cdev);
	unsigned int min_intensity = 0;
	unsigned int regval;
	int ret;

	guard(mutex)(&data->kbd_rgb_led_lock);

	/*
	 * The EC interprets a RGB value of 0x000000 as a command to restore
	 * the device-specific default RGB value. Work around this by writing
	 * a RGB value of 0x010101 (faint white) instead.
	 */
	if (data->kbd_led_mc_subled_info[0].intensity == 0 &&
	    data->kbd_led_mc_subled_info[1].intensity == 0 &&
	    data->kbd_led_mc_subled_info[2].intensity == 0)
		min_intensity = 1;

	for (int i = 0; i < KBD_LED_CHANNELS; i++) {
		regval = max(data->kbd_led_mc_subled_info[i].intensity, min_intensity);
		ret = regmap_write(data->regmap, uniwill_kbd_led_channel_to_reg[i], regval);
		if (ret < 0)
			return ret;
	}

	ret = regmap_write_bits(data->regmap, EC_ADDR_TRIGGER, RGB_APPLY_COLOR, RGB_APPLY_COLOR);
	if (ret < 0)
		return ret;

	return uniwill_kbd_led_write_brightness(data, brightness);
}

static enum led_brightness uniwill_kbd_led_mc_brightness_get(struct led_classdev *led_cdev)
{
	struct led_classdev_mc *led_mc_cdev = lcdev_to_mccdev(led_cdev);
	struct uniwill_data *data = container_of(led_mc_cdev, struct uniwill_data, kbd_led_mc_cdev);

	return uniwill_kbd_led_read_brightness(data);
}

static int uniwill_white_kbd_led_init(struct uniwill_data *data)
{
	struct led_init_data init_data = {
		.default_label = "white:" LED_FUNCTION_KBD_BACKLIGHT,
		.devicename = DRIVER_NAME,
		.devname_mandatory = true,
	};

	data->kbd_led_cdev.max_brightness = data->kbd_led_max_brightness;
	data->kbd_led_cdev.color = LED_COLOR_ID_WHITE;
	data->kbd_led_cdev.flags = LED_BRIGHT_HW_CHANGED | LED_REJECT_NAME_CONFLICT;
	data->kbd_led_cdev.brightness_set_blocking = uniwill_kbd_led_brightness_set;
	data->kbd_led_cdev.brightness_get = uniwill_kbd_led_brightness_get;

	return devm_led_classdev_register_ext(data->dev, &data->kbd_led_cdev, &init_data);
}

static int uniwill_rgb_kbd_led_init(struct uniwill_data *data)
{
	unsigned int color_indices[KBD_LED_CHANNELS] = {
		LED_COLOR_ID_RED,
		LED_COLOR_ID_GREEN,
		LED_COLOR_ID_BLUE,
	};
	struct led_init_data init_data = {
		.default_label = "rgb:" LED_FUNCTION_KBD_BACKLIGHT,
		.devicename = DRIVER_NAME,
		.devname_mandatory = true,
	};
	bool intensity_all_zeros = true;
	bool needs_trigger = false;
	unsigned int regval;
	int ret;

	for (int i = 0; i < KBD_LED_CHANNELS; i++) {
		data->kbd_led_mc_subled_info[i].color_index = color_indices[i];

		ret = regmap_read(data->regmap, uniwill_kbd_led_channel_to_reg[i], &regval);
		if (ret < 0)
			return ret;

		/*
		 * Make sure that the initial intensity value is not greater than
		 * the maximum intensity.
		 */
		if (regval > KBD_LED_MAX_INTENSITY) {
			regval = KBD_LED_MAX_INTENSITY;
			ret = regmap_write(data->regmap, uniwill_kbd_led_channel_to_reg[i], regval);
			if (ret < 0)
				return ret;

			needs_trigger = true;
		}

		if (regval)
			intensity_all_zeros = false;

		data->kbd_led_mc_subled_info[i].intensity = regval;
		data->kbd_led_mc_subled_info[i].max_intensity = KBD_LED_MAX_INTENSITY;
		data->kbd_led_mc_subled_info[i].channel = i;
	}

	/* See uniwill_kbd_led_mc_brightness_set() for an explaination. */
	if (intensity_all_zeros) {
		for (int i = 0; i < KBD_LED_CHANNELS; i++) {
			data->kbd_led_mc_subled_info[i].intensity = 1;
			ret = regmap_write(data->regmap, uniwill_kbd_led_channel_to_reg[i], 1);
			if (ret < 0)
				return ret;
		}

		needs_trigger = true;
	}

	if (needs_trigger) {
		ret = regmap_write_bits(data->regmap, EC_ADDR_TRIGGER, RGB_APPLY_COLOR,
					RGB_APPLY_COLOR);
		if (ret < 0)
			return ret;
	}

	ret = devm_mutex_init(data->dev, &data->kbd_rgb_led_lock);
	if (ret < 0)
		return ret;

	data->kbd_led_mc_cdev.led_cdev.max_brightness = data->kbd_led_max_brightness;
	data->kbd_led_mc_cdev.led_cdev.color = LED_COLOR_ID_RGB;
	data->kbd_led_mc_cdev.led_cdev.flags = LED_BRIGHT_HW_CHANGED | LED_REJECT_NAME_CONFLICT;
	data->kbd_led_mc_cdev.led_cdev.brightness_set_blocking = uniwill_kbd_led_mc_brightness_set;
	data->kbd_led_mc_cdev.led_cdev.brightness_get = uniwill_kbd_led_mc_brightness_get;
	data->kbd_led_mc_cdev.subled_info = data->kbd_led_mc_subled_info;
	data->kbd_led_mc_cdev.num_colors = KBD_LED_CHANNELS;

	return devm_led_classdev_multicolor_register_ext(data->dev, &data->kbd_led_mc_cdev,
							 &init_data);
}

static int uniwill_kbd_led_init(struct uniwill_data *data)
{
	unsigned int regval;
	int ret;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
		return 0;

	ret = devm_mutex_init(data->dev, &data->kbd_effect_lock);
	if (ret < 0)
		return ret;

	ret = regmap_read(data->regmap, EC_ADDR_SUPPORT_2, &regval);
	if (ret < 0)
		return ret;

	if (!(regval & CHINA_MODE)) {
		ret = regmap_set_bits(data->regmap, EC_ADDR_BIOS_OEM_2, ENABLE_CHINA_MODE);
		if (ret < 0)
			return ret;
	}

	ret = regmap_read(data->regmap, EC_ADDR_KBD_STATUS, &regval);
	if (ret < 0)
		return ret;

	regval |= KBD_APPLY;
	regval &= ~KBD_POWER_OFF;
	ret = regmap_write(data->regmap, EC_ADDR_KBD_STATUS, regval);
	if (ret < 0)
		return ret;

	if (data->kbd_led_single_color)
		return uniwill_white_kbd_led_init(data);

	return uniwill_rgb_kbd_led_init(data);
}

static unsigned int uniwill_sanitize_battery_threshold(unsigned int value)
{
	/* 0 means "charging threshold not active" */
	if (!value)
		return 100;

	/* Guard against invalid values */
	return min(value, 100);
}

static int uniwill_read_charge_type(struct uniwill_data *data, enum power_supply_charge_type *type)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_OEM_4, &value);
	if (ret < 0)
		return ret;

	switch (FIELD_GET(CHARGING_PROFILE_MASK, value)) {
	case CHARGING_PROFILE_HIGH_CAPACITY:
		*type = POWER_SUPPLY_CHARGE_TYPE_STANDARD;
		return 0;
	case CHARGING_PROFILE_BALANCED:
		*type = POWER_SUPPLY_CHARGE_TYPE_LONGLIFE;
		return 0;
	case CHARGING_PROFILE_STATIONARY:
		*type = POWER_SUPPLY_CHARGE_TYPE_TRICKLE;
		return 0;
	default:
		return -EPROTO;
	}
}

static int uniwill_get_property(struct power_supply *psy, const struct power_supply_ext *ext,
				void *drvdata, enum power_supply_property psp,
				union power_supply_propval *val)
{
	struct uniwill_data *data = drvdata;
	union power_supply_propval prop;
	unsigned int regval;
	int ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_TYPES:
		/*
		 * We need to use the cached value here because the charging mode
		 * reported by the EC might temporarily change when a external power
		 * source has been connected.
		 */
		mutex_lock(&data->charge_type_lock);
		val->intval = data->last_charge_type;
		mutex_unlock(&data->charge_type_lock);
		return 0;
	case POWER_SUPPLY_PROP_HEALTH:
		ret = power_supply_get_property_direct(psy, POWER_SUPPLY_PROP_PRESENT, &prop);
		if (ret < 0)
			return ret;

		if (!prop.intval) {
			val->intval = POWER_SUPPLY_HEALTH_NO_BATTERY;
			return 0;
		}

		ret = power_supply_get_property_direct(psy, POWER_SUPPLY_PROP_STATUS, &prop);
		if (ret < 0)
			return ret;

		if (prop.intval == POWER_SUPPLY_STATUS_UNKNOWN) {
			val->intval = POWER_SUPPLY_HEALTH_UNKNOWN;
			return 0;
		}

		ret = regmap_read(data->regmap, EC_ADDR_BAT_ALERT, &regval);
		if (ret < 0)
			return ret;

		if (regval) {
			/* Charging issue */
			val->intval = POWER_SUPPLY_HEALTH_UNSPEC_FAILURE;
			return 0;
		}

		val->intval = POWER_SUPPLY_HEALTH_GOOD;
		return 0;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		ret = regmap_read(data->regmap, EC_ADDR_CHARGE_CTRL, &regval);
		if (ret < 0)
			return ret;

		regval = FIELD_GET(CHARGE_CTRL_MASK, regval);
		val->intval = uniwill_sanitize_battery_threshold(regval);
		return 0;
	default:
		return -EINVAL;
	}
}

static int uniwill_write_charge_type(struct uniwill_data *data, enum power_supply_charge_type type)
{
	unsigned int value;

	switch (type) {
	case POWER_SUPPLY_CHARGE_TYPE_TRICKLE:
		value = FIELD_PREP(CHARGING_PROFILE_MASK, CHARGING_PROFILE_STATIONARY);
		break;
	case POWER_SUPPLY_CHARGE_TYPE_STANDARD:
		value = FIELD_PREP(CHARGING_PROFILE_MASK, CHARGING_PROFILE_HIGH_CAPACITY);
		break;
	case POWER_SUPPLY_CHARGE_TYPE_LONGLIFE:
		value = FIELD_PREP(CHARGING_PROFILE_MASK, CHARGING_PROFILE_BALANCED);
		break;
	default:
		return -EINVAL;
	}

	return regmap_update_bits(data->regmap, EC_ADDR_OEM_4, CHARGING_PROFILE_MASK, value);
}

static int uniwill_restore_charge_type(struct uniwill_data *data)
{
	guard(mutex)(&data->charge_type_lock);

	return uniwill_write_charge_type(data, data->last_charge_type);
}

static int uniwill_set_property(struct power_supply *psy, const struct power_supply_ext *ext,
				void *drvdata, enum power_supply_property psp,
				const union power_supply_propval *val)
{
	struct uniwill_data *data = drvdata;
	int ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_TYPES:
		mutex_lock(&data->charge_type_lock);

		ret = uniwill_write_charge_type(data, val->intval);
		if (ret >= 0)
			data->last_charge_type = val->intval;

		mutex_unlock(&data->charge_type_lock);

		return ret;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		if (val->intval < 0 || val->intval > 100)
			return -EINVAL;

		return regmap_update_bits(data->regmap, EC_ADDR_CHARGE_CTRL, CHARGE_CTRL_MASK,
					  max(val->intval, 1));
	default:
		return -EINVAL;
	}
}

static int uniwill_property_is_writeable(struct power_supply *psy,
					 const struct power_supply_ext *ext, void *drvdata,
					 enum power_supply_property psp)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_TYPES:
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		return true;
	default:
		return false;
	}
}

static const enum power_supply_property uniwill_charge_limit_properties[] = {
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
};

static const struct power_supply_ext uniwill_charge_limit_extension = {
	.name = DRIVER_NAME,
	.properties = uniwill_charge_limit_properties,
	.num_properties = ARRAY_SIZE(uniwill_charge_limit_properties),
	.get_property = uniwill_get_property,
	.set_property = uniwill_set_property,
	.property_is_writeable = uniwill_property_is_writeable,
};

static const enum power_supply_property uniwill_charge_modes_properties[] = {
	POWER_SUPPLY_PROP_CHARGE_TYPES,
	POWER_SUPPLY_PROP_HEALTH,
};

static const struct power_supply_ext uniwill_charge_modes_extension = {
	.name = DRIVER_NAME,
	.charge_types = BIT(POWER_SUPPLY_CHARGE_TYPE_TRICKLE) |
			BIT(POWER_SUPPLY_CHARGE_TYPE_STANDARD) |
			BIT(POWER_SUPPLY_CHARGE_TYPE_LONGLIFE),
	.properties = uniwill_charge_modes_properties,
	.num_properties = ARRAY_SIZE(uniwill_charge_modes_properties),
	.get_property = uniwill_get_property,
	.set_property = uniwill_set_property,
	.property_is_writeable = uniwill_property_is_writeable,
};

static int uniwill_add_battery(struct power_supply *battery, struct acpi_battery_hook *hook)
{
	struct uniwill_data *data = container_of(hook, struct uniwill_data, hook);
	struct uniwill_battery_entry *entry;
	int ret;

	entry = kzalloc_obj(*entry);
	if (!entry)
		return -ENOMEM;

	if (uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT))
		ret = power_supply_register_extension(battery, &uniwill_charge_limit_extension,
						      data->dev, data);
	else
		ret = power_supply_register_extension(battery, &uniwill_charge_modes_extension,
						      data->dev, data);

	if (ret < 0) {
		kfree(entry);
		return ret;
	}

	guard(mutex)(&data->battery_lock);

	entry->battery = battery;
	list_add(&entry->head, &data->batteries);

	return 0;
}

static int uniwill_remove_battery(struct power_supply *battery, struct acpi_battery_hook *hook)
{
	struct uniwill_data *data = container_of(hook, struct uniwill_data, hook);
	struct uniwill_battery_entry *entry, *tmp;

	scoped_guard(mutex, &data->battery_lock) {
		list_for_each_entry_safe(entry, tmp, &data->batteries, head) {
			if (entry->battery == battery) {
				list_del(&entry->head);
				kfree(entry);
				break;
			}
		}
	}

	if (uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT))
		power_supply_unregister_extension(battery, &uniwill_charge_limit_extension);
	else
		power_supply_unregister_extension(battery, &uniwill_charge_modes_extension);

	return 0;
}

static int uniwill_battery_init(struct uniwill_data *data)
{
	unsigned int value, threshold, sanitized;
	int ret;

	if (uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT)) {
		ret = regmap_read(data->regmap, EC_ADDR_CHARGE_CTRL, &value);
		if (ret < 0)
			return ret;

		/*
		 * The charge control threshold might be initialized with 0 by
		 * the EC to signal that said threshold is uninitialized. We thus
		 * need to replace this placeholder value with a valid one (100)
		 * to signal that we want to take control of battery charging.
		 * For the sake of completeness we also apply this to other
		 * invalid threshold values.
		 */
		threshold = FIELD_GET(CHARGE_CTRL_MASK, value);
		sanitized = uniwill_sanitize_battery_threshold(threshold);
		if (threshold != sanitized) {
			FIELD_MODIFY(CHARGE_CTRL_MASK, &value, sanitized);
			ret = regmap_write(data->regmap, EC_ADDR_CHARGE_CTRL, value);
			if (ret < 0)
				return ret;
		}
	} else if (uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_MODES)) {
		ret = devm_mutex_init(data->dev, &data->charge_type_lock);
		if (ret < 0)
			return ret;

		ret = uniwill_read_charge_type(data, &data->last_charge_type);
		if (ret < 0)
			return ret;
	} else {
		return 0;
	}

	ret = devm_mutex_init(data->dev, &data->battery_lock);
	if (ret < 0)
		return ret;

	INIT_LIST_HEAD(&data->batteries);
	data->hook.name = "Uniwill Battery Extension";
	data->hook.add_battery = uniwill_add_battery;
	data->hook.remove_battery = uniwill_remove_battery;

	return devm_battery_hook_register(data->dev, &data->hook);
}

static int uniwill_notifier_call(struct notifier_block *nb, unsigned long action, void *dummy)
{
	struct uniwill_data *data = container_of(nb, struct uniwill_data, nb);
	struct uniwill_battery_entry *entry;
	int ret;

	switch (action) {
	case UNIWILL_OSD_BATTERY_ALERT:
		if (!uniwill_device_supports_any(data,
						 UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT |
						 UNIWILL_FEATURE_BATTERY_CHARGE_MODES))
			return NOTIFY_DONE;

		mutex_lock(&data->battery_lock);
		list_for_each_entry(entry, &data->batteries, head) {
			power_supply_changed(entry->battery);
		}
		mutex_unlock(&data->battery_lock);

		return NOTIFY_OK;
	case UNIWILL_OSD_DC_ADAPTER_CHANGED:
		if (!uniwill_device_supports_any(data,
						 UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
						 UNIWILL_FEATURE_USB_C_POWER_PRIORITY))
			return NOTIFY_DONE;

		if (uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_MODES)) {
			ret = uniwill_restore_charge_type(data);
			if (ret < 0)
				return notifier_from_errno(ret);
		}

		if (uniwill_device_supports(data, UNIWILL_FEATURE_USB_C_POWER_PRIORITY)) {
			ret = usb_c_power_priority_restore(data);
			if (ret < 0)
				return notifier_from_errno(ret);
		}

		return NOTIFY_OK;
	case UNIWILL_OSD_PERFORMANCE_MODE_TOGGLE:
		/* MR fork: performance hotkey. When perf_key_auto is set we cycle
		 * the platform profile inside the driver (quiet -> balanced ->
		 * performance) so the key works out of the box, matching the
		 * firmware behaviour when no software is present. The KEY_F14
		 * input event is still emitted afterwards for userspace OSDs. */
		if (perf_key_auto) {
			uniwill_profile_cycle(data);
			if (data->profile_dev)
				platform_profile_notify(data->profile_dev);
		}
		fallthrough;
	case UNIWILL_OSD_FN_LOCK:
		if (!uniwill_device_supports(data, UNIWILL_FEATURE_FN_LOCK))
			return NOTIFY_DONE;

		sysfs_notify(&data->dev->kobj, NULL, "fn_lock");

		return NOTIFY_OK;
	case UNIWILL_OSD_KB_LED_LEVEL0:
		if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
			return NOTIFY_DONE;

		return notifier_from_errno(uniwill_notify_kbd_led(data, 0));
	case UNIWILL_OSD_KB_LED_LEVEL1:
		if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
			return NOTIFY_DONE;

		return notifier_from_errno(uniwill_notify_kbd_led(data, 1));
	case UNIWILL_OSD_KB_LED_LEVEL2:
		if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
			return NOTIFY_DONE;

		return notifier_from_errno(uniwill_notify_kbd_led(data, 2));
	case UNIWILL_OSD_KB_LED_LEVEL3:
		if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
			return NOTIFY_DONE;

		return notifier_from_errno(uniwill_notify_kbd_led(data, 3));
	case UNIWILL_OSD_KB_LED_LEVEL4:
		if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
			return NOTIFY_DONE;

		return notifier_from_errno(uniwill_notify_kbd_led(data, 4));
	default:
		mutex_lock(&data->input_lock);
		sparse_keymap_report_event(data->input_device, action, 1, true);
		mutex_unlock(&data->input_lock);

		return NOTIFY_OK;
	}
}

static int uniwill_input_init(struct uniwill_data *data)
{
	int ret;

	ret = devm_mutex_init(data->dev, &data->input_lock);
	if (ret < 0)
		return ret;

	data->input_device = devm_input_allocate_device(data->dev);
	if (!data->input_device)
		return -ENOMEM;

	ret = sparse_keymap_setup(data->input_device, uniwill_keymap, NULL);
	if (ret < 0)
		return ret;

	data->input_device->name = "Uniwill WMI hotkeys";
	data->input_device->phys = "wmi/input0";
	data->input_device->id.bustype = BUS_HOST;
	ret = input_register_device(data->input_device);
	if (ret < 0)
		return ret;

	data->nb.notifier_call = uniwill_notifier_call;

	return devm_uniwill_wmi_register_notifier(data->dev, &data->nb);
}

static void uniwill_disable_manual_control(void *context)
{
	struct uniwill_data *data = context;

	regmap_clear_bits(data->regmap, EC_ADDR_AP_OEM, ENABLE_MANUAL_CTRL);
}

static int uniwill_ec_init(struct uniwill_data *data)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_PROJECT_ID, &value);
	if (ret < 0)
		return ret;

	data->project_id = value;
	dev_dbg(data->dev, "Project ID: %u\n", value);

	ret = regmap_set_bits(data->regmap, EC_ADDR_AP_OEM, ENABLE_MANUAL_CTRL);
	if (ret < 0)
		return ret;

	/* MR fork: clear leftover custom-mode state from a previous session.
	 * EC RAM survives reboots, so a leftover 0x726 bit7/0x727 bit6/0x7C6
	 * bit2 would make platform_profile report "custom" at startup and
	 * confuse power-profiles-daemon. The daemon re-applies the fan tables
	 * and re-enables custom mode later. Power limits (0x783-785) are cleared
	 * like the OEM service does when leaving custom mode; VRM limits are
	 * intentionally NOT touched (measured: they survive, 0x753=65/0x754=120).
	 * The custom master switch (0x706) and the independent fan control
	 * (0x7C5 bit7) are cleared too, matching the OEM leave-custom sequence. */
	ret = regmap_write(data->regmap, EC_ADDR_AP_BIOS_CONTROL, AP_BIOS_CUSTOM_MODE_OFF);
	if (ret < 0)
		return ret;
	ret = regmap_clear_bits(data->regmap, EC_ADDR_OEM_9, EC_CUSTOM_MODE_ENABLE);
	if (ret < 0)
		return ret;
	ret = regmap_clear_bits(data->regmap, EC_ADDR_AP_CUSTOM_LIGHT, AP_CUSTOM_LIGHT_ENABLE);
	if (ret < 0)
		return ret;
	ret = regmap_clear_bits(data->regmap, EC_ADDR_UNIVERSAL_FAN_CTRL, SPLIT_TABLES);
	if (ret < 0)
		return ret;
	ret = regmap_clear_bits(data->regmap, EC_ADDR_AP_OEM_6, ENABLE_UNIVERSAL_FAN_CTRL);
	if (ret < 0)
		return ret;
	ret = regmap_write(data->regmap, EC_ADDR_PL1_SETTING, 0);
	if (ret < 0)
		return ret;
	ret = regmap_write(data->regmap, EC_ADDR_PL2_SETTING, 0);
	if (ret < 0)
		return ret;
	ret = regmap_write(data->regmap, EC_ADDR_PL4_SETTING, 0);
	if (ret < 0)
		return ret;

	return devm_add_action_or_reset(data->dev, uniwill_disable_manual_control, data);
}

static int uniwill_probe(struct platform_device *pdev)
{
	struct uniwill_data *data;
	struct regmap *regmap;
	acpi_handle handle;
	int ret;

	handle = ACPI_HANDLE(&pdev->dev);
	if (!handle)
		return -ENODEV;

	data = devm_kzalloc(&pdev->dev, sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	data->dev = &pdev->dev;
	data->handle = handle;
	platform_set_drvdata(pdev, data);

	regmap = devm_regmap_init(&pdev->dev, &uniwill_ec_bus, data, &uniwill_ec_config);
	if (IS_ERR(regmap))
		return PTR_ERR(regmap);

	data->regmap = regmap;

	ret = devm_mutex_init(&pdev->dev, &data->super_key_lock);
	if (ret < 0)
		return ret;

	ret = devm_mutex_init(&pdev->dev, &data->custom_lock);
	if (ret < 0)
		return ret;

	ret = uniwill_ec_init(data);
	if (ret < 0)
		return ret;

	data->features = device_descriptor.features;
	data->kbd_led_single_color = device_descriptor.kbd_led_single_color;
	data->kbd_led_max_brightness = device_descriptor.kbd_led_max_brightness;
	data->lightbar_max_intensity = device_descriptor.lightbar_max_intensity;

	/*
	 * Some devices might need to perform some device-specific initialization steps
	 * before the supported features are initialized. Because of this we have to call
	 * this callback just after the EC itself was initialized.
	 */
	if (device_descriptor.probe) {
		ret = device_descriptor.probe(data);
		if (ret < 0)
			return ret;
	}

	ret = uniwill_custom_cache_init(data);
	if (ret < 0)
		return ret;

	uniwill_profile_init(data);

	ret = uniwill_battery_init(data);
	if (ret < 0)
		return ret;

	ret = uniwill_led_init(data);
	if (ret < 0)
		return ret;

	ret = uniwill_kbd_led_init(data);
	if (ret < 0)
		return ret;

	ret = uniwill_hwmon_init(data);
	if (ret < 0)
		return ret;

	ret = uniwill_nvidia_ctgp_init(data);
	if (ret < 0)
		return ret;

	ret = usb_c_power_priority_init(data);
	if (ret < 0)
		return ret;

	return uniwill_input_init(data);
}

static void uniwill_shutdown(struct platform_device *pdev)
{
	struct uniwill_data *data = platform_get_drvdata(pdev);

	regmap_clear_bits(data->regmap, EC_ADDR_AP_OEM, ENABLE_MANUAL_CTRL);
}

static int uniwill_suspend_fn_lock(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_FN_LOCK))
		return 0;

	/*
	 * EC_ADDR_BIOS_OEM is marked as volatile, so we have to restore it
	 * ourselves.
	 */
	return uniwill_read_fn_lock(data, &data->last_fn_lock_state);
}

static int uniwill_suspend_super_key(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_SUPER_KEY))
		return 0;

	/*
	 * EC_ADDR_SWITCH_STATUS is marked as volatile, so we have to restore it
	 * ourselves.
	 */
	return uniwill_read_super_key_enable(data, &data->last_super_key_enable_state);
}

static int uniwill_suspend_touchpad_toggle(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_TOUCHPAD_TOGGLE))
		return 0;

	/*
	 * EC_ADDR_OEM_4 is marked as volatile, so we have to restore it
	 * ourselves.
	 */
	return uniwill_read_touchpad_toggle_enable(data, &data->last_touchpad_toggle_enable_state);
}

static int uniwill_suspend_battery(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT))
		return 0;

	/*
	 * Save the current charge limit in order to restore it during resume.
	 * We cannot use the regmap code for that since this register needs to
	 * be declared as volatile due to CHARGE_CTRL_REACHED.
	 */
	return regmap_read(data->regmap, EC_ADDR_CHARGE_CTRL, &data->last_charge_ctrl);
}

static int uniwill_suspend_kbd_led(struct uniwill_data *data)
{
	unsigned int regval;
	int ret;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
		return 0;

	ret = regmap_read(data->regmap, EC_ADDR_KBD_STATUS, &regval);
	if (ret < 0)
		return ret;

	/*
	 * Save the current keyboard backlight settings in order to restore them
	 * during resume. We cannot use the regmap code for that since this register
	 * needs to be declared as volatile because the brightness can be changed
	 * by the EC.
	 */
	data->last_kbd_status = regval;
	FIELD_MODIFY(KBD_BRIGHTNESS_MASK, &regval, 0);
	regval |= KBD_APPLY | KBD_POWER_OFF;

	return regmap_write(data->regmap, EC_ADDR_KBD_STATUS, regval);
}

static int uniwill_suspend_usb_powershare(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_USB_POWERSHARE))
		return 0;

	/*
	 * EC_ADDR_TRIGGER is marked as volatile, so we have to restore it
	 * ourselves.
	 */
	return uniwill_read_usb_powershare_high(data, &data->last_usb_powershare_high_state);
}

static int uniwill_suspend_nvidia_ctgp(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL))
		return 0;

	return regmap_clear_bits(data->regmap, EC_ADDR_CTGP_DB_CTRL,
				 CTGP_DB_DB_ENABLE | CTGP_DB_CTGP_ENABLE);
}

static int uniwill_suspend(struct device *dev)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	int ret;

	ret = uniwill_suspend_fn_lock(data);
	if (ret < 0)
		return ret;

	ret = uniwill_suspend_super_key(data);
	if (ret < 0)
		return ret;

	ret = uniwill_suspend_touchpad_toggle(data);
	if (ret < 0)
		return ret;

	ret = uniwill_suspend_battery(data);
	if (ret < 0)
		return ret;

	ret = uniwill_suspend_kbd_led(data);
	if (ret < 0)
		return ret;

	ret = uniwill_suspend_usb_powershare(data);
	if (ret < 0)
		return ret;

	ret = uniwill_suspend_nvidia_ctgp(data);
	if (ret < 0)
		return ret;

	regcache_cache_only(data->regmap, true);
	regcache_mark_dirty(data->regmap);

	return 0;
}

static int uniwill_resume_fn_lock(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_FN_LOCK))
		return 0;

	return uniwill_write_fn_lock(data, data->last_fn_lock_state);
}

static int uniwill_resume_super_key(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_SUPER_KEY))
		return 0;

	return uniwill_write_super_key_enable(data, data->last_super_key_enable_state);
}

static int uniwill_resume_touchpad_toggle(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_TOUCHPAD_TOGGLE))
		return 0;

	return uniwill_write_touchpad_toggle_enable(data, data->last_touchpad_toggle_enable_state);
}

static int uniwill_resume_battery(struct uniwill_data *data)
{
	if (uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_MODES))
		return uniwill_restore_charge_type(data);

	if (uniwill_device_supports(data, UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT))
		return regmap_update_bits(data->regmap, EC_ADDR_CHARGE_CTRL, CHARGE_CTRL_MASK,
					  data->last_charge_ctrl);

	return 0;
}

static int uniwill_resume_kbd_led(struct uniwill_data *data)
{
	int ret;

	if (!uniwill_device_supports(data, UNIWILL_FEATURE_KEYBOARD_BACKLIGHT))
		return 0;

	ret = regmap_write(data->regmap, EC_ADDR_KBD_STATUS, data->last_kbd_status | KBD_APPLY);
	if (ret < 0)
		return ret;

	if (data->kbd_led_single_color)
		return 0;

	return regmap_write_bits(data->regmap, EC_ADDR_TRIGGER, RGB_APPLY_COLOR, RGB_APPLY_COLOR);
}

static int uniwill_resume_usb_powershare(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_USB_POWERSHARE))
		return 0;

	return uniwill_write_usb_powershare_high(data, data->last_usb_powershare_high_state);
}

static int uniwill_resume_nvidia_ctgp(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL))
		return 0;

	return regmap_set_bits(data->regmap, EC_ADDR_CTGP_DB_CTRL,
			       CTGP_DB_DB_ENABLE | CTGP_DB_CTGP_ENABLE);
}

static int uniwill_resume_usb_c_power_priority(struct uniwill_data *data)
{
	if (!uniwill_device_supports(data, UNIWILL_FEATURE_USB_C_POWER_PRIORITY))
		return 0;

	return usb_c_power_priority_restore(data);
}

static int uniwill_resume(struct device *dev)
{
	struct uniwill_data *data = dev_get_drvdata(dev);
	int ret;

	regcache_cache_only(data->regmap, false);

	ret = regcache_sync(data->regmap);
	if (ret < 0)
		return ret;

	ret = uniwill_resume_fn_lock(data);
	if (ret < 0)
		return ret;

	ret = uniwill_resume_super_key(data);
	if (ret < 0)
		return ret;

	ret = uniwill_resume_touchpad_toggle(data);
	if (ret < 0)
		return ret;

	ret = uniwill_resume_battery(data);
	if (ret < 0)
		return ret;

	ret = uniwill_resume_kbd_led(data);
	if (ret < 0)
		return ret;

	ret = uniwill_resume_usb_powershare(data);
	if (ret < 0)
		return ret;

	ret = uniwill_resume_nvidia_ctgp(data);
	if (ret < 0)
		return ret;

	return uniwill_resume_usb_c_power_priority(data);
}

static DEFINE_SIMPLE_DEV_PM_OPS(uniwill_pm_ops, uniwill_suspend, uniwill_resume);

/*
 * We only use the DMI table for auoloading because the ACPI device itself
 * does not guarantee that the underlying EC implementation is supported.
 */
static const struct acpi_device_id uniwill_id_table[] = {
	{ "INOU0000" },
	{ },
};

static struct platform_driver uniwill_driver = {
	.driver = {
		.name = DRIVER_NAME,
		.dev_groups = uniwill_groups,
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
		.acpi_match_table = uniwill_id_table,
		.pm = pm_sleep_ptr(&uniwill_pm_ops),
	},
	.probe = uniwill_probe,
	.shutdown = uniwill_shutdown,
};

static struct uniwill_device_descriptor machenike_l16p_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT |
		    UNIWILL_FEATURE_AC_AUTO_BOOT |
		    UNIWILL_FEATURE_USB_POWERSHARE,
	.kbd_led_single_color = false,
	.kbd_led_max_brightness = 4,
};

static struct uniwill_device_descriptor lapqc71a_lapqc71b_descriptor __initdata = {
	.features = UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_LIGHTBAR |
		    UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN,
	.lightbar_max_intensity = 36,
};

static struct uniwill_device_descriptor lapac71h_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_TOUCHPAD_TOGGLE |
		    UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN,
};

static struct uniwill_device_descriptor lapkc71e_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_TOUCHPAD_TOGGLE |
		    UNIWILL_FEATURE_LIGHTBAR |
		    UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL,
	.lightbar_max_intensity = 200,
};

static struct uniwill_device_descriptor lapkc71f_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_TOUCHPAD_TOGGLE |
		    UNIWILL_FEATURE_LIGHTBAR |
		    UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN,
	.lightbar_max_intensity = 200,
};

static struct uniwill_device_descriptor pfxnuxx_pfxluxx_phxprxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = true,
	.kbd_led_max_brightness = 2,
};

static struct uniwill_device_descriptor gkxmrxx_gkxnpxx_gkxnrxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = false,
	.kbd_led_max_brightness = 4,
};

static struct uniwill_device_descriptor gmxmpxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_LIGHTBAR |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY,
	.lightbar_max_intensity = 36,
};

static struct uniwill_device_descriptor phxtqxx_phxagxx_phxaqxx_phxpgxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = true,
	.kbd_led_max_brightness = 2,
};

static struct uniwill_device_descriptor gmxmgxx_gmxngxx_gmxxgxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = false,
	.kbd_led_max_brightness = 4,
};

static struct uniwill_device_descriptor gmxzgxx_gmxtgxx_pol_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = false,
	.kbd_led_max_brightness = 4,
};

static struct uniwill_device_descriptor gmxzgxx_gmxtgxx_ste_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_LIGHTBAR |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY,
	.lightbar_max_intensity = 36,
};

static int gmxrgxx_probe(struct uniwill_data *data)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_SUPPORT_1, &value);
	if (ret < 0)
		return ret;

	if (value & LIGHTBAR) {
		data->features |= UNIWILL_FEATURE_LIGHTBAR;
		data->lightbar_max_intensity = 36;
	}

	ret = regmap_read(data->regmap, EC_ADDR_SUPPORT_2, &value);
	if (ret < 0)
		return ret;

	if (value & RGB_KEYBOARD) {
		data->features |= UNIWILL_FEATURE_KEYBOARD_BACKLIGHT;
		data->kbd_led_single_color = false;
		data->kbd_led_max_brightness = 4;
	}

	return 0;
};

static struct uniwill_device_descriptor gmxrgxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL,
	.probe = gmxrgxx_probe,
};

static struct uniwill_device_descriptor gmxagxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_LIGHTBAR |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL,
	.lightbar_max_intensity = 36,
};

static struct uniwill_device_descriptor gmxxgxx_gmxpxxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL,
};

static struct uniwill_device_descriptor gxxhrxx_gxxmrxx_xxxx4nxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_AC_AUTO_BOOT |
		    UNIWILL_FEATURE_USB_POWERSHARE |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = true,
	.kbd_led_max_brightness = 4,
};

static struct uniwill_device_descriptor gmxhgxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_AC_AUTO_BOOT |
		    UNIWILL_FEATURE_USB_POWERSHARE |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = false,
	.kbd_led_max_brightness = 4,
};

static struct uniwill_device_descriptor gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_AC_AUTO_BOOT |
		    UNIWILL_FEATURE_USB_POWERSHARE,
};

static int phxtuxx_phxtrxx_probe(struct uniwill_data *data)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_PROJECT_ID, &value);
	if (ret < 0)
		return ret;

	if (value == PROJECT_ID_PH4TRX1 || value == PROJECT_ID_PH6TRX1)
		data->features |= UNIWILL_FEATURE_SECONDARY_FAN;

	return 0;
};

static struct uniwill_device_descriptor phxtuxx_phxtrxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = true,
	.kbd_led_max_brightness = 2,
	.probe = phxtuxx_phxtrxx_probe,
};

static int phxarxx_phxaqxx_probe(struct uniwill_data *data)
{
	unsigned int value;
	int ret;

	ret = regmap_read(data->regmap, EC_ADDR_SYSTEM_ID, &value);
	if (ret < 0)
		return ret;

	if (value & HAS_GPU)
		data->features |= UNIWILL_FEATURE_GPU_TEMP |
				  UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL;

	return 0;
};

static struct uniwill_device_descriptor phxarxx_phxaqxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_USB_C_POWER_PRIORITY |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = true,
	.kbd_led_max_brightness = 2,
	.probe = phxarxx_phxaqxx_probe,
};

static struct uniwill_device_descriptor pfxpuxx_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT,
	.kbd_led_single_color = true,
	.kbd_led_max_brightness = 2,
};

static struct uniwill_device_descriptor x4sp4nal_descriptor __initdata = {
	.features = UNIWILL_FEATURE_FN_LOCK |
		    UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES |
		    UNIWILL_FEATURE_CPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN |
		    UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT |
		    UNIWILL_FEATURE_AC_AUTO_BOOT |
		    UNIWILL_FEATURE_USB_POWERSHARE,
	.kbd_led_single_color = true,
	.kbd_led_max_brightness = 2,
};

/* MR fork: 机械革命 JIAOLONG Series-X6xR55xK (X6DR57TK, Uniwill ODM) 专用 descriptor。
   hwmon/电池不依赖 features；平台性能模式 + 静音狂暴为本分支核心；
   触摸板禁用不在此列：EC 0x7A6 位不影响 Linux I2C-HID 触摸板设备，
   禁用请走桌面机制（GNOME send-events / xinput，详见 README）。

   上游 feature 位说明（刻意不启用的不是遗漏）：

   - USB_C_POWER_PRIORITY (0x7CC bit7)：这版固件里 0x7CC 是【只读遥测 +
     EC 维护的状态】，不是主机权威的控制项。实测（2026-09，ACPI ECRR/ECRW
     直接读写 0x7CC，圆口 DC 供电）：

       * 常态 0x7CC = 0x81：bit0 DC0C = DC 在场；bit7 TCSA = 固件自己置的
         （固件在 099E2 有 `ORL A,#80` 主动置位路径）。
       * `ECRW 0x7CC 0x00` 之后读到 0x00 —— 主机【能】写进去；但再读变回
         0x01，bit0 被固件重算回 1（bit7 未观测到自动恢复）。所以是"EC 会
         周期性重算"，不是"写不进去"。
       * bit4/bit5（TC1P/TC2P）= 【该口被接受为系统电源】。实测：65W 适配器
         插上不置位；100W 置位；把 65W 重插一次仍不置位（据此排除"插入
         事件"解释）→ 是 EC 的功率门限（在 65~100W 之间），与 PD 合同无关。
         注意与 UCSI 分层：同一时刻 UCSI（ucsi-source-psy-USBC000:00N）
         显示该口 online=1 / Charging / 20V×3.25A=65W，即"PD 协商成功"
         与"EC 接受为电源"是两件事，EC 这一层 UCSI 不提供。
       * bit1/bit2（TC1C/TC2C）语义【未验证】。唯一一次见到它置位来自一组
         【无效实验】，不作依据：用 SW3538 降压模块接成 140W 源，而模块
         输入又取自本机圆口 DC（自反馈环路），负载一变电压就稳不住，EC
         在充电/电池间反复跳变 —— 该组读数（TC1C=1、电池电流跳变）全部
         不可用。需要真·100W+ 适配器重测。
       * USB-C 功率面是两个只读字节：0x7CD = 口1、0x7CE = 口2。
         注意它们是【协商/可用】功率（瓦），不是实际取电：65W 适配器读
         0x41(=65)，而功率计串测为 0A（EC 拒绝取电）；100W → 0x64(100)。
         换口后两字节互换；另一口插 Type-C 耳机读 0。
         UCSI 报同样的瓦数，所以瓦数不必由驱动再暴露。
       * 厂商 GCU 对 0x7CC/0x7CD/0x7CE 只有 Read（GetTypeCsatusFromEC /
         GetRoundSocketStatusFromEC / GetPowerFromTypeC），方法表里没有任何
         SetTypeC*Priority。上游自己的注释也写明 "2 -> 3:
         UNIWILL_FEATURE_USB_C_POWER_PRIORITY is removed from the EC
         firmware"。

     结论：上游"写 bit7 选 charging/performance 再读回"在本机没有对应物
     —— 开了既是假开关、也是假读数。永久不启用。

     注：同一个字节仍以【只读遥测】的形式暴露给用户态，
     走 MR 自己的 UNIWILL_FEATURE_POWER_INPUT（dc_present / adapter_power /
     usb_c1_power / usb_c2_power / usb_c1_online / usb_c2_online），
     不写 0x7CC，也不复用上面这个上游 feature 位。
   - BATTERY_CHARGE_MODES：本机硬件支持（上游待合入 descriptor 已启用），
     但 fork 尚未实现/验证相关接口，暂时保持关闭。
   - 已启用：KEYBOARD_BACKLIGHT。本机是 **单区域 RGB** 键盘（REPORT 4.11：0x769/0x76A/
     0x76B = R/G/B 等级 0..50，0x78C bit5-7 = 亮度，0x78C bit1 = 开关，
     0x78C bit4 = 自清零触发；无 USB-HID 键盘 RGB），因此走 RGB 路径
     （kbd_led_single_color = false），亮度 4 档（0..4）。
   - 已启用：NVIDIA_CTGP_CONTROL。ctgp_offset 写 EC 0x744，是相对 base TGP
     的瓦数偏移；base/max TGP 和 Dynamic Boost 共同的上限由 EC/VBIOS 按
     GPU 型号决定，驱动不硬编码。0x743-0x747 在 GCU ECSpec 里也对应 MYFAN2
     L1-L5 PWM，本 fork 不使用那组用户 PWM 接口。

   规律：上游的 feature 位是"某台 TUXEDO 上验证过"，不等于本机成立。
   新位先确认那个寄存器归谁，再决定开不开。 */
static struct uniwill_device_descriptor mechrevo_jiaolong_series_x6xr55xk __initdata = {
	/* FN lock (0x74E bit4) and Win-key/super-key lock (0x768/0x767) are
	 * verified working on this machine (REPORT 4.9, 2026-08), enable them.
	 * Fan boost (0x751 bit6) is offered by the OEM service on this machine
	 * as well; the switch only read-modify-writes that one bit.
	 * POWER_INPUT is read-only telemetry: barrel DC present, adapter wattage
	 * (0x49F), and per-port USB-C power/online (0x7CC bits 4/5, 0x7CD/0x7CE). */
	.features = UNIWILL_FEATURE_CPU_TEMP | UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN | UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT |
		    UNIWILL_FEATURE_AC_AUTO_BOOT | UNIWILL_FEATURE_USB_POWERSHARE |
		    UNIWILL_FEATURE_PLATFORM_PROFILE | UNIWILL_FEATURE_SILENT_TURBO |
		    UNIWILL_FEATURE_FN_LOCK | UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_FAN_BOOST |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT |
		    UNIWILL_FEATURE_POWER_INPUT,
	.kbd_led_single_color = false,
	.kbd_led_max_brightness = 4,
};

/* MR fork: 机械革命 旷世/极光 B2 (KUANGSHI-JIGUANG Series-X6xx55xW-B2,
 * project 0x1A, BIOS N.1.25MRO33, issue #1).  Keep this descriptor separate
 * from JIAOLONG, as upstream handles each model separately.  The feature set
 * is limited to functions reported working on this board by the open-uniwill-cc
 * project:
 *   - HWMON sensors/fans, platform profile, cTGP, FanBoost;
 *   - Fn/super-key lock, AC auto boot, USB powershare;
 *   - one-zone RGB keyboard backlight (5 levels);
 *   - BATTERY_CHARGE_MODES is enabled for testing (the board's charge limit
 *     and protection modes are mutually exclusive).
 * Battery charge limit, silent turbo, read-only power input telemetry and
 * USB-C power priority stay disabled until verified.  UFME (0x751 bit7) is
 * also not forced here yet; open-uniwill-cc reports that some custom fan
 * curves need it, so it remains under test.
 */
static struct uniwill_device_descriptor mechrevo_kuangshi_jiguang_series_x6xx55xw_b2 __initdata = {
	.features = UNIWILL_FEATURE_CPU_TEMP | UNIWILL_FEATURE_GPU_TEMP |
		    UNIWILL_FEATURE_PRIMARY_FAN | UNIWILL_FEATURE_SECONDARY_FAN |
		    UNIWILL_FEATURE_NVIDIA_CTGP_CONTROL |
		    UNIWILL_FEATURE_AC_AUTO_BOOT | UNIWILL_FEATURE_USB_POWERSHARE |
		    UNIWILL_FEATURE_PLATFORM_PROFILE |
		    UNIWILL_FEATURE_FN_LOCK | UNIWILL_FEATURE_SUPER_KEY |
		    UNIWILL_FEATURE_FAN_BOOST |
		    UNIWILL_FEATURE_KEYBOARD_BACKLIGHT |
		    UNIWILL_FEATURE_BATTERY_CHARGE_MODES,
	.kbd_led_single_color = false,
	.kbd_led_max_brightness = 4,
};

static const struct dmi_system_id uniwill_dmi_table[] __initconst = {
	{
		.ident = "AiStone X4SP4NAL",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "AiStone"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X4SP4NAL"),
		},
		.driver_data = &x4sp4nal_descriptor,
	},
	{
		.ident = "MACHENIKE L16 Pro",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "MACHENIKE"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "L16P"),
		},
		.driver_data = &machenike_l16p_descriptor,
	},
	{
		.ident = "XMG FUSION 15 (L19)",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "SchenkerTechnologiesGmbH"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "LAPQC71A"),
		},
		.driver_data = &lapqc71a_lapqc71b_descriptor,
	},
	{
		.ident = "XMG FUSION 15 (L19)",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "SchenkerTechnologiesGmbH"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "LAPQC71B"),
		},
		.driver_data = &lapqc71a_lapqc71b_descriptor,
	},
	{
		.ident = "XMG FUSION 15 (L19)",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "LAPQC71A"),
		},
		.driver_data = &lapqc71a_lapqc71b_descriptor,
	},
	{
		.ident = "XMG FUSION 15 (L19)",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "LAPQC71B"),
		},
		.driver_data = &lapqc71a_lapqc71b_descriptor,
	},
	{
		.ident = "Avell A60 MUV",
		.matches = {
			DMI_MATCH(DMI_PRODUCT_NAME, "A60 MUV"),
		},
		.driver_data = &lapqc71a_lapqc71b_descriptor,
	},
	{
		.ident = "Intel NUC x15",
		.matches = {
			DMI_EXACT_MATCH(DMI_SYS_VENDOR, "Intel(R) Client Systems"),
			DMI_EXACT_MATCH(DMI_PRODUCT_NAME, "LAPAC71H"),
		},
		.driver_data = &lapac71h_descriptor,
	},
	{
		.ident = "Intel NUC x15",
		.matches = {
			DMI_EXACT_MATCH(DMI_SYS_VENDOR, "Intel(R) Client Systems"),
			DMI_EXACT_MATCH(DMI_PRODUCT_NAME, "LAPKC71E"),
		},
		.driver_data = &lapkc71e_descriptor,
	},
	{
		.ident = "Intel NUC x15",
		.matches = {
			DMI_EXACT_MATCH(DMI_SYS_VENDOR, "Intel(R) Client Systems"),
			DMI_EXACT_MATCH(DMI_PRODUCT_NAME, "LAPKC71F"),
		},
		.driver_data = &lapkc71f_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14 Gen6 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PHxTxX1"),
		},
		.driver_data = &phxtuxx_phxtrxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14 Gen6 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PHxTQx1"),
		},
		.driver_data = &phxtqxx_phxagxx_phxaqxx_phxpgxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14/16 Gen7 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PHxARX1_PHxAQF1"),
		},
		.driver_data = &phxarxx_phxaqxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 16 Gen7 Intel/Commodore Omnia-Book Pro Gen 7",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PH6AG01_PH6AQ71_PH6AQI1"),
		},
		.driver_data = &phxtqxx_phxagxx_phxaqxx_phxpgxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14/16 Gen8 Intel/Commodore Omnia-Book Pro Gen 8",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PH4PRX1_PH6PRX1"),
		},
		.driver_data = &pfxnuxx_pfxluxx_phxprxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14 Gen8 Intel/Commodore Omnia-Book Pro Gen 8",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PH4PG31"),
		},
		.driver_data = &phxtqxx_phxagxx_phxaqxx_phxpgxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 16 Gen8 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PH6PG01_PH6PG71"),
		},
		.driver_data = &phxtqxx_phxagxx_phxaqxx_phxpgxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14/15 Gen9 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GXxHRXx"),
		},
		.driver_data = &gxxhrxx_gxxmrxx_xxxx4nxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14/15 Gen9 Intel/Commodore Omnia-Book 15 Gen9",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GXxMRXx"),
		},
		.driver_data = &gxxhrxx_gxxmrxx_xxxx4nxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14/15 Gen10 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "XxHP4NAx"),
		},
		.driver_data = &gxxhrxx_gxxmrxx_xxxx4nxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 14/15 Gen10 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "XxKK4NAx_XxSP4NAx"),
		},
		.driver_data = &gxxhrxx_gxxmrxx_xxxx4nxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Pro 15 Gen10 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "XxAR4NAx"),
		},
		.driver_data = &gxxhrxx_gxxmrxx_xxxx4nxx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Max 15 Gen10 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X5KK45xS_X5SP45xS"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Max 16 Gen10 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X6HP45xU"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Max 16 Gen10 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X6KK45xU_X6SP45xU"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Max 15 Gen10 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X5AR45xS"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO InfinityBook Max 16 Gen10 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X6AR55xU"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15 Gen1 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1501A1650TI"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15 Gen1 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1501A2060"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 17 Gen1 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1701A1650TI"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 17 Gen1 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1701A2060"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15 Gen1 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1501I1650TI"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15 Gen1 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1501I2060"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 17 Gen1 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1701I1650TI"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 17 Gen1 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "POLARIS1701I2060"),
		},
		.driver_data = &gkxmrxx_gkxnpxx_gkxnrxx_descriptor,
	},
	{
		.ident = "TUXEDO Trinity 15 Intel Gen1",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "TRINITY1501I"),
		},
		.driver_data = &gmxmpxx_descriptor,
	},
	{
		.ident = "TUXEDO Trinity 17 Intel Gen1",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "TRINITY1701I"),
		},
		.driver_data = &gmxmpxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15/17 Gen2 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GMxMGxx"),
		},
		.driver_data = &gmxmgxx_gmxngxx_gmxxgxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15/17 Gen2 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GMxNGxx"),
		},
		.driver_data = &gmxmgxx_gmxngxx_gmxxgxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15/17 Gen3 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_PRODUCT_SKU, "POLARIS1XA03"),
		},
		.driver_data = &gmxzgxx_gmxtgxx_pol_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15/17 Gen3 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_PRODUCT_SKU, "POLARIS1XI03"),
		},
		.driver_data = &gmxzgxx_gmxtgxx_pol_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 15/17 Gen3 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_PRODUCT_SKU, "STELLARIS1XA03"),
		},
		.driver_data = &gmxzgxx_gmxtgxx_ste_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 15/17 Gen3 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_PRODUCT_SKU, "STELLARIS1XI03"),
		},
		.driver_data = &gmxzgxx_gmxtgxx_ste_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris/Polaris 15/17 Gen4 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GMxRGxx"),
		},
		.driver_data = &gmxrgxx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 15 Gen4 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GMxAGxx"),
		},
		.driver_data = &gmxagxx_descriptor,
	},
	{
		.ident = "TUXEDO Polaris 15/17 Gen5 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GMxXGxx"),
		},
		.driver_data = &gmxmgxx_gmxngxx_gmxxgxx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 16 Gen5 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GM6XGxX"),
		},
		.driver_data = &gmxxgxx_gmxpxxx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 16/17 Gen5 Intel/Commodore ORION Gen 5",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GMxPXxx"),
		},
		.driver_data = &gmxxgxx_gmxpxxx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris Slim 15 Gen6 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GMxHGxx"),
		},
		.driver_data = &gmxhgxx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris Slim 15 Gen6 Intel/Commodore ORION Slim 15 Gen6",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GM5IXxA"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 16 Gen6 Intel/Commodore ORION 16 Gen6",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GM6IXxB_MB1"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 16 Gen6 Intel/Commodore ORION 16 Gen6",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GM6IXxB_MB2"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 17 Gen6 Intel/Commodore ORION 17 Gen6",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "GM7IXxN"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 16 Gen7 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X6FR5xxY"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "PCSpecialist Recoil 16 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "PCSpecialist"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X6FR57TY"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 16 Gen7 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X6AR5xxY"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Stellaris 16 Gen7 Intel",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "X6AR5xxY_mLED"),
		},
		.driver_data = &gmxixxx_xxxx45xx_xxxx55xx_xxxx57xx_descriptor,
	},
	{
		.ident = "TUXEDO Book BA15 Gen10 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PF5PU1G"),
		},
		.driver_data = &pfxpuxx_descriptor,
	},
	{
		.ident = "TUXEDO Pulse 14 Gen1 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PULSE1401"),
		},
		.driver_data = &pfxnuxx_pfxluxx_phxprxx_descriptor,
	},
	{
		.ident = "TUXEDO Pulse 15 Gen1 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PULSE1501"),
		},
		.driver_data = &pfxnuxx_pfxluxx_phxprxx_descriptor,
	},
	{
		.ident = "TUXEDO Pulse 15 Gen2 AMD",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "TUXEDO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "PF5LUXG"),
		},
		.driver_data = &pfxnuxx_pfxluxx_phxprxx_descriptor,
	},
	/* MR fork: 机械革命 X6DR57TK（JIAOLONG Series，BIOS 型号族 X6DR5xxKN）。
	 * 实测本机 (2026-08, Linux 侧 sysfs):
	 *   sys_vendor/board_vendor/chassis_vendor = "MECHREVO"
	 *   product_name = "JIAOLONG Series", product_version = "Standard"
	 *   board_name   = "JIAOLONG Series-X6xR55xK"
	 *   BIOS         = American Megatrends N.1.49MRO58
	 * X6DR57TK / X6DR5xxKN 不在 DMI 字段中，故仍按 vendor+board 精确匹配；
	 * 其它 MECHREVO 机型请另加自己的 descriptor 和条目。 */
	{
		.ident = "MECHREVO JIAOLONG Series-X6xR55xK",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "MECHREVO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME, "JIAOLONG Series-X6xR55xK"),
		},
		.driver_data = &mechrevo_jiaolong_series_x6xr55xk,
	},
	/* MR fork: 机械革命 旷世/极光 B2 (issue #1, BIOS N.1.25MRO33). */
	{
		.ident = "MECHREVO KUANGSHI-JIGUANG Series-X6xx55xW-B2",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "MECHREVO"),
			DMI_EXACT_MATCH(DMI_BOARD_NAME,
					"KUANGSHI-JIGUANG Series-X6xx55xW-B2"),
		},
		.driver_data = &mechrevo_kuangshi_jiguang_series_x6xx55xw_b2,
	},
	{ }
};
MODULE_DEVICE_TABLE(dmi, uniwill_dmi_table);

static int __init uniwill_init(void)
{
	const struct uniwill_device_descriptor *descriptor;
	const struct dmi_system_id *id;
	int ret;

	id = dmi_first_match(uniwill_dmi_table);
	if (!id) {
		if (!force)
			return -ENODEV;

		pr_warn("Loading on a potentially unsupported device\n");
	} else {
		/*
		 * Some devices might support additional features depending on
		 * the BIOS version/date, so we call this callback to let them
		 * modify their device descriptor accordingly.
		 */
		if (id->callback) {
			ret = id->callback(id);
			if (ret < 0)
				return ret;
		}

		descriptor = id->driver_data;
		device_descriptor = *descriptor;
	}

	if (force) {
		/* Assume that the device supports all features except the charge limit */
		device_descriptor.features = UINT_MAX & ~UNIWILL_FEATURE_BATTERY_CHARGE_LIMIT;
		/* Some models only have a (white) single color keyboard backlight */
		device_descriptor.kbd_led_single_color = false;
		/* Some models only support 3 brightness levels */
		device_descriptor.kbd_led_max_brightness = 4;
		/* Some models only support 36 intensity levels per color component */
		device_descriptor.lightbar_max_intensity = 200;
		pr_warn("Enabling potentially unsupported features\n");
	}

	/*
	 * We cannot register the trigger inside the .probe callback of the
	 * platform driver, because each trigger needs a unique name.
	 */
	ret = led_trigger_register(&uniwill_lightbar_trigger);
	if (ret < 0)
		return ret;

	ret = platform_driver_register(&uniwill_driver);
	if (ret < 0)
		goto err_platform;

	ret = uniwill_wmi_register_driver();
	if (ret < 0)
		goto err_wmi;

	return 0;

err_wmi:
	platform_driver_unregister(&uniwill_driver);

err_platform:
	led_trigger_unregister(&uniwill_lightbar_trigger);

	return ret;
}
module_init(uniwill_init);

static void __exit uniwill_exit(void)
{
	uniwill_wmi_unregister_driver();
	platform_driver_unregister(&uniwill_driver);
	led_trigger_unregister(&uniwill_lightbar_trigger);
}
module_exit(uniwill_exit);

MODULE_AUTHOR("Armin Wolf <W_Armin@gmx.de>");
MODULE_DESCRIPTION("Uniwill/Mechrevo notebook driver (MR fork)");
MODULE_LICENSE("GPL");
