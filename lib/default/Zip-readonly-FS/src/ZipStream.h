/*
  ZipStream.h - Streaming STORE-only ZIP backup and restore for Tasmota UFS

  Copyright (C) 2026  Marko Kranjcic / Tasmota contributors

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.
*/

#ifndef __ZIP_STREAM_H__
#define __ZIP_STREAM_H__

#include <Arduino.h>
#include <FS.h>

#define ZIP_STREAM_BUF_SIZE   512
#define ZIP_STREAM_PATH_SIZE  128

#define ZIP_SIG_LFH           0x04034B50UL
#define ZIP_SIG_CDH           0x02014B50UL
#define ZIP_SIG_EOCD          0x06054B50UL

typedef bool (*ZipStreamWriteCb)(const uint8_t *buf, size_t len, void *ctx);
typedef bool (*ZipStreamSkipCb)(const char *fs_path, void *ctx);
typedef void (*ZipUnixToDosCb)(uint32_t ts, uint16_t *mtime, uint16_t *mdate);
typedef void (*ZipStreamYieldCb)(void);

class ZipStreamWriter {
public:
  static uint32_t crc32Update(uint32_t crc, const uint8_t *buf, size_t len);
  static uint32_t measureSize(FS *fs, ZipStreamSkipCb skip_cb = nullptr, void *skip_ctx = nullptr, ZipStreamYieldCb yield_cb = nullptr);
  static bool writeStream(FS *fs, ZipStreamWriteCb write_cb, void *write_ctx,
                          ZipStreamSkipCb skip_cb = nullptr, void *skip_ctx = nullptr,
                          ZipUnixToDosCb dos_cb = nullptr, ZipStreamYieldCb yield_cb = nullptr);
};

class ZipStreamRestore {
public:
  ZipStreamRestore() : _ctx(nullptr), _fs(nullptr), _yield_cb(nullptr) {}
  ~ZipStreamRestore() { reset(); }

  bool begin(FS *fs, ZipStreamYieldCb yield_cb = nullptr);
  bool write(const uint8_t *buf, size_t len);
  bool finish(uint16_t *files_restored_out = nullptr);
  void reset();
  bool isActive() const { return _ctx != nullptr; }

private:
  struct Ctx;
  Ctx *_ctx;
  FS *_fs;
  File _out_file;
  ZipStreamYieldCb _yield_cb;
};

#endif // __ZIP_STREAM_H__
