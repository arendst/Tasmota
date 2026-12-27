#!/usr/bin/env python3
"""Host checks for ESP32 FriendlyName storage and JSON.

Run with a native C++ compiler. Set CXX to override it and add --hatasmota
to validate the generated names against an installed HATasmota release.
"""
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]

HARNESS = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <map>
#include <string>
#include <vector>

#define PSTR(s) s
#define snprintf_P snprintf
#define strlcpy host_strlcpy
#define bitRead(v, i) ((v) & (uint32_t(1) << (i)))
#define bitSet(v, i) ((v) |= (uint32_t(1) << (i)))

constexpr uint32_t MAX_FRIENDLYNAMES = 8;
constexpr uint32_t MAX_RELAYS_SET = 32;
constexpr uint32_t SET_FRIENDLYNAME1 = 0;

struct String : std::string {
  bool concat(char c) { push_back(c); return true; }
  bool concat(const char* s) { append(s); return true; }
};
struct { String mqtt_data; } TasmotaGlobal;

std::map<std::string, std::vector<uint8_t>> files;
bool fail_rename = false;
bool fat = false;
bool TfsIsFat() { return fat; }

size_t TfsFileSize(const char* file) {
  return files.count(file) ? files.at(file).size() : 0;
}
bool TfsFileExists(const char* file) { return files.count(file); }
bool TfsLoadFile(const char* file, uint8_t* data, size_t size) {
  if (TfsFileSize(file) != size) { return false; }
  memcpy(data, files.at(file).data(), size);
  return true;
}
bool TfsSaveFile(const char* file, const uint8_t* data, size_t size) {
  files[file] = {data, data + size};
  return true;
}
bool TfsDeleteFile(const char* file) { return files.erase(file); }
bool TfsRenameFile(const char* from, const char* to) {
  if (fail_rename || (fat && files.count(to))) { return false; }
  files[to] = files.at(from);
  files.erase(from);
  return true;
}
void strlcpy(char* dst, const char* src, size_t size) { snprintf(dst, size, "%s", src); }
const char* SettingsText(uint32_t index) {
  assert(index < MAX_FRIENDLYNAMES);
  return index == 0 ? "Original" : "";
}
const char* GetFriendlyName(uint32_t index);
'''

COMMAND_STUBS = r'''
#define FRIENDLY_NAME "Tasmota"
#define D_CMND_FRIENDLYNAME "FriendlyName"
constexpr int SC_DEFAULT = 1;
constexpr size_t CMDSZ = 32;
struct {
  char command[CMDSZ];
  uint32_t index;
  bool usridx;
  size_t data_len;
  char data[80];
} XdrvMailbox;

int ResponseAppend_P(const char* format, ...) {
  char buf[64];
  va_list args;
  va_start(args, format);
  int size = vsnprintf(buf, sizeof(buf), format, args);
  va_end(args);
  assert(size > 0 && size < sizeof(buf));
  TasmotaGlobal.mqtt_data.concat(buf);
  return TasmotaGlobal.mqtt_data.size();
}
void ResponseClear() { TasmotaGlobal.mqtt_data.clear(); }
int Response_P(const char* format, uint32_t index) {
  ResponseClear();
  return ResponseAppend_P(format, index);
}
int ResponseJsonEnd() { return ResponseAppend_P("}"); }
void ResponseCmndError() { TasmotaGlobal.mqtt_data = String(); TasmotaGlobal.mqtt_data.concat("Error"); }
void ResponseCmndFailed() { TasmotaGlobal.mqtt_data = String(); TasmotaGlobal.mqtt_data.concat("Failed"); }
int Shortcut() { return atoi(XdrvMailbox.data); }
'''

CHECKS = r'''
String command(uint32_t index, const char* text, bool indexed = true) {
  XdrvMailbox.index = index;
  XdrvMailbox.usridx = indexed;
  XdrvMailbox.data_len = strlen(text);
  strlcpy(XdrvMailbox.data, text, sizeof(XdrvMailbox.data));
  CmndFriendlyname();
  return TasmotaGlobal.mqtt_data;
}

int main() {
  FriendlyNamesLoad();
  assert(!strcmp(GetFriendlyName(0), "Original"));
  assert(!strcmp(GetFriendlyName(8), ""));
  assert(!strcmp(GetFriendlyName(UINT32_MAX), ""));
  for (size_t size : {32, 63, 64, 65}) {
    std::string value(size, 'a');
    assert(FriendlyNameValid(value.c_str(), size) == (size <= 64));
  }
  std::string utf8 = std::string(60, 'a') + "\xf0\x9f\x98\x80";
  assert(FriendlyNameValid(utf8.c_str(), 64));
  assert(!FriendlyNameValid(utf8.c_str(), 63));
  assert(!FriendlyNameValid("\xed\xa0\x80", 3));
  assert(!FriendlyNameValid("\xf4\x90\x80\x80", 4));
  assert(!FriendlyNameValid("\xc0\xaf", 2));
  assert(!FriendlyNameValid("x\0y", 3));
  assert(!FriendlyNameValid("x\ny", 3));

  auto* names = FriendlyNamesEdit();
  assert(names);
  FriendlyNamesSet(*names, 0, "");
  for (uint32_t index : {7, 8, 23, 31}) {
    FriendlyNamesSet(*names, index, utf8.c_str());
  }
  assert(FriendlyNamesCommit(*names));
  auto file = files.at(kFriendlyNamesFile);
  FriendlyNamesLoad();
  assert(!strcmp(GetFriendlyName(0), ""));
  for (uint32_t index : {7, 8, 23, 31}) {
    assert(GetFriendlyName(index) == utf8);
  }
  assert(FriendlyNamesAppendArray(32, 1, true));
  assert(TasmotaGlobal.mqtt_data.find("null") != std::string::npos);
  assert(TasmotaGlobal.mqtt_data.find(utf8) != std::string::npos);
  TasmotaGlobal.mqtt_data.clear();
  fail_rename = true;
  assert(FriendlyNamesCommit(*names));  // An unchanged submission never writes.
  FriendlyNamesSet(*names, 31, "independent");
  assert(!FriendlyNamesCommit(*names));
  assert(!TfsFileExists(kFriendlyNamesTempFile));
  assert(files.at(kFriendlyNamesFile) == file);
  assert(GetFriendlyName(31) == utf8);
  fail_rename = false;

  fat = true;
  assert(FriendlyNamesCommit(*names));
  assert(!strcmp(GetFriendlyName(31), "independent"));
  assert(!TfsFileExists(kFriendlyNamesBackupFile));
  assert(TfsRenameFile(kFriendlyNamesFile, kFriendlyNamesBackupFile));
  FriendlyNamesLoad();
  assert(!strcmp(GetFriendlyName(31), "independent"));
  assert(TfsFileExists(kFriendlyNamesFile));
  assert(!TfsFileExists(kFriendlyNamesBackupFile));
  fat = false;

  std::vector<uint8_t> archive(32 + file.size() / 16 * 16);
  memcpy(archive.data(), kFriendlyNamesFile, sizeof(kFriendlyNamesFile));
  archive[14] = file.size() & 255;
  archive[15] = file.size() >> 8;
  memcpy(archive.data() + 16, file.data(), file.size());
  assert(!FriendlyNamesRestore(archive.data(), archive.size() - 1));
  assert(FriendlyNamesRestore(nullptr, 0));  // A legacy backup clears overrides.
  assert(!strcmp(GetFriendlyName(0), "Original"));
  assert(!TfsFileExists(kFriendlyNamesFile));
  assert(FriendlyNamesRestore(archive.data(), archive.size()));
  assert(GetFriendlyName(31) == utf8);
  files.at(kFriendlyNamesFile).back() ^= 1;
  FriendlyNamesLoad();
  assert(!strcmp(GetFriendlyName(0), "Original"));
  assert(!strcmp(GetFriendlyName(31), ""));

  for (uint32_t index : {1, 8, 9, 24, 32}) {
    std::string name = "Relay " + std::to_string(index);
    auto result = command(index, name.c_str());
    assert(result == "{\"FriendlyName" + std::to_string(index) + "\":\"" + name + "\"}");
    assert(command(index, "") == result);
  }
  assert(command(0, "Invalid") == "Error");
  assert(command(33, "Invalid") == "Error");
  assert(command(UINT32_MAX, "Invalid") == "Error");
  assert(command(32, std::string(65, 'x').c_str()) == "Error");
  assert(command(32, "1") == "{\"FriendlyName32\":\"Tasmota32\"}");
  assert(command(32, "\"") == "{\"FriendlyName32\":\"\"}");
  assert(command(1, "", false).find("\"FriendlyName24\":\"Relay 24\"") != std::string::npos);
  assert(FriendlyNamesClear());
  ResponseClear();

  *names = FriendlyNames;
  for (uint32_t i = 0; i < MAX_FRIENDLYNAME_COUNT; i++) {
    std::string value(64, '\\');
    for (uint32_t bit = 0; bit < 5; bit++) {
      if (bitRead(i, bit)) { value[bit] = '"'; }
    }
    FriendlyNamesSet(*names, i, value.c_str());
  }
  assert(FriendlyNamesCommit(*names));
  assert(TasmotaGlobal.mqtt_data.concat('['));
  assert(FriendlyNamesAppendArray(32, 32, true));
  assert(TasmotaGlobal.mqtt_data.concat(']'));
  puts(TasmotaGlobal.mqtt_data.c_str());
  free(names);
}
'''


def build_and_run():
    globals_header = (ROOT / "tasmota/include/tasmota_globals.h").read_text(encoding="utf-8")
    declarations = globals_header.split("#define USE_EXTENDED_FRIENDLYNAMES", 1)[1].split("#else", 1)[0]
    settings = (ROOT / "tasmota/tasmota_support/settings.ino").read_text(encoding="utf-8")
    crc = settings[settings.index("uint32_t GetCfgCrc32("):settings.index("uint32_t GetSettingsCrc32(")]
    source = ROOT / "tasmota/tasmota_support/support_friendlyname.ino"
    commands = (ROOT / "tasmota/tasmota_support/support_command.ino").read_text(encoding="utf-8")
    command = commands[commands.index("void CmndFriendlyname(void)"):commands.index("void CmndSwitchText(void)")]
    with tempfile.TemporaryDirectory() as temp:
        harness = Path(temp) / "friendlyname.cpp"
        binary = Path(temp) / ("friendlyname.exe" if os.name == "nt" else "friendlyname")
        harness.write_text(HARNESS + declarations + crc + f'\n#include "{source.as_posix()}"\n'
                           + COMMAND_STUBS + command + CHECKS)
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        subprocess.run([*compiler, "-std=c++17", "-DUSE_EXTENDED_FRIENDLYNAMES",
                        str(harness), "-o", str(binary)], check=True)
        return subprocess.check_output([str(binary)], text=True).strip()


def check_hatasmota(names):
    from hatasmota.discovery import TasmotaDiscoveryMsg, get_switch_entities, unique_id_from_hash

    fixture = {
        "btn": [0] * 32, "dn": "Example", "fn": names, "ft": "%prefix%/%topic%/",
        "hn": "example", "ip": "192.0.2.1", "lk": 0, "lt_st": 0,
        "mac": "020000000001", "md": "Example", "ofln": "Offline", "onln": "Online",
        "so": {str(option): 0 for option in (11, 13, 17, 20, 30, 68, 73, 82)},
        "tp": ["cmnd", "stat", "tele"], "rl": [1] * 32,
        "state": ["OFF", "ON", "TOGGLE", "HOLD"], "sw": "16.1.0.1",
        "swc": [-1] * 32, "t": "example", "ty": 0, "ver": 1,
    }
    for fn in (names, [f"Relay {i + 1}" for i in range(32)], ["Original"] + [None] * 7):
        fixture["fn"] = fn
        message = json.dumps(fixture, separators=(",", ":"), ensure_ascii=False).encode()
        assert len(message) + len("tasmota/discovery/020000000001/config") + 16 < 16384
        switches = get_switch_entities(TasmotaDiscoveryMsg(json.loads(message)))
        assert len(switches) == 32
        for i, (config, key) in enumerate(switches):
            assert config.idx == i
            assert config.friendly_name == (fn[i] if i < len(fn) and fn[i] else f"switch {i + 1}")
            assert unique_id_from_hash(key) == f"020000000001_switch_relay_{i}"


if __name__ == "__main__":
    payload = build_and_run()
    names = json.loads(payload)
    assert len(payload.encode("utf-8")) == 4193
    expected = ["".join('"' if i & (1 << bit) else "\\" for bit in range(5)) + "\\" * 59
                for i in range(32)]
    assert names == expected
    if "--hatasmota" in sys.argv:
        check_hatasmota(names)
    print("FriendlyName host checks passed")
