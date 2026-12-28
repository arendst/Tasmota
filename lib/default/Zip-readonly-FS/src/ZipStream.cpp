/*
  ZipStream.cpp - Streaming STORE-only ZIP backup and restore for Tasmota UFS

  Copyright (C) 2026  Marko Kranjcic / Tasmota contributors

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.
*/

#include "ZipStream.h"
#include <stdlib.h>
#include <string.h>

static void zipWriteLe16(uint8_t *p, uint16_t v) {
  p[0] = v & 0xff;
  p[1] = (v >> 8) & 0xff;
}

static void zipWriteLe32(uint8_t *p, uint32_t v) {
  p[0] = v & 0xff;
  p[1] = (v >> 8) & 0xff;
  p[2] = (v >> 16) & 0xff;
  p[3] = (v >> 24) & 0xff;
}

static uint16_t zipReadLe16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t zipReadLe32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t ZipStreamWriter::crc32Update(uint32_t crc, const uint8_t *buf, size_t len) {
  while (len--) {
    crc ^= *buf++;
    for (uint32_t j = 0; j < 8; j++) {
      crc = (crc >> 1) ^ (-int32_t(crc & 1) & 0xEDB88320);
    }
  }
  return crc;
}

struct ZipStreamState {
  FS *fs;
  ZipStreamWriteCb write_cb;
  void *write_ctx;
  ZipStreamSkipCb skip_cb;
  void *skip_ctx;
  ZipUnixToDosCb dos_cb;
  ZipStreamYieldCb yield_cb;
  uint8_t buf[ZIP_STREAM_BUF_SIZE];
  uint8_t rbuf[ZIP_STREAM_BUF_SIZE];
  size_t pos;
  uint32_t total_written;
  uint32_t local_offset;
  uint32_t total_size;
  uint16_t file_count;
  bool aborted;
};

static void zipYield(ZipStreamYieldCb cb) {
  delay(0);
  if (cb) { cb(); }
}

static bool zipStreamWrite(ZipStreamState *zs, const uint8_t *data, size_t len) {
  if (zs->aborted) { return false; }
  while (len > 0) {
    size_t space = sizeof(zs->buf) - zs->pos;
    size_t chunk = (len < space) ? len : space;
    memcpy(zs->buf + zs->pos, data, chunk);
    zs->pos += chunk;
    data += chunk;
    len -= chunk;
    if (zs->pos == sizeof(zs->buf)) {
      if (!zs->write_cb(zs->buf, sizeof(zs->buf), zs->write_ctx)) {
        zs->aborted = true;
        return false;
      }
      zs->total_written += sizeof(zs->buf);
      zs->pos = 0;
    }
  }
  return true;
}

static bool zipStreamFlush(ZipStreamState *zs) {
  if (zs->aborted) { return false; }
  if (zs->pos > 0) {
    if (!zs->write_cb(zs->buf, zs->pos, zs->write_ctx)) {
      zs->aborted = true;
      return false;
    }
    zs->total_written += zs->pos;
    zs->pos = 0;
  }
  return true;
}

static bool zipCalcFileCrc(ZipStreamState *zs, const char *fs_path, uint32_t *crc_out, uint32_t *size_out) {
  File f = zs->fs->open(fs_path, "r");
  if (!f || f.isDirectory()) {
    if (f) { f.close(); }
    return false;
  }
  uint32_t crc = 0xFFFFFFFF;
  uint32_t total = 0;
  while (f.available()) {
    size_t n = f.read(zs->rbuf, ZIP_STREAM_BUF_SIZE);
    if (!n) { break; }
    crc = ZipStreamWriter::crc32Update(crc, zs->rbuf, n);
    total += n;
    zipYield(zs->yield_cb);
  }
  f.close();
  *crc_out = crc ^ 0xFFFFFFFF;
  *size_out = total;
  return true;
}

static bool zipWalk(const char *fs_dir, uint8_t mode, ZipStreamState *zs) {
  File dir = zs->fs->open(fs_dir, "r");
  if (!dir || !dir.isDirectory()) {
    if (dir) { dir.close(); }
    return true;
  }
  dir.rewindDirectory();
  while (!zs->aborted) {
    File entry = dir.openNextFile();
    if (!entry) { break; }

    const char *ep = entry.name();
    if (*ep == '/') { ep++; }
    const char *lcp = strrchr(ep, '/');
    if (lcp) { ep = lcp + 1; }

    if (!*ep || !strcmp(ep, ".") || !strcmp(ep, "..")) {
      entry.close();
      continue;
    }

    char child_fs[ZIP_STREAM_PATH_SIZE];
    if (!strcmp(fs_dir, "/")) {
      snprintf_P(child_fs, sizeof(child_fs), PSTR("/%s"), ep);
    } else {
      snprintf_P(child_fs, sizeof(child_fs), PSTR("%s/%s"), fs_dir, ep);
    }

    if (entry.isDirectory()) {
      entry.close();
      if (!zipWalk(child_fs, mode, zs)) {
        dir.close();
        return false;
      }
      continue;
    }

    if (zs->skip_cb && zs->skip_cb(child_fs, zs->skip_ctx)) {
      entry.close();
      continue;
    }

    const char *rel_name = (child_fs[0] == '/') ? (child_fs + 1) : child_fs;
    uint16_t name_len = strlen(rel_name);
    uint32_t fsize = entry.size();
    uint32_t mtime_unix = entry.getLastWrite();
    entry.close();

    if (mode == 0) {
      zs->total_size += 30 + name_len + fsize + 46 + name_len;
      zs->file_count++;
    } else {
      uint32_t crc32 = 0;
      uint32_t actual_size = 0;
      if (!zipCalcFileCrc(zs, child_fs, &crc32, &actual_size)) {
        continue;
      }
      uint16_t dos_time = 0;
      uint16_t dos_date = 0x0021;
      if (zs->dos_cb) {
        zs->dos_cb(mtime_unix, &dos_time, &dos_date);
      }
      uint8_t hdr[46];
      memset(hdr, 0, sizeof(hdr));

      if (mode == 1) {
        zipWriteLe32(hdr + 0, ZIP_SIG_LFH);
        zipWriteLe16(hdr + 4, 20);
        zipWriteLe16(hdr + 10, dos_time);
        zipWriteLe16(hdr + 12, dos_date);
        zipWriteLe32(hdr + 14, crc32);
        zipWriteLe32(hdr + 18, actual_size);
        zipWriteLe32(hdr + 22, actual_size);
        zipWriteLe16(hdr + 26, name_len);
        if (!zipStreamWrite(zs, hdr, 30) ||
            !zipStreamWrite(zs, (const uint8_t*)rel_name, name_len)) {
          dir.close();
          return false;
        }
        File f = zs->fs->open(child_fs, "r");
        if (!f) {
          zs->aborted = true;
          dir.close();
          return false;
        }
        while (f.available() && !zs->aborted) {
          size_t n = f.read(zs->rbuf, ZIP_STREAM_BUF_SIZE);
          if (!n) { break; }
          if (!zipStreamWrite(zs, zs->rbuf, n)) { break; }
          zipYield(zs->yield_cb);
        }
        f.close();
      } else if (mode == 2) {
        zipWriteLe32(hdr + 0, ZIP_SIG_CDH);
        zipWriteLe16(hdr + 4, 20);
        zipWriteLe16(hdr + 6, 20);
        zipWriteLe16(hdr + 12, dos_time);
        zipWriteLe16(hdr + 14, dos_date);
        zipWriteLe32(hdr + 16, crc32);
        zipWriteLe32(hdr + 20, actual_size);
        zipWriteLe32(hdr + 24, actual_size);
        zipWriteLe16(hdr + 28, name_len);
        zipWriteLe32(hdr + 42, zs->local_offset);
        if (!zipStreamWrite(zs, hdr, 46) ||
            !zipStreamWrite(zs, (const uint8_t*)rel_name, name_len)) {
          dir.close();
          return false;
        }
        zs->local_offset += 30 + name_len + actual_size;
        zs->file_count++;
      }
    }
    yield();
  }
  dir.close();
  return !zs->aborted;
}

uint32_t ZipStreamWriter::measureSize(FS *fs, ZipStreamSkipCb skip_cb, void *skip_ctx, ZipStreamYieldCb yield_cb) {
  if (!fs) { return 0; }
  ZipStreamState *zs = (ZipStreamState*)calloc(1, sizeof(ZipStreamState));
  if (!zs) { return 0; }
  zs->fs = fs;
  zs->skip_cb = skip_cb;
  zs->skip_ctx = skip_ctx;
  zs->yield_cb = yield_cb;
  zipWalk("/", 0, zs);
  uint32_t total = zs->total_size + 22;  // + EOCD
  free(zs);
  return total;
}

bool ZipStreamWriter::writeStream(FS *fs, ZipStreamWriteCb write_cb, void *write_ctx,
                                  ZipStreamSkipCb skip_cb, void *skip_ctx,
                                  ZipUnixToDosCb dos_cb, ZipStreamYieldCb yield_cb) {
  if (!fs || !write_cb) { return false; }
  ZipStreamState *zs = (ZipStreamState*)calloc(1, sizeof(ZipStreamState));
  if (!zs) { return false; }
  zs->fs = fs;
  zs->write_cb = write_cb;
  zs->write_ctx = write_ctx;
  zs->skip_cb = skip_cb;
  zs->skip_ctx = skip_ctx;
  zs->dos_cb = dos_cb;
  zs->yield_cb = yield_cb;

  bool ok = zipWalk("/", 1, zs);
  uint32_t cd_offset = zs->total_written + zs->pos;
  if (ok) {
    ok = zipWalk("/", 2, zs);
  }
  if (ok) {
    uint32_t cd_size = (zs->total_written + zs->pos) - cd_offset;
    uint8_t eocd[22];
    memset(eocd, 0, sizeof(eocd));
    zipWriteLe32(eocd + 0, ZIP_SIG_EOCD);
    zipWriteLe16(eocd + 8, zs->file_count);
    zipWriteLe16(eocd + 10, zs->file_count);
    zipWriteLe32(eocd + 12, cd_size);
    zipWriteLe32(eocd + 16, cd_offset);
    ok = zipStreamWrite(zs, eocd, sizeof(eocd)) && zipStreamFlush(zs);
  }
  free(zs);
  return ok;
}

enum ZipRestoreState {
  ZR_SIG = 0,
  ZR_LFH,
  ZR_NAME,
  ZR_EXTRA,
  ZR_DATA,
  ZR_SKIP_REST
};

struct ZipStreamRestore::Ctx {
  ZipRestoreState state;
  uint8_t hdr[26];
  uint16_t hdr_pos;
  uint16_t name_len;
  uint16_t extra_len;
  uint32_t expected_crc;
  uint32_t running_crc;
  uint32_t remaining;
  uint32_t skip_bytes;
  char name[ZIP_STREAM_PATH_SIZE];
  uint16_t files_restored;
  bool cd_seen;
  bool error;
};

static void zipMakeParentDirs(FS *fs, const char *path) {
  char tmp[ZIP_STREAM_PATH_SIZE];
  char folder[ZIP_STREAM_PATH_SIZE] = "";
  strlcpy(tmp, path, sizeof(tmp));
  char *slash = strrchr(tmp, '/');
  if (slash) {
    *slash = '\0';
  } else {
    tmp[0] = '\0';
  }
  char *tf = strtok(tmp, "/");
  while (tf) {
    if (*tf) {
      strlcat(folder, "/", sizeof(folder));
      strlcat(folder, tf, sizeof(folder));
      fs->mkdir(folder);
    }
    tf = strtok(nullptr, "/");
  }
}

void ZipStreamRestore::reset() {
  if (_out_file) {
    _out_file.close();
  }
  if (_ctx) {
    free(_ctx);
    _ctx = nullptr;
  }
  _fs = nullptr;
  _yield_cb = nullptr;
}

bool ZipStreamRestore::begin(FS *fs, ZipStreamYieldCb yield_cb) {
  reset();
  if (!fs) { return false; }
  _ctx = (Ctx*)calloc(1, sizeof(Ctx));
  if (!_ctx) { return false; }
  _ctx->state = ZR_SIG;
  _fs = fs;
  _yield_cb = yield_cb;
  return true;
}

bool ZipStreamRestore::write(const uint8_t *buf, size_t len) {
  if (!_ctx || !_fs || _ctx->error) { return false; }
  Ctx *zr = _ctx;

  size_t off = 0;
  while (off < len && !zr->error) {
    if (zr->state == ZR_SIG) {
      size_t take = 4 - zr->hdr_pos;
      if (take > (len - off)) { take = len - off; }
      memcpy(zr->hdr + zr->hdr_pos, buf + off, take);
      zr->hdr_pos += take;
      off += take;
      if (zr->hdr_pos == 4) {
        uint32_t sig = zipReadLe32(zr->hdr);
        zr->hdr_pos = 0;
        if (sig == ZIP_SIG_LFH) {
          zr->state = ZR_LFH;
        } else if (sig == ZIP_SIG_CDH || sig == ZIP_SIG_EOCD) {
          zr->cd_seen = true;
          zr->state = ZR_SKIP_REST;
        } else {
          reset();
          return false;
        }
      }
    } else if (zr->state == ZR_LFH) {
      size_t take = 26 - zr->hdr_pos;
      if (take > (len - off)) { take = len - off; }
      memcpy(zr->hdr + zr->hdr_pos, buf + off, take);
      zr->hdr_pos += take;
      off += take;
      if (zr->hdr_pos == 26) {
        uint16_t flags = zipReadLe16(zr->hdr + 2);
        uint16_t method = zipReadLe16(zr->hdr + 4);
        zr->expected_crc = zipReadLe32(zr->hdr + 10);
        uint32_t comp_size = zipReadLe32(zr->hdr + 14);
        uint32_t uncomp_size = zipReadLe32(zr->hdr + 18);
        zr->name_len = zipReadLe16(zr->hdr + 22);
        zr->extra_len = zipReadLe16(zr->hdr + 24);
        zr->hdr_pos = 0;
        if (method != 0 || (flags & 0x0008) || comp_size != uncomp_size ||
            zr->name_len == 0 || zr->name_len >= (sizeof(zr->name) - 1)) {
          reset();
          return false;
        }
        zr->remaining = uncomp_size;
        zr->running_crc = 0xFFFFFFFF;
        zr->state = ZR_NAME;
      }
    } else if (zr->state == ZR_NAME) {
      size_t take = zr->name_len - zr->hdr_pos;
      if (take > (len - off)) { take = len - off; }
      memcpy(zr->name + zr->hdr_pos, buf + off, take);
      zr->hdr_pos += take;
      off += take;
      if (zr->hdr_pos == zr->name_len) {
        zr->name[zr->name_len] = '\0';
        zr->hdr_pos = 0;
        if (strstr(zr->name, "..")) {
          reset();
          return false;
        }
        const char *rel = zr->name;
        while (*rel == '/') { rel++; }
        if (!*rel) {
          reset();
          return false;
        }
        char fs_path[ZIP_STREAM_PATH_SIZE + 1];
        snprintf_P(fs_path, sizeof(fs_path), PSTR("/%s"), rel);
        if (fs_path[strlen(fs_path) - 1] == '/') {
          fs_path[strlen(fs_path) - 1] = '\0';
          if (fs_path[0]) {
            zipMakeParentDirs(_fs, fs_path);
            _fs->mkdir(fs_path);
          }
          zr->remaining = 0;
        } else {
          zipMakeParentDirs(_fs, fs_path);
          _fs->remove(fs_path);
          _out_file = _fs->open(fs_path, "w");
          if (!_out_file) {
            reset();
            return false;
          }
          if (zr->remaining == 0) {
            _out_file.close();
            if ((zr->running_crc ^ 0xFFFFFFFF) != zr->expected_crc) {
              reset();
              return false;
            }
            zr->files_restored++;
          }
        }
        zr->skip_bytes = zr->extra_len;
        if (zr->skip_bytes > 0) {
          zr->state = ZR_EXTRA;
        } else if (zr->remaining > 0) {
          zr->state = ZR_DATA;
        } else {
          zr->state = ZR_SIG;
        }
      }
    } else if (zr->state == ZR_EXTRA) {
      size_t take = (zr->skip_bytes < (len - off)) ? zr->skip_bytes : (len - off);
      zr->skip_bytes -= take;
      off += take;
      if (zr->skip_bytes == 0) {
        zr->state = (zr->remaining > 0) ? ZR_DATA : ZR_SIG;
      }
    } else if (zr->state == ZR_DATA) {
      size_t take = (zr->remaining < (len - off)) ? zr->remaining : (len - off);
      if (_out_file.write(buf + off, take) != take) {
        reset();
        return false;
      }
      zr->running_crc = ZipStreamWriter::crc32Update(zr->running_crc, buf + off, take);
      zr->remaining -= take;
      off += take;
      if (zr->remaining == 0) {
        _out_file.close();
        if ((zr->running_crc ^ 0xFFFFFFFF) != zr->expected_crc) {
          reset();
          return false;
        }
        zr->files_restored++;
        zr->state = ZR_SIG;
      }
    } else {  // ZR_SKIP_REST
      off = len;
    }
    zipYield(_yield_cb);
  }
  return _ctx && !_ctx->error;
}

bool ZipStreamRestore::finish(uint16_t *files_restored_out) {
  if (!_ctx) { return false; }
  bool ok = !_ctx->error && _ctx->cd_seen;
  if (files_restored_out) { *files_restored_out = _ctx->files_restored; }
  reset();
  return ok;
}
