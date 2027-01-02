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
 * Allows for storing variables by Autoexec.bat/Rules/Scripts on restart or,
 *  if a file system is present, once as command.
\*********************************************************************************************/

#define XDRV_99              99

#define MAX_FS_SET_MAX       SET_FINAL_MAX - SET_MAX - 1  // enum SettingsTextIndex
#define FS_HOUSKEEPING       71                           // Seconds before releasing possible excess of heap used by text_pool

struct FileSettings {
  uint32_t crc32;
  uint8_t changed;           // Makes detecting changes in text_pool a lot simpler
  uint8_t spare;
  uint16_t pool_size;
  char* text_pool;
} FileSettings;

uint32_t FileSettings_houskeeping;

/*********************************************************************************************/

bool FileSettingAlloc(size_t pool_size) {
  // Allocate or ReAllocate text_pool on heap

  char* text_pool = FileSettings.text_pool;
  if (nullptr == FileSettings.text_pool) {
    text_pool = (char*)calloc(pool_size, 1);  // Need calloc to reset to 0

//    AddLog(LOG_LEVEL_DEBUG, PSTR("DBG: FileSettingsAlloc init %d at %08X '%*_H`"), pool_size, text_pool, pool_size, text_pool);
  }
  else if (pool_size != FileSettings.pool_size) {
    text_pool = (char*)realloc(FileSettings.text_pool, pool_size);
    if (text_pool && (pool_size > FileSettings.pool_size)) {
      memset(text_pool + FileSettings.pool_size, 0x00, pool_size - FileSettings.pool_size);  // Reset extension
    }

//    AddLog(LOG_LEVEL_DEBUG, PSTR("DBG: FileSettingsAlloc resize %d at %08X '%*_H`"), pool_size, text_pool, pool_size, text_pool);
  }
  if (nullptr == text_pool) {
    AddLog(LOG_LEVEL_DEBUG, PSTR(D_LOG_CONFIG "Unable to allocate %d char(s)"), pool_size);
    return false;
  }
  FileSettings.text_pool = text_pool;
  FileSettings.pool_size = pool_size;
  return true;
}

#ifdef USE_UFILESYS
/*********************************************************************************************\
 * Driver Settings load and save
\*********************************************************************************************/

#define XDRV_99_KEY          "drvset99"

bool FileSettingsLoadData(void) {
  // Load JSON data from file .drvset000

  char key[] = XDRV_99_KEY;
  String json = UfsJsonSettingsRead(key);
  if (json.length() == 0) { return false; }

  // {"Crc":1882268982,"Flg":22,"TP":["WB17","FN9","FN10","","FN12"]}
  JsonParser parser((char*)json.c_str());
  JsonParserObject root = parser.getRootObject();
  if (!root) { return false; }

  FileSettings.crc32 = root.getUInt(PSTR("Crc"), FileSettings.crc32);
  JsonParserArray arr = root[PSTR("TP")];
  if (arr) {
    size_t total_str_length = 0;
    for (auto elt : arr) {
      total_str_length += strlen(elt.getStr());  // Calculate initial heap usage for text_pool
    }
    if (FileSettingAlloc(MAX_FS_SET_MAX + total_str_length)) {
      for (uint32_t i = 0; i < MAX_FS_SET_MAX; i++) {
        if (arr[i]) {
          FileSettingsUpdateText(SET_MAX + 1 + i, arr[i].getStr());
        }
      }
    }
  }
  FileSettings.changed = root.getUInt(PSTR("Flg"), FileSettings.changed);  // Revert signal String change
  return true;
}

bool FileSettingsSaveData(void) {
  // Save JSON data to file .drvset000

  Response_P(PSTR("{\"" XDRV_99_KEY "\":{"
                   "\"Crc\":%u,"
                   "\"Flg\":%u"),
                   FileSettings.crc32,
                   FileSettings.changed);
  ResponseAppend_P(PSTR(",\"TP\":"));
  const char* sn;
  for (uint32_t i = 0; i < MAX_FS_SET_MAX; i++) {
    sn = FileSettingsText(SET_MAX + 1 + i);
    ResponseAppend_P(PSTR("%c\"%s\""), (0==i)?'[':',', (strlen(sn)) ? sn : "");
  }
  ResponseAppend_P(PSTR("]}}"));

  return UfsJsonSettingsWrite(ResponseData());
}

void FileSettingsDeleteData(void) {
  // Delete JSON data from file .drvset000
  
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

  if (FileSettings.text_pool != nullptr) { 
    free(FileSettings.text_pool);
  }
  memset(&FileSettings, 0x00, sizeof(FileSettings));
  FileSettings.text_pool = nullptr;
  FileSettings.pool_size = MAX_FS_SET_MAX;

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

void FileSettingsHouskeeping(void) {
  // Free heap of excess text_pool

  if (FileSettings_houskeeping > 0) {
    FileSettings_houskeeping--;
    if (0 == FileSettings_houskeeping) {
//      size_t pool_used = GetFileSettingsTextLen();
      size_t pool_used = GetSettingsTextLen(FileSettings.text_pool, MAX_FS_SET_MAX);
      if ((pool_used > 0) && (FileSettings.pool_size > pool_used)) {
        FileSettingAlloc(pool_used);
      }
    }
  }
}

/*********************************************************************************************\
 * Call Interface
\*********************************************************************************************/

bool FileSettingsUpdateText(uint32_t enum_index, const char* replace_me) {
  // enum_index based on enum SettingsTextIndex

  if (enum_index <= SET_MAX || enum_index >= SET_FINAL_MAX) {
    return false;            // Setting not supported - internal error
  }
  if (!FileSettingAlloc(FileSettings.pool_size)) {
    return false;            // Unable to allocate memory
  }
  uint32_t index = enum_index - SET_MAX - 1;
  if (!SettingsUpdateTextLl(FileSettings.text_pool, FileSettings.pool_size, MAX_FS_SET_MAX, index, replace_me)) {
    return false;
  }
  FileSettings.changed++;  // Signal String change
  FileSettings_houskeeping = FS_HOUSKEEPING;
  return true;
}

char* FileSettingsText(uint32_t enum_index) {
  // enum_index based on enum SettingsTextIndex
  if (FileSettings.text_pool && enum_index > SET_MAX && enum_index < SET_FINAL_MAX) {
    uint32_t index = enum_index - SET_MAX - 1;
    char* position = FileSettings.text_pool;
    for (;index > 0; index--) {
      while (*position++ != '\0') { }
    }
    return position;
  }
  return EmptyStr;
}

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv99(uint32_t function) {
  bool result = false;

  switch (function) {
    case FUNC_EVERY_SECOND:
      FileSettingsHouskeeping();
      break;
#ifdef USE_UFILESYS
    case FUNC_RESET_SETTINGS:
      FileSettingsLoad(1);
      break;
    case FUNC_SAVE_SETTINGS:
      FileSettingsSave();
      break;
#endif  // USE_UFILESYS
    case FUNC_INIT:
      FileSettingsLoad(0);
      break;
    case FUNC_ACTIVE:
      result = true;
      break;
  }
  return result;
}

#endif  // No FIRMWARE_MINIMAL
#endif  // USE_FILE_SETTINGS
