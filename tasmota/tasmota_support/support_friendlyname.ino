/*
  support_friendlyname.ino - Persistent FriendlyNames for Tasmota

  SPDX-License-Identifier: GPL-3.0-only
*/

#ifdef USE_EXTENDED_FRIENDLYNAMES
// Reserved in the driver settings archive so normal configuration backups include it.
constexpr char kFriendlyNamesFile[] = "/.drvset123";
constexpr char kFriendlyNamesTempFile[] = "/.fn.tmp";
constexpr char kFriendlyNamesBackupFile[] = "/.fn.bak";

FriendlyNameSettings FriendlyNames;

bool FriendlyNameValid(const char* name, size_t length) {
  if (length > FRIENDLYNAME_SIZE) { return false; }
  const auto* bytes = reinterpret_cast<const uint8_t*>(name);
  for (size_t i = 0; i < length;) {
    uint8_t lead = bytes[i++];
    if (lead < 0x20 || lead == 0x7F) { return false; }
    if (lead < 0x80) { continue; }
    if (lead < 0xC2 || lead > 0xF4) { return false; }
    size_t tail = (lead < 0xE0) ? 1 : (lead < 0xF0) ? 2 : 3;
    if (tail > length - i) { return false; }
    uint8_t first = bytes[i];
    if ((lead == 0xE0 && first < 0xA0) || (lead == 0xED && first > 0x9F) ||
        (lead == 0xF0 && first < 0x90) || (lead == 0xF4 && first > 0x8F)) {
      return false;
    }
    while (tail--) {
      if ((bytes[i++] & 0xC0) != 0x80) { return false; }
    }
  }
  return true;
}

uint32_t FriendlyNamesCrc(const FriendlyNameSettings& names) {
  return GetCfgCrc32(reinterpret_cast<const uint8_t*>(&names) + sizeof(names.crc32),
                     sizeof(names) - sizeof(names.crc32));
}

bool FriendlyNamesValid(const FriendlyNameSettings& names) {
  if (names.version != 1 || names.crc32 != FriendlyNamesCrc(names)) { return false; }
  for (uint32_t i = 0; i < MAX_FRIENDLYNAME_COUNT; i++) {
    if (bitRead(names.present, i) &&
        !FriendlyNameValid(names.names[i], strnlen(names.names[i], sizeof(names.names[i])))) {
      return false;
    }
  }
  return true;
}

bool FriendlyNamesRead(const char* file) {
  return TfsFileSize(file) == sizeof(FriendlyNames) &&
         TfsLoadFile(file, reinterpret_cast<uint8_t*>(&FriendlyNames), sizeof(FriendlyNames)) &&
         FriendlyNamesValid(FriendlyNames);
}

bool FriendlyNamesRemove(const char* file) {
  return !TfsFileExists(file) || TfsDeleteFile(file);
}

void FriendlyNamesLoad(void) {
  if (FriendlyNamesRead(kFriendlyNamesFile)) {
    FriendlyNamesRemove(kFriendlyNamesBackupFile);
  } else if (FriendlyNamesRead(kFriendlyNamesBackupFile)) {
    if (FriendlyNamesRemove(kFriendlyNamesFile)) {
      TfsRenameFile(kFriendlyNamesBackupFile, kFriendlyNamesFile);
    }
  } else {
    memset(&FriendlyNames, 0, sizeof(FriendlyNames));
  }
}

bool FriendlyNamesClear(void) {
  if (!FriendlyNamesRemove(kFriendlyNamesBackupFile) || !FriendlyNamesRemove(kFriendlyNamesFile)) { return false; }
  FriendlyNamesRemove(kFriendlyNamesTempFile);
  memset(&FriendlyNames, 0, sizeof(FriendlyNames));
  return true;
}

bool FriendlyNamesReplace(void) {
  // LittleFS can replace an existing file in one rename. FatFs requires
  // moving the old file aside first. Boot recovers it if power is lost.
  bool move_old = TfsIsFat() && TfsFileExists(kFriendlyNamesFile);
  if (move_old && (!FriendlyNamesRemove(kFriendlyNamesBackupFile) ||
                   !TfsRenameFile(kFriendlyNamesFile, kFriendlyNamesBackupFile))) {
    return false;
  }
  if (!TfsRenameFile(kFriendlyNamesTempFile, kFriendlyNamesFile)) {
    if (move_old) { TfsRenameFile(kFriendlyNamesBackupFile, kFriendlyNamesFile); }
    return false;
  }
  FriendlyNamesRemove(kFriendlyNamesBackupFile);
  return true;
}

bool FriendlyNamesSave(const FriendlyNameSettings& names) {
  if (!TfsSaveFile(kFriendlyNamesTempFile, reinterpret_cast<const uint8_t*>(&names), sizeof(names)) ||
      TfsFileSize(kFriendlyNamesTempFile) != sizeof(names) ||
      !FriendlyNamesReplace()) {
    FriendlyNamesRemove(kFriendlyNamesTempFile);
    return false;
  }
  FriendlyNames = names;
  return true;
}

FriendlyNameSettings* FriendlyNamesEdit(void) {
  auto* names = static_cast<FriendlyNameSettings*>(malloc(sizeof(FriendlyNames)));
  if (names) { *names = FriendlyNames; }
  return names;
}

void FriendlyNamesSet(FriendlyNameSettings& names, uint32_t index, const char* text) {
  if (!strcmp(text, GetFriendlyName(index))) { return; }
  bitSet(names.present, index);
  memset(names.names[index], 0, sizeof(names.names[index]));
  strlcpy(names.names[index], text, sizeof(names.names[index]));
  names.version = 1;
}

bool FriendlyNamesCommit(FriendlyNameSettings& names) {
  if (names.present == FriendlyNames.present &&
      !memcmp(names.names, FriendlyNames.names, sizeof(names.names))) { return true; }
  names.crc32 = FriendlyNamesCrc(names);
  if (!FriendlyNamesSave(names)) { return false; }
#ifdef USE_TASMOTA_DISCOVERY
  TasRediscover();
#endif
  return true;
}

bool FriendlyNamesRestore(const uint8_t* archive, size_t remaining) {
  const uint8_t* entry = nullptr;
  while (remaining) {
    if (remaining < 16) { return false; }
    size_t size = (archive[15] << 8) | archive[14];
    size_t record = 32 + (size / 16) * 16;
    if (record > remaining) { return false; }
    if (!memcmp(archive, kFriendlyNamesFile, sizeof(kFriendlyNamesFile))) {
      if (entry || size != sizeof(FriendlyNames)) { return false; }
      entry = archive + 16;
    }
    archive += record;
    remaining -= record;
  }
  if (!entry) { return FriendlyNamesClear(); }
  auto* names = FriendlyNamesEdit();
  if (!names) { return false; }
  memcpy(names, entry, sizeof(*names));
  bool restored = FriendlyNamesValid(*names) && FriendlyNamesSave(*names);
  free(names);
  return restored;
}

// Append a JSON string without allocating an escaped copy. Older settings can
// contain control bytes that the setter now rejects.
bool FriendlyNameAppendJson(String& json, const char* text) {
  if (!json.concat('"')) { return false; }
  for (const auto* p = reinterpret_cast<const uint8_t*>(text); *p; p++) {
    if (*p < 0x20) {
      char escaped[7];
      snprintf_P(escaped, sizeof(escaped), PSTR("\\u%04x"), *p);
      if (!json.concat(escaped)) { return false; }
    } else {
      if ((*p == '"' || *p == '\\') && !json.concat('\\')) { return false; }
      if (!json.concat(static_cast<char>(*p))) { return false; }
    }
  }
  return json.concat('"');
}

bool FriendlyNamesAppendArray(uint32_t count, uint32_t active, bool discovery) {
  String& json = TasmotaGlobal.mqtt_data;
  for (uint32_t i = 0; i < count; i++) {
    if (i && !json.concat(',')) { return false; }
    if (discovery && !bitRead(FriendlyNames.present, i) && (i >= active || i >= MAX_FRIENDLYNAMES)) {
      if (!json.concat("null")) { return false; }
    } else if (!FriendlyNameAppendJson(json, GetFriendlyName(i))) {
      return false;
    }
  }
  return true;
}
#endif  // USE_EXTENDED_FRIENDLYNAMES

const char* GetFriendlyName(uint32_t index) {
#ifdef USE_EXTENDED_FRIENDLYNAMES
  if (index < MAX_FRIENDLYNAME_COUNT && bitRead(FriendlyNames.present, index)) {
    return FriendlyNames.names[index];
  }
#endif
  return (index < MAX_FRIENDLYNAMES) ? SettingsText(SET_FRIENDLYNAME1 + index) : "";
}
