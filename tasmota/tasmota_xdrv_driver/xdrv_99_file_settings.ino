/*
  xdrv_99_file_settings.ino - Settings extension support for Tasmota

  SPDX-FileCopyrightText: 2026 Theo Arends

  SPDX-License-Identifier: GPL-3.0-only
*/

#ifdef USE_FILE_SETTINGS
#ifndef FIRMWARE_MINIMAL
/*********************************************************************************************\
 * Command extensions using optional file system if enabled and present
 *
 * Allows for storing variables by Rules on restart or, if a file system is present, once
 *  as command.
\*********************************************************************************************/

#define XDRV_99                99

#define MAX_FS_WEBBUTTONS      SET_BUTTON32 - SET_BUTTON17 + 1
#define MAX_FS_FRIENDLYNAMES   SET_FRIENDLYNAME32 - SET_FRIENDLYNAME9 + 1

struct FileSettings {
  uint32_t crc32;
  uint8_t changed;     // Makes detecting changes in String* a lot simpler
  uint8_t spare[3];
#ifdef USE_WEBSERVER
  String* wb1732[MAX_FS_WEBBUTTONS];
#endif  // USE_WEBSERVER
  String* fn932[MAX_FS_FRIENDLYNAMES];
} FileSettings;

#ifdef USE_UFILESYS
/*********************************************************************************************\
 * Driver Settings load and save
\*********************************************************************************************/

#define XDRV_99_KEY            "drvset99"

bool FileSettingsLoadData(void) {
  char key[] = XDRV_99_KEY;
  String json = UfsJsonSettingsRead(key);
  if (json.length() == 0) { return false; }

  // {"Crc":1882268982,"FN":["FN9","FN10","","FN12"]}
  JsonParser parser((char*)json.c_str());
  JsonParserObject root = parser.getRootObject();
  if (!root) { return false; }

  FileSettings.crc32 = root.getUInt(PSTR("Crc"), FileSettings.crc32);
  JsonParserArray arr;
#ifdef USE_WEBSERVER
  arr = root[PSTR("WB")];
  if (arr) {
    for (uint32_t i = 0; i < MAX_FS_WEBBUTTONS; i++) {
      if (arr[i]) {
        FileSettingsUpdateText(SET_BUTTON17 + i, arr[i].getStr());
      }
    }
  }
#endif  // USE_WEBSERVER
  arr = root[PSTR("FN")];
  if (arr) {
    for (uint32_t i = 0; i < MAX_FS_FRIENDLYNAMES; i++) {
      if (arr[i]) {
        FileSettingsUpdateText(SET_FRIENDLYNAME9 + i, arr[i].getStr());
      }
    }
  }
  FileSettings.changed = root.getUInt(PSTR("Flg"), FileSettings.changed);  // Revert signal String change
  return true;
}

bool FileSettingsSaveData(void) {
  Response_P(PSTR("{\"" XDRV_99_KEY "\":{"
                   "\"Crc\":%u,"
                   "\"Flg\":%u"),
                   FileSettings.crc32,
                   FileSettings.changed);
  const char* sn;
#ifdef USE_WEBSERVER
  ResponseAppend_P(PSTR(",\"WB\":"));
  for (uint32_t i = 0; i < MAX_FS_WEBBUTTONS; i++) {
    sn = FileSettingsText(SET_BUTTON17 + i);
    ResponseAppend_P(PSTR("%c\"%s\""), (0==i)?'[':',', (strlen(sn)) ? sn : "");
  }
  ResponseAppend_P(PSTR("]"));
#endif  // USE_WEBSERVER
  ResponseAppend_P(PSTR(",\"FN\":"));
  for (uint32_t i = 0; i < MAX_FS_FRIENDLYNAMES; i++) {
    sn = FileSettingsText(SET_FRIENDLYNAME9 + i);
    ResponseAppend_P(PSTR("%c\"%s\""), (0==i)?'[':',', (strlen(sn)) ? sn : "");
  }
  ResponseAppend_P(PSTR("]}}"));

  return UfsJsonSettingsWrite(ResponseData());
}

void FileSettingsDeleteData(void) {
  char key[] = XDRV_99_KEY;
  UfsJsonSettingsDelete(key);  // Use defaults
}

/*********************************************************************************************/

void FileSettingsSave(void) {
  // Called from FUNC_SAVE_SETTINGS every SaveData second and at restart
  uint32_t crc32 = GetCfgCrc32((uint8_t*)&FileSettings +4, sizeof(FileSettings) -4);  // Skip crc32
  if (crc32 != FileSettings.crc32) {
    FileSettings.crc32 = crc32;
    if (FileSettingsSaveData()) {
      AddLog(LOG_LEVEL_DEBUG, PSTR("CFG: FileSettings saved to file"));
    } else {
      // File system not ready: No flash space reserved for file system
      AddLog(LOG_LEVEL_DEBUG_MORE, PSTR("CFG: FileSettings ERROR Invalid JSON, File system not ready or unable to save file"));
    }
  }
}
#endif  // USE_UFILESYS

void FileSettingsLoad(bool erase) {
  // Called from FUNC_PRE_INIT (erase = 0) once at restart
  // Called from FUNC_RESET_SETTINGS (erase = 1) after command reset 4, 5, or 6

  memset(&FileSettings, 0x00, sizeof(FileSettings));

  // *** End Init default values ***
#ifdef USE_UFILESYS
  // Try to load key
  if (erase) {
    FileSettingsDeleteData();
  }
  else if (FileSettingsLoadData()) {
    AddLog(LOG_LEVEL_DEBUG, PSTR("CFG: FileSettings loaded from file"));
  }
  else {
    // File system not ready: No flash space reserved for file system
    AddLog(LOG_LEVEL_DEBUG_MORE, PSTR("CFG: FileSettings use defaults as file system not ready or key not found"));
  }
#endif  // USE_UFILESYS
}

/*********************************************************************************************/

void FileSettingsInit(void) {
  FileSettingsLoad(0);
}

/*********************************************************************************************/

bool FileSettingsUpdateText(uint32_t enum_index, const char* replace_me) {
  // enum_index based on enum SettingsTextIndex
#ifdef USE_WEBSERVER
  if (enum_index >= SET_BUTTON17 && enum_index <= SET_BUTTON32) {
    uint32_t fn_index = enum_index - SET_BUTTON17;
    char valid_text[64];
    uint32_t len = snprintf_P(valid_text, sizeof(valid_text), PSTR("%s"), replace_me);
    if (0 == len) {
      delete FileSettings.wb1732[fn_index];
      FileSettings.wb1732[fn_index] = nullptr;
    } else {
      if (!FileSettings.wb1732[fn_index]) {
        FileSettings.wb1732[fn_index] = new String(valid_text);
      } else {
        *FileSettings.wb1732[fn_index] = valid_text;
      }
    }
    FileSettings.changed++;  // Signal String change
    return true;
  }
#endif  // USE_WEBSERVER
  if (enum_index >= SET_FRIENDLYNAME9 && enum_index <= SET_FRIENDLYNAME32) {
    uint32_t fn_index = enum_index - SET_FRIENDLYNAME9;
    char valid_text[64];
    uint32_t len = snprintf_P(valid_text, sizeof(valid_text), PSTR("%s"), replace_me);
    if (0 == len) {
      delete FileSettings.fn932[fn_index];
      FileSettings.fn932[fn_index] = nullptr;
    } else {
      if (!FileSettings.fn932[fn_index]) {
        FileSettings.fn932[fn_index] = new String(valid_text);
      } else {
        *FileSettings.fn932[fn_index] = valid_text;
      }
    }
    FileSettings.changed++;  // Signal String change
    return true;
  }
  return false;  // Setting not supported - internal error
}

char* FileSettingsText(uint32_t enum_index) {
  // enum_index based on enum SettingsTextIndex
#ifdef USE_WEBSERVER
  if (enum_index >= SET_BUTTON17 && enum_index <= SET_BUTTON32) {
    uint32_t fn_index = enum_index - SET_BUTTON17;
    if (FileSettings.wb1732[fn_index]) {
      return (char*)FileSettings.wb1732[fn_index]->c_str();
    }
  }
#endif  // USE_WEBSERVER
  if (enum_index >= SET_FRIENDLYNAME9 && enum_index <= SET_FRIENDLYNAME32) {
    uint32_t fn_index = enum_index - SET_FRIENDLYNAME9;
    if (FileSettings.fn932[fn_index]) {
      return (char*)FileSettings.fn932[fn_index]->c_str();
    }
  }
  return EmptyStr;
}

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv99(uint32_t function) {
  bool result = false;

  switch (function) {
#ifdef USE_UFILESYS
    case FUNC_RESET_SETTINGS:
      FileSettingsLoad(1);
      break;
    case FUNC_SAVE_SETTINGS:
      FileSettingsSave();
      break;
#endif  // USE_UFILESYS
    case FUNC_INIT:
      FileSettingsInit();
      break;
    case FUNC_ACTIVE:
      result = true;
      break;
  }
  return result;
}

#endif  // No FIRMWARE_MINIMAL
#endif  // USE_FILE_SETTINGS
