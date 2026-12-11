/*
  xdrv_96_mcp41u83.ino - MCP41U83 10-bit digital potentiometer support for Tasmota

  SPDX-FileCopyrightText: 2026 Tasmota contributors

  SPDX-License-Identifier: GPL-3.0-only
*/

#ifdef USE_I2C
#ifdef USE_MCP41U83
/*********************************************************************************************\
 * MCP41U83 - 10-bit single channel digital potentiometer with volatile and MTP nonvolatile
 *            wiper and selectable SPI/I2C interface (https://www.microchip.com/en-us/product/MCP41U83)
 *
 * This driver supports the I2C mode only (SPI2C pin strapped for I2C, CRC disabled = POR default).
 * The A1/A0 pins select the I2C address: 0b01011 A1 A0
 *
 * I2C Address: 0x2C .. 0x2F
 *
 * The device restores its nonvolatile (MTP) wiper on power-up, so no Tasmota setting is used.
 * The MTP memory allows only 1000 writes so it is never written automatically.
 *
 * Commands:
 *   Mcp41Wiper<x>                 - Show volatile wiper of device x (1..4)
 *   Mcp41Wiper<x> 0..1023         - Set volatile wiper (0 = terminal B, 512 = midscale, 1023 = terminal A)
 *   Mcp41Wiper<x> +[n] | -[n]     - Increment or decrement wiper by n steps (default 1)
 *   Mcp41NvWiper<x>               - Show nonvolatile (power-on) wiper and used MTP write cycles
 *   Mcp41NvWiper<x> 0..1023       - Store nonvolatile (power-on) wiper (max 1000 writes!)
 *   Mcp41Tcon<x>                  - Show terminal control register
 *   Mcp41Tcon<x> 0..7             - Set terminal control: bit2 = disconnect A, bit1 = disconnect W, bit0 = disconnect B
 *   Mcp41Reset<x>                 - Software reset: reload volatile wiper from MTP and reconnect all terminals
\*********************************************************************************************/

#define XDRV_96                     96
#define XI2C_100                    100   // See I2CDEVICES.md

#ifndef MCP41U83_ADDR
#define MCP41U83_ADDR               0x2C  // 0x2C .. 0x2F
#endif
#ifndef MCP41U83_MAX_DEVICES
#define MCP41U83_MAX_DEVICES        4
#endif

#define MCP41U83_WIPER_MAX          1023
#define MCP41U83_MTP_WRITES_MAX     1000
#define MCP41U83_MTP_TIMEOUT        120   // mSec - tWriteNV is max 100 mSec

// Memory map
#define MCP41U83_REG_VWIPER0        0x01  // Volatile wiper 0
#define MCP41U83_REG_NVWIPER0       0x03  // Nonvolatile (MTP) wiper 0
#define MCP41U83_REG_STATUS         0x08  // Status (read-only)
#define MCP41U83_REG_LOCK           0x09  // Bit1 LOCKNV, bit0 LOCKV
#define MCP41U83_REG_TCON0          0x0A  // Terminal control
#define MCP41U83_REG_RESET          0x0D  // Software reset (write 0x0A5)
#define MCP41U83_REG_NVW0_COUNT     0x15  // NV wiper 0 write cycle counter (read-only)

// Command byte = (register << 3) | operation
#define MCP41U83_OP_WRITE           0x00
#define MCP41U83_OP_INCREMENT       0x02
#define MCP41U83_OP_DECREMENT       0x04
#define MCP41U83_OP_READ            0x06
#define MCP41U83_CMD(reg, op)       (((reg) << 3) | (op))

#define MCP41U83_STATUS_MTPMA       0x0001  // MTP write or start-up in progress
#define MCP41U83_RESET_KEY          0x00A5

struct MCP41U83 {
  uint16_t wiper[MCP41U83_MAX_DEVICES];
  uint8_t address[MCP41U83_MAX_DEVICES];
  uint8_t bus[MCP41U83_MAX_DEVICES];
  uint8_t count;
} Mcp41;

/*********************************************************************************************\
 * Low level
\*********************************************************************************************/

bool Mcp41Read(uint32_t idx, uint32_t reg, uint16_t *data) {
  return I2cValidRead16(data, Mcp41.address[idx], MCP41U83_CMD(reg, MCP41U83_OP_READ), Mcp41.bus[idx]);
}

bool Mcp41Write(uint32_t idx, uint32_t reg, uint16_t data) {
  // Data is sent as two bytes: XXXXXX D9 D8, D7..D0
  return I2cWrite16(Mcp41.address[idx], MCP41U83_CMD(reg, MCP41U83_OP_WRITE), data & 0x03FF, Mcp41.bus[idx]);
}

bool Mcp41WaitReady(uint32_t idx) {
  // Poll MTPMA until the MTP write (or reload) has finished
  uint32_t timeout = millis() + MCP41U83_MTP_TIMEOUT;
  uint16_t status;
  do {
    delay(2);
    if (Mcp41Read(idx, MCP41U83_REG_STATUS, &status) && !(status & MCP41U83_STATUS_MTPMA)) {
      return true;
    }
  } while (!TimeReached(timeout));
  return false;
}

bool Mcp41UpdateWiper(uint32_t idx) {
  uint16_t wiper;
  if (Mcp41Read(idx, MCP41U83_REG_VWIPER0, &wiper)) {
    Mcp41.wiper[idx] = wiper & 0x03FF;
    return true;
  }
  return false;
}

bool Mcp41SetWiper(uint32_t idx, uint32_t value) {
  if (Mcp41Write(idx, MCP41U83_REG_VWIPER0, value)) {  // NACK if LOCKV is set
    Mcp41.wiper[idx] = value;
    return true;
  }
  return false;
}

bool Mcp41StepWiper(uint32_t idx, bool up, uint32_t steps) {
  uint8_t cmd = MCP41U83_CMD(MCP41U83_REG_VWIPER0, (up) ? MCP41U83_OP_INCREMENT : MCP41U83_OP_DECREMENT);
  while (steps--) {
    // Device NACKs when wiper is at zero or full scale
    if ((up && (Mcp41.wiper[idx] >= MCP41U83_WIPER_MAX)) || (!up && (0 == Mcp41.wiper[idx]))) { break; }
    if (!I2cWrite0(Mcp41.address[idx], cmd, Mcp41.bus[idx])) { break; }
    Mcp41.wiper[idx] += (up) ? 1 : -1;
  }
  return Mcp41UpdateWiper(idx);                        // Resync with device
}

/*********************************************************************************************\
 * Detection
\*********************************************************************************************/

void Mcp41Detect(void) {
  Mcp41.count = 0;
  for (uint32_t bus = 0; bus < MAX_I2C; bus++) {
    for (uint32_t address = MCP41U83_ADDR; address < MCP41U83_ADDR + 4; address++) {
      if (Mcp41.count >= MCP41U83_MAX_DEVICES) { return; }
      if (!I2cSetDevice(address, bus)) { continue; }
      // Sanity check as other devices share this address range
      uint16_t status;
      uint16_t wiper;
      if (!I2cValidRead16(&status, address, MCP41U83_CMD(MCP41U83_REG_STATUS, MCP41U83_OP_READ), bus)) { continue; }
      if (status & 0xFF80) { continue; }               // Only bits 0..6 are used
      if (!I2cValidRead16(&wiper, address, MCP41U83_CMD(MCP41U83_REG_VWIPER0, MCP41U83_OP_READ), bus)) { continue; }
      if (wiper > MCP41U83_WIPER_MAX) { continue; }

      I2cSetActiveFound(address, "MCP41U83", bus);
      Mcp41.address[Mcp41.count] = address;
      Mcp41.bus[Mcp41.count] = bus;
      Mcp41.wiper[Mcp41.count] = wiper;                // Keep wiper as restored from MTP or set before restart
      Mcp41.count++;
    }
  }
}

/*********************************************************************************************\
 * Commands
\*********************************************************************************************/

const char kMcp41Commands[] PROGMEM = "Mcp41|"  // Prefix
  "Wiper|NvWiper|Tcon|Reset";

void (* const Mcp41Command[])(void) PROGMEM = {
  &CmndMcp41Wiper, &CmndMcp41NvWiper, &CmndMcp41Tcon, &CmndMcp41Reset };

bool Mcp41ValidIndex(void) {
  return ((XdrvMailbox.index > 0) && (XdrvMailbox.index <= Mcp41.count));
}

void CmndMcp41Wiper(void) {
  // Mcp41Wiper<x> 0..1023 | +[n] | -[n]
  if (!Mcp41ValidIndex()) { return; }
  uint32_t idx = XdrvMailbox.index -1;
  bool ok = true;
  if (XdrvMailbox.data_len > 0) {
    char sign = XdrvMailbox.data[0];
    if (('+' == sign) || ('-' == sign)) {
      int32_t steps = abs(atoi(XdrvMailbox.data));
      if (0 == steps) { steps = 1; }                   // "+" or "-" only
      if (steps > MCP41U83_WIPER_MAX) { steps = MCP41U83_WIPER_MAX; }
      ok = Mcp41StepWiper(idx, ('+' == sign), steps);
    }
    else if ((XdrvMailbox.payload >= 0) && (XdrvMailbox.payload <= MCP41U83_WIPER_MAX)) {
      ok = Mcp41SetWiper(idx, XdrvMailbox.payload);
    }
  } else {
    ok = Mcp41UpdateWiper(idx);
  }
  if (ok) {
    ResponseCmndIdxNumber(Mcp41.wiper[idx]);
  } else {
    ResponseCmndError();
  }
}

void CmndMcp41NvWiper(void) {
  // Mcp41NvWiper<x> 0..1023
  if (!Mcp41ValidIndex()) { return; }
  uint32_t idx = XdrvMailbox.index -1;
  uint16_t count;
  if (!Mcp41Read(idx, MCP41U83_REG_NVW0_COUNT, &count)) {
    ResponseCmndError();
    return;
  }
  if ((XdrvMailbox.data_len > 0) && (XdrvMailbox.payload >= 0) && (XdrvMailbox.payload <= MCP41U83_WIPER_MAX)) {
    uint16_t nv_wiper;
    bool changed = !(Mcp41Read(idx, MCP41U83_REG_NVWIPER0, &nv_wiper) && ((nv_wiper & 0x03FF) == XdrvMailbox.payload));
    if (changed) {                                     // Save MTP write cycles
      if (count >= MCP41U83_MTP_WRITES_MAX) {
        ResponseCmndIdxChar(PSTR("MTP exhausted"));
        return;
      }
      if (!Mcp41Write(idx, MCP41U83_REG_NVWIPER0, XdrvMailbox.payload) ||  // NACK if LOCKNV is set
          !Mcp41WaitReady(idx)) {
        ResponseCmndError();
        return;
      }
      Mcp41Read(idx, MCP41U83_REG_NVW0_COUNT, &count);
    }
  }
  uint16_t nv_wiper;
  if (!Mcp41Read(idx, MCP41U83_REG_NVWIPER0, &nv_wiper)) {
    ResponseCmndError();
    return;
  }
  Response_P(PSTR("{\"%s%d\":{\"Wiper\":%d,\"Writes\":%d,\"Left\":%d}}"),
    XdrvMailbox.command, XdrvMailbox.index, nv_wiper & 0x03FF, count,
    (count < MCP41U83_MTP_WRITES_MAX) ? MCP41U83_MTP_WRITES_MAX - count : 0);
}

void CmndMcp41Tcon(void) {
  // Mcp41Tcon<x> 0..7
  if (!Mcp41ValidIndex()) { return; }
  uint32_t idx = XdrvMailbox.index -1;
  if ((XdrvMailbox.data_len > 0) && (XdrvMailbox.payload >= 0) && (XdrvMailbox.payload <= 7)) {
    if (!Mcp41Write(idx, MCP41U83_REG_TCON0, XdrvMailbox.payload)) {  // NACK if LOCKV is set
      ResponseCmndError();
      return;
    }
  }
  uint16_t tcon;
  if (Mcp41Read(idx, MCP41U83_REG_TCON0, &tcon)) {
    ResponseCmndIdxNumber(tcon & 0x07);
  } else {
    ResponseCmndError();
  }
}

void CmndMcp41Reset(void) {
  // Mcp41Reset<x>
  if (!Mcp41ValidIndex()) { return; }
  uint32_t idx = XdrvMailbox.index -1;
  if (Mcp41Write(idx, MCP41U83_REG_RESET, MCP41U83_RESET_KEY) &&
      Mcp41WaitReady(idx) &&
      Mcp41UpdateWiper(idx)) {
    ResponseCmndIdxChar(PSTR(D_JSON_DONE));
  } else {
    ResponseCmndError();
  }
}

/*********************************************************************************************\
 * Presentation
\*********************************************************************************************/

void Mcp41Show(bool json) {
  if (json) {
    ResponseAppend_P(PSTR(",\"MCP41U83\":{\"Wiper\":["));
    for (uint32_t idx = 0; idx < Mcp41.count; idx++) {
      ResponseAppend_P(PSTR("%s%d"), (idx) ? "," : "", Mcp41.wiper[idx]);
    }
    ResponseAppend_P(PSTR("]}"));
#ifdef USE_WEBSERVER
  } else {
    char index[8] = { 0 };
    for (uint32_t idx = 0; idx < Mcp41.count; idx++) {
      if (Mcp41.count > 1) {
        snprintf_P(index, sizeof(index), PSTR("%c%d"), IndexSeparator(), (int)(idx +1));
      }
      WSContentSend_PD(PSTR("{s}MCP41U83%s Wiper{m}%d / %d{e}"), index, Mcp41.wiper[idx], MCP41U83_WIPER_MAX);
    }
#endif  // USE_WEBSERVER
  }
}

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv96(uint32_t function) {
  if (!I2cEnabled(XI2C_100)) { return false; }

  bool result = false;

  if (FUNC_INIT == function) {
    Mcp41Detect();
  }
  else if (Mcp41.count) {
    switch (function) {
      case FUNC_JSON_APPEND:
        Mcp41Show(true);
        break;
#ifdef USE_WEBSERVER
      case FUNC_WEB_SENSOR:
        Mcp41Show(false);
        break;
#endif  // USE_WEBSERVER
      case FUNC_COMMAND:
        result = DecodeCommand(kMcp41Commands, Mcp41Command);
        break;
      case FUNC_ACTIVE:
        result = true;
        break;
    }
  }
  return result;
}

#endif  // USE_MCP41U83
#endif  // USE_I2C
