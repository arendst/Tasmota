/*
  xdrv_150_virtual_relay.ino - Virtual relay support for Tasmota

  SPDX-FileCopyrightText: 2026 Theo Arends

  SPDX-License-Identifier: GPL-3.0-only
*/

/*********************************************************************************************\
 * Virtual relay
\*********************************************************************************************/

#define XDRV_150             150

/*********************************************************************************************/

#define D_SO_VRELAY "VRelay"  // SO49

const char kVRelayCommands[] PROGMEM = "|"  // No Prefix
  // SetOptions synonyms
  D_SO_VRELAY;

SO_SYNONYMS(kVRelaySynonyms,
  49
);

namespace VRELAY {
  uint8_t vrelay_first = 0;
  uint8_t vrelay_last = 0;

  void VRelayLog(void) {
    AddLog(LOG_LEVEL_INFO, PSTR("VRL: Virtual POWER%d to POWER%d"), vrelay_first, vrelay_last);
  }

  void VRelayInit(void) {
    if (Settings->param[P_VIRTUAL_RELAYS] > 0) {  // SetOption49 - (VRelay) Number of virtual relays
      uint32_t relay_offset = TasmotaGlobal.devices_present;
      uint32_t relay_max = Settings->param[P_VIRTUAL_RELAYS];
      relay_max -= UpdateDevicesPresent(relay_max);
      if (relay_max) {
        vrelay_first = relay_offset + 1;
        vrelay_last = relay_offset + relay_max;
        VRelayLog();
      }
    }
  }
} // end namespace VRELAY

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv150(uint32_t function) {
  bool result = false;

  switch (function) {
    case FUNC_SETUP_RING2:
      VRELAY::VRelayInit();
      break;
    case FUNC_COMMAND:
      result = DecodeCommand(kVRelayCommands, nullptr, kVRelaySynonyms);
      if (result && !XdrvMailbox.data_len && VRELAY::vrelay_first) {
        VRELAY::VRelayLog();
      }
      break;
    case FUNC_ACTIVE:
      result = VRELAY::vrelay_first;
      break;
  }
  return result;
}
