/*
  xdrv_44_miel_hvac.ino - Mitsubishi Electric HVAC support for Tasmota

  Copyright (C) 2021  David Gwynne <david@gwynne.id.au>

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifdef USE_MIEL_HVAC
/*********************************************************************************************\
 * Mitsubishi Electric HVAC (CN105) serial interface
 *
 * Speaks the Mitsubishi "IT protocol" on the indoor unit's CN105 connector and exposes it
 * through the console (HVACSet* commands), MQTT (SENSOR / HVACSettings) and a web control
 * panel on the main page.  Protocol reference:
 * https://muart-group.github.io/developer/it-protocol/
 * Compile with USE_MIEL_HVAC, GPIOs "MiEl HVAC Rx" / "MiEl HVAC Tx".
 *
 * The web panel's Off button replaces the generic Tasmota power toggle, which is hidden
 * together with its ON/OFF state row, the POWER command and its MQTT / Home Assistant
 * state sync are unchanged.
 * --- Web control panel (USE_WEBSERVER) ---------------------------------------------------
 * Full climate panel on the main page: mode (Auto/Heat/Cool/Dry/Fan/Off), target
 * temperature, fan speed, vertical + horizontal vane, air direction and the remote lock
 * (prohibit).  Which controls appear is gated by the 0x7B 0xC9 Base Capabilities, and the
 * panel is refreshed in place on every web_refresh poll so it also follows changes made
 * from the IR remote / MQTT / console.
 *
 * The small state table below the controls shows, in order, Room Temp, operation
 * stage, compressor state, compressor frequency, power, energy, the error state
 * (8000 shown as "no") and, last, Timer On/Off as a single "on-time/off-time" row
 * (0x62 0x05, read-only, each side shown as "off" or as the clock time it fires
 * at, the unit only reports minutes remaining, so this adds Tasmota's local
 * clock).
 *
 * A control change is written to sc_settings straight away, before the unit confirms with
 * the next 0x62 0x02, so the panel, the Modbus registers and SENSOR show the intent
 * instead of the stale pre-change state for ~1s, and HVACSettings / SENSOR are published
 * at that point, the unit's next report wins (and republishes) if it rejects the change.
 *
 * --- Modbus RTU slave (USE_MIEL_HVAC_MODBUS_SLAVE, ESP32) ---------------------------------
 * Optional second RS485 port that mirrors every driver state as read registers and maps
 * every driver function to write registers / coils, so the unit can be driven from a PLC
 * alongside the console / MQTT.  Off by default.
 *
 *   GPIOs      "MiEl HVAC MB Rx" / "MiEl HVAC MB Tx", and optionally "MiEl HVAC MB Tx En"
 *              (RS485 DE/RE - omit for auto-direction transceivers)
 *   Commands   HVACModbus 0|1, HVACModbusAddress 1..247, HVACModbusBaudrate 1200..115200,
 *              HVACModbusConfig 8N1|8E1|8O1|8N2|8E2|8O2   (persisted, applied live)
 *   Web        a "Modbus RTU" button on the Configuration menu opens a page for the enable
 *              flag and the three parameters above (saved via the commands, applied live -
 *              no reboot).  A "Modbus" status sticker shows while the slave runs
 *   Function   0x01/0x02 read coils / discrete inputs, 0x03/0x04 read holding / input
 *   codes      registers, 0x05/0x0F/0x06/0x10 write coils / registers; CRC-16 checked,
 *              broadcast (address 0) accepted for writes
 *   Framing    requests are framed by their expected length rather than the T3.5 gap, the
 *              RX stream resyncs byte-by-byte on a mismatch, replies wait the RTU
 *              turnaround silence and are dropped once the master has already re-polled -
 *              keeps a shared bus and rates above 9600 baud reliable
 *   Task       the RS485 port is served by its own FreeRTOS task, so the slave keeps
 *              answering while the main loop is blocked (WiFi / MQTT reconnect, flash
 *              writes).  Reads come from a register snapshot the main loop refreshes
 *              every ~25 ms and after every write.  Writes are executed by the main loop
 *              (the task waits up to 150 ms for the result and returns the exception, if
 *              any); if the main loop is stalled the write is acknowledged and applied
 *              as soon as it runs again.  Snapshot older than 30 s -> exception 04
 *
 *   Addresses below are the raw 0-based protocol offset used on the wire, with the
 *   5-digit Modicon / PLC address in ().  Every register is 16-bit.  Temperatures are
 *   signed degC x10 (two's complement), so 215 = 21.5 C and 0xFFF6 = -1.0 C.  "raw" means
 *   the code byte the unit itself uses, it is passed through untranslated.  Settings and
 *   sensor registers read 0 until the unit has reported that block for the first time.
 *
 *   Input registers (FC04, 3xxxx), read-only live state
 *   -----------------------------------------------------------------------------------
 *   30001 0x0000  constant 1 (slave is alive)
 *   30002 0x0001  connected to the unit: 0 no, 1 yes
 *   30003 0x0002  capabilities read from the unit: 0 no, 1 yes
 *   30004 0x0003  i-See sensor present: 0 no, 1 yes
 *   30005 0x0004  energy metering present: 0 no, 1 yes (set once a non-zero power or
 *                 energy value was seen)
 *   30006 0x0005  temperature resolution: 0 whole degrees, 1 half degrees
 *   30007 0x0006  remote temperature override active: 0 no, 1 yes
 *
 *   30017 0x0010  power: 0 off, 1 on
 *   30018 0x0011  mode: 1 heat, 2 dry, 3 cool, 7 fan, 8 auto, 9 heat (i-See),
 *                 10 dry (i-See), 11 cool (i-See)
 *   30019 0x0012  set temperature x10
 *   30020 0x0013  fan: 0 auto, 1 quiet, 2 speed 1, 3 speed 2, 5 speed 3, 6 speed 4
 *   30021 0x0014  vane (vertical): 0 auto, 1..5 position, 7 swing
 *   30022 0x0015  wide vane (horizontal): 1 left, 2 left middle, 3 center, 4 right middle,
 *                 5 right, 6 left center, 7 right center, 8 split, 12 swing,
 *                 128 i-See direction mode
 *   30023 0x0016  remote prohibit: 0 off, 1 power, 2 mode, 3 mode+power, 4 temperature,
 *                 5 temperature+power, 6 temperature+mode, 7 all
 *   30024 0x0017  air direction (i-See): 0 even, 1 indirect, 2 direct, 3 off
 *   30025 0x0018  air purifier: 0 off, 1 on
 *   30026 0x0019  night mode: 0 off, 1 on
 *   30027 0x001a  econocool: 0 off, 1 on
 *
 *   30033 0x0020  room temperature x10
 *   30034 0x0021  outdoor temperature x10, 0x8000 when the unit has no outdoor sensor
 *   30035 0x0022  set temperature x10 as reported with the room temperature
 *   30036 0x0023  compressor: 0 off, 1 on
 *   30037 0x0024  compressor frequency, Hz
 *   30038 0x0025  instantaneous power, W
 *   30039 0x0026  total energy, kWh x10 (the unit's 16-bit lifetime counter, wraps to 0
 *                 after 6553.5 kWh, so keep a running total in the PLC)
 *   30040 0x0027  operating time, upper 16 bits of the unit's 24-bit counter
 *   30041 0x0028  operating time, lower 16 bits
 *   30042 0x0029  remote temperature x10 (the value last written to 40013)
 *   30043 0x002a  remote temperature auto-clear time, seconds
 *   30044 0x002b  operating time, whole hours (from the same counter, limited to 65535)
 *
 *   30049 0x0030  timer mode: 0 none, 1 off timer, 2 on timer, 3 both
 *   30050 0x0031  on timer set, minutes
 *   30051 0x0032  off timer set, minutes
 *   30052 0x0033  on timer remaining, minutes
 *   30053 0x0034  off timer remaining, minutes
 *   30057 0x0038  stage operation: 0 normal, 1 service, 2 defrost, 4 preheat, 8 standby
 *                 (3, 5, 6, 7 are not identified)
 *   30058 0x0039  stage fan: 0 off, 1..5 speed, 6 quiet
 *   30059 0x003a  stage mode: 0 direct, 1 auto fan, 2 auto heat, 3 auto cool, 4 auto leader
 *
 *   30065 0x0040  capabilities valid: 0 no, 1 yes (all registers below read 0 until then)
 *   30066 0x0041  capability bits: bit0 heat, bit1 dry, bit2 fan mode, bit3 vertical vane,
 *                 bit4 vane swing, bit5 fan auto, bit6 outdoor temperature,
 *                 bit7 run state, bit8 external (remote) temperature, bit9 installer
 *   30067 0x0042  number of fan speeds
 *   30068 0x0043  cool/dry minimum set temperature x10
 *   30069 0x0044  cool/dry maximum set temperature x10
 *   30070 0x0045  heat minimum set temperature x10
 *   30071 0x0046  heat maximum set temperature x10
 *   30072 0x0047  auto minimum set temperature x10
 *   30073 0x0048  auto maximum set temperature x10
 *
 *   30081 0x0050  Modbus requests received (wraps at 65535)
 *   30082 0x0051  Modbus CRC errors
 *   30083 0x0052  Modbus exceptions returned
 *   30084 0x0053  Modbus RX overruns
 *   30085 0x0054  error code as BCD-decoded decimal: 8000 no error, 6999 indoor unit
 *                 communication error, other values are the unit's own spec code
 *   30086 0x0055  error code as two characters (high byte first), 0 until the unit reported
 *
 *   Holding registers (FC03 read, FC06 / FC10 write, 4xxxx)
 *   -----------------------------------------------------------------------------------
 *   Control registers 40001..40015.  A read returns the current setting (the intended
 *   value right after a write), a write is sent to the unit.  Writes use the same
 *   capability checks as the console commands.  A value outside the table, or one the
 *   unit does not support (for example heat mode on a cool-only unit), answers with
 *   exception 03.  Writes before the HVAC link is up are queued.
 *
 *   40001 0x0000  power: 0 off, any other value on
 *   40002 0x0001  mode: 1 heat, 2 dry, 3 cool, 7 fan, 8 auto (the i-See variants 9..11
 *                 are report-only and rejected)
 *   40003 0x0002  set temperature x10, 100..310 (10.0..31.0 C) and within the unit's
 *                 range for the current mode (30068..30073)
 *   40004 0x0003  fan: 0 auto, 1 quiet, 2 speed 1, 3 speed 2, 5 speed 3, 6 speed 4
 *                 (0 needs fan auto, 1 needs 5 speeds, 6 needs 4 speeds)
 *   40005 0x0004  vane (vertical): 0 auto, 1..5 position, 7 swing
 *   40006 0x0005  wide vane (horizontal): 1 left, 2 left middle, 3 center, 4 right middle,
 *                 5 right, 6 left center, 7 right center, 8 split, 12 swing,
 *                 128 i-See direction mode
 *   40007 0x0006  remote prohibit: 0 off, 1 power, 2 mode, 3 mode+power, 4 temperature,
 *                 5 temperature+power, 6 temperature+mode, 7 all
 *   40008 0x0007  air direction (needs vertical vane and i-See): 0 even, 1 indirect,
 *                 2 direct, 3 off.  Even, indirect and direct also set the vertical vane
 *                 to auto, the unit ignores them (and reports even) while the vane is
 *                 fixed.  Off puts the vane positions from before i-See back.
 *                 Even, indirect and direct are rejected (exception 03) outside
 *                 the *_isee modes, only the remote control can turn i-See control
 *                 on.  The web panel and MQTT show air direction in those modes only
 *   40009 0x0008  air purifier: 0 off, any other value on
 *   40010 0x0009  night mode: 0 off, any other value on
 *   40011 0x000a  econocool: 0 off, any other value on
 *   40012 0x000b  home-assistant style mode: write 0 = power off, 1 / 2 / 3 / 7 / 8 = power
 *                 on and set that mode (codes as 40002).  A read returns the mode
 *   40013 0x000c  remote temperature x10, limited to -63.0..63.0 C, 32767 (0x7fff)
 *                 clears the override and the unit goes back to its own sensor
 *   40014 0x000d  remote temperature auto-clear time, seconds
 *   40015 0x000e  raw wide vane byte, sent to the unit without any check (a read is 0)
 *
 *   Read-only mirror 40016..40031 of input registers, for masters that only speak FC03.
 *   A write to these answers with exception 02.
 *
 *   40016 0x000f  room temperature x10               (= 30033)
 *   40017 0x0010  compressor: 0 off, 1 on            (= 30036)
 *   40018 0x0011  instantaneous power, W             (= 30038)
 *   40019 0x0012  stage operation, codes as 30057    (= 30057)
 *   40020 0x0013  stage fan, codes as 30058          (= 30058)
 *   40021 0x0014  stage mode, codes as 30059         (= 30059)
 *   40022 0x0015  Modbus requests received           (= 30081)
 *   40023 0x0016  Modbus CRC errors                  (= 30082)
 *   40024 0x0017  connected to the unit: 0 no, 1 yes (= 30002)
 *   40025 0x0018  error code, BCD decimal, 8000 none (= 30085)
 *   40026 0x0019  error code, two characters         (= 30086)
 *   40027 0x001a  total energy, kWh x10              (= 30039)
 *   40028 0x001b  compressor frequency, Hz           (= 30037)
 *   40029 0x001c  operating time, hours              (= 30044)
 *   40030 0x001d  number of fan speeds               (= 30067)
 *   40031 0x001e  outdoor temperature x10, 0x8000 if no sensor (= 30034)
 *
 *   Coils (FC01 read, FC05 / FC0F write, 0xxxx)
 *   -----------------------------------------------------------------------------------
 *   00001 0  power: 0 off, 1 on
 *   00002 1  air purifier: 0 off, 1 on
 *   00003 2  night mode: 0 off, 1 on
 *   00004 3  econocool: 0 off, 1 on
 *   00005 4  remote temperature override: reads 1 while active, write 0 clears it,
 *            write 1 is accepted and does nothing (set the value in 40013)
 *
 *   Discrete inputs (FC02, 1xxxx), read-only
 *   -----------------------------------------------------------------------------------
 *   10001 0  connected to the unit
 *   10002 1  capabilities valid
 *   10003 2  compressor running
 *   10004 3  i-See sensor present
 *   10005 4  energy metering present
 *   10006 5  remote temperature override active
 *   10007 6  defrost running (stage operation = 2)
 *
 *   Exceptions: 01 function not supported, 02 address not mapped or read-only, 03 value
 *   rejected, 04 the register snapshot is older than 30 s (the main loop is stuck),
 *   06 busy.  Input registers 0x0000..0x00ff that are not listed read 0.
 *
 *   Data age: reads are served from a snapshot the main loop rebuilds every 25 ms, so
 *   values are normally at most 25 ms old and up to 30 s old while the main loop is
 *   blocked (WiFi / MQTT reconnect).  Past 30 s the slave answers exception 04 instead of
 *   returning old values, treat it as "no data".  The snapshot age says nothing about the
 *   link to the unit, check 30002 / 10001 / 40024 (connected) before trusting the values.
 *
 *   Writes reuse the miel_hvac_apply_* setters (same capability gating as the console
 *   commands) and are queued when the HVAC link is not up yet rather than rejected.
\*********************************************************************************************/

#define XDRV_44 44

#ifndef nitems
#define nitems(_a) (sizeof((_a)) / sizeof((_a)[0]))
#endif

// clang-format off
#ifndef CTASSERT
#define CTASSERT(x)		extern char  _ctassert[(x) ? 1 : -1 ]	\
				    __attribute__((__unused__))
#endif
// clang-format on

#define MIEL_HVAC_LOGNAME "MiElHVAC"

#define D_CMND_MIEL_HVAC_SETFANSPEED              "HVACSetFanSpeed"
#define D_CMND_MIEL_HVAC_SETMODE                  "HVACSetMode"
#define D_CMND_MIEL_HVAC_SETHAMODE                "HVACSetHAMode"
#define D_CMND_MIEL_HVAC_SETTEMP                  "HVACSetTemp"
#define D_CMND_MIEL_HVAC_SETSWINGV                "HVACSetSwingV"
#define D_CMND_MIEL_HVAC_SETSWINGH                "HVACSetSwingH"
#define D_CMND_MIEL_HVAC_SETAIRDIRECTION          "HVACSetAirDirection"
#define D_CMND_MIEL_HVAC_SETPROHIBIT              "HVACSetProhibit"
#define D_CMND_MIEL_HVAC_SETPURIFY                "HVACSetPurify"
#define D_CMND_MIEL_HVAC_SETNIGHTMODE             "HVACSetNightMode"
#define D_CMND_MIEL_HVAC_SETECONOCOOL             "HVACSetEconoCool"
#define D_CMND_MIEL_HVAC_REMOTETEMP               "HVACRemoteTemp"
#define D_CMND_MIEL_HVAC_REMOTETEMP_CLEAR_TIME "HVACRemoteTempClearTime"
#define D_CMND_MIEL_HVAC_SEND_COMMAND             "HVACSendCommand"
#define D_CMND_MIEL_HVAC_MODBUS                   "HVACModbus"
#define D_CMND_MIEL_HVAC_MODBUS_ADDRESS           "HVACModbusAddress"
#define D_CMND_MIEL_HVAC_MODBUS_BAUDRATE          "HVACModbusBaudrate"
#define D_CMND_MIEL_HVAC_MODBUS_CONFIG            "HVACModbusConfig"

#include <TasmotaSerial.h>


struct miel_hvac_header
{
	uint8_t start;
#define MIEL_HVAC_H_START 0xfc
	uint8_t type;
#define MIEL_HVAC_H_TYPE_UPDATED  0x61
#define MIEL_HVAC_H_TYPE_DATA     0x62
#define MIEL_HVAC_H_TYPE_CONNECTED 0x7a
	uint8_t middle1;
#define MIEL_HVAC_H_MIDDLE1 0x01
	uint8_t middle2;
#define MIEL_HVAC_H_MIDDLE2 0x30
	uint8_t len;
};

struct miel_hvac_data_settings
{
	uint8_t _pad1[2];
	uint8_t power;
#define MIEL_HVAC_SETTINGS_POWER_OFF 0x00
#define MIEL_HVAC_SETTINGS_POWER_ON  0x01
	uint8_t mode;
#define MIEL_HVAC_SETTINGS_MODE_MASK      0x7f
#define MIEL_HVAC_SETTINGS_MODE_HEAT      0x01
#define MIEL_HVAC_SETTINGS_MODE_DRY       0x02
#define MIEL_HVAC_SETTINGS_MODE_COOL      0x03
#define MIEL_HVAC_SETTINGS_MODE_FAN       0x07
#define MIEL_HVAC_SETTINGS_MODE_AUTO      0x08
#define MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE 0x09
#define MIEL_HVAC_SETTINGS_MODE_DRY_ISEE  0x0a
#define MIEL_HVAC_SETTINGS_MODE_COOL_ISEE 0x0b
	uint8_t temp;
#ifndef MIEL_HVAC_SETTINGS_TEMP_MIN
#define MIEL_HVAC_SETTINGS_TEMP_MIN 10
#endif
#ifndef MIEL_HVAC_SETTINGS_TEMP_MAX
#define MIEL_HVAC_SETTINGS_TEMP_MAX 31
#endif
	uint8_t fan;
#define MIEL_HVAC_SETTINGS_FAN_AUTO  0x00
#define MIEL_HVAC_SETTINGS_FAN_QUIET 0x01
#define MIEL_HVAC_SETTINGS_FAN_1     0x02
#define MIEL_HVAC_SETTINGS_FAN_2     0x03
#define MIEL_HVAC_SETTINGS_FAN_3     0x05
#define MIEL_HVAC_SETTINGS_FAN_4     0x06
	uint8_t vane;
#define MIEL_HVAC_SETTINGS_VANE_AUTO       0x00
#define MIEL_HVAC_SETTINGS_VANE_1          0x01
#define MIEL_HVAC_SETTINGS_VANE_2          0x02
#define MIEL_HVAC_SETTINGS_VANE_3          0x03
#define MIEL_HVAC_SETTINGS_VANE_4          0x04
#define MIEL_HVAC_SETTINGS_VANE_5          0x05
#define MIEL_HVAC_SETTINGS_VANE_SWING      0x07
	uint8_t prohibit;
#define MIEL_HVAC_SETTINGS_PROHIBIT_OFF        0x00
#define MIEL_HVAC_SETTINGS_PROHIBIT_POWER      0x01
#define MIEL_HVAC_SETTINGS_PROHIBIT_MODE       0x02
#define MIEL_HVAC_SETTINGS_PROHIBIT_MODE_POWER 0x03
#define MIEL_HVAC_SETTINGS_PROHIBIT_TEMP       0x04
#define MIEL_HVAC_SETTINGS_PROHIBIT_TEMP_POWER 0x05
#define MIEL_HVAC_SETTINGS_PROHIBIT_TEMP_MODE  0x06
#define MIEL_HVAC_SETTINGS_PROHIBIT_ALL        0x07
	uint8_t _pad2[1];
	uint8_t widevane;
#define MIEL_HVAC_SETTINGS_WIDEVANE_MASK  0x0f
#define MIEL_HVAC_SETTINGS_WIDEVANE_LL    0x01
#define MIEL_HVAC_SETTINGS_WIDEVANE_L     0x02
#define MIEL_HVAC_SETTINGS_WIDEVANE_C     0x03
#define MIEL_HVAC_SETTINGS_WIDEVANE_R     0x04
#define MIEL_HVAC_SETTINGS_WIDEVANE_RR    0x05
#define MIEL_HVAC_SETTINGS_WIDEVANE_LC    0x06
#define MIEL_HVAC_SETTINGS_WIDEVANE_RC    0x07
#define MIEL_HVAC_SETTINGS_WIDEVANE_SPLIT 0x08
#define MIEL_HVAC_SETTINGS_WIDEVANE_SWING 0x0c
#define MIEL_HVAC_SETTINGS_WIDEVANE_ISEE  0x80
	uint8_t temp05;
	uint8_t _pad3[2];
	uint8_t airdirection;
/*
 * Airflow direction values (0x62 0x02 byte 14, 0x08 byte 6).
 * OFF is expressed as widevane=0x8c; no airdirection byte is used.
 */
#define MIEL_HVAC_SETTINGS_AIRDIRECTION_EVEN     0x00
#define MIEL_HVAC_SETTINGS_AIRDIRECTION_INDIRECT 0x01
#define MIEL_HVAC_SETTINGS_AIRDIRECTION_DIRECT   0x02
#define MIEL_HVAC_SETTINGS_AIRDIRECTION_OFF      0x03
};

struct miel_hvac_data_roomtemp
{
	uint8_t _pad1[2];
	uint8_t temp;
	uint8_t _pad2[1];
	uint8_t outdoortemp;
	uint8_t temp05;
	uint8_t settemp;
	uint8_t _pad3[3];
	/* 3-byte big-endian cumulative runtime, in minutes. */
	uint8_t operationtime;   /* most-significant byte */
	uint8_t operationtime1;
	uint8_t operationtime2;  /* least-significant byte */
};

/*
 * Response to request 0x04 (Get Error State).
 * https://muart-group.github.io/developer/it-protocol/0x62-get-response/0x04-get-error-state
 *   bytes 4-5  error code, big-endian.  0x8000 = no error, 0x6999 = bad
 *              communication with the indoor unit, other codes per the spec.
 *   byte  6    packed two-character code; 0x00 decodes to "A0" (no error)
 */
struct miel_hvac_data_error
{
	uint8_t _pad1[3];
	uint8_t code;
	uint8_t code1;
	uint8_t shortcode;
};

struct miel_hvac_data_timers
{
	uint8_t _pad1[2];
	uint8_t mode;
#define MIEL_HVAC_TIMER_MODE_NONE 0x00
#define MIEL_HVAC_TIMER_MODE_OFF  0x01
#define MIEL_HVAC_TIMER_MODE_ON   0x02
#define MIEL_HVAC_TIMER_MODE_BOTH 0x03
	uint8_t onminutes;
	uint8_t offminutes;
	uint8_t onminutesremaining;
	uint8_t offminutesremaining;
};

struct miel_hvac_data_status
{
	uint8_t _pad1[2];
	uint8_t compressorfrequency;
	uint8_t compressor;
#define MIEL_HVAC_STATUS_COMPRESSOR_OFF 0x00
#define MIEL_HVAC_STATUS_COMPRESSOR_ON  0x01
	uint8_t operationpower;
	uint8_t operationpower1;
	uint8_t operationenergy;
	uint8_t operationenergy1;
};

struct miel_hvac_data_stage
{
	uint8_t _pad1[2];
	uint8_t operation;
#define MIEL_HVAC_STAGE_OPERATION_NORMAL   0x00
#define MIEL_HVAC_STAGE_OPERATION_SERVICE  0x01
#define MIEL_HVAC_STAGE_OPERATION_DEFROST  0x02
#define MIEL_HVAC_STAGE_OPERATION_UNKNOWN  0x03
#define MIEL_HVAC_STAGE_OPERATION_PREHEAT  0x04
#define MIEL_HVAC_STAGE_OPERATION_UNKNOWN1 0x05
#define MIEL_HVAC_STAGE_OPERATION_UNKNOWN2 0x06
#define MIEL_HVAC_STAGE_OPERATION_UNKNOWN3 0x07
#define MIEL_HVAC_STAGE_OPERATION_STANDBY  0x08
	uint8_t fan;
#define MIEL_HVAC_STAGE_FAN_OFF  0x00
#define MIEL_HVAC_STAGE_FAN_1    0x01
#define MIEL_HVAC_STAGE_FAN_2    0x02
#define MIEL_HVAC_STAGE_FAN_3    0x03
#define MIEL_HVAC_STAGE_FAN_4    0x04
#define MIEL_HVAC_STAGE_FAN_5    0x05
#define MIEL_HVAC_STAGE_FAN_QUIT 0x06
	uint8_t mode;
#define MIEL_HVAC_STAGE_MODE_DIRECT      0x00
#define MIEL_HVAC_STAGE_MODE_AUTO_FAN    0x01
#define MIEL_HVAC_STAGE_MODE_AUTO_HEAT   0x02
#define MIEL_HVAC_STAGE_MODE_AUTO_COOL   0x03
#define MIEL_HVAC_STAGE_MODE_AUTO_LEADER 0x04
};

/*
 * Response to request 0x42 (Get Options).
 * Documented at:
 * https://muart-group.github.io/developer/it-protocol/0x62-get-response/0x42-unknown-hvac-options
 *
 * The unit returns this inside a standard 0x62 data packet.
 * Byte layout (relative to the start of the data payload, i.e. after the
 * 0x62 type byte which occupies miel_hvac_data.type):
 *
 *   byte 1 (data.options.purifier)  – Air Purifier (Plasma Quad): 0=off 1=on
 *   byte 2 (data.options.nightmode) – Night Mode (dims LED):       0=off 1=on
 *   byte 3 (data.options.econocool)– EconoCool (COOL mode only):      0=off 1=on
 */
struct miel_hvac_data_options
{
	uint8_t _pad1[1];
	uint8_t purifier;
#define MIEL_HVAC_OPTIONS_PURIFIER_OFF 0x00
#define MIEL_HVAC_OPTIONS_PURIFIER_ON  0x01
	uint8_t nightmode;
#define MIEL_HVAC_OPTIONS_NIGHTMODE_OFF 0x00
#define MIEL_HVAC_OPTIONS_NIGHTMODE_ON  0x01
	uint8_t econocool;
#define MIEL_HVAC_OPTIONS_ECONOCOOL_OFF 0x00
#define MIEL_HVAC_OPTIONS_ECONOCOOL_ON  0x01
};

struct miel_hvac_data
{
	uint8_t type;
#define MIEL_HVAC_DATA_T_SETTINGS    0x02
#define MIEL_HVAC_DATA_T_ROOMTEMP    0x03
#define MIEL_HVAC_DATA_T_ERROR       0x04
#define MIEL_HVAC_DATA_T_TIMERS      0x05
#define MIEL_HVAC_DATA_T_STATUS      0x06
#define MIEL_HVAC_DATA_T_STAGE       0x09
#define MIEL_HVAC_DATA_T_OPTIONS 0x42

	union
	{
		struct miel_hvac_data_settings     settings;
		struct miel_hvac_data_roomtemp     roomtemp;
		struct miel_hvac_data_error        error;
		struct miel_hvac_data_timers       timers;
		struct miel_hvac_data_status       status;
		struct miel_hvac_data_stage        stage;
		struct miel_hvac_data_options      options;
		uint8_t bytes[15];
	} data;
};

CTASSERT(sizeof(struct miel_hvac_data) == 16);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.power)        == 3);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.mode)         == 4);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.temp)         == 5);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.fan)          == 6);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.vane)         == 7);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.prohibit)     == 8);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.widevane)     == 10);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.temp05)       == 11);
CTASSERT(offsetof(struct miel_hvac_data, data.settings.airdirection) == 14);

CTASSERT(offsetof(struct miel_hvac_data, data.roomtemp.temp)           == 3);
CTASSERT(offsetof(struct miel_hvac_data, data.roomtemp.outdoortemp)    == 5);
CTASSERT(offsetof(struct miel_hvac_data, data.roomtemp.temp05)         == 6);
CTASSERT(offsetof(struct miel_hvac_data, data.roomtemp.settemp)        == 7);
CTASSERT(offsetof(struct miel_hvac_data, data.roomtemp.operationtime)  == 11);
CTASSERT(offsetof(struct miel_hvac_data, data.roomtemp.operationtime1) == 12);
CTASSERT(offsetof(struct miel_hvac_data, data.roomtemp.operationtime2) == 13);

CTASSERT(offsetof(struct miel_hvac_data, data.error.code)      == 4);
CTASSERT(offsetof(struct miel_hvac_data, data.error.shortcode) == 6);

CTASSERT(offsetof(struct miel_hvac_data, data.timers.mode)               == 3);
CTASSERT(offsetof(struct miel_hvac_data, data.timers.onminutes)           == 4);
CTASSERT(offsetof(struct miel_hvac_data, data.timers.offminutes)          == 5);
CTASSERT(offsetof(struct miel_hvac_data, data.timers.onminutesremaining)  == 6);
CTASSERT(offsetof(struct miel_hvac_data, data.timers.offminutesremaining) == 7);

CTASSERT(offsetof(struct miel_hvac_data, data.stage.operation) == 3);
CTASSERT(offsetof(struct miel_hvac_data, data.stage.fan)       == 4);
CTASSERT(offsetof(struct miel_hvac_data, data.stage.mode)      == 5);

CTASSERT(offsetof(struct miel_hvac_data, data.status.compressorfrequency) == 3);
CTASSERT(offsetof(struct miel_hvac_data, data.status.compressor)          == 4);
CTASSERT(offsetof(struct miel_hvac_data, data.status.operationpower)      == 5);
CTASSERT(offsetof(struct miel_hvac_data, data.status.operationpower1)     == 6);
CTASSERT(offsetof(struct miel_hvac_data, data.status.operationenergy)     == 7);
CTASSERT(offsetof(struct miel_hvac_data, data.status.operationenergy1)    == 8);

/* options: purifier=byte2, nightmode=byte3, econocool=byte4 */
CTASSERT(offsetof(struct miel_hvac_data, data.options.purifier)   == 2);
CTASSERT(offsetof(struct miel_hvac_data, data.options.nightmode)  == 3);
CTASSERT(offsetof(struct miel_hvac_data, data.options.econocool) == 4);

/* to hvac */

#define MIEL_HVAC_H_TYPE_CONNECT 0x5a
static const uint8_t miel_hvac_msg_connect[] = {0xca, 0x01};

#define MIEL_HVAC_H_TYPE_REQUEST 0x42

struct miel_hvac_msg_request
{
	uint8_t type;
#define MIEL_HVAC_REQUEST_SETTINGS    0x02
#define MIEL_HVAC_REQUEST_ROOMTEMP    0x03
#define MIEL_HVAC_REQUEST_ERROR       0x04
#define MIEL_HVAC_REQUEST_TIMERS      0x05
#define MIEL_HVAC_REQUEST_STATUS      0x06
#define MIEL_HVAC_REQUEST_STAGE       0x09
#define MIEL_HVAC_REQUEST_OPTIONS 0x42
	uint8_t zero[15];
};

#define MIEL_HVAC_H_TYPE_UPDATE 0x41

struct miel_hvac_msg_update_settings
{
	uint8_t one;
	/*
	 * flags is big-endian on the wire. Always use htons() when setting or testing.
	 */
	uint16_t flags;
#define MIEL_HVAC_SETTINGS_F_WIDEVANE      (1 << 0)
#define MIEL_HVAC_SETTINGS_F_AIRDIRECTION  (1 << 3)
#define MIEL_HVAC_SETTINGS_F_POWER         (1 << 8)
#define MIEL_HVAC_SETTINGS_F_MODE          (1 << 9)
#define MIEL_HVAC_SETTINGS_F_TEMP          (1 << 10)
#define MIEL_HVAC_SETTINGS_F_FAN           (1 << 11)
#define MIEL_HVAC_SETTINGS_F_VANE          (1 << 12)
/*
 * Prohibit / remote lock: update flag is 0x0040 on the wire (i.e. bit 14
 * of the host-order uint16 before htons()), and the lock byte sits at
 * payload offset 11 — not the offset the GET response uses (8).
 * Docs: muart-group.github.io/.../0x41-set-request/0x01-set-settings
 */
#define MIEL_HVAC_SETTINGS_F_PROHIBIT      (1 << 14)
	uint8_t power;
	uint8_t mode;
	uint8_t temp;
	uint8_t fan;
	uint8_t vane;
	uint8_t _pad1[3];
	uint8_t prohibit;
	uint8_t _pad2[1];
	uint8_t widevane;
	uint8_t temp05;
	uint8_t airdirection;
} __packed;

CTASSERT(sizeof(struct miel_hvac_msg_update_settings) == 16);
#define MIEL_HVAC_OFFS(_v) ((_v) - sizeof(struct miel_hvac_header))
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, flags)        == MIEL_HVAC_OFFS(6));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, power)        == MIEL_HVAC_OFFS(8));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, mode)         == MIEL_HVAC_OFFS(9));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, temp)         == MIEL_HVAC_OFFS(10));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, fan)          == MIEL_HVAC_OFFS(11));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, vane)         == MIEL_HVAC_OFFS(12));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, prohibit)     == MIEL_HVAC_OFFS(16));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, widevane)     == MIEL_HVAC_OFFS(18));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, temp05)       == MIEL_HVAC_OFFS(19));
CTASSERT(offsetof(struct miel_hvac_msg_update_settings, airdirection) == MIEL_HVAC_OFFS(20));

struct miel_hvac_msg_update_remotetemp
{
	uint8_t seven;
	uint8_t control;
#define MIEL_HVAC_REMOTETEMP_CLR 0x00
#define MIEL_HVAC_REMOTETEMP_SET 0x01
	/* setting for older units expressed as .5C units starting at 8C */
	uint8_t temp_old;
#define MIEL_HVAC_REMOTETEMP_OLD_MIN    8
#define MIEL_HVAC_REMOTETEMP_OLD_MAX    38
#define MIEL_HVAC_REMOTETEMP_OLD_FACTOR 2
	/* setting for newer units expressed as .5C units starting at -63C */
	uint8_t temp;
#define MIEL_HVAC_REMOTETEMP_MIN    -63
#define MIEL_HVAC_REMOTETEMP_MAX    63
#define MIEL_HVAC_REMOTETEMP_OFFSET 64
#define MIEL_HVAC_REMOTETEMP_FACTOR 2
	uint8_t _pad2[12];
};

CTASSERT(sizeof(struct miel_hvac_msg_update_remotetemp) == 16);

/*
 * Command 0x08 — Set Run State.
 * Used to toggle Air Purifier, Night Mode and Airflow control mode (i-See).
 * EconoCool is reported via 0x42 and set via 0x08 flag 0x10 (HVACSetEconoCool).
 * Documented at:
 * https://muart-group.github.io/developer/it-protocol/0x41-set-request/0x08-set-run-state
 *
 * Wire layout (all within a 0x41 UPDATE packet, 16-byte payload):
 *   byte  0      = 0x08  (command type)
 *   bytes 1-2    = flags (big-endian), indicate which fields to update
 *   bytes 3-5    = reserved (zeroed)
 *   byte  6      = Airflow control mode (i-See)  (update flag 0x2000)
 *                  0=even, 1=indirect, 2=direct
 *                  Requires widevane=0x80 to be set via 0x01 first.
 *                  Confirmed on MSZ-LN##VG#* units with DIRECTION key on RC.
 *   bytes 7-11   = reserved (zeroed)
 *   byte 12      = Air Purifier  (update flag 0x0004)
 *   byte 13      = Night Mode    (update flag 0x0008)
 *   byte 14      = EconoCool (update flag 0x10)
 *   byte 15      = reserved
 */
struct miel_hvac_msg_update_runstate
{
	uint8_t  eight;           /* always 0x08 */
	/*
	 * flags is big-endian on the wire. Always use htons() when setting or testing.
	 */
	uint16_t flags;
#define MIEL_HVAC_RUNSTATE_F_AIRDIRECTION (1 << 13)  /* 0x2000 */
#define MIEL_HVAC_RUNSTATE_F_PURIFIER     (1 << 2)   /* 0x0004 */
#define MIEL_HVAC_RUNSTATE_F_NIGHTMODE    (1 << 3)   /* 0x0008 */
	uint8_t  _pad1[3];        /* bytes 3-5, zeroed */
	uint8_t  airdirection;    /* byte 6 — i-See airflow control mode */
	uint8_t  _pad2[5];        /* bytes 7-11, zeroed */
	uint8_t  purifier;        /* byte 12 */
	uint8_t  nightmode;       /* byte 13 */
#define MIEL_HVAC_RUNSTATE_F_ECONOCOOL    (1 << 4)   /* 0x0010 */
	uint8_t  econocool;       /* byte 14 — EconoCool */
	uint8_t  _pad3[1];        /* byte 15 */
} __packed;

CTASSERT(sizeof(struct miel_hvac_msg_update_runstate) == 16);
CTASSERT(offsetof(struct miel_hvac_msg_update_runstate, flags)        == MIEL_HVAC_OFFS(6));
CTASSERT(offsetof(struct miel_hvac_msg_update_runstate, airdirection) == MIEL_HVAC_OFFS(11));
CTASSERT(offsetof(struct miel_hvac_msg_update_runstate, purifier)     == MIEL_HVAC_OFFS(17));
CTASSERT(offsetof(struct miel_hvac_msg_update_runstate, nightmode)    == MIEL_HVAC_OFFS(18));
CTASSERT(offsetof(struct miel_hvac_msg_update_runstate, econocool)   == MIEL_HVAC_OFFS(19));

static inline uint8_t
miel_hvac_cksum_fini(uint8_t sum)
{
	return (0xfc - sum);
}

struct miel_hvac_map
{
	uint8_t     byte;
	const char *name;
};

static const struct miel_hvac_map miel_hvac_power_map[] = {
	{MIEL_HVAC_SETTINGS_POWER_OFF, "off"},
	{MIEL_HVAC_SETTINGS_POWER_ON,  "on"},
};

static const struct miel_hvac_map miel_hvac_mode_map[] = {
	{MIEL_HVAC_SETTINGS_MODE_HEAT,      "heat"},
	{MIEL_HVAC_SETTINGS_MODE_DRY,       "dry"},
	{MIEL_HVAC_SETTINGS_MODE_COOL,      "cool"},
	{MIEL_HVAC_SETTINGS_MODE_FAN,       "fan"},
	{MIEL_HVAC_SETTINGS_MODE_FAN,       "fan_only"},  /* Home Assistant alias for "fan" */
	{MIEL_HVAC_SETTINGS_MODE_AUTO,      "auto"},
	{MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE, "heat_isee"},
	{MIEL_HVAC_SETTINGS_MODE_DRY_ISEE,  "dry_isee"},
	{MIEL_HVAC_SETTINGS_MODE_COOL_ISEE, "cool_isee"},
};

static const struct miel_hvac_map miel_hvac_fan_map[] = {
	{MIEL_HVAC_SETTINGS_FAN_AUTO,  "auto"},
	{MIEL_HVAC_SETTINGS_FAN_QUIET, "quiet"},
	{MIEL_HVAC_SETTINGS_FAN_1,     "1"},
	{MIEL_HVAC_SETTINGS_FAN_2,     "2"},
	{MIEL_HVAC_SETTINGS_FAN_3,     "3"},
	{MIEL_HVAC_SETTINGS_FAN_4,     "4"},
};

/*
 * On dual-vertical-vane units (confirmed on MSZ-LN, remote has separate
 * Left/Right vertical vane buttons) this single byte tracks only the
 * RIGHT vane. Changing the left vane's position, to any value, leaves
 * every byte of the Settings packet unchanged, confirmed by testing:
 * set left=up/right=down, then left=down/right=up (same final vane byte
 * both times), then changed only the right vane (byte followed it) and
 * only the left vane three times in a row (byte never moved). There is
 * no separate field anywhere in the Settings packet that exposes the
 * left vane's position, CN105 simply has no visibility into it on this
 * unit, the same class of gap as Purifier/NightMode/EconoCool being
 * settable from the remote but unreported over CN105.
 */
static const struct miel_hvac_map miel_hvac_vane_map[] = {
	{MIEL_HVAC_SETTINGS_VANE_AUTO,       "auto"},
	{MIEL_HVAC_SETTINGS_VANE_1,          "up"},
	{MIEL_HVAC_SETTINGS_VANE_2,          "up_middle"},
	{MIEL_HVAC_SETTINGS_VANE_3,          "center"},
	{MIEL_HVAC_SETTINGS_VANE_4,          "down_middle"},
	{MIEL_HVAC_SETTINGS_VANE_5,          "down"},
	{MIEL_HVAC_SETTINGS_VANE_SWING,      "swing"},
};

/*
 * Ordered left-to-right by physical vane position (LL/L/LC/C/RC/RR/R do not
 * sort by their raw protocol byte value), then the non-positional extras.
 * Lookups below are by name/value, not array index, so this order only
 * affects display order in the web select and HA discovery swing_horizontal_modes.
 *
 * On dual-vane units, confirmed by testing against a real MSZ-LN unit:
 * "left"/"left_middle"/"center"/"right_middle"/"right"/"split"/"swing"
 * move both vanes together to that position. "left_center" and
 * "right_center" are asymmetric splits instead of a synchronized position:
 * left_center puts the left vane at the left_middle angle and the right
 * vane at center, right_center mirrors that (left vane at center, right
 * vane at the right_middle angle). WIDEVANE_RR is named "right" here, not
 * "right_middle", because it drives both vanes to the furthest-right
 * extreme, matching what "right" means on the left/center side.
 * WIDEVANE_R ("right_middle") is the lesser position. This is not
 * necessarily true on other models -- there is no capability bit
 * indicating vane count or this per-side behavior (checked against
 * mUART's independently reverse-engineered protocol docs, which describe
 * a different, single-vane-oriented scheme for these same raw values,
 * and another real unit reported by a PR reviewer showed yet another
 * variant) -- so do not assume this mapping generalizes.
 */
static const struct miel_hvac_map miel_hvac_widevane_map[] = {
	{MIEL_HVAC_SETTINGS_WIDEVANE_LL,    "left"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_L,     "left_middle"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_LC,    "left_center"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_C,     "center"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_RC,    "right_center"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_R,     "right_middle"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_RR,    "right"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_SPLIT, "split"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_SWING, "swing"},
	{MIEL_HVAC_SETTINGS_WIDEVANE_ISEE,  "isee"},
};

static const struct miel_hvac_map miel_hvac_prohibit_map[] = {
	{MIEL_HVAC_SETTINGS_PROHIBIT_OFF,        "off"},
	{MIEL_HVAC_SETTINGS_PROHIBIT_POWER,      "power"},
	{MIEL_HVAC_SETTINGS_PROHIBIT_MODE,       "mode"},
	{MIEL_HVAC_SETTINGS_PROHIBIT_MODE_POWER, "mode_power"},
	{MIEL_HVAC_SETTINGS_PROHIBIT_TEMP,       "temp"},
	{MIEL_HVAC_SETTINGS_PROHIBIT_TEMP_POWER, "temp_power"},
	{MIEL_HVAC_SETTINGS_PROHIBIT_TEMP_MODE,  "temp_mode"},
	{MIEL_HVAC_SETTINGS_PROHIBIT_ALL,        "all"},
};

static const struct miel_hvac_map miel_hvac_airdirection_map[] = {
	{MIEL_HVAC_SETTINGS_AIRDIRECTION_INDIRECT, "indirect"},
	{MIEL_HVAC_SETTINGS_AIRDIRECTION_DIRECT,   "direct"},
	{MIEL_HVAC_SETTINGS_AIRDIRECTION_EVEN,     "even"},
	{MIEL_HVAC_SETTINGS_AIRDIRECTION_OFF,      "off"},
};

static const struct miel_hvac_map miel_hvac_purifier_map[] = {
	{MIEL_HVAC_OPTIONS_PURIFIER_OFF, "off"},
	{MIEL_HVAC_OPTIONS_PURIFIER_ON,  "on"},
};

static const struct miel_hvac_map miel_hvac_nightmode_map[] = {
	{MIEL_HVAC_OPTIONS_NIGHTMODE_OFF, "off"},
	{MIEL_HVAC_OPTIONS_NIGHTMODE_ON,  "on"},
};

static const struct miel_hvac_map miel_hvac_econocool_map[] = {
	{MIEL_HVAC_OPTIONS_ECONOCOOL_OFF, "off"},
	{MIEL_HVAC_OPTIONS_ECONOCOOL_ON,  "on"},
};

static const struct miel_hvac_map miel_hvac_compressor_map[] = {
	{MIEL_HVAC_STATUS_COMPRESSOR_OFF, "off"},
	{MIEL_HVAC_STATUS_COMPRESSOR_ON,  "on"},
};

static const struct miel_hvac_map miel_hvac_timer_mode_map[] = {
	{MIEL_HVAC_TIMER_MODE_NONE, "none"},
	{MIEL_HVAC_TIMER_MODE_OFF,  "off"},
	{MIEL_HVAC_TIMER_MODE_ON,   "on"},
	{MIEL_HVAC_TIMER_MODE_BOTH, "on_and_off"},
};

static const struct miel_hvac_map miel_hvac_stage_operation_map[] = {
	{MIEL_HVAC_STAGE_OPERATION_NORMAL,   "normal"},
	{MIEL_HVAC_STAGE_OPERATION_SERVICE,  "service"},
	{MIEL_HVAC_STAGE_OPERATION_DEFROST,  "defrost"},
	{MIEL_HVAC_STAGE_OPERATION_UNKNOWN,  "unknown"},
	{MIEL_HVAC_STAGE_OPERATION_PREHEAT,  "preheat"},
	{MIEL_HVAC_STAGE_OPERATION_UNKNOWN1, "unknown1"},
	{MIEL_HVAC_STAGE_OPERATION_UNKNOWN2, "unknown2"},
	{MIEL_HVAC_STAGE_OPERATION_UNKNOWN3, "unknown3"},
	{MIEL_HVAC_STAGE_OPERATION_STANDBY,  "standby"},
};

static const struct miel_hvac_map miel_hvac_stage_fan_map[] = {
	{MIEL_HVAC_STAGE_FAN_OFF,  "off"},
	{MIEL_HVAC_STAGE_FAN_QUIT, "quiet"},
	{MIEL_HVAC_STAGE_FAN_1,    "1"},
	{MIEL_HVAC_STAGE_FAN_2,    "2"},
	{MIEL_HVAC_STAGE_FAN_3,    "3"},
	{MIEL_HVAC_STAGE_FAN_4,    "4"},
	{MIEL_HVAC_STAGE_FAN_5,    "5"},
};

static const struct miel_hvac_map miel_hvac_stage_mode_map[] = {
	{MIEL_HVAC_STAGE_MODE_DIRECT,      "direct"},
	{MIEL_HVAC_STAGE_MODE_AUTO_FAN,    "auto_fan"},
	{MIEL_HVAC_STAGE_MODE_AUTO_HEAT,   "auto_heat"},
	{MIEL_HVAC_STAGE_MODE_AUTO_COOL,   "auto_cool"},
	{MIEL_HVAC_STAGE_MODE_AUTO_LEADER, "auto_leader"},
};

/*
 * Result of the miel_hvac_apply_* typed setters shared by the console commands
 * and the Modbus RTU slave.  Plain uint8_t is used as the return type (not this
 * enum) so the Arduino auto-generated function prototypes need not see it.
 */
enum miel_hvac_apply_result
{
	MIEL_HVAC_APPLY_OK = 0,
	MIEL_HVAC_APPLY_BAD_VALUE,   /* value outside the protocol's domain */
	MIEL_HVAC_APPLY_BAD_ADDR,    /* no such setting */
	MIEL_HVAC_APPLY_UNSUPPORTED, /* rejected by unit capabilities */
	MIEL_HVAC_APPLY_SENSOR_OFF,  /* needs i-See control, off on the unit */
};

enum miel_hvac_parser_state
{
	MIEL_HVAC_P_START,
	MIEL_HVAC_P_TYPE,
	MIEL_HVAC_P_MIDDLE1,
	MIEL_HVAC_P_MIDDLE2,
	MIEL_HVAC_P_LEN,
	MIEL_HVAC_P_DATA,
	MIEL_HVAC_P_CKSUM,
	MIEL_HVAC_P_SKIP,
	MIEL_HVAC_P_SKIP_CKSUM,
};

#define MIEL_HVAC_DATABUFLEN 64

struct miel_hvac_parser
{
	enum miel_hvac_parser_state p_state;
	uint8_t p_tmo;
	uint8_t p_type;
	uint8_t p_sum;
	uint8_t p_len;
	uint8_t p_off;
	uint8_t p_data[MIEL_HVAC_DATABUFLEN];
};

/* 0x5B Identify Request / 0x7B Identify Response.
 * Docs: muart-group.github.io/.../0xC9-base-capabilities */
#define MIEL_HVAC_H_TYPE_IDENTIFY_REQ  0x5b
#define MIEL_HVAC_H_TYPE_IDENTIFY_RESP 0x7b

#define MIEL_HVAC_IDENTIFY_C9 0xc9   /* Base Capabilities command type */

/*
 * Parsed result of the 0x7B 0xC9 Base Capabilities response.
 *
 * Wire layout (16-byte data payload after packet header):
 *   byte  0    = 0xC9 (command type)
 *   bytes 1-6  = "arbitrary data" (partially meaningful, see notes)
 *   byte  7    = capability flags A
 *   byte  8    = capability flags B
 *   byte  9    = capability flags C
 *   bytes 10-15 = temperature range pairs (cool, heat, auto) — only present
 *                 when extended temp range is supported (flags_b & 0x04)
 *
 * byte 9 bit 0x10 was previously assumed to indicate 0x08 Set Run State
 * support (stored as cap_run_state), but per mUART's own docs
 * (0x7B-identify-response/0xC9-base-capabilities) that bit is undocumented
 * ("???", observed both true and false) — it is kept only for diagnostics
 * (CapabilitiesHex / Modbus raw register) and no longer gates any command,
 * polling, or UI visibility.
 */
struct miel_hvac_capabilities
{
	bool     sc_caps_valid;        /* true once 0xC9 response received */
	uint8_t  sc_caps_raw[16];      /* raw 0xC9 response data */

	/* capability flags A (byte 7) */
	bool     cap_mode_heat;             /* heat mode available (inverted: bit 0x02) */
	bool     cap_vane_v;           /* vertical vane support (bit 0x20) */
	bool     cap_vane_swing;       /* vane swing support (bit 0x40) */

	/* capability flags B (byte 8) */
	bool     cap_mode_dry;              /* dry mode available (inverted: bit 0x01) */
	bool     cap_mode_fan;         /* fan-only mode available (inverted: bit 0x02) */
	bool     cap_ext_temp;         /* extended temperature range (bit 0x04) */
	bool     cap_fan_auto;         /* auto fan speed available (inverted: bit 0x10) */
	bool     cap_installer;        /* installer function settings (bit 0x20) */

	/* capability flags C (byte 9) */
	bool     cap_outdoor_temp;     /* outdoor temperature reporting (bit 0x20) */
	bool     cap_run_state;        /* byte 9 bit 0x10 — undocumented, unreliable, diagnostics-only */

	/* temperature ranges (bytes 10-15, only when cap_ext_temp) */
	bool     cap_temp_ranges;      /* temperature range bytes present */
	uint8_t  temp_cool_min;        /* byte 10 */
	uint8_t  temp_cool_max;        /* byte 11 */
	uint8_t  temp_heat_min;        /* byte 12 */
	uint8_t  temp_heat_max;        /* byte 13 */
	uint8_t  temp_auto_min;        /* byte 14 */
	uint8_t  temp_auto_max;        /* byte 15 */
};

#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
/*
 * Modbus RTU slave state.  A second RS485 port that exposes every driver state as
 * read registers and every driver function as write registers/coils, so the unit can
 * be driven directly from a PLC.
 *
 * The RS485 side runs in its own FreeRTOS task, so a stall of the Tasmota main loop
 * (WiFi / MQTT reconnect, flash writes, ...) does not silence the slave.  The task
 * only touches data of its own:
 *   - reads are answered from a snapshot of the register map that the main loop
 *     refreshes every few milliseconds (and straight after every write),
 *   - writes are queued to the main loop, which runs the miel_hvac_apply_* setters
 *     exactly as the console commands do, and the task replies with the result.
 * Nothing of the driver state is shared between the two threads except the snapshot
 * (guarded by a mutex), the write queue and a few counters.
 */
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#define MIEL_HVAC_MB_BUFLEN           260
#define MIEL_HVAC_MB_DEFAULT_ADDRESS  1
#define MIEL_HVAC_MB_DEFAULT_BAUDRATE 9600
#define MIEL_HVAC_MB_MIN_BAUDRATE     1200
#define MIEL_HVAC_MB_MAX_BAUDRATE     115200

#define MIEL_HVAC_MB_INPUT_COUNT      0x100   /* input registers 0x0000..0x00ff */
#define MIEL_HVAC_MB_HOLD_COUNT       0x1f    /* holding registers 0x0000..0x001e */
#define MIEL_HVAC_MB_DI_COUNT         7       /* discrete inputs 0..6 */
#define MIEL_HVAC_MB_COIL_COUNT       5       /* coils 0..4 */

#define MIEL_HVAC_MB_SNAP_PERIOD_MS   25      /* main loop refreshes the snapshot this often */
#define MIEL_HVAC_MB_SNAP_MAX_AGE_MS  30000   /* older than this the slave answers "failure" */
#define MIEL_HVAC_MB_WRITE_WAIT_MS    150     /* how long the task waits for a write result */
#define MIEL_HVAC_MB_WRITE_QUEUE      4
#define MIEL_HVAC_MB_TASK_STACK       4096
#define MIEL_HVAC_MB_TASK_PRIO        2

/* Modbus exception codes */
#define MIEL_HVAC_MB_EXC_FUNCTION     0x01
#define MIEL_HVAC_MB_EXC_ADDRESS      0x02
#define MIEL_HVAC_MB_EXC_VALUE        0x03
#define MIEL_HVAC_MB_EXC_FAILURE      0x04
#define MIEL_HVAC_MB_EXC_BUSY         0x06

/* Register map snapshot, built by the main loop and read by the RS485 task. */
struct miel_hvac_mb_snap
{
	uint16_t in[MIEL_HVAC_MB_INPUT_COUNT];
	uint16_t hold[MIEL_HVAC_MB_HOLD_COUNT];
	uint8_t  di;                   /* discrete inputs, bit n = input n */
	uint8_t  coil;                 /* coils, bit n = coil n */
};

/* A write request handed from the RS485 task to the main loop (PDU without CRC). */
struct miel_hvac_mb_wreq
{
	uint32_t seq;
	uint16_t len;
	uint8_t  broadcast;
	uint8_t  pdu[MIEL_HVAC_MB_BUFLEN];
};

struct miel_hvac_mb_softc
{
	TasmotaSerial *sc_serial;
	int8_t   sc_txen_pin;
	volatile uint8_t sc_address;
	uint8_t  sc_sconfig;
	uint32_t sc_baudrate;
	uint32_t sc_t35_us;      /* 3.5-char inter-frame gap, microseconds */
	uint32_t sc_last_us;     /* micros() of last received byte */
	uint16_t sc_len;
	bool     sc_no_reply;    /* suppress the response for a stale request */
	uint8_t  sc_buf[MIEL_HVAC_MB_BUFLEN];
	volatile uint32_t sc_requests;
	volatile uint32_t sc_crc_errors;
	volatile uint32_t sc_exceptions;
	volatile uint32_t sc_overruns;

	/*
	 * Execution context used by the main loop to run a queued write with the
	 * same request handlers as before: the reply is captured instead of
	 * transmitted and handed back to the RS485 task.
	 */
	bool     sc_capture;
	uint16_t sc_caplen;
	uint8_t  sc_cap[MIEL_HVAC_MB_BUFLEN];

	/* RS485 task side (RS485 context only) */
	struct miel_hvac_mb_softc *sc_x;       /* execution context */
	TaskHandle_t       sc_task;
	volatile bool      sc_stop;
	volatile bool      sc_task_done;
	QueueHandle_t      sc_wq;              /* struct miel_hvac_mb_wreq */
	SemaphoreHandle_t  sc_wdone;           /* a write result is ready */
	SemaphoreHandle_t  sc_snap_mux;
	uint32_t           sc_wseq;
	volatile uint32_t  sc_wres_seq;
	volatile uint16_t  sc_wres_len;
	uint8_t            sc_wres[MIEL_HVAC_MB_BUFLEN];
	struct miel_hvac_mb_snap sc_snap;
	volatile uint32_t  sc_snap_ms;         /* millis() of the last snapshot */
	volatile bool      sc_snap_valid;
	uint32_t           sc_snap_built_ms;
};
#endif  /* USE_MIEL_HVAC_MODBUS_SLAVE && ESP32 */

struct miel_hvac_softc
{
	TasmotaSerial *sc_serial;
	struct miel_hvac_parser sc_parser;
#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
	struct miel_hvac_mb_softc *sc_mb;
#endif

	unsigned int sc_device;
	unsigned int sc_tick;
	bool sc_settings_set;
	bool sc_connected;
	bool sc_identified;            /* true once 0x5B 0xC9 has been sent */
	bool sc_has_isee;              /* true once i-See widevane state observed */
	bool sc_has_widevane;          /* assumed true; cleared only after positive no-support evidence */
	bool sc_widevane_seen;         /* at least one genuine 0x62/0x02 widevane value received */
	bool sc_widevane_pending;      /* waiting for round-trip verification of a requested position */
	uint8_t sc_widevane_last;      /* last genuine widevane byte from the indoor unit */
	uint8_t sc_widevane_want;      /* requested widevane byte being verified */
	bool sc_widevane_probed;       /* true once the one-shot startup support probe has run */
	bool sc_widevane_probing;      /* probe's round trip is in flight, revert once it resolves */
	uint8_t sc_widevane_probe_revert; /* position to restore once the probe resolves */
	bool sc_has_energy;            /* true once non-zero Power or Energy seen */
	bool sc_temp_type;             /* true once extended .5°C encoding observed */
	bool sc_remotetemp_active;     /* true when remote temp override is active */
	unsigned long sc_remotetemp_auto_clear_time;
	unsigned long sc_remotetemp_last_call_time;
	int sc_remotetemp_half;        /* last remote temp in 0.5°C units */
	uint8_t sc_last_airdirection;  /* last EVEN/DIRECT/INDIRECT (never OFF), for
	                                 * re-engaging air direction from SwingH=I-See */
	bool sc_isee_control;          /* unit reports heat_isee, dry_isee or cool_isee */
	bool sc_isee_saved;            /* vane positions from before i-See were remembered */
	uint8_t sc_isee_saved_vane;    /* vertical vane before i-See was engaged */
	uint8_t sc_isee_saved_widevane; /* horizontal vane before i-See was engaged */

	struct miel_hvac_data sc_settings;
	struct miel_hvac_data sc_roomtemp;
	struct miel_hvac_data sc_timers;
	struct miel_hvac_data sc_status;
	struct miel_hvac_data sc_stage;
	struct miel_hvac_data sc_options; /* 0x42 Options */
	bool sc_options_confirmed; /* true once any genuine 0x62 0x42 response
	                             * has been parsed — used only to gate the
	                             * raw OptionsHex diagnostic dump */

	/*
	 * Not all units that answer 0x42 support all three of Purifier,
	 * NightMode and EconoCool (e.g. some report NightMode/Purifier but
	 * not EconoCool). There is no capability bit for this in the 0x42
	 * response, so each is only proven supported by a round trip: a Set
	 * Run State request is sent asking for a value that DIFFERS from the
	 * last confirmed value (armed below, sc_*_pending/sc_*_want), and if
	 * the next genuine 0x42 response reads back exactly that requested
	 * value, the transition really happened and that option is marked
	 * confirmed. A no-op resend of the already-current value is not
	 * armed, since matching it back would prove nothing.
	 */
	bool    sc_purifier_pending;
	uint8_t sc_purifier_want;
	bool    sc_purifier_confirmed;
	bool    sc_nightmode_pending;
	uint8_t sc_nightmode_want;
	bool    sc_nightmode_confirmed;
	bool    sc_econocool_pending;
	uint8_t sc_econocool_want;
	bool    sc_econocool_confirmed;

	struct miel_hvac_data sc_error;   /* 0x04 Error State */

	struct miel_hvac_capabilities sc_caps; /* 0x7B 0xC9 Base Capabilities */

	struct miel_hvac_msg_update_settings   sc_settings_update;
	struct miel_hvac_msg_update_remotetemp sc_remotetemp_update;
	struct miel_hvac_msg_update_runstate   sc_runstate_update; /* 0x08 Set Run State */
};

static inline bool
miel_hvac_update_settings_pending(struct miel_hvac_softc *sc)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	return (update->flags != htons(0));
}

static struct miel_hvac_softc *miel_hvac_sc = nullptr;
static void miel_hvac_log_bytes(struct miel_hvac_softc *, const char *, const void *, size_t);
static void miel_hvac_identify(struct miel_hvac_softc *);
static void miel_hvac_input_connected(struct miel_hvac_softc *, const void *, size_t);
static void miel_hvac_input_data(struct miel_hvac_softc *, const void *, size_t);
static void miel_hvac_input_updated(struct miel_hvac_softc *, const void *, size_t);
static void miel_hvac_input_identify(struct miel_hvac_softc *, const void *, size_t);
static void miel_hvac_hass_discovery(struct miel_hvac_softc *);

static enum miel_hvac_parser_state
miel_hvac_parse(struct miel_hvac_softc *sc, uint8_t byte)
{
	struct miel_hvac_parser *p = &sc->sc_parser;
	enum miel_hvac_parser_state nstate = p->p_state;

	switch (p->p_state)
	{
	case MIEL_HVAC_P_START:
		if (byte != MIEL_HVAC_H_START)
			return (MIEL_HVAC_P_START);

		/* reset state */
		p->p_sum = 0;
		p->p_tmo = 0;
		nstate = MIEL_HVAC_P_TYPE;
		break;
	case MIEL_HVAC_P_TYPE:
		p->p_type = byte;
		nstate = MIEL_HVAC_P_MIDDLE1;
		break;
	case MIEL_HVAC_P_MIDDLE1:
		if (byte != MIEL_HVAC_H_MIDDLE1)
		{
			AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
				": parse state MIDDLE1 expected %02x got %02x, restarting"),
				MIEL_HVAC_H_MIDDLE1, byte);
			return (MIEL_HVAC_P_START);
		}
		nstate = MIEL_HVAC_P_MIDDLE2;
		break;
	case MIEL_HVAC_P_MIDDLE2:
		if (byte != MIEL_HVAC_H_MIDDLE2)
		{
			AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
				": parse state MIDDLE2 expected %02x got %02x, restarting"),
				MIEL_HVAC_H_MIDDLE2, byte);
			return (MIEL_HVAC_P_START);
		}
		nstate = MIEL_HVAC_P_LEN;
		break;
	case MIEL_HVAC_P_LEN:
		if (byte == 0)
		{
			AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
				": skipping 0 byte message type 0x%02x"), p->p_type);
			return (MIEL_HVAC_P_SKIP_CKSUM);
		}
		p->p_len = byte;
		p->p_off = 0;

		switch (p->p_type)
		{
		case MIEL_HVAC_H_TYPE_CONNECTED:
		case MIEL_HVAC_H_TYPE_DATA:
		case MIEL_HVAC_H_TYPE_UPDATED:
		case MIEL_HVAC_H_TYPE_IDENTIFY_RESP:
			break;
		default:
			AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
				": skipping unknown message type 0x%02x"), p->p_type);
			return (MIEL_HVAC_P_SKIP);
		}

		if (byte > sizeof(p->p_data))
		{
			AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
				": skipping %u data bytes of message type 0x%02x"),
				p->p_len, p->p_type);
			return (MIEL_HVAC_P_SKIP);
		}
		nstate = MIEL_HVAC_P_DATA;
		break;
	case MIEL_HVAC_P_DATA:
		p->p_data[p->p_off++] = byte;
		if (p->p_off >= p->p_len)
			nstate = MIEL_HVAC_P_CKSUM;
		break;
	case MIEL_HVAC_P_CKSUM:
		if (miel_hvac_cksum_fini(p->p_sum) != byte)
		{
			AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
				": checksum failed, restarting"));
			return (MIEL_HVAC_P_START);
		}

		switch (p->p_type)
		{
		case MIEL_HVAC_H_TYPE_CONNECTED:
			miel_hvac_input_connected(sc, p->p_data, p->p_len);
			break;
		case MIEL_HVAC_H_TYPE_DATA:
			miel_hvac_input_data(sc, p->p_data, p->p_len);
			break;
		case MIEL_HVAC_H_TYPE_UPDATED:
			miel_hvac_input_updated(sc, p->p_data, p->p_len);
			break;
		case MIEL_HVAC_H_TYPE_IDENTIFY_RESP:
			miel_hvac_input_identify(sc, p->p_data, p->p_len);
			break;
		}

		/* this message is done, wait for another */
		return (MIEL_HVAC_P_START);
	case MIEL_HVAC_P_SKIP:
		if (++p->p_off >= p->p_len)
			return (MIEL_HVAC_P_SKIP_CKSUM);
		return (nstate);
	case MIEL_HVAC_P_SKIP_CKSUM:
		return (MIEL_HVAC_P_START);
	default:
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": unknown parser state %d, resetting"), p->p_state);
		return (MIEL_HVAC_P_START);
	}
	p->p_sum += byte;

	return (nstate);
}

static uint8_t
miel_hvac_write(struct miel_hvac_softc *sc, const uint8_t *bytes, size_t len)
{
	TasmotaSerial *serial = sc->sc_serial;
	uint8_t cksum = 0;
	size_t i;

	for (i = 0; i < len; i++)
	{
		uint8_t b = bytes[i];
		serial->write(b);
		cksum += b;
	}

	return (cksum);
}

static void
miel_hvac_send(struct miel_hvac_softc *sc, uint8_t type, const void *data, size_t len)
{
	TasmotaSerial *serial = sc->sc_serial;
	struct miel_hvac_header h = {
		MIEL_HVAC_H_START,
		type,
		MIEL_HVAC_H_MIDDLE1,
		MIEL_HVAC_H_MIDDLE2,
		(uint8_t)len,
	};
	uint8_t cksum = 0;

	cksum += miel_hvac_write(sc, (const uint8_t *)&h, sizeof(h));
	cksum += miel_hvac_write(sc, (const uint8_t *)data, len);

	char hex_h[(sizeof(h) + 1) * 2];
	char hex_d[(MIEL_HVAC_DATABUFLEN + 1) * 2];
	AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME ": sending %s %s %02x"),
		ToHex_P((uint8_t *)&h, sizeof(h), hex_h, sizeof(hex_h)),
		ToHex_P((uint8_t *)data, len, hex_d, sizeof(hex_d)),
		miel_hvac_cksum_fini(cksum));

	serial->write(miel_hvac_cksum_fini(cksum));
	serial->flush();
}

#define miel_hvac_send_connect(_sc)                   \
	miel_hvac_send((_sc), MIEL_HVAC_H_TYPE_CONNECT,   \
		miel_hvac_msg_connect, sizeof(miel_hvac_msg_connect))

static const struct miel_hvac_map *
miel_hvac_map_byname(const char *name, const struct miel_hvac_map *m, size_t n)
{
	const struct miel_hvac_map *e;
	size_t i;

	for (i = 0; i < n; i++)
	{
		e = &m[i];
		if (strcasecmp(e->name, name) == 0)
			return (e);
	}

	return (NULL);
}

static const char *
miel_hvac_map_byval(uint8_t byte, const struct miel_hvac_map *m, size_t n)
{
	const struct miel_hvac_map *e;
	size_t i;

	for (i = 0; i < n; i++)
	{
		e = &m[i];
		if (byte == e->byte)
			return (e->name);
	}

	return (NULL);
}

static void
miel_hvac_request(struct miel_hvac_softc *sc, uint8_t type)
{
	struct miel_hvac_msg_request request = {type};
	miel_hvac_send(sc, MIEL_HVAC_H_TYPE_REQUEST, &request, sizeof(request));
}

/*
 * Some command types (e.g. 0x42 Options) do not use the standard
 * 16-byte body — the protocol documentation states the body is ignored
 * and some units only respond when len=1 (command byte only).
 */
static void
miel_hvac_request_short(struct miel_hvac_softc *sc, uint8_t type)
{
	miel_hvac_send(sc, MIEL_HVAC_H_TYPE_REQUEST, &type, sizeof(type));
}

static void
miel_hvac_init_update_settings(struct miel_hvac_msg_update_settings *update)
{
	memset(update, 0, sizeof(*update));
	update->one = 1;
}

static inline void
miel_hvac_send_update_settings(struct miel_hvac_softc *sc,
	const struct miel_hvac_msg_update_settings *update)
{
	miel_hvac_send(sc, MIEL_HVAC_H_TYPE_UPDATE, update, sizeof(*update));
}

static inline void
miel_hvac_send_update_remotetemp(struct miel_hvac_softc *sc,
	const struct miel_hvac_msg_update_remotetemp *update)
{
	miel_hvac_send(sc, MIEL_HVAC_H_TYPE_UPDATE, update, sizeof(*update));
}

static inline void
miel_hvac_send_update_runstate(struct miel_hvac_softc *sc,
	const struct miel_hvac_msg_update_runstate *update)
{
	miel_hvac_send(sc, MIEL_HVAC_H_TYPE_UPDATE, update, sizeof(*update));
}

static inline bool
miel_hvac_update_runstate_pending(struct miel_hvac_softc *sc)
{
	return (sc->sc_runstate_update.flags != 0);
}

/* cmnd helpers */

static void
miel_hvac_respond_unsupported(void)
{
	ResponseCmndChar_P(PSTR("Unsupported"));
}

static void
miel_hvac_respond_not_supported(void)
{
	ResponseCmndChar_P(PSTR("NotSupported"));
}

static void
miel_hvac_respond_control_not_supported(void)
{
	ResponseCmndChar_P(PSTR("ControlNotSupported"));
}

/*
 * Returns the number of fan speed steps supported by the unit as decoded
 * from the three fan bits in the 0xC9 Base Capabilities response.
 * Returns 0 if capabilities have not been received yet.
 */
static uint8_t
miel_hvac_get_fan_count(const struct miel_hvac_softc *sc)
{
	static const uint8_t fan_speed_lut[8] = {
		3,  /* 0b000 = 0 → 3 speeds */
		1,  /* 0b001 = 1 → 1 speed  */
		2,  /* 0b010 = 2 → 2 speeds */
		0,  /* 0b011 = 3 → (unused) */
		4,  /* 0b100 = 4 → 4 speeds */
		0,  /* 0b101 = 5 → (unused) */
		5,  /* 0b110 = 6 → 5 speeds */
		0,  /* 0b111 = 7 → (unused) */
	};
	const struct miel_hvac_capabilities *caps = &sc->sc_caps;
	uint8_t raw;

	if (!caps->sc_caps_valid)
		return (0);

	raw = ((caps->sc_caps_raw[7] & 0x10) >> 2)
	    | ((caps->sc_caps_raw[8] & 0x08) >> 2)
	    | ((caps->sc_caps_raw[9] & 0x02) >> 1);

	return (fan_speed_lut[raw]);
}

static inline uint8_t
miel_hvac_deg2temp(bool temp_type, float deg)
{
	if (!temp_type)
		return (31 - deg);
	else
	{
		deg = 2 * deg + 128;
		return ((uint8_t)deg);
	}
}

static inline float
miel_hvac_temp2deg(bool temp_type, uint8_t temp)
{
	if (!temp_type)
		return (31 - temp);
	else
	{
		return (((int)temp - 128) / 2.0f);
	}
}

static inline float
miel_hvac_roomtemp2deg(bool temp_type, uint8_t roomtemp)
{
	if (!temp_type)
		return ((unsigned int)roomtemp + 10);
	else
	{
		return (((int)roomtemp - 128) / 2.0f);
	}
}

static inline float
miel_hvac_outdoortemp2deg(uint8_t outdoortemp)
{
	/* int, not uint8_t: below 0 C the raw byte is under 128 and must go negative */
	return (((int)outdoortemp - 128) / 2.0f);
}

static inline uint8_t
miel_hvac_remotetemp2old(int degc_half)
{
	int min_half = MIEL_HVAC_REMOTETEMP_OLD_MIN * 2;
	int max_half = MIEL_HVAC_REMOTETEMP_OLD_MAX * 2;

	if (degc_half < min_half)
		degc_half = min_half;
	else if (degc_half > max_half)
		degc_half = max_half;

	return (degc_half - min_half);
}

static inline uint8_t
miel_hvac_remotetemp2new(int degc_half)
{
	int min_half = MIEL_HVAC_REMOTETEMP_MIN * 2;
	int max_half = MIEL_HVAC_REMOTETEMP_MAX * 2;

	if (degc_half < min_half)
		degc_half = min_half;
	else if (degc_half > max_half)
		degc_half = max_half;

	return (degc_half + MIEL_HVAC_REMOTETEMP_OFFSET * 2);
}

/*
 * Sends a CLR frame to the unit and resets the remote temperature override.
 * Triggered after remotetemp_auto_clear_time ms of inactivity.
 */
static void
miel_hvac_remotetemp_auto_clear(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_remotetemp *update = &sc->sc_remotetemp_update;

	sc->sc_remotetemp_half = 0;
	sc->sc_remotetemp_active = false;

	memset(update, 0, sizeof(*update));
	update->seven   = 0x7;
	update->control = MIEL_HVAC_REMOTETEMP_CLR;
	update->temp_old = miel_hvac_remotetemp2old(0);
	update->temp     = miel_hvac_remotetemp2new(0);
}

/* cmnd */

static bool
miel_hvac_cmnd_setpower(struct miel_hvac_softc *sc)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	uint16_t source = XdrvMailbox.payload;

	if (source == SRC_SWITCH)
		return (false);

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_POWER);
	update->power = (XdrvMailbox.index & (1 << sc->sc_device))
		? MIEL_HVAC_SETTINGS_POWER_ON
		: MIEL_HVAC_SETTINGS_POWER_OFF;

	return (true);
}

static void
miel_hvac_cmnd_setfanspeed(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_fan_map, nitems(miel_hvac_fan_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	if (sc->sc_caps.sc_caps_valid)
	{
		/* AUTO requires cap_fan_auto; QUIET needs 5 speeds; FAN_4 needs 4 speeds. */
		uint8_t fan_count = miel_hvac_get_fan_count(sc);
		if (e->byte == MIEL_HVAC_SETTINGS_FAN_AUTO && !sc->sc_caps.cap_fan_auto)
		{
			miel_hvac_respond_not_supported();
			return;
		}
		if (fan_count > 0)
		{
			if (e->byte == MIEL_HVAC_SETTINGS_FAN_QUIET && fan_count < 5)
			{
				miel_hvac_respond_not_supported();
				return;
			}
			if (e->byte == MIEL_HVAC_SETTINGS_FAN_4 && fan_count < 4)
			{
				miel_hvac_respond_not_supported();
				return;
			}
		}
	}

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_FAN);
	update->fan = e->byte;

	ResponseCmndChar_P(e->name);
}

/*
 * Air direction is offered only while the unit reports one of the *_isee modes.
 * Even, indirect and direct all belong to i-See, and the unit ignores indirect
 * and direct without it.  The i-See control can be switched on with the SENSOR
 * button of the remote control only, the *_isee modes are read-only.
 */
static bool
miel_hvac_airdirection_sensor_off(const struct miel_hvac_softc *sc, uint8_t dir)
{
	return (!sc->sc_isee_control
	    && dir != MIEL_HVAC_SETTINGS_AIRDIRECTION_OFF);
}

static void
miel_hvac_respond_sensor_off(void)
{
	ResponseCmndChar_P(PSTR("SensorOff"));
}

/* Translate a miel_hvac_apply_* result into the console cmnd response. */
static void
miel_hvac_cmnd_apply_response(uint8_t result, const char *name)
{
	switch (result)
	{
	case MIEL_HVAC_APPLY_OK:
		ResponseCmndChar_P(name);
		break;
	case MIEL_HVAC_APPLY_UNSUPPORTED:
		miel_hvac_respond_not_supported();
		break;
	case MIEL_HVAC_APPLY_SENSOR_OFF:
		miel_hvac_respond_sensor_off();
		break;
	default:
		miel_hvac_respond_unsupported();
		break;
	}
}

static void
miel_hvac_cmnd_setmode(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_mode_map, nitems(miel_hvac_mode_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	miel_hvac_cmnd_apply_response(miel_hvac_apply_mode(sc, e->byte), e->name);
}

static void
miel_hvac_cmnd_sethamode(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	if (strcasecmp(XdrvMailbox.data, "off") == 0)
	{
		miel_hvac_apply_hamode(sc, 0);
		ResponseCmndChar_P(PSTR("off"));
		return;
	}

	/*
	 * Set both power and mode atomically so we do not turn the unit on
	 * if the mode argument turns out to be invalid.
	 */
	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_mode_map, nitems(miel_hvac_mode_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	miel_hvac_cmnd_apply_response(miel_hvac_apply_hamode(sc, e->byte), e->name);
}

static void
miel_hvac_cmnd_settemp(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	float degc;

	if (XdrvMailbox.data_len == 0)
		return;

	degc = CharToFloat(XdrvMailbox.data);
	if (degc < MIEL_HVAC_SETTINGS_TEMP_MIN || degc > MIEL_HVAC_SETTINGS_TEMP_MAX)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	/* Narrow the range using unit-reported capabilities when available. */
	if (sc->sc_caps.sc_caps_valid && sc->sc_caps.cap_temp_ranges)
	{
		const struct miel_hvac_capabilities *caps = &sc->sc_caps;
		const struct miel_hvac_data_settings *set =
			&sc->sc_settings.data.settings;
		uint8_t mode = set->mode & MIEL_HVAC_SETTINGS_MODE_MASK;
		float cap_min, cap_max;

		if (mode == MIEL_HVAC_SETTINGS_MODE_HEAT)
		{
			cap_min = (caps->temp_heat_min - 128) / 2.0f;
			cap_max = (caps->temp_heat_max - 128) / 2.0f;
		}
		else if (mode == MIEL_HVAC_SETTINGS_MODE_AUTO)
		{
			cap_min = (caps->temp_auto_min - 128) / 2.0f;
			cap_max = (caps->temp_auto_max - 128) / 2.0f;
		}
		else
		{
			cap_min = (caps->temp_cool_min - 128) / 2.0f;
			cap_max = (caps->temp_cool_max - 128) / 2.0f;
		}

		if (degc < cap_min || degc > cap_max)
		{
			miel_hvac_respond_not_supported();
			return;
		}
	}
	update->flags |= htons(MIEL_HVAC_SETTINGS_F_TEMP);
	if (!sc->sc_temp_type)
	{
		update->temp   = miel_hvac_deg2temp(sc->sc_temp_type, degc);
		update->temp05 = 0;
	}
	else
	{
		update->temp   = 0;
		update->temp05 = miel_hvac_deg2temp(sc->sc_temp_type, degc);
	}

	ResponseCmndNumber(degc);
}

static void
miel_hvac_cmnd_setvane(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_vane_map, nitems(miel_hvac_vane_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}
	update->flags |= htons(MIEL_HVAC_SETTINGS_F_VANE);
	update->vane = e->byte;

	ResponseCmndChar_P(e->name);
}

static void
miel_hvac_cmnd_setprohibit(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_prohibit_map, nitems(miel_hvac_prohibit_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}
	update->flags |= htons(MIEL_HVAC_SETTINGS_F_PROHIBIT);
	update->prohibit = e->byte;

	ResponseCmndChar_P(e->name);
}

static void
miel_hvac_cmnd_setwidevane(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_widevane_map, nitems(miel_hvac_widevane_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	if (e->byte == MIEL_HVAC_SETTINGS_WIDEVANE_ISEE)
	{
		/* i-See isn't a plain vane position: it's a read-back of air
		 * direction control being active. Selecting it here re-engages
		 * air direction at whatever direction was last active, instead
		 * of sending a bare widevane byte the unit won't act on. */
		miel_hvac_cmnd_apply_response(
			miel_hvac_apply_airdirection(sc, sc->sc_last_airdirection), e->name);
		return;
	}

	/* A static widevane read-back cannot tell us whether horizontal-vane
	 * hardware exists: units such as MSZ-GE35VA (no horizontal vane) still
	 * report the dummy value CENTER (0x03).  Track a requested change so the
	 * next genuine 0x62/0x02 read-back can prove support or no support. */
	if (sc->sc_widevane_seen && e->byte != sc->sc_widevane_last)
	{
		sc->sc_widevane_want = e->byte;
		sc->sc_widevane_pending = true;
	}

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
	update->widevane = e->byte;

	ResponseCmndChar_P(e->name);
}

/*
 * The unit does not restore the vane positions when i-See is switched off, the
 * remote control does that. Remember them when i-See is engaged from a plain
 * position and send them back on OFF.
 */
static void
miel_hvac_isee_remember(struct miel_hvac_softc *sc)
{
	const struct miel_hvac_data_settings *set = &sc->sc_settings.data.settings;

	if (sc->sc_settings.type == 0)
		return;
	if (set->widevane == MIEL_HVAC_SETTINGS_WIDEVANE_ISEE
	    || set->widevane == 0x28 || set->widevane == 0xaa)
		return;		/* already engaged, keep what was saved */

	sc->sc_isee_saved_vane = set->vane;
	sc->sc_isee_saved_widevane = set->widevane & MIEL_HVAC_SETTINGS_WIDEVANE_MASK;
	sc->sc_isee_saved = true;
}

static void
miel_hvac_isee_off(struct miel_hvac_softc *sc,
    struct miel_hvac_msg_update_settings *update)
{
	update->flags |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
	if (!sc->sc_isee_saved)
	{
		update->widevane = 0x8c;
		return;
	}

	/* 0x80 | position: i-See off, last horizontal position kept */
	update->widevane = 0x80 | sc->sc_isee_saved_widevane;
	update->flags |= htons(MIEL_HVAC_SETTINGS_F_VANE);
	update->vane = sc->sc_isee_saved_vane;
	sc->sc_isee_saved = false;
}

static void
miel_hvac_cmnd_setairdirection(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_airdirection_map, nitems(miel_hvac_airdirection_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	/* AirDirection control requires a vertical vane and an observed i-See
	 * sensor. It works independently of cap_run_state. */
	if (sc->sc_caps.sc_caps_valid
	    && (!sc->sc_caps.cap_vane_v || !sc->sc_has_isee))
	{
		miel_hvac_respond_not_supported();
		return;
	}

	if (miel_hvac_airdirection_sensor_off(sc, e->byte))
	{
		miel_hvac_respond_sensor_off();
		return;
	}

	/*
	 * Airflow control (i-See direction) is set via 0x41 0x08 byte 6, flag 0x2000.
	 * Values: 0=EVEN, 1=INDIRECT, 2=DIRECT. Requires widevane=0x80 set via 0x01.
	 * OFF has no 0x08 equivalent and is expressed as widevane=0x8c via 0x01.
	 */
	switch (e->byte)
	{
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_INDIRECT:
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_DIRECT:
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_EVEN:
	{
		struct miel_hvac_msg_update_runstate *rs = &sc->sc_runstate_update;

		/* Enable i-See airflow control first: widevane=0x80 via 0x01.
		 * The dispatcher sends the settings (0x01) packet before the
		 * runstate (0x41) packet, so this reaches the unit ahead of the
		 * airdirection value below. */
		miel_hvac_isee_remember(sc);
		update->flags     |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
		update->widevane   = MIEL_HVAC_SETTINGS_WIDEVANE_ISEE;

		/* The unit ignores indirect / direct (and reports even) while the
		 * vertical vane is on a fixed position. The remote control sets
		 * the vertical vane to auto on every i-See selection, so do the same.
		 * OFF puts the remembered positions back. */
		update->flags |= htons(MIEL_HVAC_SETTINGS_F_VANE);
		update->vane   = MIEL_HVAC_SETTINGS_VANE_AUTO;

		rs->eight          = 0x08;
		rs->flags         |= htons(MIEL_HVAC_RUNSTATE_F_AIRDIRECTION);
		rs->airdirection   = e->byte;
		sc->sc_last_airdirection = e->byte;
		break;
	}
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_OFF:
		miel_hvac_isee_off(sc, update);
		break;
	}

	ResponseCmndChar_P(e->name);
}

static void
miel_hvac_cmnd_setpurify(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_runstate *update = &sc->sc_runstate_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_purifier_map, nitems(miel_hvac_purifier_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	update->eight     = 0x08;
	update->flags    |= htons(MIEL_HVAC_RUNSTATE_F_PURIFIER);
	update->purifier  = e->byte;

	ResponseCmndChar_P(e->name);
}

static void
miel_hvac_cmnd_setnightmode(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_runstate *update = &sc->sc_runstate_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_nightmode_map, nitems(miel_hvac_nightmode_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	update->eight      = 0x08;
	update->flags     |= htons(MIEL_HVAC_RUNSTATE_F_NIGHTMODE);
	update->nightmode  = e->byte;

	ResponseCmndChar_P(e->name);
}

static void
miel_hvac_cmnd_seteconocool(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_runstate *update = &sc->sc_runstate_update;
	const struct miel_hvac_map *e;

	if (XdrvMailbox.data_len == 0)
		return;

	e = miel_hvac_map_byname(XdrvMailbox.data,
		miel_hvac_econocool_map, nitems(miel_hvac_econocool_map));
	if (e == NULL)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	update->eight       = 0x08;
	update->flags      |= htons(MIEL_HVAC_RUNSTATE_F_ECONOCOOL);
	update->econocool  = e->byte;

	ResponseCmndChar_P(e->name);
}

static void
miel_hvac_cmnd_remotetemp_auto_clear_time(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;

	if (XdrvMailbox.data_len == 0)
		return;

	unsigned long clear_time = strtoul(XdrvMailbox.data, nullptr, 10);
	if (clear_time < 1000 || clear_time > 600000)
	{
		miel_hvac_respond_unsupported();
		return;
	}
	sc->sc_remotetemp_auto_clear_time = clear_time;

	ResponseCmndNumber(sc->sc_remotetemp_auto_clear_time);
}

static void
miel_hvac_cmnd_remotetemp(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_remotetemp *update = &sc->sc_remotetemp_update;
	uint8_t control;
	int temp_half = 0;

	if (XdrvMailbox.data_len == 0)
		return;

	if (strcasecmp(XdrvMailbox.data, "clear") == 0)
	{
		control                  = MIEL_HVAC_REMOTETEMP_CLR;
		sc->sc_remotetemp_half   = 0;
		sc->sc_remotetemp_active = false;

		ResponseCmndChar_P("clear");
	}
	else
	{
		/* Check for a plain decimal number without pulling in strtod() */
		char *end;
		strtol(XdrvMailbox.data, &end, 10);
		if (*end == '.')
		{
			end++;
			while (isdigit(*end)) { end++; }
		}

		if (*end != '\0')
		{
			ResponseCmndChar_P("invalid");
			return;
		}

		temp_half = (int)(CharToFloat(XdrvMailbox.data) * 2.0f + 0.5f);

		int min_half = MIEL_HVAC_REMOTETEMP_MIN * 2;
		int max_half = MIEL_HVAC_REMOTETEMP_MAX * 2;

		if (temp_half < min_half)
			temp_half = min_half;
		else if (temp_half > max_half)
			temp_half = max_half;

		sc->sc_remotetemp_half          = temp_half;
		control                         = MIEL_HVAC_REMOTETEMP_SET;
		sc->sc_remotetemp_active        = true;
		sc->sc_remotetemp_last_call_time = millis();

		ResponseCmndFloat(sc->sc_remotetemp_half / 2.0, 1);
	}

	memset(update, 0, sizeof(*update));
	update->seven    = 0x7;
	update->control  = control;
	update->temp_old = miel_hvac_remotetemp2old(sc->sc_remotetemp_half);
	update->temp     = miel_hvac_remotetemp2new(sc->sc_remotetemp_half);
}

static void
miel_hvac_cmnd_send_command(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	uint8_t val;

	if (XdrvMailbox.data_len == 0)
		return;

	char *endptr;
	long parsed = strtol(XdrvMailbox.data, &endptr, 0);

	if (endptr == XdrvMailbox.data || parsed < 0 || parsed > 255)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	val = (uint8_t)parsed;

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
	update->widevane = val;

	ResponseCmndChar_P(XdrvMailbox.data);
}

#ifdef MIEL_HVAC_DEBUG
static void
miel_hvac_cmnd_request(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	uint8_t type = MIEL_HVAC_REQUEST_ROOMTEMP;

	if (XdrvMailbox.data_len > 0)
		type = strtoul(XdrvMailbox.data, nullptr, 0);

	miel_hvac_request(sc, type);

	ResponseCmndDone();
}

/*
 * HVACProbeRunState <flags_hex> <byte_offset> <value_hex>
 *
 * Debug-only raw probe of the 0x08 Set Run State surface, for testing
 * undocumented flag/byte combinations (e.g. reports of a flag 0x1000,
 * byte 12 buzzer test on other units). byte_offset is the 0-based
 * position within the 16-byte 0x08 payload (3-15, bytes 0-2 are the
 * command type and flags themselves and are not writable this way).
 * No validation of whether the combination is safe or meaningful —
 * this exists purely to let a human correlate a raw packet with a
 * physically observed effect (LED, sound, fan) on real hardware.
 */
static void
miel_hvac_cmnd_proberunstate(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;
	struct miel_hvac_msg_update_runstate *update = &sc->sc_runstate_update;
	unsigned int flags, offset, value;

	if (sscanf(XdrvMailbox.data, "%x %u %x", &flags, &offset, &value) != 3
	    || flags > 0xffff || offset < 3 || offset > 15 || value > 0xff)
	{
		miel_hvac_respond_unsupported();
		return;
	}

	update->eight = 0x08;
	update->flags |= htons((uint16_t)flags);
	((uint8_t *)update)[offset] = (uint8_t)value;

	ResponseCmndChar_P(XdrvMailbox.data);
}
#endif

/* serial data handlers */

static void
miel_hvac_identify(struct miel_hvac_softc *sc)
{
	uint8_t cmd = MIEL_HVAC_IDENTIFY_C9;
	miel_hvac_send(sc, MIEL_HVAC_H_TYPE_IDENTIFY_REQ, &cmd, sizeof(cmd));
}

/*
 * Parse 0x7B 0xC9 Base Capabilities response and populate sc_caps.
 * Wire layout (16-byte data payload):
 *   [0]    = 0xC9 (command type)
 *   [1-6]  = "arbitrary data"
 *   [7]    = flags_a (vane types, heat, fan bits)
 *   [8]    = flags_b (dry, fan mode, ext temp, installer)
 *   [9]    = flags_c (outside temp, run state features)
 *   [10-15]= temperature ranges (only when flags_b & 0x04)
 */
static void
miel_hvac_input_identify(struct miel_hvac_softc *sc,
	const void *buf, size_t len)
{
	const uint8_t *d = (const uint8_t *)buf;
	struct miel_hvac_capabilities *caps = &sc->sc_caps;
	char hex[(16 + 1) * 2];

	miel_hvac_log_bytes(sc, "identify", buf, len);

	if (len < 10)
	{
		AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
			": short identify response (%zu), ignoring"), len);
		return;
	}

	if (d[0] != MIEL_HVAC_IDENTIFY_C9)
	{
		AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
			": unknown identify command 0x%02x, ignoring"), d[0]);
		return;
	}

	/* store raw bytes */
	memcpy(caps->sc_caps_raw, d, len < 16 ? len : 16);

	/* flags_a = byte 7 */
	uint8_t fa = d[7];
	caps->cap_mode_heat      = !(fa & 0x02);  /* inverted */
	caps->cap_vane_v    = (fa & 0x20) != 0;
	caps->cap_vane_swing= (fa & 0x40) != 0;

	/* flags_b = byte 8 */
	uint8_t fb = d[8];
	caps->cap_mode_dry       = !(fb & 0x01);  /* inverted */
	caps->cap_mode_fan  = !(fb & 0x02);  /* inverted */
	caps->cap_ext_temp  = (fb & 0x04) != 0;
	caps->cap_fan_auto  = !(fb & 0x10);  /* inverted */
	caps->cap_installer = (fb & 0x20) != 0;

	/* flags_c = byte 9 */
	uint8_t fc = d[9];
	caps->cap_outdoor_temp = (fc & 0x20) != 0;
	/* bit 0x10 of byte 9 indicates 0x08 Set Run State support. */
	caps->cap_run_state = (fc & 0x10) != 0;

	/* temperature ranges — only present when cap_ext_temp */
	caps->cap_temp_ranges = (len >= 16 && caps->cap_ext_temp);
	if (caps->cap_temp_ranges)
	{
		caps->temp_cool_min = d[10];
		caps->temp_cool_max = d[11];
		caps->temp_heat_min = d[12];
		caps->temp_heat_max = d[13];
		caps->temp_auto_min = d[14];
		caps->temp_auto_max = d[15];
	}

	caps->sc_caps_valid = true;

	AddLog(LOG_LEVEL_INFO, PSTR(MIEL_HVAC_LOGNAME
		": capabilities: mode_heat=%d mode_dry=%d mode_fan=%d vane_v=%d swing=%d "
		"ext_temp=%d fan_auto=%d outdoor_temp=%d run_state=%d"),
		caps->cap_mode_heat, caps->cap_mode_dry, caps->cap_mode_fan,
		caps->cap_vane_v, caps->cap_vane_swing, caps->cap_ext_temp,
		caps->cap_fan_auto, caps->cap_outdoor_temp, caps->cap_run_state);

	/* raw packet bytes */
	AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME ": capabilities hex %s"),
		ToHex_P(caps->sc_caps_raw, 16, hex, sizeof(hex)));

	/* MQTT may have connected before the C9 response arrived.  Republish
	 * the custom climate discovery now so fan modes reflect the actual
	 * unit capabilities instead of the conservative startup fallback. */
	miel_hvac_hass_discovery(sc);
}

static void
miel_hvac_log_bytes(struct miel_hvac_softc *sc, const char *name,
	const void *buf, size_t len)
{
	char hex[(MIEL_HVAC_DATABUFLEN + 1) * 2];
	const unsigned char *b = (const unsigned char *)buf;
	AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME ": response %s %s"),
		name, ToHex_P(b, len, hex, sizeof(hex)));
}

static void
miel_hvac_input_connected(struct miel_hvac_softc *sc,
	const void *buf, size_t len)
{
	AddLog(LOG_LEVEL_INFO, PSTR(MIEL_HVAC_LOGNAME
		": connected to Mitsubishi Electric HVAC"));
	sc->sc_connected = true;
}

/*
 * Home Assistant "hvac_action" (heating/cooling/drying/fan/idle/defrosting/
 * preheating/off).  HAMode alone can't distinguish Auto's actual heat/cool
 * stage, or a defrost/preheat/standby cycle, so this also consults the
 * 0x62 0x09 Stage packet when available.  Used both for the "HAAction"
 * SENSOR field and, indirectly, by the climate discovery config.
 */
static const char *
miel_hvac_ha_action(struct miel_hvac_softc *sc)
{
	const struct miel_hvac_data_settings *set;

	if (sc->sc_settings.type == 0)
		return NULL;

	set = &sc->sc_settings.data.settings;
	if (!set->power)
		return "off";

	/* Standby/defrost/preheat can happen in any active mode (heat, cool,
	 * dry, auto), and HA has dedicated actions for all three, so report
	 * those ahead of the mode-based mapping below. */
	if (sc->sc_stage.type != 0)
	{
		switch (sc->sc_stage.data.stage.operation)
		{
		case MIEL_HVAC_STAGE_OPERATION_STANDBY:
			return "idle";
		case MIEL_HVAC_STAGE_OPERATION_DEFROST:
			return "defrosting";
		case MIEL_HVAC_STAGE_OPERATION_PREHEAT:
			return "preheating";
		}
	}

	switch (set->mode & MIEL_HVAC_SETTINGS_MODE_MASK)
	{
	case MIEL_HVAC_SETTINGS_MODE_HEAT:
	case MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE:
		return "heating";
	case MIEL_HVAC_SETTINGS_MODE_COOL:
	case MIEL_HVAC_SETTINGS_MODE_COOL_ISEE:
		return "cooling";
	case MIEL_HVAC_SETTINGS_MODE_DRY:
	case MIEL_HVAC_SETTINGS_MODE_DRY_ISEE:
		return "drying";
	case MIEL_HVAC_SETTINGS_MODE_FAN:
		return "fan";
	case MIEL_HVAC_SETTINGS_MODE_AUTO:
		if (sc->sc_stage.type != 0)
		{
			switch (sc->sc_stage.data.stage.mode)
			{
			case MIEL_HVAC_STAGE_MODE_AUTO_HEAT:
				return "heating";
			case MIEL_HVAC_STAGE_MODE_AUTO_COOL:
				return "cooling";
			}
		}
		return "fan";
	}
	return NULL;
}

/*
 * Appends all current settings fields to the active response buffer.
 * Used by both miel_hvac_publish_settings() (HVACSettings topic) and
 * miel_hvac_sensor() (SENSOR topic).
 */
static void
miel_hvac_append_settings_json(struct miel_hvac_softc *sc)
{
	const struct miel_hvac_data_settings *set = &sc->sc_settings.data.settings;
	char hex[(sizeof(sc->sc_settings) + 1) * 2];
	char temp[33];
	const char *name;
	const char *ha_name = "off";
	/* i-See direction control is active for widevane 0x80, 0x28, 0xaa.
	 * Other values with the 0x80 bit encode the last vane position; direction is OFF. */
	bool widevane_isee = (set->widevane == 0x80
	                   || set->widevane == 0x28
	                   || set->widevane == 0xaa);

	/* Power */
	name = miel_hvac_map_byval(set->power,
		miel_hvac_power_map, nitems(miel_hvac_power_map));
	if (name != NULL)
		ResponseAppend_P(PSTR("\"PowerState\":\"%s\""), name);

	/* Mode */
	name = miel_hvac_map_byval(set->mode & MIEL_HVAC_SETTINGS_MODE_MASK,
		miel_hvac_mode_map, nitems(miel_hvac_mode_map));
	if (name != NULL)
	{
		ResponseAppend_P(PSTR(",\"" D_JSON_IRHVAC_MODE "\":\"%s\""), name);
		if (set->power)
		{
			switch (set->mode & MIEL_HVAC_SETTINGS_MODE_MASK)
			{
			case MIEL_HVAC_SETTINGS_MODE_HEAT:
			case MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE:
				ha_name = "heat"; break;
			case MIEL_HVAC_SETTINGS_MODE_COOL:
			case MIEL_HVAC_SETTINGS_MODE_COOL_ISEE:
				ha_name = "cool"; break;
			case MIEL_HVAC_SETTINGS_MODE_DRY:
			case MIEL_HVAC_SETTINGS_MODE_DRY_ISEE:
				ha_name = "dry"; break;
			case MIEL_HVAC_SETTINGS_MODE_FAN:
				ha_name = "fan_only"; break;
			case MIEL_HVAC_SETTINGS_MODE_AUTO:
				ha_name = "auto"; break;
			}
		}
		ResponseAppend_P(PSTR(",\"HA" D_JSON_IRHVAC_MODE "\":\"%s\""), ha_name);
	}

	/* Temperature */
	if (set->temp05 == 0)
		dtostrfd(ConvertTemp(miel_hvac_temp2deg(sc->sc_temp_type, set->temp)),
			Settings->flag2.temperature_resolution, temp);
	else
		dtostrfd(ConvertTemp(miel_hvac_temp2deg(sc->sc_temp_type, set->temp05)),
			Settings->flag2.temperature_resolution, temp);
	ResponseAppend_P(PSTR(",\"SetTemperature\":%s"), temp);

	/* Fan */
	name = miel_hvac_map_byval(set->fan,
		miel_hvac_fan_map, nitems(miel_hvac_fan_map));
	if (name != NULL)
		ResponseAppend_P(PSTR(",\"" D_JSON_IRHVAC_FANSPEED "\":\"%s\""), name);

	/* Swing vertical */
	name = miel_hvac_map_byval(set->vane,
		miel_hvac_vane_map, nitems(miel_hvac_vane_map));
	if (name != NULL)
		ResponseAppend_P(PSTR(",\"" D_JSON_IRHVAC_SWINGV "\":\"%s\""), name);

	/* Swing horizontal / widevane — only report it after a real horizontal
	 * vane state has been observed. Units without horizontal vanes commonly
	 * leave the widevane byte at 0x00, which is not a valid mapped position. */
	if (sc->sc_has_widevane)
	{
		name = widevane_isee
			? "isee"
			: miel_hvac_map_byval(set->widevane & MIEL_HVAC_SETTINGS_WIDEVANE_MASK,
				miel_hvac_widevane_map, nitems(miel_hvac_widevane_map));
		if (name != NULL)
			ResponseAppend_P(PSTR(",\"" D_JSON_IRHVAC_SWINGH "\":\"%s\""), name);
	}

	/* Air direction — only reported once the unit is confirmed to have both
	 * a vertical vane and an observed i-See sensor, matching the HA
	 * discovery preset_modes gate (isee_capable) and the web panel's Air
	 * Direction control, so all three stay in sync on the same criterion. */
	if (sc->sc_caps.sc_caps_valid
	    && sc->sc_caps.cap_vane_v && sc->sc_has_isee && sc->sc_isee_control)
	{
		name = widevane_isee
			? miel_hvac_map_byval(set->airdirection,
				miel_hvac_airdirection_map, nitems(miel_hvac_airdirection_map))
			: "off";
		if (name != NULL)
			ResponseAppend_P(PSTR(",\"AirDirection\":\"%s\""), name);
	}

	/* Prohibit */
	name = miel_hvac_map_byval(set->prohibit,
		miel_hvac_prohibit_map, nitems(miel_hvac_prohibit_map));
	if (name != NULL)
		ResponseAppend_P(PSTR(",\"Prohibit\":\"%s\""), name);

	/* Purifier, NightMode, EconoCool — state from 0x62 0x42 Options.
	 * cap_run_state (0xC9 byte 9 bit 0x10) is not a reliable indicator
	 * (undocumented per mUART, observed both true and false). Not all
	 * units that answer 0x42 support all three, so each is gated on its
	 * own round-trip-confirmed flag (sc_purifier_confirmed et al, set
	 * only once a Set Run State request's value is read back exactly).
	 * Only published once confirmed — *Supported in the capabilities
	 * block already reports "not_supported" otherwise, no need to repeat
	 * that here too. */
	{
		const struct miel_hvac_data_options *opt =
			&sc->sc_options.data.options;

		if (sc->sc_purifier_confirmed)
		{
			name = miel_hvac_map_byval(opt->purifier,
				miel_hvac_purifier_map, nitems(miel_hvac_purifier_map));
			if (name != NULL)
				ResponseAppend_P(PSTR(",\"Purifier\":\"%s\""), name);
		}

		if (sc->sc_nightmode_confirmed)
		{
			name = miel_hvac_map_byval(opt->nightmode,
				miel_hvac_nightmode_map, nitems(miel_hvac_nightmode_map));
			if (name != NULL)
				ResponseAppend_P(PSTR(",\"NightMode\":\"%s\""), name);
		}

		if (sc->sc_econocool_confirmed)
		{
			name = miel_hvac_map_byval(opt->econocool,
				miel_hvac_econocool_map, nitems(miel_hvac_econocool_map));
			if (name != NULL)
				ResponseAppend_P(PSTR(",\"EconoCool\":\"%s\""), name);
		}
	}

	/* raw packet bytes */
	ResponseAppend_P(PSTR(",\"SettingsHex\":\"%s\""),
		ToHex_P((uint8_t *)&sc->sc_settings,
			sizeof(sc->sc_settings), hex, sizeof(hex)));
}

static void
miel_hvac_publish_settings(struct miel_hvac_softc *sc)
{
	Response_P(PSTR("{"));
	miel_hvac_append_settings_json(sc);
	ResponseAppend_P(PSTR("}"));
	MqttPublishPrefixTopicRulesProcess_P(TELE, PSTR("HVACSettings"));
}

static void
miel_hvac_input_settings(struct miel_hvac_softc *sc,
	const struct miel_hvac_data *d)
{
	const struct miel_hvac_data_settings *set = &d->data.settings;
	uint32_t state = set->power ? 1 : 0;
	bool publish;
	bool had_isee = sc->sc_has_isee;
	bool had_isee_control = sc->sc_isee_control;
	bool had_widevane = sc->sc_has_widevane;

	if (miel_hvac_update_settings_pending(sc))
	{
		/*
		 * Do not publish settings that might be mid-change.
		 * Force re-publication on the next settled read.
		 */
		sc->sc_settings_set = false;
		return;
	}

	if (bitRead(TasmotaGlobal.power, sc->sc_device) != !!state)
		ExecuteCommandPower(sc->sc_device, state, SRC_SWITCH);

	/* Taken from the unit's report, not from sc_settings which also holds
	 * commanded values. */
	sc->sc_isee_control = (set->mode == MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE
	                    || set->mode == MIEL_HVAC_SETTINGS_MODE_DRY_ISEE
	                    || set->mode == MIEL_HVAC_SETTINGS_MODE_COOL_ISEE);

	/* There is no reliable C9 capability bit for horizontal-vane hardware,
	 * and a static read-back is not enough to decide it: the MSZ-GE35VA has
	 * no horizontal vane but genuinely reports CENTER (0x03).  Therefore
	 * VaneHSupported starts ON and is turned OFF only by positive evidence:
	 * we requested a DIFFERENT valid position and the next genuine settings
	 * report returned exactly the previous position instead of the request.
	 *
	 * A successful requested change, a genuine change from another source,
	 * or an i-See state is positive support evidence and can turn it back ON. */
	uint8_t widevane_raw = set->widevane;
	uint8_t widevane_pos = widevane_raw & MIEL_HVAC_SETTINGS_WIDEVANE_MASK;
	bool widevane_mapped = (widevane_pos != 0
	    && miel_hvac_map_byval(widevane_pos, miel_hvac_widevane_map,
	        nitems(miel_hvac_widevane_map)) != NULL);

	if (!sc->sc_widevane_seen)
	{
		sc->sc_widevane_seen = true;
		sc->sc_widevane_last = widevane_raw;

		/* One-shot startup probe: nudge the horizontal vane to a different
		 * position and immediately revert it once the round trip resolves,
		 * so VaneHSupported is established automatically on every boot
		 * instead of only after a user happens to send HVACSetSwingH.
		 * Skipped when i-See is already active below -- that alone already
		 * proves horizontal-vane hardware exists. */
		if (!sc->sc_widevane_probed
		    && !((widevane_raw & 0x80) || widevane_raw == 0x28 || widevane_raw == 0xaa))
		{
			struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
			uint8_t probe = (widevane_pos == MIEL_HVAC_SETTINGS_WIDEVANE_LL)
				? MIEL_HVAC_SETTINGS_WIDEVANE_RR : MIEL_HVAC_SETTINGS_WIDEVANE_LL;

			sc->sc_widevane_probed = true;
			sc->sc_widevane_probing = true;
			sc->sc_widevane_probe_revert = widevane_raw;

			update->flags |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
			update->widevane = probe;
			sc->sc_widevane_want = probe;
			sc->sc_widevane_pending = true;
		}
	}
	else
	{
		if (sc->sc_widevane_pending)
		{
			if (widevane_raw == sc->sc_widevane_want)
			{
				/* Requested position survived genuine CN105 read-back. */
				sc->sc_has_widevane = true;
			}
			else if (widevane_raw == sc->sc_widevane_last)
			{
				/* Strong no-support evidence: a different widevane position was
				 * sent, but the indoor unit ignored it and returned the exact
				 * pre-command position (GE35VA: typically CENTER/0x03). */
				sc->sc_has_widevane = false;
			}
			/* A third value is ambiguous: do not change capability state. */
			sc->sc_widevane_pending = false;

			/* Startup probe resolved (either way) -- restore the position
			 * the unit was actually in before we nudged it. */
			if (sc->sc_widevane_probing)
			{
				sc->sc_widevane_probing = false;
				if (widevane_raw != sc->sc_widevane_probe_revert)
				{
					struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

					update->flags |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
					update->widevane = sc->sc_widevane_probe_revert;
					sc->sc_widevane_want = sc->sc_widevane_probe_revert;
					sc->sc_widevane_pending = true;
				}
			}
		}
		else if (widevane_raw != sc->sc_widevane_last && widevane_mapped)
		{
			/* A genuine mapped change not caused by our optimistic local apply
			 * proves horizontal-vane state is actually changing. */
			sc->sc_has_widevane = true;
		}

		sc->sc_widevane_last = widevane_raw;
	}

	/* i-See itself positively proves horizontal/wide-vane control exists. */
	if ((set->widevane & 0x80) || set->widevane == 0x28 || set->widevane == 0xaa)
	{
		sc->sc_has_isee = true;
		sc->sc_has_widevane = true;
	}

	/* Republish discovery whenever VaneHSupported changes in either direction,
	 * when i-See is first learned, or when the i-See control is switched, so HA
	 * adds/removes horizontal swing and air direction without requiring an
	 * MQTT reconnect or restart. */
	if ((had_widevane != sc->sc_has_widevane)
	    || (!had_isee && sc->sc_has_isee)
	    || (had_isee_control != sc->sc_isee_control))
		miel_hvac_hass_discovery(sc);

	publish = (sc->sc_settings_set == 0)
	       || (memcmp(d, &sc->sc_settings, sizeof(sc->sc_settings)) != 0);
	sc->sc_settings_set = true;
	sc->sc_settings = *d;

	if (publish)
	{
		miel_hvac_publish_settings(sc);
		MqttPublishSensor();
		TasRediscover();
	}
}

static void
miel_hvac_data_response(struct miel_hvac_softc *sc,
	const struct miel_hvac_data *d)
{
	char hex[(sizeof(*d) + 1) * 2];
	Response_P(PSTR("{\"Bytes\":\"%s\"}"),
		ToHex_P((uint8_t *)d, sizeof(*d), hex, sizeof(hex)));
	MqttPublishPrefixTopicRulesProcess_P(TELE, PSTR("HVACData"));
}

static void
miel_hvac_input_sensor(struct miel_hvac_softc *sc,
	struct miel_hvac_data *dst, const struct miel_hvac_data *src)
{
	bool publish = (memcmp(dst, src, sizeof(*dst)) != 0);
	*dst = *src;

	if (publish)
		MqttPublishSensor();
}

static void
miel_hvac_input_data(struct miel_hvac_softc *sc,
	const void *buf, size_t len)
{
	const struct miel_hvac_data *d;

	miel_hvac_log_bytes(sc, "data", buf, len);
	if (len < sizeof(*d))
	{
		AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME
			": short data response (%zu < %zu)"), len, sizeof(*d));
		return;
	}
	d = (const struct miel_hvac_data *)buf;

	switch (d->type)
	{
	case MIEL_HVAC_DATA_T_SETTINGS:
		if (d->data.settings.temp05 != 0)
			sc->sc_temp_type = true;
		miel_hvac_input_settings(sc, d);
		break;
	case MIEL_HVAC_DATA_T_ROOMTEMP:
		if (d->data.roomtemp.temp05 != 0)
			sc->sc_temp_type = true;
		miel_hvac_input_sensor(sc, &sc->sc_roomtemp, d);
		break;
	case MIEL_HVAC_DATA_T_ERROR:
		miel_hvac_input_sensor(sc, &sc->sc_error, d);
		break;
	case MIEL_HVAC_DATA_T_TIMERS:
		miel_hvac_input_sensor(sc, &sc->sc_timers, d);
		break;
	case MIEL_HVAC_DATA_T_STATUS:
		miel_hvac_input_sensor(sc, &sc->sc_status, d);
		/* Mark energy metering as supported once we see any non-zero
		 * power or energy value. Units that never report these will
		 * keep the flag false and the ENERGY sub-object stays hidden. */
		{
			const struct miel_hvac_data_status *st = &d->data.status;
			uint16_t p = ((uint16_t)st->operationpower << 8)
			           | (uint16_t)st->operationpower1;
			uint16_t e = ((uint16_t)st->operationenergy << 8)
			           | (uint16_t)st->operationenergy1;
			if (p != 0 || e != 0)
				sc->sc_has_energy = true;
		}
		break;
	case MIEL_HVAC_DATA_T_STAGE:
		miel_hvac_input_sensor(sc, &sc->sc_stage, d);
		break;
	case MIEL_HVAC_DATA_T_OPTIONS:
	{
		bool changed = (memcmp(&sc->sc_options, d, sizeof(sc->sc_options)) != 0);
		const struct miel_hvac_data_options *opt = &d->data.options;

		sc->sc_options = *d;
		sc->sc_options_confirmed = true;

		if (sc->sc_purifier_pending)
		{
			if (opt->purifier == sc->sc_purifier_want)
				sc->sc_purifier_confirmed = true;
			sc->sc_purifier_pending = false;
		}
		if (sc->sc_nightmode_pending)
		{
			if (opt->nightmode == sc->sc_nightmode_want)
				sc->sc_nightmode_confirmed = true;
			sc->sc_nightmode_pending = false;
		}
		if (sc->sc_econocool_pending)
		{
			if (opt->econocool == sc->sc_econocool_want)
				sc->sc_econocool_confirmed = true;
			sc->sc_econocool_pending = false;
		}

		if (changed)
		{
			MqttPublishSensor();
			miel_hvac_publish_settings(sc);
			TasRediscover();
		}
		break;
	}
	default:
		miel_hvac_data_response(sc, d);
		break;
	}
}

static void
miel_hvac_input_updated(struct miel_hvac_softc *sc,
	const void *buf, size_t len)
{
	miel_hvac_log_bytes(sc, "updated", buf, len);
}

/*
 * Typed setters shared by the console commands and (when enabled) the Modbus
 * RTU slave.  Each queues the matching wire update in the same
 * sc_settings_update / sc_runstate_update / sc_remotetemp_update structures the
 * console handlers use and returns the outcome so each front end can render its
 * own response.  The capability gating mirrors the checks in the miel_hvac_cmnd_*
 * handlers below; keep the two in sync.
 */

static uint8_t
miel_hvac_apply_power(struct miel_hvac_softc *sc, bool on)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_POWER);
	update->power = on ? MIEL_HVAC_SETTINGS_POWER_ON : MIEL_HVAC_SETTINGS_POWER_OFF;

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_mode(struct miel_hvac_softc *sc, uint8_t mode_raw)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
	uint8_t mode = mode_raw & MIEL_HVAC_SETTINGS_MODE_MASK;

	if (miel_hvac_map_byval(mode_raw,
	    miel_hvac_mode_map, nitems(miel_hvac_mode_map)) == NULL)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	/* heat_isee/dry_isee/cool_isee are reported by the unit only (i-See
	 * sensor active) and cannot be commanded on any interface. */
	if (mode_raw >= MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	if (sc->sc_caps.sc_caps_valid)
	{
		if (mode == MIEL_HVAC_SETTINGS_MODE_HEAT && !sc->sc_caps.cap_mode_heat)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
		if (mode == MIEL_HVAC_SETTINGS_MODE_DRY && !sc->sc_caps.cap_mode_dry)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
		if (mode == MIEL_HVAC_SETTINGS_MODE_FAN && !sc->sc_caps.cap_mode_fan)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
	}

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_MODE);
	update->mode = mode_raw;

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_hamode(struct miel_hvac_softc *sc, uint8_t mode_raw)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	if (mode_raw == 0)
	{
		update->flags |= htons(MIEL_HVAC_SETTINGS_F_POWER);
		update->power = MIEL_HVAC_SETTINGS_POWER_OFF;
		return (MIEL_HVAC_APPLY_OK);
	}

	if (miel_hvac_map_byval(mode_raw,
	    miel_hvac_mode_map, nitems(miel_hvac_mode_map)) == NULL)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	/* *_isee mode variants are report-only, see miel_hvac_apply_mode(). */
	if (mode_raw >= MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	if (sc->sc_caps.sc_caps_valid)
	{
		uint8_t mode = mode_raw & MIEL_HVAC_SETTINGS_MODE_MASK;
		if (mode == MIEL_HVAC_SETTINGS_MODE_HEAT && !sc->sc_caps.cap_mode_heat)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
		if (mode == MIEL_HVAC_SETTINGS_MODE_DRY && !sc->sc_caps.cap_mode_dry)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
		if (mode == MIEL_HVAC_SETTINGS_MODE_FAN && !sc->sc_caps.cap_mode_fan)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
	}

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_POWER)
	              |  htons(MIEL_HVAC_SETTINGS_F_MODE);
	update->power = MIEL_HVAC_SETTINGS_POWER_ON;
	update->mode = mode_raw;

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_temp(struct miel_hvac_softc *sc, float degc)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	if (degc < MIEL_HVAC_SETTINGS_TEMP_MIN || degc > MIEL_HVAC_SETTINGS_TEMP_MAX)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	if (sc->sc_caps.sc_caps_valid && sc->sc_caps.cap_temp_ranges)
	{
		const struct miel_hvac_capabilities *caps = &sc->sc_caps;
		const struct miel_hvac_data_settings *set =
			&sc->sc_settings.data.settings;
		uint8_t mode = set->mode & MIEL_HVAC_SETTINGS_MODE_MASK;
		float cap_min, cap_max;

		if (mode == MIEL_HVAC_SETTINGS_MODE_HEAT)
		{
			cap_min = (caps->temp_heat_min - 128) / 2.0f;
			cap_max = (caps->temp_heat_max - 128) / 2.0f;
		}
		else if (mode == MIEL_HVAC_SETTINGS_MODE_AUTO)
		{
			cap_min = (caps->temp_auto_min - 128) / 2.0f;
			cap_max = (caps->temp_auto_max - 128) / 2.0f;
		}
		else
		{
			cap_min = (caps->temp_cool_min - 128) / 2.0f;
			cap_max = (caps->temp_cool_max - 128) / 2.0f;
		}

		if (degc < cap_min || degc > cap_max)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
	}

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_TEMP);
	if (!sc->sc_temp_type)
	{
		update->temp   = miel_hvac_deg2temp(sc->sc_temp_type, degc);
		update->temp05 = 0;
	}
	else
	{
		update->temp   = 0;
		update->temp05 = miel_hvac_deg2temp(sc->sc_temp_type, degc);
	}

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_fan(struct miel_hvac_softc *sc, uint8_t fan_raw)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	if (miel_hvac_map_byval(fan_raw,
	    miel_hvac_fan_map, nitems(miel_hvac_fan_map)) == NULL)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	if (sc->sc_caps.sc_caps_valid)
	{
		uint8_t fan_count = miel_hvac_get_fan_count(sc);
		if (fan_raw == MIEL_HVAC_SETTINGS_FAN_AUTO && !sc->sc_caps.cap_fan_auto)
			return (MIEL_HVAC_APPLY_UNSUPPORTED);
		if (fan_count > 0)
		{
			if (fan_raw == MIEL_HVAC_SETTINGS_FAN_QUIET && fan_count < 5)
				return (MIEL_HVAC_APPLY_UNSUPPORTED);
			if (fan_raw == MIEL_HVAC_SETTINGS_FAN_4 && fan_count < 4)
				return (MIEL_HVAC_APPLY_UNSUPPORTED);
		}
	}

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_FAN);
	update->fan = fan_raw;

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_vane(struct miel_hvac_softc *sc, uint8_t vane_raw)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	if (miel_hvac_map_byval(vane_raw,
	    miel_hvac_vane_map, nitems(miel_hvac_vane_map)) == NULL)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_VANE);
	update->vane = vane_raw;

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_prohibit(struct miel_hvac_softc *sc, uint8_t proh_raw)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	if (miel_hvac_map_byval(proh_raw,
	    miel_hvac_prohibit_map, nitems(miel_hvac_prohibit_map)) == NULL)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_PROHIBIT);
	update->prohibit = proh_raw;

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_widevane(struct miel_hvac_softc *sc, uint8_t wv_raw)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	if (miel_hvac_map_byval(wv_raw,
	    miel_hvac_widevane_map, nitems(miel_hvac_widevane_map)) == NULL)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	if (sc->sc_widevane_seen && wv_raw != sc->sc_widevane_last)
	{
		sc->sc_widevane_want = wv_raw;
		sc->sc_widevane_pending = true;
	}

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
	update->widevane = wv_raw;

	return (MIEL_HVAC_APPLY_OK);
}

/* HVACSendCommand: raw widevane byte pass-through, no validation. */
static uint8_t
miel_hvac_apply_command_raw(struct miel_hvac_softc *sc, uint8_t byte)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	update->flags |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
	update->widevane = byte;

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_airdirection(struct miel_hvac_softc *sc, uint8_t dir)
{
	struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;

	if (miel_hvac_map_byval(dir,
	    miel_hvac_airdirection_map, nitems(miel_hvac_airdirection_map)) == NULL)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	if (sc->sc_caps.sc_caps_valid
	    && (!sc->sc_caps.cap_vane_v || !sc->sc_has_isee))
		return (MIEL_HVAC_APPLY_UNSUPPORTED);

	if (miel_hvac_airdirection_sensor_off(sc, dir))
		return (MIEL_HVAC_APPLY_SENSOR_OFF);

	switch (dir)
	{
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_INDIRECT:
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_DIRECT:
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_EVEN:
	{
		struct miel_hvac_msg_update_runstate *rs = &sc->sc_runstate_update;

		miel_hvac_isee_remember(sc);
		update->flags   |= htons(MIEL_HVAC_SETTINGS_F_WIDEVANE);
		update->widevane = MIEL_HVAC_SETTINGS_WIDEVANE_ISEE;

		/* The unit ignores indirect / direct (and reports even) while the
		 * vertical vane is on a fixed position. The remote control sets
		 * the vertical vane to auto on every i-See selection, so do the same.
		 * OFF puts the remembered positions back. */
		update->flags |= htons(MIEL_HVAC_SETTINGS_F_VANE);
		update->vane   = MIEL_HVAC_SETTINGS_VANE_AUTO;

		rs->eight        = 0x08;
		rs->flags       |= htons(MIEL_HVAC_RUNSTATE_F_AIRDIRECTION);
		rs->airdirection = dir;
		sc->sc_last_airdirection = dir;
		break;
	}
	case MIEL_HVAC_SETTINGS_AIRDIRECTION_OFF:
		miel_hvac_isee_off(sc, update);
		break;
	}

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_runstate(struct miel_hvac_softc *sc, uint16_t flag,
	uint8_t *field, bool on)
{
	struct miel_hvac_msg_update_runstate *update = &sc->sc_runstate_update;

	update->eight = 0x08;
	update->flags |= htons(flag);
	*field = on ? 0x01 : 0x00;

	return (MIEL_HVAC_APPLY_OK);
}

static inline uint8_t
miel_hvac_apply_purifier(struct miel_hvac_softc *sc, bool on)
{
	return (miel_hvac_apply_runstate(sc, MIEL_HVAC_RUNSTATE_F_PURIFIER,
	    &sc->sc_runstate_update.purifier, on));
}

static inline uint8_t
miel_hvac_apply_nightmode(struct miel_hvac_softc *sc, bool on)
{
	return (miel_hvac_apply_runstate(sc, MIEL_HVAC_RUNSTATE_F_NIGHTMODE,
	    &sc->sc_runstate_update.nightmode, on));
}

static inline uint8_t
miel_hvac_apply_econocool(struct miel_hvac_softc *sc, bool on)
{
	return (miel_hvac_apply_runstate(sc, MIEL_HVAC_RUNSTATE_F_ECONOCOOL,
	    &sc->sc_runstate_update.econocool, on));
}

/* temp_half is the remote temperature in 0.5 degC units. */
static uint8_t
miel_hvac_apply_remotetemp(struct miel_hvac_softc *sc, int temp_half, bool clear)
{
	struct miel_hvac_msg_update_remotetemp *update = &sc->sc_remotetemp_update;
	uint8_t control;

	if (clear)
	{
		control = MIEL_HVAC_REMOTETEMP_CLR;
		sc->sc_remotetemp_half   = 0;
		sc->sc_remotetemp_active = false;
	}
	else
	{
		int min_half = MIEL_HVAC_REMOTETEMP_MIN * 2;
		int max_half = MIEL_HVAC_REMOTETEMP_MAX * 2;

		if (temp_half < min_half)
			temp_half = min_half;
		else if (temp_half > max_half)
			temp_half = max_half;

		sc->sc_remotetemp_half           = temp_half;
		control                          = MIEL_HVAC_REMOTETEMP_SET;
		sc->sc_remotetemp_active         = true;
		sc->sc_remotetemp_last_call_time = millis();
	}

	memset(update, 0, sizeof(*update));
	update->seven    = 0x7;
	update->control  = control;
	update->temp_old = miel_hvac_remotetemp2old(sc->sc_remotetemp_half);
	update->temp     = miel_hvac_remotetemp2new(sc->sc_remotetemp_half);

	return (MIEL_HVAC_APPLY_OK);
}

static uint8_t
miel_hvac_apply_remotetemp_clear_time(struct miel_hvac_softc *sc,
	unsigned long clear_time)
{
	if (clear_time < 1000 || clear_time > 600000)
		return (MIEL_HVAC_APPLY_BAD_VALUE);

	sc->sc_remotetemp_auto_clear_time = clear_time;

	return (MIEL_HVAC_APPLY_OK);
}

#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
/*********************************************************************************************\
 * Modbus RTU slave
 *
 * A second RS485 serial port that lets a PLC read every driver state and drive every
 * driver function.  Function codes 0x01-0x06, 0x0F and 0x10 are supported.
 *
 * Input registers (FC04) and holding-register reads (FC03) expose live state; holding
 * register / coil writes (FC06/0x10/0x05/0x0F) are translated into the miel_hvac_apply_*
 * setters above.  See the register map in the documentation.
\*********************************************************************************************/

static uint16_t
miel_hvac_mb_crc(const uint8_t *buf, size_t len)
{
	uint16_t crc = 0xffff;
	size_t i;
	uint8_t j;

	for (i = 0; i < len; i++)
	{
		crc ^= buf[i];
		for (j = 0; j < 8; j++)
			crc = (crc & 1) ? ((crc >> 1) ^ 0xa001) : (crc >> 1);
	}

	return (crc);
}

static uint32_t
miel_hvac_mb_t35_us(uint32_t baud)
{
	if (baud == 0)
		return (2000);
	if (baud > 19200)
		return (1750);
	/* 3.5 chars * 11 bits/char * 1e6 us / baud */
	return (38500000UL / baud);
}

static int16_t
miel_hvac_mb_x10(float v)
{
	v *= 10.0f;
	return ((int16_t)(v + (v >= 0 ? 0.5f : -0.5f)));
}

/*
 * Mitsubishi error codes are packed BCD - e.g. wire 0x8000 -> 8000 (no error),
 * 0x6999 -> 6999 (bad indoor-unit comms).  Decode so a Modbus register holds the
 * printed code rather than the raw 0x.. value.
 */
static uint16_t
miel_hvac_mb_bcd16(uint16_t v)
{
	return ((v >> 12 & 0xf) * 1000 + (v >> 8 & 0xf) * 100
	     +  (v >>  4 & 0xf) * 10   + (v      & 0xf));
}

static void
miel_hvac_mb_reply(struct miel_hvac_mb_softc *mb, uint8_t *buf, uint16_t len)
{
	uint16_t crc;
	uint32_t since, quiet;

	if (mb->sc_capture)
	{
		/* write run on the main loop: hand the PDU back to the RS485 task */
		if (len > sizeof(mb->sc_cap))
			len = sizeof(mb->sc_cap);
		memcpy(mb->sc_cap, buf, len);
		mb->sc_caplen = len;
		return;
	}

	if (mb->sc_no_reply)
		return;   /* master already re-polled - a late answer would derail it */

	crc = miel_hvac_mb_crc(buf, len);
	buf[len++] = (uint8_t)crc;
	buf[len++] = (uint8_t)(crc >> 8);

	/*
     * Modbus RTU turnaround: keep quiet for ~3.5 char times after the last
     * received byte so the master (and an auto-direction transceiver) has
     * switched from transmit to receive before the response starts.
     */
	since = micros() - mb->sc_last_us;
	quiet = mb->sc_t35_us > 3500 ? 3500 : mb->sc_t35_us;
	if (since < quiet)
		delayMicroseconds(quiet - since);

	if (mb->sc_txen_pin >= 0)
	{
		digitalWrite(mb->sc_txen_pin, HIGH);
		mb->sc_serial->write(buf, len);
		mb->sc_serial->flush();   /* hold DE until the frame has left the UART */
		digitalWrite(mb->sc_txen_pin, LOW);
	}
	else
	{
		/*
         * Auto-direction transceiver: just queue the frame.  flush() is
         * avoided here because on ESP32 it also discards the RX buffer,
         * which would drop the next request on a busy bus.
         */
		mb->sc_serial->write(buf, len);
	}
}

static void
miel_hvac_mb_exception(struct miel_hvac_mb_softc *mb, uint8_t fc, uint8_t code)
{
	uint8_t r[5];   /* 3-byte pdu + 2-byte crc appended by miel_hvac_mb_reply */

	r[0] = mb->sc_address;
	r[1] = fc | 0x80;
	r[2] = code;

	/* the counter belongs to the RS485 task, which counts the captured ones itself */
	if (!mb->sc_capture)
		mb->sc_exceptions++;
	miel_hvac_mb_reply(mb, r, 3);
}

static uint8_t
miel_hvac_mb_exc_for(uint8_t r)
{
	switch (r)
	{
	case MIEL_HVAC_APPLY_OK:       return (0);
	case MIEL_HVAC_APPLY_BAD_ADDR: return (MIEL_HVAC_MB_EXC_ADDRESS);
	default:                       return (MIEL_HVAC_MB_EXC_VALUE);
	}
}

/*
 * Read-only state map (FC04 input registers, PLC 3xxxx; also reachable via the FC03
 * holding mirror).  addr is the raw 0-based offset; see the register map at the head
 * of this file for the addresses and their PLC equivalents.
 */
static uint16_t
miel_hvac_mb_reg_input(struct miel_hvac_softc *sc, uint16_t addr, bool *ok)
{
	const struct miel_hvac_data_settings *set = &sc->sc_settings.data.settings;
	const struct miel_hvac_data_roomtemp *rt = &sc->sc_roomtemp.data.roomtemp;
	const struct miel_hvac_data_timers *tm = &sc->sc_timers.data.timers;
	const struct miel_hvac_data_status *st = &sc->sc_status.data.status;
	const struct miel_hvac_data_stage *sg = &sc->sc_stage.data.stage;
	const struct miel_hvac_data_options *op = &sc->sc_options.data.options;
	const struct miel_hvac_capabilities *caps = &sc->sc_caps;
	bool has_set = (sc->sc_settings.type != 0);
	bool has_rt  = (sc->sc_roomtemp.type != 0);
	bool has_tm  = (sc->sc_timers.type != 0);
	bool has_st  = (sc->sc_status.type != 0);
	bool has_sg  = (sc->sc_stage.type != 0);

	*ok = true;

	switch (addr)
	{
	case 0x0000: return (1);
	case 0x0001: return (sc->sc_connected ? 1 : 0);
	case 0x0002: return (caps->sc_caps_valid ? 1 : 0);
	case 0x0003: return (sc->sc_has_isee ? 1 : 0);
	case 0x0004: return (sc->sc_has_energy ? 1 : 0);
	case 0x0005: return (sc->sc_temp_type ? 1 : 0);
	case 0x0006: return (sc->sc_remotetemp_active ? 1 : 0);

	case 0x0010: return (has_set ? (set->power ? 1 : 0) : 0);
	case 0x0011: return (has_set ? (set->mode & MIEL_HVAC_SETTINGS_MODE_MASK) : 0);
	case 0x0012:
		if (!has_set) return (0);
		return ((uint16_t)miel_hvac_mb_x10(miel_hvac_temp2deg(sc->sc_temp_type,
		    set->temp05 != 0 ? set->temp05 : set->temp)));
	case 0x0013: return (has_set ? set->fan : 0);
	case 0x0014: return (has_set ? set->vane : 0);
	case 0x0015:
		/* report the wide-vane position only; the unit mixes the i-See
		 * sensor bit (0x80) into this byte. 0x80 = i-See direction mode. */
		if (!has_set)
			return (0);
		if (set->widevane == 0x80 || set->widevane == 0x28 || set->widevane == 0xaa)
			return (0x80);
		return (set->widevane & MIEL_HVAC_SETTINGS_WIDEVANE_MASK);
	case 0x0016: return (has_set ? set->prohibit : 0);
	case 0x0017: return (has_set ? set->airdirection : 0);
	case 0x0018: return (sc->sc_purifier_confirmed  ? (op->purifier  ? 1 : 0) : 0);
	case 0x0019: return (sc->sc_nightmode_confirmed ? (op->nightmode ? 1 : 0) : 0);
	case 0x001a: return (sc->sc_econocool_confirmed ? (op->econocool ? 1 : 0) : 0);

	case 0x0020:
		if (!has_rt) return (0);
		return ((uint16_t)miel_hvac_mb_x10(miel_hvac_roomtemp2deg(sc->sc_temp_type,
		    rt->temp05 != 0 ? rt->temp05 : rt->temp)));
	case 0x0021:
		if (!has_rt || rt->outdoortemp <= 1) return (0x8000);
		return ((uint16_t)miel_hvac_mb_x10(miel_hvac_outdoortemp2deg(rt->outdoortemp)));
	case 0x0022:
		if (!has_rt) return (0);
		return ((uint16_t)miel_hvac_mb_x10(miel_hvac_temp2deg(sc->sc_temp_type,
		    rt->settemp)));
	case 0x0023: return (has_st ? (st->compressor ? 1 : 0) : 0);
	case 0x0024: return (has_st ? st->compressorfrequency : 0);
	case 0x0025:
		if (!has_st) return (0);
		return (((uint16_t)st->operationpower << 8) | st->operationpower1);
	case 0x0026:
		if (!has_st) return (0);
		return (((uint16_t)st->operationenergy << 8) | st->operationenergy1);
	case 0x0027:
		if (!has_rt) return (0);
		return ((uint16_t)((((uint32_t)rt->operationtime << 16)
		    | ((uint32_t)rt->operationtime1 << 8)
		    | rt->operationtime2) >> 16));
	case 0x0028:
		if (!has_rt) return (0);
		return ((uint16_t)((((uint32_t)rt->operationtime << 16)
		    | ((uint32_t)rt->operationtime1 << 8)
		    | rt->operationtime2) & 0xffff));
	case 0x0029: return ((uint16_t)(int16_t)(sc->sc_remotetemp_half * 5));
	case 0x002a: return ((uint16_t)(sc->sc_remotetemp_auto_clear_time / 1000));
	case 0x002b:
	{
		uint32_t hours;

		if (!has_rt) return (0);
		/* the unit counts minutes, a 16-bit register holds 7.4 years of hours */
		hours = (((uint32_t)rt->operationtime << 16)
		    | ((uint32_t)rt->operationtime1 << 8)
		    | rt->operationtime2) / 60;
		return (hours > 0xffff ? 0xffff : (uint16_t)hours);
	}

	case 0x0030: return (has_tm ? tm->mode : 0);
	case 0x0031: return (has_tm ? (uint16_t)tm->onminutes * 10 : 0);
	case 0x0032: return (has_tm ? (uint16_t)tm->offminutes * 10 : 0);
	case 0x0033: return (has_tm ? (uint16_t)tm->onminutesremaining * 10 : 0);
	case 0x0034: return (has_tm ? (uint16_t)tm->offminutesremaining * 10 : 0);

	case 0x0038: return (has_sg ? sg->operation : 0);
	case 0x0039: return (has_sg ? sg->fan : 0);
	case 0x003a: return (has_sg ? sg->mode : 0);

	case 0x0040: return (caps->sc_caps_valid ? 1 : 0);
	case 0x0041:
		if (!caps->sc_caps_valid) return (0);
		return ((caps->cap_mode_heat    ? (1 << 0) : 0)
		     |  (caps->cap_mode_dry     ? (1 << 1) : 0)
		     |  (caps->cap_mode_fan     ? (1 << 2) : 0)
		     |  (caps->cap_vane_v       ? (1 << 3) : 0)
		     |  (caps->cap_vane_swing   ? (1 << 4) : 0)
		     |  (caps->cap_fan_auto     ? (1 << 5) : 0)
		     |  (caps->cap_outdoor_temp ? (1 << 6) : 0)
		     |  (caps->cap_run_state    ? (1 << 7) : 0)
		     |  (caps->cap_ext_temp     ? (1 << 8) : 0)
		     |  (caps->cap_installer    ? (1 << 9) : 0));
	case 0x0042: return (miel_hvac_get_fan_count(sc));
	case 0x0043: return (caps->cap_temp_ranges ? (uint16_t)miel_hvac_mb_x10((caps->temp_cool_min - 128) / 2.0f) : 0);
	case 0x0044: return (caps->cap_temp_ranges ? (uint16_t)miel_hvac_mb_x10((caps->temp_cool_max - 128) / 2.0f) : 0);
	case 0x0045: return (caps->cap_temp_ranges ? (uint16_t)miel_hvac_mb_x10((caps->temp_heat_min - 128) / 2.0f) : 0);
	case 0x0046: return (caps->cap_temp_ranges ? (uint16_t)miel_hvac_mb_x10((caps->temp_heat_max - 128) / 2.0f) : 0);
	case 0x0047: return (caps->cap_temp_ranges ? (uint16_t)miel_hvac_mb_x10((caps->temp_auto_min - 128) / 2.0f) : 0);
	case 0x0048: return (caps->cap_temp_ranges ? (uint16_t)miel_hvac_mb_x10((caps->temp_auto_max - 128) / 2.0f) : 0);

	case 0x0050: return ((uint16_t)sc->sc_mb->sc_requests);
	case 0x0051: return ((uint16_t)sc->sc_mb->sc_crc_errors);
	case 0x0052: return ((uint16_t)sc->sc_mb->sc_exceptions);
	case 0x0053: return ((uint16_t)sc->sc_mb->sc_overruns);

	/* 0x04 Get Error State - 0x0054..0x0055 (PLC 30085..30086).
	 * BCD-decoded spec codes: 8000 = no error, 6999 = bad indoor-unit comms. */
	case 0x0054:
		return (miel_hvac_mb_bcd16(sc->sc_error.type != 0
		    ? (((uint16_t)sc->sc_error.data.error.code << 8)
		       | sc->sc_error.data.error.code1)
		    : 0x8000));
	case 0x0055:
		return (sc->sc_error.type != 0
		    ? sc->sc_error.data.error.shortcode : 0);
	}

	if (addr <= 0x00ff)
		return (0);

	*ok = false;
	return (0);
}

/*
 * FC03 holding-register reads.  Raw 0-based offset (PLC 4xxxx):
 *   0x0000..0x000e (40001..40015)  read-back of the writable control registers
 *   0x000f..0x0017 (40016..40024)  mirror of selected read-only sensor values, so a
 *                                  master that only speaks FC03 can still reach them
 *   0x0018..0x0019 (40025..40026)  error state mirror (input regs 0x0054..0x0055)
 *   0x001a         (40027)         total energy kWh x10 (input reg 0x0026)
 *   0x001b..0x001e (40028..40031)  compressor Hz, operating hours, fan speed count,
 *                                  outdoor temperature x10 (input regs 0x0024, 0x002b,
 *                                  0x0042, 0x0021)
 */
#define MIEL_HVAC_MB_HOLD_MIRROR_BASE 0x000f
static uint16_t
miel_hvac_mb_reg_holding(struct miel_hvac_softc *sc, uint16_t addr, bool *ok)
{
	static const uint16_t control_of[] = {
		0x0010, 0x0011, 0x0012, 0x0013, 0x0014, 0x0015, 0x0016, 0x0017,
		0x0018, 0x0019, 0x001a, 0x0011, 0x0029, 0x002a,
	};
	static const uint16_t mirror_of[] = {
		0x0020,   /* 0x000f (40016) room temperature C x10 */
		0x0023,   /* 0x0010 (40017) compressor 0/1 */
		0x0025,   /* 0x0011 (40018) instantaneous power W */
		0x0038,   /* 0x0012 (40019) stage operation */
		0x0039,   /* 0x0013 (40020) stage fan */
		0x003a,   /* 0x0014 (40021) stage mode */
		0x0050,   /* 0x0015 (40022) diagnostics: requests received */
		0x0051,   /* 0x0016 (40023) diagnostics: CRC errors */
		0x0001,   /* 0x0017 (40024) connected to unit 0/1 */
		0x0054,   /* 0x0018 (40025) error BCD code (8000 = no error) */
		0x0055,   /* 0x0019 (40026) error packed two-char code */
		0x0026,   /* 0x001a (40027) total energy kWh x10 */
		0x0024,   /* 0x001b (40028) compressor frequency Hz */
		0x002b,   /* 0x001c (40029) operating time hours */
		0x0042,   /* 0x001d (40030) number of fan speeds */
		0x0021,   /* 0x001e (40031) outdoor temperature x10 */
	};

	*ok = true;

	if (addr < nitems(control_of))
		return (miel_hvac_mb_reg_input(sc, control_of[addr], ok));
	if (addr == 0x000e)
		return (0);
	if (addr >= MIEL_HVAC_MB_HOLD_MIRROR_BASE
	    && addr < MIEL_HVAC_MB_HOLD_MIRROR_BASE + nitems(mirror_of))
		return (miel_hvac_mb_reg_input(sc,
		    mirror_of[addr - MIEL_HVAC_MB_HOLD_MIRROR_BASE], ok));

	*ok = false;
	return (0);
}

/*
 * Writable control registers (FC06 / FC10 holding, PLC 40001..40015).  addr is the
 * raw 0-based offset; see the register map at the head of this file.
 */
static uint8_t
miel_hvac_mb_write_reg(struct miel_hvac_softc *sc, uint16_t addr, uint16_t val)
{
	switch (addr)
	{
	case 0x0000: return (miel_hvac_apply_power(sc, val != 0));
	case 0x0001: return (miel_hvac_apply_mode(sc, val & 0xff));
	case 0x0002: return (miel_hvac_apply_temp(sc, (int16_t)val / 10.0f));
	case 0x0003: return (miel_hvac_apply_fan(sc, val & 0xff));
	case 0x0004: return (miel_hvac_apply_vane(sc, val & 0xff));
	case 0x0005: return (miel_hvac_apply_widevane(sc, val & 0xff));
	case 0x0006: return (miel_hvac_apply_prohibit(sc, val & 0xff));
	case 0x0007: return (miel_hvac_apply_airdirection(sc, val & 0xff));
	case 0x0008: return (miel_hvac_apply_purifier(sc, val != 0));
	case 0x0009: return (miel_hvac_apply_nightmode(sc, val != 0));
	case 0x000a: return (miel_hvac_apply_econocool(sc, val != 0));
	case 0x000b: return (miel_hvac_apply_hamode(sc, val & 0xff));
	case 0x000c:
		if (val == 0x7fff)
			return (miel_hvac_apply_remotetemp(sc, 0, true));
		/* val is degC x10; convert to 0.5 degC units (x10 -> x2 = /5) */
		return (miel_hvac_apply_remotetemp(sc,
		    ((int16_t)val * 2 + ((int16_t)val >= 0 ? 5 : -5)) / 10, false));
	case 0x000d:
		return (miel_hvac_apply_remotetemp_clear_time(sc,
		    (unsigned long)val * 1000UL));
	case 0x000e: return (miel_hvac_apply_command_raw(sc, val & 0xff));
	}

	return (MIEL_HVAC_APPLY_BAD_ADDR);
}

static bool
miel_hvac_mb_read_bit(struct miel_hvac_softc *sc, uint8_t fc, uint16_t addr, bool *ok)
{
	const struct miel_hvac_data_settings *set = &sc->sc_settings.data.settings;
	const struct miel_hvac_data_status *st = &sc->sc_status.data.status;
	const struct miel_hvac_data_stage *sg = &sc->sc_stage.data.stage;
	const struct miel_hvac_data_options *op = &sc->sc_options.data.options;

	*ok = true;

	if (fc == 0x02)   /* discrete inputs, PLC 1xxxx (bit 0 = 10001) */
	{
		switch (addr)
		{
		case 0: return (sc->sc_connected);
		case 1: return (sc->sc_caps.sc_caps_valid);
		case 2: return (sc->sc_status.type != 0 && st->compressor);
		case 3: return (sc->sc_has_isee);
		case 4: return (sc->sc_has_energy);
		case 5: return (sc->sc_remotetemp_active);
		case 6: return (sc->sc_stage.type != 0
		    && sg->operation == MIEL_HVAC_STAGE_OPERATION_DEFROST);
		}
	}
	else              /* coils, PLC 0xxxx (bit 0 = 00001) */
	{
		switch (addr)
		{
		case 0: return (sc->sc_settings.type != 0 && set->power);
		case 1: return (sc->sc_purifier_confirmed  && op->purifier);
		case 2: return (sc->sc_nightmode_confirmed && op->nightmode);
		case 3: return (sc->sc_econocool_confirmed && op->econocool);
		case 4: return (sc->sc_remotetemp_active);
		}
	}

	*ok = false;
	return (false);
}

static uint8_t
miel_hvac_mb_write_coil(struct miel_hvac_softc *sc, uint16_t addr, bool on)
{
	switch (addr)
	{
	case 0: return (miel_hvac_apply_power(sc, on));
	case 1: return (miel_hvac_apply_purifier(sc, on));
	case 2: return (miel_hvac_apply_nightmode(sc, on));
	case 3: return (miel_hvac_apply_econocool(sc, on));
	case 4:
		/* coil 4: write 0 clears the remote-temp override, 1 is a no-op ack */
		return (on ? MIEL_HVAC_APPLY_OK
		           : miel_hvac_apply_remotetemp(sc, 0, true));
	}

	return (MIEL_HVAC_APPLY_BAD_ADDR);
}

/*
 * Copy the register snapshot.  False when the main loop has not refreshed it for
 * MIEL_HVAC_MB_SNAP_MAX_AGE_MS (it is hung), so the master gets an exception
 * rather than readings of unknown age.
 */
static bool
miel_hvac_mb_snap_get(struct miel_hvac_mb_softc *mb, struct miel_hvac_mb_snap *out)
{
	bool ok = false;

	if (xSemaphoreTake(mb->sc_snap_mux, pdMS_TO_TICKS(20)) != pdTRUE)
		return (false);
	if (mb->sc_snap_valid
		&& (uint32_t)(millis() - mb->sc_snap_ms) < MIEL_HVAC_MB_SNAP_MAX_AGE_MS)
	{
		memcpy(out, &mb->sc_snap, sizeof(*out));
		ok = true;
	}
	xSemaphoreGive(mb->sc_snap_mux);

	return (ok);
}

/* The diagnostics counters belong to the RS485 task, so they are read live. */
static uint16_t
miel_hvac_mb_snap_input(struct miel_hvac_mb_softc *mb,
	const struct miel_hvac_mb_snap *snap, uint16_t addr, bool *ok)
{
    *ok = true;

	switch (addr)
	{
	case 0x0050: return ((uint16_t)mb->sc_requests);
	case 0x0051: return ((uint16_t)mb->sc_crc_errors);
	case 0x0052: return ((uint16_t)mb->sc_exceptions);
	case 0x0053: return ((uint16_t)mb->sc_overruns);
	}
	if (addr < MIEL_HVAC_MB_INPUT_COUNT)
		return (snap->in[addr]);

    *ok = false;
	return (0);
}

static uint16_t
miel_hvac_mb_snap_holding(struct miel_hvac_mb_softc *mb,
	const struct miel_hvac_mb_snap *snap, uint16_t addr, bool *ok)
{
    *ok = true;

	/* mirrors of input registers 0x0050 / 0x0051 (see miel_hvac_mb_reg_holding) */
	if (addr == 0x0015)
		return ((uint16_t)mb->sc_requests);
	if (addr == 0x0016)
		return ((uint16_t)mb->sc_crc_errors);
	if (addr < MIEL_HVAC_MB_HOLD_COUNT)
		return (snap->hold[addr]);

    *ok = false;
	return (0);
}

static void
miel_hvac_mb_do_read_regs(struct miel_hvac_mb_softc *mb, uint8_t fc)
{
	uint16_t start = ((uint16_t)mb->sc_buf[2] << 8) | mb->sc_buf[3];
	uint16_t count = ((uint16_t)mb->sc_buf[4] << 8) | mb->sc_buf[5];
	struct miel_hvac_mb_snap snap;
	uint8_t r[MIEL_HVAC_MB_BUFLEN];
	uint16_t i;

	if (mb->sc_len < 6)
		return;
	if (count < 1 || count > 125)
	{
		miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_VALUE);
		return;
	}
	if (!miel_hvac_mb_snap_get(mb, &snap))
	{
		miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_FAILURE);
		return;
	}

	r[0] = mb->sc_address;
	r[1] = fc;
	r[2] = count * 2;
	for (i = 0; i < count; i++)
	{
		bool ok = true;
		uint16_t v = (fc == 0x03)
			? miel_hvac_mb_snap_holding(mb, &snap, start + i, &ok)
			: miel_hvac_mb_snap_input(mb, &snap, start + i, &ok);
		if (!ok)
		{
			miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_ADDRESS);
			return;
		}
		r[3 + i * 2]     = (uint8_t)(v >> 8);
		r[3 + i * 2 + 1] = (uint8_t)v;
	}

	miel_hvac_mb_reply(mb, r, 3 + count * 2);
}

static void
miel_hvac_mb_do_read_bits(struct miel_hvac_mb_softc *mb, uint8_t fc)
{
	uint16_t start = ((uint16_t)mb->sc_buf[2] << 8) | mb->sc_buf[3];
	uint16_t count = ((uint16_t)mb->sc_buf[4] << 8) | mb->sc_buf[5];
	struct miel_hvac_mb_snap snap;
	uint8_t r[MIEL_HVAC_MB_BUFLEN];
	uint16_t nbytes, i;

	if (mb->sc_len < 6)
		return;
	if (count < 1 || count > 2000)
	{
		miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_VALUE);
		return;
	}
	if (!miel_hvac_mb_snap_get(mb, &snap))
	{
		miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_FAILURE);
		return;
	}

	nbytes = (count + 7) / 8;
	r[0] = mb->sc_address;
	r[1] = fc;
	r[2] = nbytes;
	memset(&r[3], 0, nbytes);
	for (i = 0; i < count; i++)
	{
		uint16_t addr = start + i;
		uint8_t bits = (fc == 0x02) ? snap.di : snap.coil;
		uint16_t limit = (fc == 0x02) ? MIEL_HVAC_MB_DI_COUNT : MIEL_HVAC_MB_COIL_COUNT;

		if (addr >= limit)
		{
			miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_ADDRESS);
			return;
		}
		if ((bits >> addr) & 1)
			r[3 + (i / 8)] |= (1 << (i % 8));
	}

	miel_hvac_mb_reply(mb, r, 3 + nbytes);
}

static void
miel_hvac_mb_do_write_single_reg(struct miel_hvac_softc *sc,
    struct miel_hvac_mb_softc *mb, bool broadcast)
{
	uint16_t addr = ((uint16_t)mb->sc_buf[2] << 8) | mb->sc_buf[3];
	uint16_t val  = ((uint16_t)mb->sc_buf[4] << 8) | mb->sc_buf[5];
	uint8_t res;

	if (mb->sc_len < 6)
		return;

	res = miel_hvac_mb_write_reg(sc, addr, val);
	if (broadcast)
		return;
	if (res != MIEL_HVAC_APPLY_OK)
	{
		miel_hvac_mb_exception(mb, 0x06, miel_hvac_mb_exc_for(res));
		return;
	}
	miel_hvac_mb_reply(mb, mb->sc_buf, 6);   /* echo request */
}

static void
miel_hvac_mb_do_write_multi_reg(struct miel_hvac_softc *sc,
    struct miel_hvac_mb_softc *mb, bool broadcast)
{
	uint16_t start = ((uint16_t)mb->sc_buf[2] << 8) | mb->sc_buf[3];
	uint16_t count = ((uint16_t)mb->sc_buf[4] << 8) | mb->sc_buf[5];
	uint8_t bc = mb->sc_buf[6];
	uint8_t r[8];   /* 6-byte pdu + 2-byte crc */
	uint16_t i;

	if (mb->sc_len < 7 || mb->sc_len < 7 + bc)
		return;
	if (count < 1 || count > 123 || bc != count * 2)
	{
		if (!broadcast)
			miel_hvac_mb_exception(mb, 0x10, MIEL_HVAC_MB_EXC_VALUE);
		return;
	}

	for (i = 0; i < count; i++)
	{
		uint16_t val = ((uint16_t)mb->sc_buf[7 + i * 2] << 8)
		             | mb->sc_buf[7 + i * 2 + 1];
		uint8_t res =
			miel_hvac_mb_write_reg(sc, start + i, val);
		if (res != MIEL_HVAC_APPLY_OK)
		{
			if (!broadcast)
				miel_hvac_mb_exception(mb, 0x10, miel_hvac_mb_exc_for(res));
			return;
		}
	}

	if (broadcast)
		return;
	memcpy(r, mb->sc_buf, 6);
	miel_hvac_mb_reply(mb, r, 6);
}

static void
miel_hvac_mb_do_write_single_coil(struct miel_hvac_softc *sc,
    struct miel_hvac_mb_softc *mb, bool broadcast)
{
	uint16_t addr = ((uint16_t)mb->sc_buf[2] << 8) | mb->sc_buf[3];
	uint16_t val  = ((uint16_t)mb->sc_buf[4] << 8) | mb->sc_buf[5];
	uint8_t res;

	if (mb->sc_len < 6)
		return;
	if (val != 0xff00 && val != 0x0000)
	{
		if (!broadcast)
			miel_hvac_mb_exception(mb, 0x05, MIEL_HVAC_MB_EXC_VALUE);
		return;
	}

	res = miel_hvac_mb_write_coil(sc, addr, val == 0xff00);
	if (broadcast)
		return;
	if (res != MIEL_HVAC_APPLY_OK)
	{
		miel_hvac_mb_exception(mb, 0x05, miel_hvac_mb_exc_for(res));
		return;
	}
	miel_hvac_mb_reply(mb, mb->sc_buf, 6);   /* echo request */
}

static void
miel_hvac_mb_do_write_multi_coil(struct miel_hvac_softc *sc,
    struct miel_hvac_mb_softc *mb, bool broadcast)
{
	uint16_t start = ((uint16_t)mb->sc_buf[2] << 8) | mb->sc_buf[3];
	uint16_t count = ((uint16_t)mb->sc_buf[4] << 8) | mb->sc_buf[5];
	uint8_t bc = mb->sc_buf[6];
	uint8_t r[8];   /* 6-byte pdu + 2-byte crc */
	uint16_t i;

	if (mb->sc_len < 7 || mb->sc_len < 7 + bc)
		return;
	if (count < 1 || count > 0x07b0 || bc != (count + 7) / 8)
	{
		if (!broadcast)
			miel_hvac_mb_exception(mb, 0x0f, MIEL_HVAC_MB_EXC_VALUE);
		return;
	}

	for (i = 0; i < count; i++)
	{
		bool on = (mb->sc_buf[7 + (i / 8)] >> (i % 8)) & 1;
		uint8_t res =
			miel_hvac_mb_write_coil(sc, start + i, on);
		if (res != MIEL_HVAC_APPLY_OK)
		{
			if (!broadcast)
				miel_hvac_mb_exception(mb, 0x0f, miel_hvac_mb_exc_for(res));
			return;
		}
	}

	if (broadcast)
		return;
	memcpy(r, mb->sc_buf, 6);
	miel_hvac_mb_reply(mb, r, 6);
}

/*
 * Total length (including the 2-byte CRC) of the RTU request whose leading
 * bytes are in buf, or 0 if it cannot be determined yet / the function code is
 * unknown.  Used to frame incoming requests by length rather than by relying on
 * the T3.5 inter-frame gap, which a cooperatively-scheduled FUNC_LOOP poll is
 * too coarse to measure reliably above 9600 baud.
 */
static uint16_t
miel_hvac_mb_framelen(const uint8_t *buf, uint16_t len)
{
	if (len < 2)
		return (0);

	switch (buf[1])
	{
	case 0x01: case 0x02: case 0x03: case 0x04:
	case 0x05: case 0x06:
		return (8);
	case 0x0f: case 0x10:
		if (len < 7)
			return (0);
		return (7 + buf[6] + 2);
	default:
		return (0);
	}
}

/*
 * Run one queued write on the main loop.  The same request handlers as before do
 * the work (they call the miel_hvac_apply_* setters), on the execution context so
 * that the RS485 task's receive buffer is left alone; the reply they build is
 * captured and passed back to the task.
 */
static void
miel_hvac_mb_exec_write(struct miel_hvac_softc *sc, const struct miel_hvac_mb_wreq *rq)
{
	struct miel_hvac_mb_softc *mb = sc->sc_mb;
	struct miel_hvac_mb_softc *x = mb->sc_x;
	bool broadcast = (rq->broadcast != 0);

	memcpy(x->sc_buf, rq->pdu, rq->len);
	x->sc_len = rq->len;
	x->sc_caplen = 0;
	x->sc_capture = true;

	switch (rq->pdu[1])
	{
	case 0x05:
		miel_hvac_mb_do_write_single_coil(sc, x, broadcast);
		break;
	case 0x06:
		miel_hvac_mb_do_write_single_reg(sc, x, broadcast);
		break;
	case 0x0f:
		miel_hvac_mb_do_write_multi_coil(sc, x, broadcast);
		break;
	case 0x10:
		miel_hvac_mb_do_write_multi_reg(sc, x, broadcast);
		break;
	}

	x->sc_capture = false;

	mb->sc_wres_len = 0;
	if (!broadcast && x->sc_caplen > 0)
	{
		memcpy(mb->sc_wres, x->sc_cap, x->sc_caplen);
		mb->sc_wres_len = x->sc_caplen;
	}
	mb->sc_wres_seq = rq->seq;
	xSemaphoreGive(mb->sc_wdone);
}

/*
 * RS485 task: hand a CRC-validated write to the main loop and wait a short time
 * for its result, so the PLC gets the real exception code when there is one.  If
 * the main loop is stalled the write stays queued and is acknowledged, like a
 * write made while the unit is not connected yet; it is applied when the main
 * loop runs again.
 */
static void
miel_hvac_mb_submit_write(struct miel_hvac_mb_softc *mb, bool broadcast)
{
	struct miel_hvac_mb_wreq rq;
	uint8_t fc = mb->sc_buf[1];
	uint8_t ack[8];   /* 6-byte pdu + 2-byte crc appended by miel_hvac_mb_reply */
	TickType_t until;

	if (mb->sc_len < 6 || mb->sc_len > sizeof(rq.pdu))
		return;

	rq.seq = ++mb->sc_wseq;
	rq.len = mb->sc_len;
	rq.broadcast = broadcast ? 1 : 0;
	memcpy(rq.pdu, mb->sc_buf, rq.len);
	memcpy(ack, mb->sc_buf, 6);

	if (xQueueSend(mb->sc_wq, &rq, 0) != pdTRUE)
	{
		if (!broadcast)
			miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_BUSY);
		return;
	}
	if (broadcast || mb->sc_no_reply)
		return;   /* nobody is waiting for an answer */

	until = xTaskGetTickCount() + pdMS_TO_TICKS(MIEL_HVAC_MB_WRITE_WAIT_MS);
	for (;;)
	{
		TickType_t now = xTaskGetTickCount();
		TickType_t left = ((int32_t)(until - now) > 0) ? (until - now) : 0;

		if (xSemaphoreTake(mb->sc_wdone, left) != pdTRUE)
			break;
		if (mb->sc_wres_seq == rq.seq)
		{
			if (mb->sc_wres_len > 0)
			{
				uint8_t r[MIEL_HVAC_MB_BUFLEN];
				memcpy(r, mb->sc_wres, mb->sc_wres_len);
				if (r[1] & 0x80)
					mb->sc_exceptions++;
				miel_hvac_mb_reply(mb, r, mb->sc_wres_len);
			}
			return;
		}
		/* result of an earlier write that timed out: keep waiting for ours */
	}

	miel_hvac_mb_reply(mb, ack, 6);   /* accepted, applied by the main loop */
}

/* Dispatch one CRC-validated request; sc_buf holds the PDU without the CRC. */
static void
miel_hvac_mb_handle(struct miel_hvac_mb_softc *mb)
{
	uint8_t fc = mb->sc_buf[1];
	bool broadcast = (mb->sc_buf[0] == 0);

	mb->sc_requests++;

	switch (fc)
	{
	case 0x01:
	case 0x02:
		if (!broadcast)
			miel_hvac_mb_do_read_bits(mb, fc);
		break;
	case 0x03:
	case 0x04:
		if (!broadcast)
			miel_hvac_mb_do_read_regs(mb, fc);
		break;
	/*
     * Writes are accepted whether or not the unit is connected yet - the
     * update is queued and sent once the link is up, matching the HVACSet*
     * console commands.
     */
	case 0x05:
	case 0x06:
	case 0x0f:
	case 0x10:
		miel_hvac_mb_submit_write(mb, broadcast);
		break;
	default:
		if (!broadcast)
			miel_hvac_mb_exception(mb, fc, MIEL_HVAC_MB_EXC_FUNCTION);
		break;
	}
}

/*
 * Try to consume one request from the front of sc_buf.  Returns the number of
 * leading bytes dealt with (0 = wait for more data).  On a framing/CRC mismatch
 * a single byte is dropped so a genuine frame starting later in the buffer can
 * still be recovered without waiting for the bus to fall idle - important on a
 * shared bus where our slave also sees every other device's traffic.
 */
static uint16_t
miel_hvac_mb_consume(struct miel_hvac_mb_softc *mb)
{
	uint16_t need, crc;

	if (mb->sc_len < 4)
		return (0);

	need = miel_hvac_mb_framelen(mb->sc_buf, mb->sc_len);
	if (need == 0)
	{
		/* FC 0x0f / 0x10 byte-count field not received yet -> wait */
		if ((mb->sc_buf[1] == 0x0f || mb->sc_buf[1] == 0x10) && mb->sc_len < 7)
			return (0);
		return (1);   /* unknown function code -> slide to resync */
	}
	if (mb->sc_len < need)
		return (0);   /* rest of the frame is still on the wire */
	if (need > MIEL_HVAC_MB_BUFLEN)
		return (1);   /* absurd length -> resync */

	crc = ((uint16_t)mb->sc_buf[need - 1] << 8) | mb->sc_buf[need - 2];
	if (miel_hvac_mb_crc(mb->sc_buf, need - 2) != crc)
	{
		if (mb->sc_buf[0] == mb->sc_address)
			mb->sc_crc_errors++;   /* count only frames that claim to be ours */
		return (1);
	}

	if (mb->sc_buf[0] == mb->sc_address || mb->sc_buf[0] == 0)
	{
		uint16_t total = mb->sc_len;

		/*
         * If another request is already buffered behind this one, the master
         * has timed out and re-polled: apply this (stale) request but do not
         * put a late response on the bus - it would land on the master's next
         * transaction and make that one fail too.
         */
		mb->sc_no_reply = (total > need
			&& (mb->sc_buf[need] == mb->sc_address || mb->sc_buf[need] == 0));

		mb->sc_len = need - 2;       /* handlers see the PDU without the CRC */
		miel_hvac_mb_handle(mb);
		mb->sc_len = total;
		mb->sc_no_reply = false;
	}
	/* else: a valid frame for another slave - consumed silently */

	return (need);
}

/* Read and parse whatever has arrived on the RS485 port (RS485 task). */
static void
miel_hvac_mb_rx(struct miel_hvac_mb_softc *mb)
{
	TasmotaSerial *serial = mb->sc_serial;
	int avail;

	while ((avail = serial->available()) > 0)
	{
		uint16_t room = MIEL_HVAC_MB_BUFLEN - mb->sc_len;
		size_t want, n;

		if (room == 0)
		{
			mb->sc_overruns++;
			mb->sc_len = 0;   /* buffer full of unparseable data -> resync */
			room = MIEL_HVAC_MB_BUFLEN;
		}
		want = ((size_t)avail < room) ? (size_t)avail : room;
		n = serial->read(&mb->sc_buf[mb->sc_len], want);
		if (n == 0)
			break;
		mb->sc_len += n;
		mb->sc_last_us = micros();   /* needed by the turnaround wait in reply */

		for (;;)
		{
			uint16_t used = miel_hvac_mb_consume(mb);
			uint16_t rem;

			if (used == 0)
				break;
			rem = mb->sc_len > used ? mb->sc_len - used : 0;
			if (rem)
				memmove(mb->sc_buf, &mb->sc_buf[used], rem);
			mb->sc_len = rem;
		}
	}

	/* drop a stale sub-minimal fragment once the bus has gone idle */
	if (mb->sc_len > 0 && mb->sc_len < 4)
	{
		uint32_t gap = mb->sc_t35_us > 4000 ? mb->sc_t35_us : 4000;
		if ((micros() - mb->sc_last_us) > gap)
			mb->sc_len = 0;
	}
}

/* RS485 task body: poll the port every millisecond, independent of the main loop. */
static void
miel_hvac_mb_task(void *arg)
{
	struct miel_hvac_mb_softc *mb = (struct miel_hvac_mb_softc *)arg;

	while (!mb->sc_stop)
	{
		miel_hvac_mb_rx(mb);
		vTaskDelay(1);
	}

	mb->sc_task_done = true;
	vTaskDelete(NULL);
}

/* Build the register snapshot the RS485 task answers reads from (main loop). */
static void
miel_hvac_mb_snapshot(struct miel_hvac_softc *sc)
{
	struct miel_hvac_mb_softc *mb = sc->sc_mb;
	struct miel_hvac_mb_snap s;
	bool ok;
	uint16_t a;

	for (a = 0; a < MIEL_HVAC_MB_INPUT_COUNT; a++)
		s.in[a] = miel_hvac_mb_reg_input(sc, a, &ok);
	for (a = 0; a < MIEL_HVAC_MB_HOLD_COUNT; a++)
		s.hold[a] = miel_hvac_mb_reg_holding(sc, a, &ok);
	s.di = 0;
	for (a = 0; a < MIEL_HVAC_MB_DI_COUNT; a++)
		if (miel_hvac_mb_read_bit(sc, 0x02, a, &ok))
			s.di |= (1 << a);
	s.coil = 0;
	for (a = 0; a < MIEL_HVAC_MB_COIL_COUNT; a++)
		if (miel_hvac_mb_read_bit(sc, 0x01, a, &ok))
			s.coil |= (1 << a);

	mb->sc_snap_built_ms = millis();
	if (xSemaphoreTake(mb->sc_snap_mux, pdMS_TO_TICKS(10)) == pdTRUE)
	{
		memcpy(&mb->sc_snap, &s, sizeof(s));
		mb->sc_snap_ms = mb->sc_snap_built_ms;
		mb->sc_snap_valid = true;
		xSemaphoreGive(mb->sc_snap_mux);
	}
}

/* Main loop part of the Modbus slave: run queued writes, keep the snapshot fresh. */
static void
miel_hvac_mb_loop(struct miel_hvac_softc *sc)
{
	struct miel_hvac_mb_softc *mb = sc->sc_mb;
	struct miel_hvac_mb_wreq rq;
	bool dirty = false;

	while (xQueueReceive(mb->sc_wq, &rq, 0) == pdTRUE)
	{
		miel_hvac_mb_exec_write(sc, &rq);
		dirty = true;
	}

	if (dirty || !mb->sc_snap_valid
		|| (uint32_t)(millis() - mb->sc_snap_built_ms) >= MIEL_HVAC_MB_SNAP_PERIOD_MS)
		miel_hvac_mb_snapshot(sc);
}

static void miel_hvac_mb_init(struct miel_hvac_softc *sc);
static void miel_hvac_mb_deinit(struct miel_hvac_softc *sc);

static void
miel_hvac_mb_apply_config(struct miel_hvac_softc *sc)
{
	if (sc->sc_mb == NULL)
		return;

	/* the serial port belongs to the RS485 task: stop it, then start afresh */
	miel_hvac_mb_deinit(sc);
	miel_hvac_mb_init(sc);
}

static void
miel_hvac_mb_settings_clamp(void)
{
	uint32_t baud;

	if (Settings->miel_hvac_mb_address < 1 || Settings->miel_hvac_mb_address > 247)
		Settings->miel_hvac_mb_address = MIEL_HVAC_MB_DEFAULT_ADDRESS;

	baud = (uint32_t)Settings->miel_hvac_mb_baudrate * 300;
	if (baud < MIEL_HVAC_MB_MIN_BAUDRATE || baud > MIEL_HVAC_MB_MAX_BAUDRATE)
		Settings->miel_hvac_mb_baudrate = MIEL_HVAC_MB_DEFAULT_BAUDRATE / 300;

	/* Modbus RTU is always 8 data bits; anything else (incl. a zeroed field) -> 8N1 */
	if ((Settings->miel_hvac_mb_sconfig & 0x03) != 0x03
	    || Settings->miel_hvac_mb_sconfig > TS_SERIAL_8O2)
		Settings->miel_hvac_mb_sconfig = TS_SERIAL_8N1;
}

static void
miel_hvac_mb_free(struct miel_hvac_mb_softc *mb)
{
	if (mb->sc_x != NULL)
		free(mb->sc_x);
	if (mb->sc_wq != NULL)
		vQueueDelete(mb->sc_wq);
	if (mb->sc_wdone != NULL)
		vSemaphoreDelete(mb->sc_wdone);
	if (mb->sc_snap_mux != NULL)
		vSemaphoreDelete(mb->sc_snap_mux);
	if (mb->sc_serial != NULL)
		delete mb->sc_serial;
	free(mb);
}

static void
miel_hvac_mb_init(struct miel_hvac_softc *sc)
{
	struct miel_hvac_mb_softc *mb;
	struct miel_hvac_mb_softc *x;

	if (sc->sc_mb != NULL)
		return;
	if (!Settings->sbflag1.miel_hvac_mb_enable)
		return;
	if (!PinUsed(GPIO_MIEL_HVAC_MB_RX) || !PinUsed(GPIO_MIEL_HVAC_MB_TX))
		return;

	mb = (struct miel_hvac_mb_softc *)calloc(1, sizeof(*mb));
	x  = (struct miel_hvac_mb_softc *)calloc(1, sizeof(*x));
	if (mb == NULL || x == NULL)
	{
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": modbus: unable to allocate state"));
		free(x);
		free(mb);
		return;
	}
	mb->sc_x = x;

	miel_hvac_mb_settings_clamp();

	mb->sc_address  = Settings->miel_hvac_mb_address;
	mb->sc_sconfig  = Settings->miel_hvac_mb_sconfig;
	mb->sc_baudrate = (uint32_t)Settings->miel_hvac_mb_baudrate * 300;
	mb->sc_t35_us   = miel_hvac_mb_t35_us(mb->sc_baudrate);
	mb->sc_txen_pin = PinUsed(GPIO_MIEL_HVAC_MB_TXEN) ? Pin(GPIO_MIEL_HVAC_MB_TXEN) : -1;
	x->sc_address   = mb->sc_address;

	mb->sc_wq       = xQueueCreate(MIEL_HVAC_MB_WRITE_QUEUE, sizeof(struct miel_hvac_mb_wreq));
	mb->sc_wdone    = xSemaphoreCreateBinary();
	mb->sc_snap_mux = xSemaphoreCreateMutex();
	if (mb->sc_wq == NULL || mb->sc_wdone == NULL || mb->sc_snap_mux == NULL)
	{
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": modbus: unable to allocate queues"));
		miel_hvac_mb_free(mb);
		return;
	}

	/* Large RX buffer: on a shared bus we also see every other slave's traffic. */
	mb->sc_serial = new TasmotaSerial(Pin(GPIO_MIEL_HVAC_MB_RX),
		Pin(GPIO_MIEL_HVAC_MB_TX), 2, 0, 1024);
	if (!mb->sc_serial->begin(mb->sc_baudrate,
		ConvertSerialConfig(mb->sc_sconfig)))
	{
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": modbus: unable to begin serial (baudrate %u)"), mb->sc_baudrate);
		miel_hvac_mb_free(mb);
		return;
	}

	if (mb->sc_txen_pin >= 0)
	{
		pinMode(mb->sc_txen_pin, OUTPUT);
		digitalWrite(mb->sc_txen_pin, LOW);
	}
	mb->sc_last_us = micros();
	sc->sc_mb = mb;

	/* the snapshot must exist before the task can answer the first read */
	miel_hvac_mb_snapshot(sc);

	if (xTaskCreatePinnedToCore(miel_hvac_mb_task, "mielmb", MIEL_HVAC_MB_TASK_STACK,
		mb, MIEL_HVAC_MB_TASK_PRIO, &mb->sc_task, tskNO_AFFINITY) != pdPASS)
	{
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": modbus: unable to start the RS485 task"));
		sc->sc_mb = nullptr;
		miel_hvac_mb_free(mb);
		return;
	}

	AddLog(LOG_LEVEL_INFO, PSTR(MIEL_HVAC_LOGNAME
		": modbus RTU slave: address %u, %u baud, UART%d, own task"),
		mb->sc_address, mb->sc_baudrate, mb->sc_serial->getUart());
}

static void
miel_hvac_mb_deinit(struct miel_hvac_softc *sc)
{
	struct miel_hvac_mb_softc *mb = sc->sc_mb;
	uint32_t waited = 0;

	if (mb == NULL)
		return;

	/* stop the RS485 task first: it owns the serial port and the queues */
	mb->sc_stop = true;
	while (!mb->sc_task_done && waited < 1000)
	{
		delay(5);
		waited += 5;
	}
	if (!mb->sc_task_done)
	{
		/* should not happen; never free memory a running task still uses */
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": modbus: RS485 task did not stop"));
		return;
	}

	sc->sc_mb = nullptr;
	miel_hvac_mb_free(mb);
}

/* console commands */

static void
miel_hvac_cmnd_modbus(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;

	if (XdrvMailbox.data_len > 0)
	{
		bool on = (strtol(XdrvMailbox.data, nullptr, 10) != 0);
		Settings->sbflag1.miel_hvac_mb_enable = on;
		if (on)
			miel_hvac_mb_init(sc);
		else
			miel_hvac_mb_deinit(sc);
	}

	ResponseCmndStateText(Settings->sbflag1.miel_hvac_mb_enable);
}

static void
miel_hvac_cmnd_modbus_address(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;

	if (XdrvMailbox.data_len > 0)
	{
		long v = strtol(XdrvMailbox.data, nullptr, 10);
		if (v < 1 || v > 247)
		{
			miel_hvac_respond_unsupported();
			return;
		}
		Settings->miel_hvac_mb_address = (uint8_t)v;
		if (sc->sc_mb != NULL)
		{
			sc->sc_mb->sc_address = (uint8_t)v;
			sc->sc_mb->sc_x->sc_address = (uint8_t)v;
		}
	}

	ResponseCmndNumber(Settings->miel_hvac_mb_address);
}

static void
miel_hvac_cmnd_modbus_baudrate(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;

	if (XdrvMailbox.data_len > 0)
	{
		uint32_t baud = strtoul(XdrvMailbox.data, nullptr, 10);
		if (baud < MIEL_HVAC_MB_MIN_BAUDRATE || baud > MIEL_HVAC_MB_MAX_BAUDRATE)
		{
			miel_hvac_respond_unsupported();
			return;
		}
		Settings->miel_hvac_mb_baudrate = baud / 300;
		miel_hvac_mb_apply_config(sc);
	}

	ResponseCmndNumber((uint32_t)Settings->miel_hvac_mb_baudrate * 300);
}

static void
miel_hvac_cmnd_modbus_config(void)
{
	struct miel_hvac_softc *sc = miel_hvac_sc;

	if (XdrvMailbox.data_len > 0)
	{
		int8_t cfg = ParseSerialConfig(XdrvMailbox.data);
		if (cfg < 0 || (cfg & 0x03) != 0x03 || cfg > TS_SERIAL_8O2)
		{
			miel_hvac_respond_unsupported();
			return;
		}
		Settings->miel_hvac_mb_sconfig = (uint8_t)cfg;
		miel_hvac_mb_apply_config(sc);
	}

	ResponseCmndChar(GetSerialConfig(Settings->miel_hvac_mb_sconfig).c_str());
}

static void
miel_hvac_mb_sensor(struct miel_hvac_softc *sc)
{
	struct miel_hvac_mb_softc *mb = sc->sc_mb;

	ResponseAppend_P(PSTR(",\"Modbus\":{\"Enable\":\"%s\",\"Address\":%u,"
		"\"Baudrate\":%u,\"Config\":\"%s\""),
		Settings->sbflag1.miel_hvac_mb_enable ? "on" : "off",
		Settings->miel_hvac_mb_address,
		(uint32_t)Settings->miel_hvac_mb_baudrate * 300,
		GetSerialConfig(Settings->miel_hvac_mb_sconfig).c_str());
	if (mb != NULL)
	{
		ResponseAppend_P(PSTR(",\"Requests\":%u,\"CrcErrors\":%u,"
			"\"Exceptions\":%u,\"Overruns\":%u"),
			mb->sc_requests, mb->sc_crc_errors,
			mb->sc_exceptions, mb->sc_overruns);
	}
	ResponseAppend_P(PSTR("}"));
}
#endif  /* USE_MIEL_HVAC_MODBUS_SLAVE && ESP32 */

/* FUNC handlers */

static void
miel_hvac_pre_init(void)
{
	struct miel_hvac_softc *sc;
	int baudrate = 2400;

	if (!PinUsed(GPIO_MIEL_HVAC_TX) || !PinUsed(GPIO_MIEL_HVAC_RX))
		return;

	sc = (struct miel_hvac_softc *)malloc(sizeof(*sc));
	if (sc == NULL)
	{
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": unable to allocate state"));
		return;
	}

	memset(sc, 0, sizeof(*sc));

	/* There is no reliable C9 bit that says whether a horizontal/wide vane
	 * exists.  Default to supported so capable units get the control
	 * immediately.  A real rejected position change can later provide
	 * positive evidence that the unit has no horizontal vane and clear this. */
	sc->sc_has_widevane = true;

	sc->sc_remotetemp_auto_clear_time = 10000;
	miel_hvac_init_update_settings(&sc->sc_settings_update);

	sc->sc_serial = new TasmotaSerial(
		Pin(GPIO_MIEL_HVAC_RX), Pin(GPIO_MIEL_HVAC_TX), 2);

	if (!sc->sc_serial->begin(baudrate, SERIAL_8E1))
	{
		AddLog(LOG_LEVEL_ERROR, PSTR(MIEL_HVAC_LOGNAME
			": unable to begin serial (baudrate %d)"), baudrate);
		delete sc->sc_serial;
		free(sc);
		return;
	}

	if (sc->sc_serial->hardwareSerial())
	{
		ClaimSerial();
		SetSerial(baudrate, TS_SERIAL_8E1);
	}
#ifdef ESP32
	AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME ": Serial UART%d"),
		sc->sc_serial->getUart());
#endif

	sc->sc_device = TasmotaGlobal.devices_present;
	UpdateDevicesPresent(1);

	miel_hvac_sc = sc;

#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
	/* Normalise the persisted config even when the slave is disabled, so the
	 * SENSOR block and the HVACModbus* queries never report the zeroed field. */
	miel_hvac_mb_settings_clamp();
	miel_hvac_mb_init(sc);
#endif
}

static void
miel_hvac_loop(struct miel_hvac_softc *sc)
{
	TasmotaSerial *serial = sc->sc_serial;

	while (serial->available())
	{
		yield();
		sc->sc_parser.p_state = miel_hvac_parse(sc, serial->read());
	}
}

/*
 * Decode the packed two-character error code from 0x62 0x04 byte 6.
 * Upper 3 bits -> a letter, lower 5 bits -> an alphanumeric.  0x00 -> "A0".
 * https://muart-group.github.io/developer/it-protocol/0x62-get-response/0x04-get-error-state
 */
static void
miel_hvac_error_shortcode(uint8_t c, char *out)
{
	static const char upper[] = "AbEFJLPU";
	static const char lower[] = "0123456789ABCDEFOHJLPU";

	out[0] = upper[(c & 0xe0) >> 5];
	out[1] = ((c & 0x1f) < sizeof(lower) - 1) ? lower[c & 0x1f] : '?';
	out[2] = '\0';
}

static void
miel_hvac_sensor(struct miel_hvac_softc *sc)
{
	const char *name;

	ResponseAppend_P(PSTR(",\"MiElHVAC\":{"));

	/* Settings (power, mode, temp, fan, vane, widevane, prohibit, purifier, nightmode) */
	if (sc->sc_settings.type != 0)
	{
		const char *ha_action;

		miel_hvac_append_settings_json(sc);

		ha_action = miel_hvac_ha_action(sc);
		if (ha_action != NULL)
			ResponseAppend_P(PSTR(",\"HAAction\":\"%s\""), ha_action);
	}

	/* Room temperature */
	if (sc->sc_roomtemp.type != 0)
	{
		const struct miel_hvac_data_roomtemp *rt =
			&sc->sc_roomtemp.data.roomtemp;
		char hex[(sizeof(sc->sc_roomtemp) + 1) * 2];
		char room_temp[33];
		char remote_temp[33];

		if (rt->temp05 == 0)
		{
			unsigned int t = miel_hvac_roomtemp2deg(sc->sc_temp_type, rt->temp);
			dtostrfd(ConvertTemp(t),
				Settings->flag2.temperature_resolution, room_temp);
		}
		else
		{
			float t = miel_hvac_roomtemp2deg(sc->sc_temp_type, rt->temp05);
			dtostrfd(ConvertTemp(t),
				Settings->flag2.temperature_resolution, room_temp);
		}
		ResponseAppend_P(PSTR(",\"RoomTemperature\":%s"), room_temp);

		dtostrfd(sc->sc_remotetemp_half / 2.0, 1, remote_temp);
		ResponseAppend_P(PSTR(",\"RemoteTemperature\":%s"), remote_temp);

		/* "on" = remote temperature override is active */
		ResponseAppend_P(PSTR(",\"RemoteTemperatureSensorState\":\"%s\""),
			sc->sc_remotetemp_active ? "on" : "off");

		ResponseAppend_P(PSTR(",\"RemoteTemperatureSensorAutoClearTime\":%lu"),
			sc->sc_remotetemp_auto_clear_time);

		if (rt->outdoortemp > 1)
		{
			char outdoor_temp[33];
			float t = miel_hvac_outdoortemp2deg(rt->outdoortemp);
			dtostrfd(ConvertTemp(t), 1, outdoor_temp);
			ResponseAppend_P(PSTR(",\"OutdoorTemperature\":%s"), outdoor_temp);
		}

		/* operationtime: 3-byte big-endian, minutes */
		uint32_t combined_time =
			((uint32_t)rt->operationtime  << 16) |
			((uint32_t)rt->operationtime1 << 8)  |
			 (uint32_t)rt->operationtime2;
		char operationtime[33];
		dtostrf((float)combined_time, 1, 0, operationtime);
		ResponseAppend_P(PSTR(",\"OperationTime\":%s"), operationtime);

		ResponseAppend_P(PSTR(",\"RoomTempHex\":\"%s\""),
			ToHex_P((uint8_t *)&sc->sc_roomtemp,
				sizeof(sc->sc_roomtemp), hex, sizeof(hex)));
	}

	/* Error state (0x04).  Spec error codes: 8000 = no error,
	 * 6999 = bad communication with the indoor unit, etc. */
	if (sc->sc_error.type != 0)
	{
		const struct miel_hvac_data_error *er = &sc->sc_error.data.error;
		uint16_t ec = ((uint16_t)er->code << 8) | er->code1;
		char shortcode[3];
		char hex[(sizeof(sc->sc_error) + 1) * 2];

		miel_hvac_error_shortcode(er->shortcode, shortcode);

		ResponseAppend_P(PSTR(",\"ErrorState\":\"%s\",\"ErrorCode\":\"%04X\",\"ErrorShort\":\"%s\""),
			(ec != 0x8000) ? "on" : "off", ec, shortcode);
		ResponseAppend_P(PSTR(",\"ErrorHex\":\"%s\""),
			ToHex_P((uint8_t *)&sc->sc_error,
				sizeof(sc->sc_error), hex, sizeof(hex)));
	}

	/* Timers */
	if (sc->sc_timers.type != 0)
	{
		const struct miel_hvac_data_timers *timer =
			&sc->sc_timers.data.timers;
		char hex[(sizeof(sc->sc_timers) + 1) * 2];

		name = miel_hvac_map_byval(timer->mode,
			miel_hvac_timer_mode_map, nitems(miel_hvac_timer_mode_map));
		if (name != NULL)
		{
			ResponseAppend_P(PSTR(",\"TimerMode\":\"%s\""), name);

			char buf[33];

			utoa(timer->onminutes * 10, buf, 10);
			ResponseAppend_P(PSTR(",\"TimerOn\":%s"), buf);

			utoa(timer->onminutesremaining * 10, buf, 10);
			ResponseAppend_P(PSTR(",\"TimerOnRemaining\":%s"), buf);

			utoa(timer->offminutes * 10, buf, 10);
			ResponseAppend_P(PSTR(",\"TimerOff\":%s"), buf);

			utoa(timer->offminutesremaining * 10, buf, 10);
			ResponseAppend_P(PSTR(",\"TimerOffRemaining\":%s"), buf);
		}

		ResponseAppend_P(PSTR(",\"TimersHex\":\"%s\""),
			ToHex_P((uint8_t *)&sc->sc_timers,
				sizeof(sc->sc_timers), hex, sizeof(hex)));
	}

	/* Status */
	if (sc->sc_status.type != 0)
	{
		const struct miel_hvac_data_status *status =
			&sc->sc_status.data.status;
		char hex[(sizeof(sc->sc_status) + 1) * 2];
		char buf[33];

		name = miel_hvac_map_byval(status->compressor,
			miel_hvac_compressor_map, nitems(miel_hvac_compressor_map));
		ResponseAppend_P(PSTR(",\"CompressorState\":\"%s\""),
			name != NULL ? name : "N/A");

		utoa(status->compressorfrequency, buf, 10);
		ResponseAppend_P(PSTR(",\"CompressorFrequency\":%s"), buf);

		/* Power / Energy — only when the unit reports energy metering. */
		if (sc->sc_has_energy)
		{
			uint16_t combined_power =
				((uint16_t)status->operationpower << 8) |
				 (uint16_t)status->operationpower1;
			dtostrfd((float)combined_power, 0, buf);
			ResponseAppend_P(PSTR(",\"Power\":%s"), buf);

			uint16_t combined_energy =
				((uint16_t)status->operationenergy << 8) |
				 (uint16_t)status->operationenergy1;
			dtostrfd((float)combined_energy / 10.0f, 1, buf);
			ResponseAppend_P(PSTR(",\"Energy\":%s"), buf);
		}

		ResponseAppend_P(PSTR(",\"StatusHex\":\"%s\""),
			ToHex_P((uint8_t *)&sc->sc_status,
				sizeof(sc->sc_status), hex, sizeof(hex)));
	}

	/* Stage */
	if (sc->sc_stage.type != 0)
	{
		const struct miel_hvac_data_stage *stage =
			&sc->sc_stage.data.stage;
		char hex[(sizeof(sc->sc_stage) + 1) * 2];

		name = miel_hvac_map_byval(stage->operation,
			miel_hvac_stage_operation_map,
			nitems(miel_hvac_stage_operation_map));
		if (name != NULL)
			ResponseAppend_P(PSTR(",\"OperationStage\":\"%s\""), name);

		name = miel_hvac_map_byval(stage->fan,
			miel_hvac_stage_fan_map, nitems(miel_hvac_stage_fan_map));
		if (name != NULL)
			ResponseAppend_P(PSTR(",\"FanStage\":\"%s\""), name);

		name = miel_hvac_map_byval(stage->mode,
			miel_hvac_stage_mode_map, nitems(miel_hvac_stage_mode_map));
		if (name != NULL)
			ResponseAppend_P(PSTR(",\"ModeStage\":\"%s\""), name);

		ResponseAppend_P(PSTR(",\"StageHex\":\"%s\""),
			ToHex_P((uint8_t *)&sc->sc_stage,
				sizeof(sc->sc_stage), hex, sizeof(hex)));
	}

	/* Options raw hex — Purifier/NightMode/EconoCool already in settings block above. */
	if (sc->sc_options_confirmed)
	{
		char hex[(sizeof(sc->sc_options) + 1) * 2];
		ResponseAppend_P(PSTR(",\"OptionsHex\":\"%s\""),
			ToHex_P((uint8_t *)&sc->sc_options,
				sizeof(sc->sc_options), hex, sizeof(hex)));
	}

	/* Capabilities from 0x7B 0xC9 Base Capabilities response */
	if (sc->sc_caps.sc_caps_valid)
	{
		const struct miel_hvac_capabilities *caps = &sc->sc_caps;
		char hex_caps[(16 + 1) * 2];

		ResponseAppend_P(PSTR(","
			"\"ModeHeatSupported\":\"%s\","
			"\"ModeDrySupported\":\"%s\","
			"\"ModeFanSupported\":\"%s\","
			"\"VaneVSupported\":\"%s\","
			"\"VaneHSupported\":\"%s\","
			"\"SwingSupported\":\"%s\","
			"\"FanAutoSupported\":\"%s\","
			"\"OutdoorTemperatureSupported\":\"%s\","
			"\"AirDirectionSupported\":\"%s\","
			"\"PurifierSupported\":\"%s\","
			"\"NightModeSupported\":\"%s\","
			"\"EconoCoolSupported\":\"%s\""),
			caps->cap_mode_heat    ? "on" : "off",
			caps->cap_mode_dry     ? "on" : "off",
			caps->cap_mode_fan     ? "on" : "off",
			caps->cap_vane_v       ? "on" : "off",
			sc->sc_has_widevane    ? "on" : "off",
			caps->cap_vane_swing   ? "on" : "off",
			caps->cap_fan_auto     ? "on" : "off",
			caps->cap_outdoor_temp ? "on" : "off",
			/* AirDirection requires cap_vane_v and an observed i-See sensor.
			 * It works independently of cap_run_state. */
			(!caps->cap_vane_v || !sc->sc_has_isee) ? "not_supported" : "on",
			/* cap_run_state (0xC9 byte 9 bit 0x10) is undocumented per mUART
			 * and not a reliable capability indicator. Not all units that
			 * answer 0x42 support all three of these, so each is reported
			 * independently based on its own round-trip-confirmed flag. */
			sc->sc_purifier_confirmed  ? "on" : "not_supported",
			sc->sc_nightmode_confirmed ? "on" : "not_supported",
			sc->sc_econocool_confirmed ? "on" : "not_supported");

		if (caps->cap_temp_ranges)
		{
			char tmin[12], tmax[12];
			dtostrfd((caps->temp_cool_min - 128) / 2.0f, 1, tmin);
			dtostrfd((caps->temp_cool_max - 128) / 2.0f, 1, tmax);
			ResponseAppend_P(PSTR(",\"SetTemperatureCoolMinMax\":[%s,%s]"), tmin, tmax);
			dtostrfd((caps->temp_heat_min - 128) / 2.0f, 1, tmin);
			dtostrfd((caps->temp_heat_max - 128) / 2.0f, 1, tmax);
			ResponseAppend_P(PSTR(",\"SetTemperatureHeatMinMax\":[%s,%s]"), tmin, tmax);
			dtostrfd((caps->temp_auto_min - 128) / 2.0f, 1, tmin);
			dtostrfd((caps->temp_auto_max - 128) / 2.0f, 1, tmax);
			ResponseAppend_P(PSTR(",\"SetTemperatureAutoMinMax\":[%s,%s]"), tmin, tmax);
		}

		ResponseAppend_P(PSTR(",\"CapabilitiesHex\":\"%s\""),
			ToHex_P(caps->sc_caps_raw, 16, hex_caps, sizeof(hex_caps)));
	}

#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
	miel_hvac_mb_sensor(sc);
#endif

	ResponseAppend_P(PSTR("}"));

	/* ENERGY sub-object: Power (W) and Total (kWh).
	 * Only published when non-zero values have been observed at least once. */
	if (sc->sc_status.type != 0 && sc->sc_has_energy)
	{
		const struct miel_hvac_data_status *status =
			&sc->sc_status.data.status;
		char buf[33];

		uint16_t combined_power =
			((uint16_t)status->operationpower << 8) |
			 (uint16_t)status->operationpower1;
		dtostrfd((float)combined_power, 0, buf);
		ResponseAppend_P(PSTR(",\"ENERGY\":{\"" D_JSON_POWERUSAGE "\":%s"), buf);

		uint16_t combined_energy =
			((uint16_t)status->operationenergy << 8) |
			 (uint16_t)status->operationenergy1;
		dtostrfd((float)combined_energy / 10.0f, 1, buf);
		ResponseAppend_P(PSTR(",\"" D_JSON_TOTAL "\":%s}"), buf);
	}
}

#ifdef USE_WEBSERVER
/*
 * Current mode as a control-panel keyword ("off" when powered down; i-See
 * mode variants folded onto their base mode).
 */
static const char *
miel_hvac_web_curmode(const struct miel_hvac_data_settings *set)
{
	if (!set->power)
		return ("off");

	switch (set->mode & MIEL_HVAC_SETTINGS_MODE_MASK)
	{
	case MIEL_HVAC_SETTINGS_MODE_HEAT:
	case MIEL_HVAC_SETTINGS_MODE_HEAT_ISEE:
		return ("heat");
	case MIEL_HVAC_SETTINGS_MODE_COOL:
	case MIEL_HVAC_SETTINGS_MODE_COOL_ISEE:
		return ("cool");
	case MIEL_HVAC_SETTINGS_MODE_DRY:
	case MIEL_HVAC_SETTINGS_MODE_DRY_ISEE:
		return ("dry");
	case MIEL_HVAC_SETTINGS_MODE_FAN:
		return ("fan");
	case MIEL_HVAC_SETTINGS_MODE_AUTO:
		return ("auto");
	}
	return ("");
}

/* Apply the locale decimal separator to a plain number string in place. */
static void
miel_hvac_dsep(char *s)
{
	if (D_DECIMAL_SEPARATOR[0] == '.')
		return;
	for (; *s != '\0'; s++)
	{
		if (*s == '.')
			*s = D_DECIMAL_SEPARATOR[0];
	}
}

/*
 * Emit one state row.  js=false renders the initial <tr> into the panel
 * card (miel_hvac_web_panel); js=true emits a JS statement that refreshes
 * that same row's <td> in place, driven from FUNC_WEB_SENSOR so the values
 * update without a page reload.
 */
static void
miel_hvac_web_ro(bool js, const char *id, const char *label, const char *value)
{
	char v[48];
	size_t i;

	/* protocol keywords use '_' between words; show them with spaces */
	for (i = 0; i + 1 < sizeof(v) && value[i] != '\0'; i++)
		v[i] = (value[i] == '_') ? ' ' : value[i];
	v[i] = '\0';

	if (js)
		WSContentSend_P(PSTR("(e=eb('%s'))&&(e.innerHTML='%s');"), id, v);
	else
		WSContentSend_P(PSTR("<tr><th>%s</th><td id='%s'>%s</td></tr>"),
			label, id, v);
}

/*
 * Read-only state table shown inside the control-panel card, below the
 * controls: Room Temp, operation stage, compressor, power, energy and the
 * error state, in that order.  Called once with js=false to lay it out,
 * then every Settings->web_refresh ms with js=true to refresh the values
 * live.
 */
static void
miel_hvac_web_readout(struct miel_hvac_softc *sc, bool js)
{
	const struct miel_hvac_data_settings *set = &sc->sc_settings.data.settings;
	uint8_t traw = (set->temp05 != 0) ? set->temp05 : set->temp;
	const char *name;
	char val[48];
	char buf[33];

	/* Needed by the control-sync block below, not by any row in this table. */
	bool wv_isee = (set->widevane == 0x80 || set->widevane == 0x28
	             || set->widevane == 0xaa);

	if (!js)
		WSContentSend_P(PSTR("<div class='hp-ro-w'><table class='hp-ro'>"));

	if (sc->sc_roomtemp.type != 0)
	{
		const struct miel_hvac_data_roomtemp *rt =
			&sc->sc_roomtemp.data.roomtemp;
		float t = (rt->temp05 != 0)
			? miel_hvac_roomtemp2deg(sc->sc_temp_type, rt->temp05)
			: miel_hvac_roomtemp2deg(sc->sc_temp_type, rt->temp);

		dtostrfd(ConvertTemp(t),
			Settings->flag2.temperature_resolution, buf);
		miel_hvac_dsep(buf);
		snprintf_P(val, sizeof(val), PSTR("%s " D_UNIT_DEGREE "%c"), buf, TempUnit());
		miel_hvac_web_ro(js, "hvro_room", "Room Temp", val);
	}

	if (sc->sc_stage.type != 0)
	{
		name = miel_hvac_map_byval(sc->sc_stage.data.stage.operation,
			miel_hvac_stage_operation_map,
			nitems(miel_hvac_stage_operation_map));
		miel_hvac_web_ro(js, "hvro_oper", "Operation",
			name != NULL ? name : "-");
	}

	if (sc->sc_status.type != 0)
	{
		const struct miel_hvac_data_status *st = &sc->sc_status.data.status;

		name = miel_hvac_map_byval(st->compressor,
			miel_hvac_compressor_map, nitems(miel_hvac_compressor_map));
		miel_hvac_web_ro(js, "hvro_comp", "Compressor", name != NULL ? name : "off");

		snprintf_P(val, sizeof(val), PSTR("%u Hz"), st->compressorfrequency);
		miel_hvac_web_ro(js, "hvro_freq", "Frequency", val);

		if (sc->sc_has_energy)
		{
			uint16_t p = ((uint16_t)st->operationpower << 8) |
				(uint16_t)st->operationpower1;
			dtostrfd((float)p, 0, buf);
			miel_hvac_dsep(buf);
			snprintf_P(val, sizeof(val), PSTR("%s " D_UNIT_WATT), buf);
			miel_hvac_web_ro(js, "hvro_pow", "Power Usage", val);

			uint16_t e = ((uint16_t)st->operationenergy << 8) |
				(uint16_t)st->operationenergy1;
			dtostrfd((float)e / 10.0f, 1, buf);
			miel_hvac_dsep(buf);
			snprintf_P(val, sizeof(val), PSTR("%s " D_UNIT_KILOWATTHOUR), buf);
			miel_hvac_web_ro(js, "hvro_egy", "Energy Total", val);
		}
	}

	/* Error state (0x04).  8000 is the spec's "no error" code, shown as
	 * text rather than the number, other codes are shown as the packed
	 * BCD value SENSOR also uses (6999 = bad indoor-unit communication,
	 * and so on per the spec). */
	if (sc->sc_error.type != 0)
	{
		const struct miel_hvac_data_error *er = &sc->sc_error.data.error;
		uint16_t ec = ((uint16_t)er->code << 8) | er->code1;

		if (ec == 0x8000)
			miel_hvac_web_ro(js, "hvro_err", "Error", "no");
		else
		{
			snprintf_P(val, sizeof(val), PSTR("%04X"), ec);
			miel_hvac_web_ro(js, "hvro_err", "Error", val);
		}
	}

	/* Timer on/off (0x62 0x05) — read-only, see miel_hvac_web_timer_hhmm() */
	if (sc->sc_timers.type != 0)
	{
		const struct miel_hvac_data_timers *tm = &sc->sc_timers.data.timers;
		char on_hhmm[6], off_hhmm[6];

		miel_hvac_web_timer_hhmm(tm->mode & MIEL_HVAC_TIMER_MODE_ON,
			tm->onminutesremaining, on_hhmm, sizeof(on_hhmm));
		miel_hvac_web_timer_hhmm(tm->mode & MIEL_HVAC_TIMER_MODE_OFF,
			tm->offminutesremaining, off_hhmm, sizeof(off_hhmm));
		snprintf_P(val, sizeof(val), PSTR("%s/%s"), on_hhmm, off_hhmm);
		miel_hvac_web_ro(js, "hvro_timer", "Timer On/Off", val);
	}

	if (js)
	{
		/*
		 * Keep the interactive controls in sync with the unit — but not
		 * while a change is still queued (sc_settings is only made to
		 * reflect it once the packet goes out), and never yank a control
		 * the user is currently interacting with.
		 */
		if (!miel_hvac_update_settings_pending(sc)
		    && !miel_hvac_update_runstate_pending(sc))
		{
			const char *fn = miel_hvac_map_byval(set->fan,
				miel_hvac_fan_map, nitems(miel_hvac_fan_map));
			const char *vn = miel_hvac_map_byval(set->vane,
				miel_hvac_vane_map, nitems(miel_hvac_vane_map));
			const char *wn = wv_isee ? "isee"
				: miel_hvac_map_byval(set->widevane & MIEL_HVAC_SETTINGS_WIDEVANE_MASK,
					miel_hvac_widevane_map, nitems(miel_hvac_widevane_map));
			const char *ad = wv_isee
				? miel_hvac_map_byval(set->airdirection,
					miel_hvac_airdirection_map, nitems(miel_hvac_airdirection_map))
				: "off";
			const char *pr = miel_hvac_map_byval(set->prohibit,
				miel_hvac_prohibit_map, nitems(miel_hvac_prohibit_map));

			WSContentSend_P(PSTR(
				"function S(i,v){var s=eb(i);"
				"if(s&&v&&s!==document.activeElement)s.value=v;}"
				"var b=document.querySelectorAll('#hvacp .hp-seg .hp-b'),i;"
				"for(i=0;i<b.length;i++){"
				"b[i].className=(b[i].dataset.m=='%s')?'hp-b':'hp-b off';}"),
				miel_hvac_web_curmode(set));
			if (fn != NULL)
				WSContentSend_P(PSTR("S('hvf','%s');"), fn);
			if (vn != NULL)
				WSContentSend_P(PSTR("S('hvv','%s');"), vn);
			/* add or remove I-See before the current value is selected */
			WSContentSend_P(PSTR("var h=eb('hvh'),o=h&&h.querySelector('option[value=isee]');"));
			if (sc->sc_has_isee && sc->sc_isee_control)
				WSContentSend_P(PSTR("if(h&&!o)h.add(new Option('I-See','isee'));"));
			else
				WSContentSend_P(PSTR("if(o)o.remove();"));
			if (wn != NULL)
				WSContentSend_P(PSTR("S('hvh','%s');"), wn);
			if (ad != NULL)
				WSContentSend_P(PSTR("S('hvd','%s');"), ad);
			WSContentSend_P(PSTR("if(eb('hvdw'))eb('hvdw').style.display='%s';"),
				sc->sc_isee_control ? "" : "none");
			if (pr != NULL)
				WSContentSend_P(PSTR("S('hvpr','%s');"), pr);

			/* target temperature: reuse the panel's own hvts() setter */
			char tstr[12];
			dtostrfd(miel_hvac_temp2deg(sc->sc_temp_type, traw), 1, tstr);
			WSContentSend_P(PSTR("if(eb('hvtr')&&eb('hvtr')!==document.activeElement)"
				"hvts(%s);"), tstr);
		}
	}
	else
		WSContentSend_P(PSTR("</table></div>"));
}

/*
 * FUNC_WEB_SENSOR — refresh the panel's read-only rows in place.  Uses the
 * same <img onerror> exec trick as other Tasmota drivers so the values
 * update on every root-page poll without redrawing the interactive panel.
 */
static void
miel_hvac_web_sensor(struct miel_hvac_softc *sc)
{
	if (sc->sc_settings.type == 0)
		return;

	WSContentSend_P(PSTR("</table>"));
	WSContentSend_P(HTTP_MSG_EXEC_JAVASCRIPT);
	WSContentSend_P(PSTR("var e;"));
	miel_hvac_web_readout(sc, true);
	WSContentSend_P(PSTR("\">{t}"));
	WSContentSeparator(3);
}

/*
 * Interactive HVAC control panel on the Tasmota main page.
 *
 * Rendered once per full page load from FUNC_WEB_ADD_MAIN_BUTTON (it is
 * not part of the la() refresh region, so it keeps focus/selection while
 * the sensor rows above update).  Each control optimistically updates its
 * own appearance and calls la('&<key>=<value>'); the browser issues
 * GET /?m=1&<key>=<value> and miel_hvac_web_getarg() (FUNC_WEB_GET_ARG)
 * turns that into the matching HVACSet* console command.
 *
 * Which controls/options render is gated by the 0x7B 0xC9 Base
 * Capabilities response (sc_caps); when capabilities are not yet known
 * everything is shown and the unit rejects anything it cannot do.
 */
#define MIEL_HVAC_WEBARG_MODE   "hvm"
#define MIEL_HVAC_WEBARG_TEMP   "hvt"
#define MIEL_HVAC_WEBARG_FAN    "hvf"
#define MIEL_HVAC_WEBARG_VANEV  "hvv"
#define MIEL_HVAC_WEBARG_VANEH  "hvh"
#define MIEL_HVAC_WEBARG_AIRDIR "hvd"
#define MIEL_HVAC_WEBARG_PROHIBIT "hvpr"
#define MIEL_HVAC_WEBARG_PURIFY "hvp"
#define MIEL_HVAC_WEBARG_NIGHT  "hvn"
#define MIEL_HVAC_WEBARG_ECONO  "hve"

/*
 * Scoped stylesheet reproducing the design proposal exactly (dark palette,
 * type scale, spacing).  Everything is namespaced under #hvacp so it never
 * touches the rest of the Tasmota page.  The webfonts load when the device
 * has internet; the fallback stack keeps the same metrics otherwise.
 */
static const char miel_hvac_web_style[] PROGMEM =
	"<link rel='stylesheet' href='https://fonts.googleapis.com/css2?"
	"family=Barlow:wght@400;500;600&amp;"
	"family=Barlow+Semi+Condensed:wght@600;700&amp;display=swap'>"
	"<style>"
	"#hvacp{margin-top:10px;text-align:left;color:#e7eaec;font-size:14px;line-height:1.4;"
		"font-family:'Barlow','Segoe UI',system-ui,-apple-system,sans-serif}"
	"#hvacp *{box-sizing:border-box}"
	"#hvacp,#hvacp div,#hvacp input,#hvacp table,#hvacp td,#hvacp th{padding:0;margin:0}"
	"#hvacp .hp-panel{background:#262a2d;border:1px solid #4a5054;border-radius:8px;padding:12px;"
		"box-shadow:0 1px 2px rgba(0,0,0,.4),0 10px 34px rgba(0,0,0,.45)}"
	"#hvacp .hp-field{margin-bottom:12px}"
	"#hvacp .hp-field:last-child{margin-bottom:0}"
	"#hvacp .hp-label{font-family:'Barlow Semi Condensed','Barlow',system-ui,sans-serif;"
		"text-transform:uppercase;letter-spacing:.06em;font-size:11px;font-weight:600;"
		"color:#9aa1a7;margin-bottom:5px}"
	"#hvacp .hp-seg{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-bottom:12px}"
	"#hvacp .hp-b{font-family:'Barlow Semi Condensed','Barlow',system-ui,sans-serif;font-weight:600;"
		"font-size:13px;line-height:1.3;color:#08151d;background:#1fa3ec;border:0;border-radius:6px;"
		"padding:8px 4px;width:100%%;cursor:pointer;transition:filter .12s ease}"
	"#hvacp .hp-b:hover{filter:brightness(1.06)}"
	"#hvacp .hp-b.off{background:#565c61;color:#e7eaec}"
	"#hvacp .hp-b:focus-visible,#hvacp .hp-sel:focus-visible{outline:2px solid #1fa3ec;outline-offset:1px}"
	"#hvacp .hp-seg .hp-b{display:flex;flex-direction:column;align-items:center;gap:2px;line-height:1.15}"
	"#hvacp .hp-ico{font-size:15px;line-height:1}"
	"#hvacp .hp-temp{display:flex;align-items:center;gap:10px}"
	"#hvacp .hp-temp .hp-b{width:40px;height:40px;font-size:20px;flex:none;padding:0}"
	"#hvacp .hp-val{font-family:'Barlow Semi Condensed','Barlow',system-ui,sans-serif;font-weight:700;"
		"font-size:26px;flex:1;text-align:center;font-variant-numeric:tabular-nums}"
	"#hvacp .hp-val small{font-size:14px;font-weight:600;color:#9aa1a7}"
	"#hvacp .hp-sel{width:100%%;font-family:'Barlow','Segoe UI',system-ui,sans-serif;font-size:14px;"
		"color:#e7eaec;background:#1f2325;border:1px solid #4a5054;border-radius:6px;padding:8px 9px;"
		"cursor:pointer}"
	"#hvacp input[type=range]{width:100%%;accent-color:#1fa3ec;margin-top:8px;display:block}"
	"#hvacp .hp-toggles{display:grid;grid-template-columns:repeat(3,1fr);gap:6px}"
	"#hvacp .hp-toggles .hp-b{font-size:12px}"
	"#hvacp .hp-ro-w{padding-top:10px;border-top:1px solid #4a5054}"
	"#hvacp .hp-ro{width:100%%;border-collapse:collapse;font-size:13px}"
	"#hvacp .hp-ro th{text-align:left;font-weight:500;color:#9aa1a7;padding:3px 0}"
	"#hvacp .hp-ro td{text-align:right;font-variant-numeric:tabular-nums;padding:3px 0;white-space:nowrap}"
	"</style>";

static const char miel_hvac_web_script[] PROGMEM =
	"<script>"
	"function hvm(b,v){"
		"var q=b.parentNode.getElementsByTagName('button');"
		"for(var i=0;i<q.length;i++){q[i].className='hp-b off';}"
		"b.className='hp-b';"
		"la('&" MIEL_HVAC_WEBARG_MODE "='+v);"
	"}"
	"function hvo(b,k){"
		"var o=(b.dataset.on=='1')?0:1;"
		"b.dataset.on=o;"
		"b.className=o?'hp-b':'hp-b off';"
		"la('&'+k+'='+(o?'on':'off'));"
	"}"
	"function hvts(t){"
		"t=Math.round(t/hvcs)*hvcs;"
		"if(t<hvcl){t=hvcl;}if(t>hvch){t=hvch;}"
		"hvct=t;"
		"eb('hvtv').innerHTML=t.toFixed(1)+'<small>&deg;C</small>';"
		"eb('hvtr').value=t;"
	"}"
	"function hvtb(d){hvts(hvct+d);la('&" MIEL_HVAC_WEBARG_TEMP "='+hvct.toFixed(1));}"
	"function hvsl(v){hvts(v*1);la('&" MIEL_HVAC_WEBARG_TEMP "='+hvct.toFixed(1));}"
	"</script>";

static void
miel_hvac_web_label(const char *label)
{
	WSContentSend_P(PSTR("<div class='hp-label'>%s</div>"), label);
}

static void
miel_hvac_web_modebtn(const char *v, const char *icon, const char *label,
    const char *curm)
{
	WSContentSend_P(PSTR("<button class='hp-b%s' data-m='%s' onclick=\"hvm(this,'%s')\">"
		"<span class='hp-ico'>%s</span>%s</button>"),
		(strcmp(v, curm) == 0) ? "" : " off", v, v, icon, label);
}

static void
miel_hvac_web_optbtn(const char *key, const char *label, bool on)
{
	WSContentSend_P(PSTR("<button class='hp-b%s' data-on='%d' "
		"onclick=\"hvo(this,'%s')\">%s</button>"),
		on ? "" : " off", on ? 1 : 0, key, label);
}

/*
 * Friendly display text for a protocol keyword.  The <option> value stays
 * the machine name so the emitted HVACSet* command is unchanged.
 */
static const char *
miel_hvac_web_optlabel(const char *name)
{
	static const struct {
		const char *k;
		const char *v;
	} lbl[] = {
		{ "auto",         "Auto"          },
		{ "quiet",        "Quiet"         },
		{ "up",           "Up"            },
		{ "up_middle",    "Up Middle"     },
		{ "center",       "Center"        },
		{ "down_middle",  "Down Middle"   },
		{ "down",         "Down"          },
		{ "swing",        "Swing"         },
		{ "left",         "Left"          },
		{ "left_middle",  "Left Middle"   },
		{ "right",        "Right"         },
		{ "right_middle", "Right Middle"  },
		{ "left_center",  "Left Center"   },
		{ "right_center", "Right Center"  },
		{ "split",        "Split"         },
		{ "isee",         "I-See"         },
		{ "even",         "Even"          },
		{ "indirect",     "Indirect"      },
		{ "direct",       "Direct"        },
		{ "off",          "Off"           },
		{ "power",        "Power"         },
		{ "mode",         "Mode"          },
		{ "mode_power",   "Mode Power"    },
		{ "temp",         "Temp"          },
		{ "temp_power",   "Temp Power"    },
		{ "temp_mode",    "Temp Mode"     },
		{ "all",          "All"           },
	};
	static char buf[24];
	size_t i;

	for (i = 0; i < nitems(lbl); i++)
	{
		if (strcmp(name, lbl[i].k) == 0)
			return (lbl[i].v);
	}

	/* fallback: protocol keyword with '_' shown as spaces */
	for (i = 0; i + 1 < sizeof(buf) && name[i] != '\0'; i++)
		buf[i] = (name[i] == '_') ? ' ' : name[i];
	buf[i] = '\0';
	return (buf);
}

static void
miel_hvac_web_select(const char *label, const char *id, const char *key,
    const struct miel_hvac_map *m, size_t n, uint8_t cur,
    const uint8_t *skip, size_t nskip)
{
	size_t i, j;

	WSContentSend_P(PSTR("<div class='hp-field'>"));
	miel_hvac_web_label(label);
	WSContentSend_P(PSTR("<select class='hp-sel' id='%s' onchange=\"la('&%s='+this.value)\">"),
		id, key);

	for (i = 0; i < n; i++)
	{
		bool skipit = false;
		for (j = 0; j < nskip; j++)
		{
			if (skip[j] == m[i].byte)
			{
				skipit = true;
				break;
			}
		}
		if (skipit)
			continue;

		WSContentSend_P(PSTR("<option value='%s'%s>%s</option>"),
			m[i].name, (m[i].byte == cur) ? " selected" : "",
			miel_hvac_web_optlabel(m[i].name));
	}

	WSContentSend_P(PSTR("</select></div>"));
}

/*
 * Timer on/off (0x62 0x05), read-only.  The unit only reports how many
 * minutes remain until a side fires, so the displayed clock time is that
 * plus Tasmota's local clock, wrapping past midnight.  No reference
 * implementation (SwiCago, ESPHome mitsubishi_itp/mitsubishiheatpump,
 * muart-group) documents a way to write the plug timer over CN105, only
 * to read it back.
 */
static void
miel_hvac_web_timer_hhmm(bool active, uint8_t remaining_x10, char *out, size_t len)
{
	if (active && RtcTime.valid)
	{
		uint16_t now = RtcTime.hour * 60 + RtcTime.minute;
		uint16_t t = (now + (uint16_t)remaining_x10 * 10) % 1440;

		snprintf_P(out, len, PSTR("%02u:%02u"), t / 60, t % 60);
	}
	else
		snprintf_P(out, len, PSTR("off"));
}

static void
miel_hvac_web_panel(struct miel_hvac_softc *sc)
{
	/*
	 * The Mode segment (with its Off button) replaces the generic power
	 * toggle, so hide that button and its ON/OFF state row.  When the HVAC
	 * is the only device the whole button table and the state row go; with
	 * other relays present only this device's button cell is hidden.  The
	 * POWER command and its MQTT state sync stay in place for rules and
	 * Home Assistant.
	 */
	if (TasmotaGlobal.devices_present == 1)
		WSContentSend_P(PSTR("<style>"
			"table:has(#o1){display:none}"
			"#l1>table:last-of-type{display:none}"
			"</style>"));
	else
		WSContentSend_P(PSTR("<style>td:has(>#o%u){display:none}</style>"),
			sc->sc_device + 1);

	if (sc->sc_settings.type == 0)
		return;

	const struct miel_hvac_data_settings *set = &sc->sc_settings.data.settings;
	const struct miel_hvac_capabilities *caps = &sc->sc_caps;
	bool cv = caps->sc_caps_valid;
	bool m_heat = !cv || caps->cap_mode_heat;
	bool m_dry  = !cv || caps->cap_mode_dry;
	bool m_fan  = !cv || caps->cap_mode_fan;
	const char *curm = miel_hvac_web_curmode(set);
	uint8_t traw = (set->temp05 != 0) ? set->temp05 : set->temp;
	float curtemp = miel_hvac_temp2deg(sc->sc_temp_type, traw);
	int tlo = 16, thi = 31;
	char tbuf[16];

	if (cv && caps->cap_temp_ranges)
	{
		uint8_t mm = set->mode & MIEL_HVAC_SETTINGS_MODE_MASK;
		if (mm == MIEL_HVAC_SETTINGS_MODE_HEAT)
		{
			tlo = (caps->temp_heat_min - 128) / 2;
			thi = (caps->temp_heat_max - 128) / 2;
		}
		else if (mm == MIEL_HVAC_SETTINGS_MODE_AUTO)
		{
			tlo = (caps->temp_auto_min - 128) / 2;
			thi = (caps->temp_auto_max - 128) / 2;
		}
		else
		{
			tlo = (caps->temp_cool_min - 128) / 2;
			thi = (caps->temp_cool_max - 128) / 2;
		}
	}
	dtostrfd(curtemp, 1, tbuf);

	WSContentSend_P(miel_hvac_web_style);
	WSContentSend_P(PSTR("<div id='hvacp'><div class='hp-panel'>"));

	/* per-page JS state, then the shared helpers */
	WSContentSend_P(PSTR("<script>var hvct=%s,hvcs=%s,hvcl=%d,hvch=%d;</script>"),
		tbuf, sc->sc_temp_type ? "0.5" : "1", tlo, thi);
	WSContentSend_P(miel_hvac_web_script);

	/* Mode */
	miel_hvac_web_label("Mode");
	WSContentSend_P(PSTR("<div class='hp-seg'>"));
	miel_hvac_web_modebtn("auto", "A", "Auto", curm);
	if (m_heat)
		miel_hvac_web_modebtn("heat", "\xe2\x98\x80", "Heat", curm);
	miel_hvac_web_modebtn("cool", "\xe2\x9d\x84", "Cool", curm);
	if (m_dry)
		miel_hvac_web_modebtn("dry", "\xf0\x9f\x92\xa7", "Dry", curm);
	if (m_fan)
		miel_hvac_web_modebtn("fan", "\xe2\x9c\xb1", "Fan", curm);
	miel_hvac_web_modebtn("off", "\xe2\x8f\xbb", "Off", curm);
	WSContentSend_P(PSTR("</div>"));

	/* Target temperature */
	WSContentSend_P(PSTR("<div class='hp-field'>"));
	miel_hvac_web_label("Target temperature");
	WSContentSend_P(PSTR("<div class='hp-temp'>"
		"<button class='hp-b' onclick='hvtb(-hvcs)'>&minus;</button>"
		"<div class='hp-val' id='hvtv'>%s<small>&deg;C</small></div>"
		"<button class='hp-b' onclick='hvtb(hvcs)'>+</button></div>"
		"<input type='range' id='hvtr' min='%d' max='%d' step='%s' value='%s' "
		"onchange='hvsl(this.value)'></div>"),
		tbuf, tlo, thi, sc->sc_temp_type ? "0.5" : "1", tbuf);

	/* Fan speed — numbered speeds are capped to the fan count reported by
	 * the C9 Base Capabilities response, same as the HA discovery
	 * fan_modes list. Quiet is only offered once fan_count is confirmed to
	 * be 5, the same threshold SetFanSpeed itself enforces. */
	{
		uint8_t fskip[5];
		size_t nf = 0;
		uint8_t fc = miel_hvac_get_fan_count(sc);

		if (cv && !caps->cap_fan_auto)
			fskip[nf++] = MIEL_HVAC_SETTINGS_FAN_AUTO;
		if (fc != 0 && fc < 5)
			fskip[nf++] = MIEL_HVAC_SETTINGS_FAN_QUIET;
		if (fc != 0 && fc < 2)
			fskip[nf++] = MIEL_HVAC_SETTINGS_FAN_2;
		if (fc != 0 && fc < 3)
			fskip[nf++] = MIEL_HVAC_SETTINGS_FAN_3;
		if (fc != 0 && fc < 4)
			fskip[nf++] = MIEL_HVAC_SETTINGS_FAN_4;

		miel_hvac_web_select("Fan speed", "hvf", MIEL_HVAC_WEBARG_FAN,
			miel_hvac_fan_map, nitems(miel_hvac_fan_map),
			set->fan, fskip, nf);
	}

	/* Vane vertical — only when the unit has a controllable vertical vane */
	if (!cv || caps->cap_vane_v)
	{
		uint8_t vskip[1];
		size_t nv = 0;

		if (cv && !caps->cap_vane_swing)
			vskip[nv++] = MIEL_HVAC_SETTINGS_VANE_SWING;

		miel_hvac_web_select("Vane vertical", "hvv", MIEL_HVAC_WEBARG_VANEV,
			miel_hvac_vane_map, nitems(miel_hvac_vane_map),
			set->vane, vskip, nv);
	}

	/* i-See is a distinct high-bit marker (0x80), or one of two odd values
	 * (0x28/0xaa) seen in the wild -- none fall within
	 * MIEL_HVAC_SETTINGS_WIDEVANE_MASK's low nibble, so it must be checked
	 * before masking, not after (masking it away is what previously made
	 * the Vane horizontal selector never show I-See as current). */
	bool wv_isee = (set->widevane == 0x80 || set->widevane == 0x28
	             || set->widevane == 0xaa);

	/* Vane horizontal / wide vane — available by default because C9 has no
	 * reliable horizontal-vane capability bit.  It is hidden only after a
	 * real CN105 position-change request is positively rejected by read-back.
	 * I-See remains separately gated as before. */
	if (sc->sc_has_widevane)
	{
		uint8_t vhcur = wv_isee ? MIEL_HVAC_SETTINGS_WIDEVANE_ISEE
			: (set->widevane & MIEL_HVAC_SETTINGS_WIDEVANE_MASK);

		miel_hvac_web_select("Vane horizontal", "hvh", MIEL_HVAC_WEBARG_VANEH,
			miel_hvac_widevane_map, nitems(miel_hvac_widevane_map),
			vhcur, NULL, 0);

		/* I-See is offered only while the i-See control is on,
		 * FUNC_WEB_SENSOR adds or removes it later */
		if (!cv || !caps->cap_vane_v || !sc->sc_has_isee || !sc->sc_isee_control)
			WSContentSend_P(PSTR("<script>var o=document.querySelector("
				"'#hvh option[value=isee]');if(o)o.remove();</script>"));
	}

	/* Air direction (i-See) — separate function; needs a confirmed vertical
	 * vane and an observed i-See sensor, same isee_capable gate as the HA
	 * discovery preset_modes.  Direction is only meaningful while the wide
	 * vane is in i-See mode; otherwise the control reads "off". */
	if (cv && caps->cap_vane_v && sc->sc_has_isee)
	{
		uint8_t adcur = wv_isee
			? set->airdirection
			: MIEL_HVAC_SETTINGS_AIRDIRECTION_OFF;

		/* Hidden while the i-See control is off, FUNC_WEB_SENSOR toggles it */
		WSContentSend_P(PSTR("<div id='hvdw'%s>"),
			sc->sc_isee_control ? "" : " style='display:none'");
		miel_hvac_web_select("Air direction", "hvd", MIEL_HVAC_WEBARG_AIRDIR,
			miel_hvac_airdirection_map, nitems(miel_hvac_airdirection_map),
			adcur, NULL, 0);
		WSContentSend_P(PSTR("</div>"));
	}

	/* Prohibit — lock out RC changes (power / mode / temperature) */
	miel_hvac_web_select("Prohibit", "hvpr", MIEL_HVAC_WEBARG_PROHIBIT,
		miel_hvac_prohibit_map, nitems(miel_hvac_prohibit_map),
		set->prohibit, NULL, 0);

	/* Purifier / Night mode / EconoCool (0x08 Set Run State).
	 * cap_run_state is undocumented/unreliable, so don't gate on it.
	 * Not all units that answer 0x42 support all three, so each button
	 * only appears once its own round-trip-confirmed flag is set. */
	if (sc->sc_purifier_confirmed || sc->sc_nightmode_confirmed
	    || sc->sc_econocool_confirmed)
	{
		const struct miel_hvac_data_options *opt = &sc->sc_options.data.options;

		WSContentSend_P(PSTR("<div class='hp-field'>"));
		miel_hvac_web_label("Options");
		WSContentSend_P(PSTR("<div class='hp-toggles'>"));
		if (sc->sc_purifier_confirmed)
			miel_hvac_web_optbtn(MIEL_HVAC_WEBARG_PURIFY, "Purifier",
				opt->purifier == MIEL_HVAC_OPTIONS_PURIFIER_ON);
		if (sc->sc_nightmode_confirmed)
			miel_hvac_web_optbtn(MIEL_HVAC_WEBARG_NIGHT, "Night",
				opt->nightmode == MIEL_HVAC_OPTIONS_NIGHTMODE_ON);
		if (sc->sc_econocool_confirmed)
			miel_hvac_web_optbtn(MIEL_HVAC_WEBARG_ECONO, "EconoCool",
				opt->econocool == MIEL_HVAC_OPTIONS_ECONOCOOL_ON);
		WSContentSend_P(PSTR("</div></div>"));
	}

	miel_hvac_web_readout(sc, false);
	WSContentSend_P(PSTR("</div></div>"));	/* close .hp-panel, #hvacp */
}

/*
 * FUNC_WEB_GET_ARG — turn a control-panel GET argument into the matching
 * HVACSet* console command.  Mode uses HVACSetHAMode so a mode button also
 * powers the unit on and "Off" powers it down.
 */
static void
miel_hvac_web_getarg(void)
{
	char tmp[24];
	char cmnd[48];

#define MIEL_HVAC_WEB_GETARG(_k, _c) do {                              \
		WebGetArg(PSTR(_k), tmp, sizeof(tmp));                         \
		if (strlen(tmp))                                               \
		{                                                             \
			snprintf_P(cmnd, sizeof(cmnd), PSTR(_c " %s"), tmp);       \
			ExecuteWebCommand(cmnd);                                   \
		}                                                             \
	} while (0)

	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_MODE,   D_CMND_MIEL_HVAC_SETHAMODE);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_TEMP,   D_CMND_MIEL_HVAC_SETTEMP);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_FAN,    D_CMND_MIEL_HVAC_SETFANSPEED);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_VANEV,  D_CMND_MIEL_HVAC_SETSWINGV);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_VANEH,  D_CMND_MIEL_HVAC_SETSWINGH);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_AIRDIR, D_CMND_MIEL_HVAC_SETAIRDIRECTION);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_PROHIBIT, D_CMND_MIEL_HVAC_SETPROHIBIT);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_PURIFY, D_CMND_MIEL_HVAC_SETPURIFY);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_NIGHT,  D_CMND_MIEL_HVAC_SETNIGHTMODE);
	MIEL_HVAC_WEB_GETARG(MIEL_HVAC_WEBARG_ECONO,  D_CMND_MIEL_HVAC_SETECONOCOOL);

#undef MIEL_HVAC_WEB_GETARG
}

#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
/*
 * Modbus RTU slave configuration page, reached from a "Modbus RTU" button on
 * the Configuration menu (the same place as "MQTT").  The enable flag and the
 * three parameters are saved through the HVACModbus* console commands, which
 * apply live - no reboot.  While the slave is running a "Modbus" sticker is
 * shown on the main-page status line.
 */
#define MIEL_HVAC_WEB_MB_PAGE  "hvac_mb"

static const char miel_hvac_web_mb_form[] PROGMEM =
	"<p><label><input id='mbe' type='checkbox'%s><b>Enable Modbus RTU</b></label></p>"
	"<p><b>" D_ADDRESS "</b> (1)<br><input id='mba' placeholder='1' value='%d'></p>"
	"<p><b>Baudrate</b><br><select id='mbr'>%s</select></p>"
	"<p><b>Config</b><br><select id='mbc'>%s</select></p>";

static void
miel_hvac_web_mb_config(void)
{
	static const uint32_t bauds[] =
	    { 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200 };
	static const char cfgs[][4] =
	    { "8N1", "8E1", "8O1", "8N2", "8E2", "8O2" };
	String opts_baud;
	String opts_cfg;
	String cur_cfg;
	uint32_t cur_baud;
	unsigned int i;

	if (!HttpCheckPriviledgedAccess())
		return;

	if (Webserver->hasArg(F("save")))
	{
		String cmnd = F(D_CMND_BACKLOG "0 ");
		cmnd += F(D_CMND_MIEL_HVAC_MODBUS " ");
		cmnd += Webserver->hasArg(F("mbe")) ? F("1") : F("0");
		cmnd += AddWebCommand(PSTR(D_CMND_MIEL_HVAC_MODBUS_ADDRESS),
		    PSTR("mba"), PSTR("1"));
		cmnd += AddWebCommand(PSTR(D_CMND_MIEL_HVAC_MODBUS_BAUDRATE),
		    PSTR("mbr"), PSTR("9600"));
		cmnd += AddWebCommand(PSTR(D_CMND_MIEL_HVAC_MODBUS_CONFIG),
		    PSTR("mbc"), PSTR("8N1"));
		ExecuteWebCommand((char *)cmnd.c_str());
		HandleConfiguration();		/* applied live, back to the menu */
		return;
	}

	miel_hvac_mb_settings_clamp();
	cur_baud = (uint32_t)Settings->miel_hvac_mb_baudrate * 300;
	cur_cfg = GetSerialConfig(Settings->miel_hvac_mb_sconfig);

	for (i = 0; i < nitems(bauds); i++)
	{
		char o[32];
		snprintf_P(o, sizeof(o), PSTR("<option%s>%u</option>"),
		    (bauds[i] == cur_baud) ? " selected" : "", bauds[i]);
		opts_baud += o;
	}
	for (i = 0; i < nitems(cfgs); i++)
	{
		char o[36];
		snprintf_P(o, sizeof(o), PSTR("<option%s>%s</option>"),
		    cur_cfg.equals(cfgs[i]) ? " selected" : "", cfgs[i]);
		opts_cfg += o;
	}

	WSContentStart_P(PSTR("Modbus RTU"));
	WSContentSendStyle();
	WSContentSend_P(HTTP_FIELDSET_LEGEND, PSTR("Modbus RTU"));
	WSContentSend_P(HTTP_FORM_GET_ACTION, PSTR(MIEL_HVAC_WEB_MB_PAGE));
	WSContentSend_P(miel_hvac_web_mb_form,
	    Settings->sbflag1.miel_hvac_mb_enable ? PSTR(" checked") : PSTR(""),
	    Settings->miel_hvac_mb_address,
	    opts_baud.c_str(), opts_cfg.c_str());
	if (!PinUsed(GPIO_MIEL_HVAC_MB_RX) || !PinUsed(GPIO_MIEL_HVAC_MB_TX))
		WSContentSend_P(PSTR("<p style='width:320px;max-width:100%%'>"
		    "&#9888; The \"MiEl HVAC MB Rx\" and \"MiEl HVAC MB Tx\" GPIOs "
		    "are not assigned, so the slave cannot start.</p>"));
	WSContentSend_P(HTTP_FORM_END);
	WSContentSpaceButton(BUTTON_CONFIGURATION);
	WSContentStop();
}
#endif  /* USE_MIEL_HVAC_MODBUS_SLAVE && ESP32 */
#endif  /* USE_WEBSERVER */

/*
 * Connection negotiation: try 2400 baud then 9600 baud, sending a connect
 * packet on each non-baud tick.  Once sc_connected is set we move to the
 * normal request cycle in miel_hvac_tick().
 */

enum miel_hvac_connect_states
{
	MIEL_HVAC_CONNECT_S_2400,
	MIEL_HVAC_CONNECT_S_2400_MSG,
	MIEL_HVAC_CONNECT_S_9600,
	MIEL_HVAC_CONNECT_S_9600_MSG,
	MIEL_HVAC_CONNECT_S_COUNT,
};

static void
miel_hvac_connect(struct miel_hvac_softc *sc)
{
	TasmotaSerial *serial = sc->sc_serial;
	uint32_t baudrate;
	unsigned int state;

	state = (sc->sc_tick++ % MIEL_HVAC_CONNECT_S_COUNT);
	switch (state)
	{
	case MIEL_HVAC_CONNECT_S_2400:
		baudrate = 2400;
		break;
	case MIEL_HVAC_CONNECT_S_9600:
		baudrate = 9600;
		break;
	default:
		miel_hvac_send_connect(sc);
		return;
	}

	serial->begin(baudrate, SERIAL_8E1);
	if (serial->hardwareSerial())
		SetSerial(baudrate, TS_SERIAL_8E1);
}

static void
miel_hvac_tick(struct miel_hvac_softc *sc)
{
	static const uint8_t updates[] = {
		MIEL_HVAC_REQUEST_SETTINGS,
		MIEL_HVAC_REQUEST_STATUS,
		MIEL_HVAC_REQUEST_SETTINGS,
		MIEL_HVAC_REQUEST_ROOMTEMP,
		/* 0x04 Get Error State. Non-supporting units timeout via p_tmo. */
		MIEL_HVAC_REQUEST_ERROR,
		MIEL_HVAC_REQUEST_SETTINGS,
		MIEL_HVAC_REQUEST_TIMERS,
		MIEL_HVAC_REQUEST_SETTINGS,
		/* MUZ-GA80VA does not respond to STAGE */
		MIEL_HVAC_REQUEST_STAGE,
		MIEL_HVAC_REQUEST_SETTINGS,
		/* 0x42: Purifier, NightMode, EconoCool state. Sent with len=1
		 * (short request form). Non-supporting units timeout via p_tmo. */
		MIEL_HVAC_REQUEST_OPTIONS,
	};

	struct miel_hvac_parser *p = &sc->sc_parser;
	unsigned int i;

	if (p->p_state != MIEL_HVAC_P_START)
	{
		if (p->p_tmo)
		{
			AddLog(LOG_LEVEL_DEBUG, PSTR(MIEL_HVAC_LOGNAME ": read timeout"));
			sc->sc_parser.p_state = MIEL_HVAC_P_START;
		}
		else
		{
			p->p_tmo = 1;
			return;
		}
	}

	/* Send 0x5B 0xC9 Base Capabilities request once after connecting.
	 * sc_identified is cleared on each new connection so reconnect re-queries. */
	if (!sc->sc_identified)
	{
		miel_hvac_identify(sc);
		sc->sc_identified = true;
		return;
	}

	if (miel_hvac_update_settings_pending(sc))
	{
		struct miel_hvac_msg_update_settings *update = &sc->sc_settings_update;
		uint16_t f = update->flags;

		miel_hvac_send_update_settings(sc, update);

		/*
		 * Optimistic local apply: reflect what was just sent in
		 * sc_settings so every reader (web panel sync, Modbus registers,
		 * SENSOR) shows the intent right away instead of the pre-change
		 * state for the ~1s until the unit confirms with the next 0x62
		 * 0x02.  If the unit rejects the change its report wins on the
		 * next read.  The update and settings structs share field names.
		 */
		if (sc->sc_settings.type != 0)
		{
			struct miel_hvac_data_settings *set =
				&sc->sc_settings.data.settings;

			if (f & htons(MIEL_HVAC_SETTINGS_F_POWER))
				set->power = update->power;
			if (f & htons(MIEL_HVAC_SETTINGS_F_MODE))
				set->mode = update->mode;
			if (f & htons(MIEL_HVAC_SETTINGS_F_TEMP))
			{
				set->temp = update->temp;
				set->temp05 = update->temp05;
			}
			if (f & htons(MIEL_HVAC_SETTINGS_F_FAN))
				set->fan = update->fan;
			if (f & htons(MIEL_HVAC_SETTINGS_F_VANE))
				set->vane = update->vane;
			if (f & htons(MIEL_HVAC_SETTINGS_F_PROHIBIT))
				set->prohibit = update->prohibit;
			if (f & htons(MIEL_HVAC_SETTINGS_F_WIDEVANE))
				set->widevane = update->widevane;
			if (f & htons(MIEL_HVAC_SETTINGS_F_AIRDIRECTION))
				set->airdirection = update->airdirection;

			/*
			 * Publish the new state now.  The confirming 0x62 0x02
			 * normally equals the optimistically applied sc_settings,
			 * so miel_hvac_input_settings()'s memcmp() would not fire
			 * and HVACSettings / SENSOR would not go out until the
			 * next TelePeriod.  If the unit rejects or changes the
			 * request its report still differs and republishes.
			 */
			if (sc->sc_settings_set)
			{
				miel_hvac_publish_settings(sc);
				MqttPublishSensor();
			}
		}

		miel_hvac_init_update_settings(update);

		/* refresh settings on next tick */
		sc->sc_tick = 0;
		return;
	}

	if (sc->sc_remotetemp_update.seven)
	{
		struct miel_hvac_msg_update_remotetemp *remotetemp =
			&sc->sc_remotetemp_update;

		miel_hvac_send_update_remotetemp(sc, remotetemp);
		memset(remotetemp, 0, sizeof(*remotetemp));
		return;
	}

	if (miel_hvac_update_runstate_pending(sc))
	{
		struct miel_hvac_msg_update_runstate *runstate =
			&sc->sc_runstate_update;
		uint16_t sent_flags = runstate->flags;

		/* No optimistic apply here — Purifier/NightMode/EconoCool must
		 * reflect the unit's own confirmed state, not what we just asked
		 * for, since on some units the 0x42 read-back below never
		 * arrives and an optimistic guess would then never get
		 * corrected. Arm a pending round-trip check per option instead,
		 * only when the request actually asks for a different value
		 * than last confirmed — see sc_purifier_pending et al. */
		if ((sent_flags & htons(MIEL_HVAC_RUNSTATE_F_PURIFIER))
		    && runstate->purifier != sc->sc_options.data.options.purifier)
		{
			sc->sc_purifier_want = runstate->purifier;
			sc->sc_purifier_pending = true;
		}
		if ((sent_flags & htons(MIEL_HVAC_RUNSTATE_F_NIGHTMODE))
		    && runstate->nightmode != sc->sc_options.data.options.nightmode)
		{
			sc->sc_nightmode_want = runstate->nightmode;
			sc->sc_nightmode_pending = true;
		}
		if ((sent_flags & htons(MIEL_HVAC_RUNSTATE_F_ECONOCOOL))
		    && runstate->econocool != sc->sc_options.data.options.econocool)
		{
			sc->sc_econocool_want = runstate->econocool;
			sc->sc_econocool_pending = true;
		}

		miel_hvac_send_update_runstate(sc, runstate);
		memset(runstate, 0, sizeof(*runstate));

		/* 0x61 set-response has no value echo — immediately re-read the state
		 * packet. airdirection: 0x62 0x02; purifier/nightmode: 0x62 0x42. */
		if (sent_flags & htons(MIEL_HVAC_RUNSTATE_F_AIRDIRECTION))
			miel_hvac_request(sc, MIEL_HVAC_REQUEST_SETTINGS);
		else
			miel_hvac_request_short(sc, MIEL_HVAC_REQUEST_OPTIONS);
		return;
	}

	i = (sc->sc_tick++ % nitems(updates));

	/* 0x42 uses short request form (len=1). cap_run_state is not a
	 * reliable predictor of 0x42 support (undocumented per mUART,
	 * observed both true and false) so it is always polled here. */
	if (updates[i] == MIEL_HVAC_REQUEST_OPTIONS)
		miel_hvac_request_short(sc, updates[i]);
	else
		miel_hvac_request(sc, updates[i]);
}

/*********************************************************************************************\
 * Home Assistant MQTT Discovery
 *
 * Publishes a single retained "climate" config exposing everything: mode,
 * current/target temperature, fan, action, vertical swing, horizontal
 * swing/widevane and air direction (as a preset). Uses HA's full,
 * non-abbreviated config keys throughout (the same schema as the YAML
 * "climate:" platform config) rather than the short "avty_t"-style
 * abbreviations, since not all of the keys used here (notably
 * swing_horizontal_mode_*, a newer addition) have a documented short form.
 *
 * Fan speed is capability-driven: Auto follows cap_fan_auto, Quiet is only
 * offered once the C9 Base Capabilities response confirms 5 fan speeds
 * (fan_count == 5, same threshold SetFanSpeed itself enforces), and
 * numbered speeds are capped to the reported fan count. AirDirection
 * presets are exposed only after a vertical vane and i-See support are
 * known.
 * Swing controls and state/command values use capitalized/spaced HA labels
 * mapped to the lower_snake_case values used by MiELHVAC commands/SENSOR JSON.
 *
 * This payload does not fit under Tasmota's default MQTT_MAX_PACKET_SIZE
 * (1200 bytes), my_user_config.h raises it to 4096 whenever USE_MIEL_HVAC
 * is defined, so other drivers/builds keep the smaller default. A
 * driver alone cannot do this itself -- by the time this file is reached,
 * all .ino files are concatenated (alphabetically, per subdirectory) into
 * one translation unit, and xdrv_02_9_mqtt.ino has already read the macro
 * to size the MQTT client's buffer.
 *
 * Republished whenever MQTT (re)connects, and again once C9 capabilities
 * arrive or i-See is first observed, so fan/preset modes catch up to the
 * unit's actual capabilities without a reconnect. SetOption19 enables (0,
 * default) or disables (1) it, same as the rest of Tasmota's HA discovery.
 *
 * "I-See" (widevane 0x80) is a read-back of the unit's i-See auto-tracking
 * sub-mode -- it is engaged via AirDirection (the preset), not by sending
 * SwingH="I-See" directly, and only exists on units with an i-See sensor.
 * So it's listed as a swing_horizontal_modes option (and mapped in its
 * templates) only while the unit reports i-See control as active.
\*********************************************************************************************/
/* Ordered left-to-right by physical vane position, then the non-positional
 * extras, matching miel_hvac_widevane_map. */
static const char miel_hvac_swingh_modes_isee[] PROGMEM =
	"[\"Left\",\"Left Middle\",\"Left Center\",\"Center\",\"Right Center\",\"Right Middle\",\"Right\",\"Split\",\"Swing\",\"I-See\"]";
static const char miel_hvac_swingh_modes_noisee[] PROGMEM =
	"[\"Left\",\"Left Middle\",\"Left Center\",\"Center\",\"Right Center\",\"Right Middle\",\"Right\",\"Split\",\"Swing\"]";

static const char miel_hvac_swingh_state_tpl_isee[] PROGMEM =
	"{{ {'left':'Left','left_middle':'Left Middle','left_center':'Left Center','center':'Center','right_center':'Right Center','right_middle':'Right Middle','right':'Right','split':'Split','swing':'Swing','isee':'I-See'}.get(value_json.MiElHVAC.SwingH, 'Center') }}";
/* "None" clears the selection in Home Assistant, I-See is not listed here */
static const char miel_hvac_swingh_state_tpl_noisee[] PROGMEM =
	"{{ {'left':'Left','left_middle':'Left Middle','left_center':'Left Center','center':'Center','right_center':'Right Center','right_middle':'Right Middle','right':'Right','split':'Split','swing':'Swing','isee':'None'}.get(value_json.MiElHVAC.SwingH, 'Center') }}";

static const char miel_hvac_swingh_cmd_tpl_isee[] PROGMEM =
	"{{ {'Left':'left','Left Middle':'left_middle','Left Center':'left_center','Center':'center','Right Center':'right_center','Right Middle':'right_middle','Right':'right','Split':'split','Swing':'swing','I-See':'isee'}[value] }}";
static const char miel_hvac_swingh_cmd_tpl_noisee[] PROGMEM =
	"{{ {'Left':'left','Left Middle':'left_middle','Left Center':'left_center','Center':'center','Right Center':'right_center','Right Middle':'right_middle','Right':'right','Split':'split','Swing':'swing'}[value] }}";

/*
 * Purifier / NightMode / EconoCool as separate Home Assistant MQTT switch
 * entities -- climate has no slot for arbitrary on/off toggles. Each is
 * only published once its own round-trip-confirmed flag is set, same as
 * the SENSOR JSON (miel_hvac_append_settings_json()) and the web panel,
 * both of which gate on these per-feature flags rather than the
 * unreliable cap_run_state bit. Called only when discovery is enabled,
 * the SetOption19-disabled path clears all three unconditionally instead.
 */
static void
miel_hvac_hass_discovery_switch(const char *dev_id, const char *base_topic,
	const char *esc_devname, const char *object_suffix, const char *name,
	const char *json_key, const char *cmnd_name, bool confirmed)
{
	char object_id[24];
	char stopic[TOPSZ];
	char cmnd_topic[TOPSZ];

	snprintf_P(object_id, sizeof(object_id), PSTR("%s_%s"), dev_id, object_suffix);
	snprintf_P(stopic, sizeof(stopic), PSTR("homeassistant/switch/%s/config"), object_id);

	if (!confirmed)
	{
		/* Not (yet) confirmed on this unit: clear any previously retained
		 * config -- it may have been published before a firmware update
		 * added the confirmed-flag gating, or the unit may just not have
		 * answered a Set Run State round trip for this feature yet. */
		ResponseClear();
		MqttPublish(stopic, true);
		return;
	}

	GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, cmnd_name);
	Response_P(PSTR(
		"{\"~\":\"%s\","
		"\"name\":\"%s\","
		"\"unique_id\":\"%s\","
		"\"availability_topic\":\"~LWT\","
		"\"payload_available\":\"" MQTT_LWT_ONLINE "\","
		"\"payload_not_available\":\"" MQTT_LWT_OFFLINE "\","
		"\"state_topic\":\"~SENSOR\","
		"\"value_template\":\"{{value_json.MiElHVAC.%s}}\","
		"\"command_topic\":\"%s\","
		"\"payload_on\":\"on\","
		"\"payload_off\":\"off\","
		"\"device\":{\"identifiers\":[\"%s\"],\"name\":\"%s\",\"model\":\"MiELHVAC\",\"sw_version\":\"%s\",\"manufacturer\":\"Tasmota\"}}"),
		base_topic, name, object_id, json_key, cmnd_topic,
		dev_id, esc_devname, TasmotaGlobal.version);

	MqttPublish(stopic, true);
}

static void
miel_hvac_hass_discovery(struct miel_hvac_softc *sc)
{
	char dev_id[9];
	char object_id[16];
	char stopic[TOPSZ];
	char base_topic[TOPSZ];
	char cmnd_topic[TOPSZ];
	bool caps_valid = sc->sc_caps.sc_caps_valid;
	bool widevane_capable = sc->sc_has_widevane;
	bool isee_capable = caps_valid && sc->sc_caps.cap_vane_v
	    && widevane_capable && sc->sc_has_isee;
	bool swingh_isee = isee_capable && sc->sc_isee_control;
	PGM_P swingh_modes = swingh_isee ? miel_hvac_swingh_modes_isee : miel_hvac_swingh_modes_noisee;
	PGM_P swingh_state_tpl = swingh_isee ? miel_hvac_swingh_state_tpl_isee : miel_hvac_swingh_state_tpl_noisee;
	PGM_P swingh_cmd_tpl = swingh_isee ? miel_hvac_swingh_cmd_tpl_isee : miel_hvac_swingh_cmd_tpl_noisee;
	uint8_t fan_count = miel_hvac_get_fan_count(sc);
	bool fan_count_known = caps_valid && (fan_count > 0);
	bool fan_auto_capable = !caps_valid || sc->sc_caps.cap_fan_auto;
	bool fan_quiet_capable = fan_count_known && (fan_count >= 5);
	uint8_t max_numbered_fan = fan_count_known ? ((fan_count > 4) ? 4 : fan_count) : 4;

	/* Build the Home Assistant fan mode list from the capabilities reported
	 * by the indoor unit. Auto is included only when cap_fan_auto is set;
	 * numbered speeds are capped to the C9-reported fan count. Quiet is
	 * only offered once the unit is confirmed to have 5 fan speeds
	 * (fan_count == 5), the same threshold the SetFanSpeed command itself
	 * already enforces -- on units that report fewer, Quiet either doesn't
	 * exist or can't be told apart from fan speed 1. Until fan
	 * capabilities are known, conservatively expose Auto + 1..4. */
	String fan_modes = "[";
	bool fan_first = true;
	if (fan_auto_capable)
	{
		fan_modes += "\"Auto\"";
		fan_first = false;
	}
	if (fan_quiet_capable)
	{
		if (!fan_first) fan_modes += ',';
		fan_modes += "\"Quiet\"";
		fan_first = false;
	}
	for (uint8_t i = 1; i <= max_numbered_fan; i++)
	{
		if (!fan_first) fan_modes += ',';
		fan_modes += "\"";
		fan_modes += (char)('0' + i);
		fan_modes += "\"";
		fan_first = false;
	}
	fan_modes += ']';

	/* Device (not entity) name -- Tasmota's "Device Name" setting, so the
	 * device page in HA shows it instead of falling back to the topic/IP. */
	String esc_devname = EscapeJSONString(SettingsText(SET_DEVICENAME));

	snprintf_P(dev_id, sizeof(dev_id), PSTR("%06X"), ESP_getChipId());
	snprintf_P(object_id, sizeof(object_id), PSTR("%s_hvac"), dev_id);
	snprintf_P(stopic, sizeof(stopic), PSTR("homeassistant/climate/%s/config"), object_id);

	if (Settings->flag.hass_discovery)
	{
		/* SetOption19 1 - discovery disabled: clear any previously retained
		 * config for the climate entity and every separate entity below. */
		ResponseClear();
		MqttPublish(stopic, true);

		snprintf_P(object_id, sizeof(object_id), PSTR("%s_prohibit"), dev_id);
		snprintf_P(stopic, sizeof(stopic), PSTR("homeassistant/select/%s/config"), object_id);
		MqttPublish(stopic, true);

		static const char *const swsuffix[] = { "purifier", "nightmode", "econocool" };
		for (size_t i = 0; i < nitems(swsuffix); i++)
		{
			snprintf_P(object_id, sizeof(object_id), PSTR("%s_%s"), dev_id, swsuffix[i]);
			snprintf_P(stopic, sizeof(stopic), PSTR("homeassistant/switch/%s/config"), object_id);
			MqttPublish(stopic, true);
		}
		return;
	}

	/* "~" - shared topic prefix, expanded by HA wherever "~" appears in a
	 * topic string. Both tele/<topic>/SENSOR and tele/<topic>/LWT share it. */
	GetTopic_P(base_topic, TELE, TasmotaGlobal.mqtt_topic, PSTR(""));

	GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, PSTR(D_CMND_MIEL_HVAC_SETTEMP));
	Response_P(PSTR(
		"{\"~\":\"%s\","
		"\"name\":null,"
		"\"unique_id\":\"%s\","
		"\"availability_topic\":\"~LWT\","
		"\"payload_available\":\"" MQTT_LWT_ONLINE "\","
		"\"payload_not_available\":\"" MQTT_LWT_OFFLINE "\","
		"\"current_temperature_topic\":\"~SENSOR\","
		"\"current_temperature_template\":\"{{value_json.MiElHVAC.RoomTemperature}}\","
		"\"temperature_state_topic\":\"~SENSOR\","
		"\"temperature_state_template\":\"{{value_json.MiElHVAC.SetTemperature}}\","
		"\"temperature_command_topic\":\"%s\","
		"\"temperature_unit\":\"%c\","
		"\"precision\":0.5,\"temp_step\":0.5,"
		"\"min_temp\":%d,\"max_temp\":%d,"
		"\"modes\":[\"off\",\"heat\",\"dry\",\"cool\",\"fan_only\",\"auto\"],"
		"\"mode_state_topic\":\"~SENSOR\","
		"\"mode_state_template\":\"{{value_json.MiElHVAC.HAMode}}\","
		"\"mode_command_topic\":\""),
		base_topic, object_id, cmnd_topic, TempUnit(),
		MIEL_HVAC_SETTINGS_TEMP_MIN, MIEL_HVAC_SETTINGS_TEMP_MAX);

	GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, PSTR(D_CMND_MIEL_HVAC_SETHAMODE));
	const char *fan_auto_state = fan_auto_capable ? "Auto" : "1";
	const char *fan_quiet_state = fan_quiet_capable ? "Quiet" : "1";
	ResponseAppend_P(PSTR("%s\","
		"\"action_topic\":\"~SENSOR\","
		"\"action_template\":\"{{value_json.MiElHVAC.HAAction}}\","
		"\"fan_modes\":%s,"
		"\"fan_mode_state_topic\":\"~SENSOR\","
		"\"fan_mode_state_template\":\"{{ {'auto':'%s','quiet':'%s','1':'1','2':'2','3':'3','4':'4'}.get(value_json.MiElHVAC.FanSpeed, '%s') }}\","
		"\"fan_mode_command_topic\":\""), cmnd_topic, fan_modes.c_str(),
		fan_auto_state, fan_quiet_state, fan_auto_state);

	GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, PSTR(D_CMND_MIEL_HVAC_SETFANSPEED));
	const char *fan_quiet_cmd_entry = fan_quiet_capable ? "'Quiet':'quiet'," : "";
	ResponseAppend_P(PSTR("%s\","
		"\"fan_mode_command_template\":\"{{ {'Auto':'auto',%s'1':'1','2':'2','3':'3','4':'4'}[value] }}\","
		"\"swing_modes\":[\"Auto\",\"Up\",\"Up Middle\",\"Center\",\"Down Middle\",\"Down\",\"Swing\"],"
		"\"swing_mode_state_topic\":\"~SENSOR\","
		"\"swing_mode_state_template\":\"{{ {'auto':'Auto','up':'Up','up_middle':'Up Middle','center':'Center','down_middle':'Down Middle','down':'Down','swing':'Swing'}.get(value_json.MiElHVAC.SwingV, 'Auto') }}\","
		"\"swing_mode_command_topic\":\""), cmnd_topic, fan_quiet_cmd_entry);

	GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, PSTR(D_CMND_MIEL_HVAC_SETSWINGV));
	ResponseAppend_P(PSTR("%s\","
		"\"swing_mode_command_template\":\"{{ {'Auto':'auto','Up':'up','Up Middle':'up_middle','Center':'center','Down Middle':'down_middle','Down':'down','Swing':'swing'}[value] }}\""),
		cmnd_topic);

	/* Horizontal swing is advertised by default.  Because C9 has no reliable
	 * horizontal-vane capability bit, it is removed only after a real requested
	 * position change is positively rejected by genuine CN105 read-back. */
	if (widevane_capable)
	{
		ResponseAppend_P(PSTR(","
			"\"swing_horizontal_modes\":%s,"
			"\"swing_horizontal_mode_state_topic\":\"~SENSOR\","
			"\"swing_horizontal_mode_state_template\":\"%s\","
			"\"swing_horizontal_mode_command_topic\":\""),
			swingh_modes, swingh_state_tpl);

		GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, PSTR(D_CMND_MIEL_HVAC_SETSWINGH));
		ResponseAppend_P(PSTR("%s\","
			"\"swing_horizontal_mode_command_template\":\"%s\""),
			cmnd_topic, swingh_cmd_tpl);
	}

	/* AirDirection is meaningful only on units with a vertical vane and an
	 * observed i-See sensor.  Omit the entire preset-mode capability from
	 * MQTT discovery on units that do not support it. */
	if (isee_capable && sc->sc_isee_control)
	{
		ResponseAppend_P(PSTR(","
			"\"preset_modes\":[\"Even\",\"Direct\",\"Indirect\",\"Off\"],"
			"\"preset_mode_state_topic\":\"~SENSOR\","
			"\"preset_mode_value_template\":\"{{ {'even':'Even','direct':'Direct','indirect':'Indirect','off':'Off'}.get(value_json.MiElHVAC.AirDirection, 'Off') }}\","
			"\"preset_mode_command_topic\":\""));

		GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, PSTR(D_CMND_MIEL_HVAC_SETAIRDIRECTION));
		ResponseAppend_P(PSTR("%s\","
			"\"preset_mode_command_template\":\"{{ {'Even':'even','Direct':'direct','Indirect':'indirect','Off':'off'}[value] }}\""),
			cmnd_topic);
	}

	ResponseAppend_P(PSTR(","
		"\"device\":{\"identifiers\":[\"%s\"],\"name\":\"%s\",\"model\":\"MiELHVAC\",\"sw_version\":\"%s\",\"manufacturer\":\"Tasmota\"}}"),
		dev_id, esc_devname.c_str(), TasmotaGlobal.version);

	MqttPublish(stopic, true);

	/* Prohibit / remote-control lock as a separate Home Assistant MQTT
	 * select entity -- climate has no native lockout concept. Options and
	 * labels mirror the web panel's Prohibit dropdown; the same device
	 * identifier as the climate entity keeps both on one HA device page.
	 *
	 * entity_category "config" is deliberate: it is a device-lockout
	 * setting, not a primary control, so HA is correct to keep it off the
	 * Area dashboard's auto-generated card even once an Area is assigned --
	 * that is standard behavior for config/diagnostic entities, not a bug.
	 * It stays reachable from the device page and from Settings > Areas.
	 * Drop this line if a visible Area-card entity is wanted instead. */
	snprintf_P(object_id, sizeof(object_id), PSTR("%s_prohibit"), dev_id);
	snprintf_P(stopic, sizeof(stopic), PSTR("homeassistant/select/%s/config"), object_id);
	GetTopic_P(cmnd_topic, CMND, TasmotaGlobal.mqtt_topic, PSTR(D_CMND_MIEL_HVAC_SETPROHIBIT));

	Response_P(PSTR(
		"{\"~\":\"%s\","
		"\"name\":\"Prohibit\","
		"\"unique_id\":\"%s\","
		"\"entity_category\":\"config\","
		"\"availability_topic\":\"~LWT\","
		"\"payload_available\":\"" MQTT_LWT_ONLINE "\","
		"\"payload_not_available\":\"" MQTT_LWT_OFFLINE "\","
		"\"options\":[\"Off\",\"Power\",\"Mode\",\"Mode Power\",\"Temp\",\"Temp Power\",\"Temp Mode\",\"All\"],"
		"\"state_topic\":\"~SENSOR\","
		"\"value_template\":\"{{ {'off':'Off','power':'Power','mode':'Mode','mode_power':'Mode Power','temp':'Temp','temp_power':'Temp Power','temp_mode':'Temp Mode','all':'All'}.get(value_json.MiElHVAC.Prohibit, 'Off') }}\","
		"\"command_topic\":\"%s\","
		"\"command_template\":\"{{ {'Off':'off','Power':'power','Mode':'mode','Mode Power':'mode_power','Temp':'temp','Temp Power':'temp_power','Temp Mode':'temp_mode','All':'all'}[value] }}\","
		"\"device\":{\"identifiers\":[\"%s\"],\"name\":\"%s\",\"model\":\"MiELHVAC\",\"sw_version\":\"%s\",\"manufacturer\":\"Tasmota\"}}"),
		base_topic, object_id, cmnd_topic, dev_id, esc_devname.c_str(), TasmotaGlobal.version);

	MqttPublish(stopic, true);

	miel_hvac_hass_discovery_switch(dev_id, base_topic, esc_devname.c_str(),
		PSTR("purifier"), PSTR("Purifier"), PSTR("Purifier"),
		PSTR(D_CMND_MIEL_HVAC_SETPURIFY), sc->sc_purifier_confirmed);
	miel_hvac_hass_discovery_switch(dev_id, base_topic, esc_devname.c_str(),
		PSTR("nightmode"), PSTR("Night Mode"), PSTR("NightMode"),
		PSTR(D_CMND_MIEL_HVAC_SETNIGHTMODE), sc->sc_nightmode_confirmed);
	miel_hvac_hass_discovery_switch(dev_id, base_topic, esc_devname.c_str(),
		PSTR("econocool"), PSTR("EconoCool"), PSTR("EconoCool"),
		PSTR(D_CMND_MIEL_HVAC_SETECONOCOOL), sc->sc_econocool_confirmed);
}

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/
static const char miel_hvac_cmnd_names[] PROGMEM =
	"|" D_CMND_MIEL_HVAC_SETFANSPEED
	"|" D_CMND_MIEL_HVAC_SETMODE
	"|" D_CMND_MIEL_HVAC_SETHAMODE
	"|" D_CMND_MIEL_HVAC_SETTEMP
	"|" D_CMND_MIEL_HVAC_SETSWINGV
	"|" D_CMND_MIEL_HVAC_SETSWINGH
	"|" D_CMND_MIEL_HVAC_SETAIRDIRECTION
	"|" D_CMND_MIEL_HVAC_SETPROHIBIT
	"|" D_CMND_MIEL_HVAC_SETPURIFY
	"|" D_CMND_MIEL_HVAC_SETNIGHTMODE
	"|" D_CMND_MIEL_HVAC_SETECONOCOOL
	"|" D_CMND_MIEL_HVAC_REMOTETEMP
	"|" D_CMND_MIEL_HVAC_REMOTETEMP_CLEAR_TIME
	"|" D_CMND_MIEL_HVAC_SEND_COMMAND
#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
	"|" D_CMND_MIEL_HVAC_MODBUS
	"|" D_CMND_MIEL_HVAC_MODBUS_ADDRESS
	"|" D_CMND_MIEL_HVAC_MODBUS_BAUDRATE
	"|" D_CMND_MIEL_HVAC_MODBUS_CONFIG
#endif
#ifdef MIEL_HVAC_DEBUG
	"|HVACRequest"
	"|HVACProbeRunState"
#endif
	;

static void (*const miel_hvac_cmnds[])(void) PROGMEM = {
	&miel_hvac_cmnd_setfanspeed,
	&miel_hvac_cmnd_setmode,
	&miel_hvac_cmnd_sethamode,
	&miel_hvac_cmnd_settemp,
	&miel_hvac_cmnd_setvane,
	&miel_hvac_cmnd_setwidevane,
	&miel_hvac_cmnd_setairdirection,
	&miel_hvac_cmnd_setprohibit,
	&miel_hvac_cmnd_setpurify,
	&miel_hvac_cmnd_setnightmode,
	&miel_hvac_cmnd_seteconocool,
	&miel_hvac_cmnd_remotetemp,
	&miel_hvac_cmnd_remotetemp_auto_clear_time,
	&miel_hvac_cmnd_send_command,
#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
	&miel_hvac_cmnd_modbus,
	&miel_hvac_cmnd_modbus_address,
	&miel_hvac_cmnd_modbus_baudrate,
	&miel_hvac_cmnd_modbus_config,
#endif
#ifdef MIEL_HVAC_DEBUG
	&miel_hvac_cmnd_request,
	&miel_hvac_cmnd_proberunstate,
#endif
};

bool Xdrv44(uint32_t function)
{
	if (function == FUNC_PRE_INIT)
	{
		miel_hvac_pre_init();
		return false;
	}
	struct miel_hvac_softc *sc = miel_hvac_sc;
	if (sc == NULL)
		return false;

	switch (function)
	{
	case FUNC_LOOP:
		miel_hvac_loop(sc);
#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
		if (sc->sc_mb != nullptr)
			miel_hvac_mb_loop(sc);
#endif
		break;
	case FUNC_SET_DEVICE_POWER:
		return miel_hvac_cmnd_setpower(sc);
	case FUNC_EVERY_250_MSECOND:
		if (sc->sc_connected)
			miel_hvac_tick(sc);
		else
			miel_hvac_connect(sc);
		break;
	/* Auto-clear the remote temperature override after timeout. */
	case FUNC_EVERY_50_MSECOND:
		 break;
	case FUNC_EVERY_100_MSECOND:
		 break;
	case FUNC_EVERY_200_MSECOND:
	     break;
	case FUNC_EVERY_SECOND:
		if (sc->sc_remotetemp_active &&
			millis() - sc->sc_remotetemp_last_call_time > sc->sc_remotetemp_auto_clear_time)
		{
			miel_hvac_remotetemp_auto_clear();
		}
		break;
	case FUNC_JSON_APPEND:
		miel_hvac_sensor(sc);
		break;
#ifdef USE_WEBSERVER
	case FUNC_WEB_SENSOR:
		miel_hvac_web_sensor(sc);
		break;
	case FUNC_WEB_ADD_MAIN_BUTTON:
		miel_hvac_web_panel(sc);
		break;
	case FUNC_WEB_GET_ARG:
		miel_hvac_web_getarg();
		break;
#if defined(USE_MIEL_HVAC_MODBUS_SLAVE) && defined(ESP32)
	case FUNC_WEB_ADD_BUTTON:
		WSContentSend_P(HTTP_FORM_BUTTON, PSTR(MIEL_HVAC_WEB_MB_PAGE),
		    PSTR("Modbus RTU"));
		break;
	case FUNC_WEB_ADD_HANDLER:
		WebServer_on(PSTR("/" MIEL_HVAC_WEB_MB_PAGE), miel_hvac_web_mb_config);
		break;
#ifdef USE_WEB_STATUS_LINE
	case FUNC_WEB_STATUS_RIGHT:
		if (sc->sc_mb != nullptr)
			WSContentStatusSticker(PSTR("Modbus"));
		break;
#endif
#endif
#endif
	case FUNC_AFTER_TELEPERIOD:
		if (sc->sc_settings_set)
			miel_hvac_publish_settings(sc);
		break;
	case FUNC_MQTT_SUBSCRIBE:
		miel_hvac_hass_discovery(sc);
		break;
	case FUNC_COMMAND:
		return DecodeCommand(miel_hvac_cmnd_names, miel_hvac_cmnds);
	case FUNC_ACTIVE:
		return true;
	}

	return false;
}

#endif // USE_MIEL_HVAC
