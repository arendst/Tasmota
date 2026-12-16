/*
  xdrv_150_virtual_relay.ino - Virtual relay support for Tasmota

  SPDX-FileCopyrightText: 2026 Theo Arends

  SPDX-License-Identifier: GPL-3.0-only
*/

/*********************************************************************************************\
 * Virtual relay
\*********************************************************************************************/

#define XDRV_150             150

bool VRelay_active = false;

/*********************************************************************************************/

#define D_SO_VRELAY "VRelay"  // SO49

const char kVRelayCommands[] PROGMEM = "|"  // No Prefix
  // SetOptions synonyms
  D_SO_VRELAY;

SO_SYNONYMS(kVRelaySynonyms,
  49
);

void VRelayInit(void) {
  if ((Settings->param[P_VIRTUAL_RELAYS] > 0) &&       // SetOption49 - (VRelay) Number of virtual relays
      (Settings->param[P_VIRTUAL_RELAYS] < MAX_RELAYS_SET)) {
    uint32_t relay_offset = TasmotaGlobal.devices_present;
    uint32_t relay_max = Settings->param[P_VIRTUAL_RELAYS];
    relay_max -= UpdateDevicesPresent(relay_max);
    if (relay_max) {
      VRelay_active = true;
      relay_max += relay_offset;
      AddLog(LOG_LEVEL_INFO, PSTR("VRL: Virtual POWER%d to POWER%d"), relay_offset +1, relay_max);
    }
  }
}

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv150(uint32_t function) {
  bool result = false;

  switch (function) {
    case FUNC_SETUP_RING2:
      VRelayInit();
      break;
    case FUNC_COMMAND:
      result = DecodeCommand(kVRelayCommands, nullptr, kVRelaySynonyms);
      break;
  }  
  if (VRelay_active) {
    switch (function) {
      case FUNC_ACTIVE:
        result = true;
        break;
    }
  }
  return result;
}
