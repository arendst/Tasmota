#!/usr/bin/env python3
"""Host regression checks for Sonoff SPM power reporting and grouped polling.

Run with a native C++ compiler (CXX overrides c++). Use --hatasmota
to replay the firmware payload with HATasmota 0.11.0 installed.
"""
import asyncio
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
from types import SimpleNamespace

DRIVER = (Path(__file__).resolve().parents[1] / "tasmota" /
          "tasmota_xdrv_driver" / "xdrv_86_esp32_sonoff_spm.ino")

STUBS = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#define PSTR(s) s
#define snprintf_P snprintf
#define D_JSON_ACTIVE_POWERUSAGE "ActivePower"
#define D_RSLT_SENSOR "SENSOR"
#define TASM_FILE_DRIVER "/.drvset%03d"
#define USE_UFILESYS
constexpr int TOPSZ = 151;
constexpr int TIMESZ = 100;
constexpr int TELE = 2;
constexpr int SSPM_MAX_MODULES = 8;
constexpr int SSPM_TOTAL_MODULES = 32;
constexpr int SPM_DISPLAY_TABS = 2;
constexpr int XDRV_86 = 86;
constexpr int LOG_LEVEL_DEBUG = 3;
constexpr int LOG_LEVEL_INFO = 2;
using power_t = uint32_t;
"""

DRIVER_STUBS = r"""
struct {
  tSspmSettings Settings;
  uint32_t power_centiwatts[32], reported_power_centiwatts[32];
  power_t power_valid, reported_power_valid;
  uint16_t power_mqtt_connection;
  uint8_t module_max = 8, allow_updates;
  bool power_frame_ready;
  uint8_t grouped_requested, grouped_received, grouped_first_relay;
  bool grouped_pending;
  uint8_t get_energy_relay, next_interleaved_total;
  int8_t get_energy_relay_focus;
  uint16_t last_totals;
  bool interleaved_totals_pending, total_sent_at_boundary;
  float current[8][4], voltage[8][4], active_power[8][4];
  float reactive_power[8][4], apparent_power[8][4], power_factor[8][4];
} driver, *Sspm = &driver;
struct {
  uint32_t devices_present = 32;
  power_t power = UINT32_MAX;
  const char* mqtt_topic = "meter";
} TasmotaGlobal;
struct {
  struct { bool mqtt_enabled = true; } flag;
  struct { uint32_t time_format; } flag2;
  struct { uint32_t sspm_display; } sbflag1;
} config, *Settings = &config;
struct { int32_t payload; } XdrvMailbox;
uint8_t frame[92];
uint8_t *SspmBuffer = frame;
bool connected = true, send_ok = true;
uint16_t connection = 1;
unsigned sent = 0, acked = 0;
std::string payload;

uint32_t command_result, request_relay;
unsigned power_requests, total_requests, settings_writes;
bool settings_exist;
tSspmSettings saved_settings;

void ResponseCmndNumber(uint32_t value) { command_result = value; }
void SSPMSetLock(uint32_t seconds) { assert(seconds == 4); }
void SSPMSendGetEnergy(uint32_t relay) { power_requests++; request_relay = relay; }
void SSPMSendGetEnergyTotal(uint32_t relay) { total_requests++; request_relay = relay; }
void AddLog(int, const char*, ...) {}
void TfsDeleteFile(const char*) { settings_exist = false; }
bool TfsLoadFile(const char*, uint8_t* data, size_t size) {
  if (!settings_exist) { return false; }
  assert(size == sizeof(saved_settings));
  memcpy(data, &saved_settings, size);
  return true;
}
bool TfsSaveFile(const char*, const uint8_t* data, size_t size) {
  assert(size == sizeof(saved_settings));
  memcpy(&saved_settings, data, size);
  settings_writes++;
  settings_exist = true;
  return true;
}
uint32_t GetCfgCrc32(const uint8_t* data, size_t size) {
  uint32_t value = 0;
  for (size_t i = 0; i < size; i++) { value = (value * 31) + data[i]; }
  return value;
}
void Xdrv86SettingsSave();
bool MqttIsConnected() { return connected; }
uint16_t MqttConnectCount() { return connection; }
void GetTopic_P(char* topic, int prefix, const char* device, const char* suffix) {
  assert(prefix == TELE);
  snprintf(topic, TOPSZ, "site/%s/tele/%s", device, suffix);
}
bool MqttPublishLib(const char* topic, const uint8_t* data, unsigned size, bool retain) {
  assert(std::string(topic) == "site/meter/tele/SENSOR" && !retain);
  if (sent == 6) { assert(acked == 4); }
  if (!send_ok) { return false; }
  sent++;
  payload.assign(reinterpret_cast<const char*>(data), size);
  return true;
}
void SSPMSendAck(uint32_t sequence) { assert(sequence == 42); acked++; }
int SSPMGetModuleNumberFromMapIfFound(uint32_t id) { return id == 0x1234 ? 7 : -1; }
float SSPMGetValue(const uint8_t *data) { return ((data[0] << 8) | data[1]) + data[2] / 100.0f; }

char* ResponseGetTime(uint32_t, char* output) {
  return strcpy(output, "{\"Time\":\"2000-01-01T00:00:00\"");
}
"""

CHECKS = r"""
void CheckGroupedSettings() {
  Xdrv86SettingsLoad(false);
  assert(Sspm->Settings.flag.grouped == 0);

  saved_settings = Sspm->Settings;
  saved_settings.version = 0x0105;
  saved_settings.power_delta = 123;
  saved_settings.flag.grouped = 1;  // Formerly reserved bit in old settings.
  settings_exist = true;
  Xdrv86SettingsLoad(false);
  assert(Sspm->Settings.flag.grouped == 0 && Sspm->Settings.power_delta == 123);

  XdrvMailbox.payload = 1;
  const unsigned before = settings_writes;
  CmndSSPMGrouped();
  assert(command_result == 1 && settings_writes == before + 1);
  CmndSSPMGrouped();
  assert(settings_writes == before + 1);
  Xdrv86SettingsLoad(false);
  assert(Sspm->Settings.flag.grouped == 1 && Sspm->Settings.power_delta == 123);

  XdrvMailbox.payload = 0;
  CmndSSPMGrouped();
  Xdrv86SettingsLoad(false);
  assert(command_result == 0 && Sspm->Settings.flag.grouped == 0);
  Xdrv86SettingsLoad(true);
}

void CheckGroupedScheduling() {
  Sspm->Settings.flag.grouped = 1;
  TasmotaGlobal.devices_present = 8;
  TasmotaGlobal.power = 0x51;
  Sspm->interleaved_totals_pending = true;
  Sspm->get_energy_relay = 2;
  assert(!SSPMScheduleInterleavedTotal());
  Sspm->get_energy_relay = 3;
  assert(SSPMScheduleInterleavedTotal() && request_relay == 0);
  assert(!SSPMScheduleInterleavedTotal() && total_requests == 1);
  Sspm->get_energy_relay = 7;
  Sspm->total_sent_at_boundary = false;
  assert(SSPMScheduleInterleavedTotal() && request_relay == 4);
  Sspm->total_sent_at_boundary = false;
  assert(SSPMScheduleInterleavedTotal() && request_relay == 6);
  Sspm->total_sent_at_boundary = false;
  assert(!SSPMScheduleInterleavedTotal() && total_requests == 3 && !Sspm->interleaved_totals_pending);

  Sspm->grouped_pending = true;
  Sspm->grouped_first_relay = 4;
  Sspm->grouped_received = 4;  // First powered channel was missing.
  assert(SSPMRetryFirstGroupedRelay() && request_relay == 4);
  assert(!SSPMRetryFirstGroupedRelay() && power_requests == 1);

  Sspm->Settings.flag.grouped = 0;
  Sspm->interleaved_totals_pending = true;
  assert(!SSPMScheduleInterleavedTotal() && Sspm->last_totals > 1200);
  TasmotaGlobal.devices_present = 32;
  TasmotaGlobal.power = UINT32_MAX;
}

int main() {
  CheckGroupedSettings();
  CheckGroupedScheduling();
  SSPMPublishActivePower();
  assert(sent == 0);

  SSPMRecordActivePower(0, 0);
  SSPMPublishActivePower();
  assert(sent == 0);  // Factory default is disabled.

  XdrvMailbox.payload = 1;
  CmndSSPMPowerDelta();
  assert(Sspm->Settings.power_delta == 1);
  SSPMPublishActivePower();
  assert(sent == 1);  // An initial valid zero is reportable.
  SSPMPublishActivePower();
  assert(sent == 1);
  SSPMRecordActivePower(0, 1);
  SSPMPublishActivePower();
  assert(sent == 2);
  SSPMRecordActivePower(0, 0);
  SSPMPublishActivePower();
  assert(sent == 3);

  XdrvMailbox.payload = 100;
  CmndSSPMPowerDelta();
  XdrvMailbox.payload = 65536;
  CmndSSPMPowerDelta();
  assert(Sspm->Settings.power_delta == 100);
  SSPMRecordActivePower(0, 80);
  SSPMPublishActivePower();
  assert(sent == 4);  // Zero transition overrides the threshold.
  SSPMRecordActivePower(0, 179);
  SSPMPublishActivePower();
  assert(sent == 4);
  SSPMRecordActivePower(0, 180);
  send_ok = false;
  SSPMPublishActivePower();
  assert(sent == 4 && Sspm->reported_power_centiwatts[0] == 80);
  send_ok = true;
  SSPMPublishActivePower();
  assert(sent == 5 && Sspm->reported_power_centiwatts[0] == 180);

  connected = false;
  SSPMRecordActivePower(0, 181);
  SSPMPublishActivePower();
  assert(sent == 5);
  connected = true;
  connection++;
  SSPMPublishActivePower();
  assert(sent == 6 && Sspm->reported_power_centiwatts[0] == 181);
  SSPMPublishActivePower();
  assert(sent == 6);

  // Two records for the last module with a gap between the selected channels.
  frame[19] = 0x12;
  frame[20] = 0x34;
  frame[31] = 0x09;
  frame[38] = 123;
  frame[39] = 45;
  frame[52] = 1;
  frame[53] = 2;
  SSPMProcessEnergyResult(41, 42);
  assert(acked == 1 && sent == 6);  // Truncated payload.
  frame[20] = 0;
  SSPMProcessEnergyResult(42, 42);
  assert(acked == 2 && sent == 6);  // Unknown module.
  frame[20] = 0x34;
  frame[39] = 100;
  frame[53] = 100;
  SSPMProcessEnergyResult(42, 42);
  assert(acked == 3 && sent == 6);  // Invalid fractional bytes.
  frame[39] = 45;
  frame[53] = 2;
  Sspm->grouped_pending = true;
  Sspm->grouped_first_relay = 28;
  Sspm->grouped_requested = 0x09;
  Sspm->grouped_received = 0;
  SSPMProcessEnergyResult(42, 42);
  assert(Sspm->grouped_received == 0x09);
  assert(acked == 4 && sent == 6 && Sspm->power_frame_ready);
  SSPMPublishActivePower();  // Serial input has been drained.
  assert(acked == 4 && sent == 7 && Sspm->allow_updates);
  SSPMProcessEnergyResult(42, 42);
  SSPMPublishActivePower();
  assert(acked == 5 && sent == 7);  // No duplicate for repeated frames.
  const std::string partial = payload;

  XdrvMailbox.payload = 0;
  CmndSSPMPowerDelta();
  for (uint32_t relay = 0; relay < 32; relay++) { SSPMRecordActivePower(relay, 6553599); }
  SSPMPublishActivePower();
  assert(sent == 7);
  XdrvMailbox.payload = 65535;
  CmndSSPMPowerDelta();
  SSPMPublishActivePower();
  const std::string value = "65535.99";
  std::string full = value;
  for (unsigned relay = 1; relay < 32; relay++) { full += "," + value; }
  assert(sent == 8 && payload.ends_with(full + "]}}"));
  puts(partial.c_str());
}
"""


def build_and_run():
    source = DRIVER.read_text(encoding="utf-8")
    settings = source[source.index("typedef union {"):source.index("} tSspmSettings;") + len("} tSspmSettings;")]
    version = re.search(r"(?m)^const uint16_t XDRV_86_VERSION = .*?;", source).group()
    names = ("Xdrv86SettingsLoad", "Xdrv86SettingsSave", "SSPMScheduleInterleavedTotal",
             "SSPMRetryFirstGroupedRelay", "SSPMRecordActivePower", "SSPMPublishActivePower",
             "SSPMDecodeEnergyResult", "SSPMProcessEnergyResult", "CmndSSPMPowerDelta",
             "CmndSSPMGrouped")
    functions = [re.search(rf"(?m)^(?:bool|void) {name}\([^\n]*\) \{{[\s\S]*?^\}}",
                           source).group() for name in names]
    with tempfile.TemporaryDirectory() as directory:
        cpp = Path(directory) / "sspm.cpp"
        binary = Path(directory) / ("sspm.exe" if os.name == "nt" else "sspm")
        cpp.write_text("\n".join([STUBS, settings, version, DRIVER_STUBS, *functions, CHECKS]),
                       encoding="utf-8")
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        subprocess.run([*compiler, "-std=c++20", str(cpp), "-o", str(binary)], check=True)
        return subprocess.check_output([str(binary)], text=True).strip()


async def check_hatasmota(payload):
    from hatasmota import const, sensor

    device = {
        const.CONF_TOPIC: "meter",
        const.CONF_FULLTOPIC: "site/%topic%/%prefix%/",
        const.CONF_PREFIX: ["cmnd", "stat", "tele"],
        const.CONF_HOSTNAME: "example-device",
        const.CONF_MAC: "020000000001",
        const.CONF_OFFLINE: "Offline",
        const.CONF_ONLINE: "Online",
        const.CONF_DEEP_SLEEP: False,
    }
    discovery = {const.CONF_SENSOR: {"SPM": {
        "ActivePower": [0.0] * 32,
        "Voltage": [230.0] * 32,
    }}}
    configs = {tuple(cfg.value_path): cfg
               for cfg, _ in sensor.get_sensor_entities(discovery, device)}

    async def subscribe(_state, topics):
        return topics

    for quantity, expected in (("ActivePower", [1.02]), ("Voltage", [])):
        cfg = configs["SPM", quantity, 31]
        entity = sensor.TasmotaSensor(config=cfg, mqtt_client=SimpleNamespace(subscribe=subscribe))
        values = []
        entity.set_on_state_callback(values.append)
        await entity.subscribe_topics()
        state = entity._sub_state["state_topic1"]
        assert state["topic"] == "site/meter/tele/SENSOR"
        assert entity.unique_id == f"020000000001_sensor_sensor_SPM_{quantity}_31"
        state["msg_callback"](SimpleNamespace(topic=state["topic"], payload=payload))
        assert values == expected


if __name__ == "__main__":
    payload = build_and_run()
    power = json.loads(payload)["SPM"]["ActivePower"]
    assert len(power) == 32
    assert power[0] == 1.81 and power[28] == 123.45 and power[31] == 1.02
    assert all(power[i] is None for i in [*range(1, 28), 29, 30])
    print("SPM reporting host checks passed")
    if "--hatasmota" in sys.argv:
        asyncio.run(check_hatasmota(payload))
        print("HATasmota replay passed")
