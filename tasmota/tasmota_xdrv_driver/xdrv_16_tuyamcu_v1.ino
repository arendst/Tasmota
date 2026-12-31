/*
  xdrv_16_tuyamcu.ino - Tuya MCU support for Tasmota

  Copyright (C) 2021  Federico Leoni, digiblur, Joel Stein and Theo Arends

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifdef USE_LIGHT
#ifdef USE_TUYA_MCU
/*********************************************************************************************\
 * Tuya MCU V1
\*********************************************************************************************/

#define XDRV_16                16
#define XNRG_32                32   // Needs to be the last XNRG_xx

#ifndef TUYA_DIMMER_ID
#define TUYA_DIMMER_ID         0
#endif

#define TUYA_CMD_HEARTBEAT          0x00
#define TUYA_CMD_QUERY_PRODUCT      0x01
#define TUYA_CMD_MCU_CONF           0x02
#define TUYA_CMD_WIFI_STATE         0x03
#define TUYA_CMD_WIFI_RESET         0x04
#define TUYA_CMD_WIFI_SELECT        0x05
#define TUYA_CMD_SET_DP             0x06
#define TUYA_CMD_STATE              0x07
#define TUYA_CMD_QUERY_STATE        0x08
#define TUYA_CMD_INITIATING_UPGRADE 0x0A
#define TUYA_CMD_UPGRADE_PACKAGE    0x0B
#define TUYA_CMD_TEST_WIFI          0x0E
#define TUYA_CMD_SET_TIME           0x1C
#define TUYA_CMD_GET_NETWORK_STATUS 0x2B
#define TUYA_CMD_GET_WIFI_STRENGTH  0x24

#define TUYA_LOW_POWER_CMD_WIFI_STATE   0x02
#define TUYA_LOW_POWER_CMD_WIFI_RESET   0x03
#define TUYA_LOW_POWER_CMD_WIFI_CONFIG  0x04
#define TUYA_LOW_POWER_CMD_STATE        0x05

#define TUYA_TYPE_RAW          0x00
#define TUYA_TYPE_BOOL         0x01
#define TUYA_TYPE_VALUE        0x02
#define TUYA_TYPE_STRING       0x03
#define TUYA_TYPE_ENUM         0x04

#define TUYA_BUFFER_SIZE       256

#include <TasmotaSerial.h>

TasmotaSerial *TuyaSerial = nullptr;

void TuyaSendCmd(uint8_t cmd, uint8_t payload[], uint16_t payload_len);
uint8_t TuyaTxAckFor(uint8_t cmd);

// TX pacing. Heartbeat (0x00), local time (0x1C) and wifi state (0x03) are all
// sent from FUNC_EVERY_SECOND and can go out in the same tick. Some MCUs crash
// when they receive frames back to back.

// Minimum gap between frames. Matches the v2 driver.
#ifndef TUYA_TX_MIN_GAP_MS
#define TUYA_TX_MIN_GAP_MS      200
#endif
#ifndef TUYA_TX_QUEUE_LEN
#define TUYA_TX_QUEUE_LEN       12
#endif
// MCU must be silent this long before we send. Frames in an MCU burst are
// 10-20ms apart at 9600 baud.
#ifndef TUYA_TX_QUIET_MS
#define TUYA_TX_QUIET_MS        50
#endif
// Stop waiting for a reply after this. No effect unless > TUYA_TX_MIN_GAP_MS.
#ifndef TUYA_TX_ACK_TIMEOUT_MS
#define TUYA_TX_ACK_TIMEOUT_MS  400
#endif
// Max time the reply and quiet checks can hold a frame. Excludes the min gap.
#ifndef TUYA_TX_MAX_HOLD_MS
#define TUYA_TX_MAX_HOLD_MS     500
#endif
// No reply pending. Not 0, which is TUYA_CMD_HEARTBEAT.
#define TUYA_TX_ACK_NONE        0xFF
#define TUYA_TX_FRAME_MAX       72

struct TUYA {
  uint16_t Levels[5] = {0,0,0,0,0};       // Array to store the values of TuyaMCU channels
  uint16_t Snapshot[5] = {0,0,0,0,0};     // Array to store a snapshot of Tasmota actual channel values
  uint16_t EnumState[4] = {0,0,0,0};      // Array to store up to four Enum type 4 values
  char RGBColor[7] = "000000";            // Stores RGB Color string in Hex format
  uint16_t CTMin = 153;                   // Minimum CT level allowed - When SetOption82 is enabled will default to 200
  uint16_t CTMax = 500;                   // Maximum CT level allowed - When SetOption82 is enabled will default to 380
  bool ModeSet = false;                   // Controls 0 - Single Tone light, 1 - RGB Light
  int16_t Sensors[14];                    // Stores the values of Sensors connected to the Tuya Device
  bool SensorsValid[14];                  // Bool used for nullify the sensor value until a real value is received from the MCU
  bool SuspendTopic = false;              // Used to reduce the load at init time or when polling the configuraton on demand
  uint32_t ignore_topic_timeout = 0;      // Suppress the /STAT topic (if enabled) to avoid data overflow until the configuration is over
  bool ignore_dim = false;                // Flag to skip serial send to prevent looping when processing inbound states from the faceplate interaction
  uint8_t cmd_checksum = 0;               // Checksum of tuya command
  uint8_t data_len = 0;                   // Data lenght of command
  uint8_t wifi_state = -2;                // Keep MCU wifi-status in sync with WifiState()
  uint8_t heartbeat_timer = 0;            // 10 second heartbeat timer for tuya module
#ifdef USE_ENERGY_SENSOR
  uint32_t lastPowerCheckTime = 0;        // Time when last power was checked
#endif // USE_ENERGY_SENSOR
  char *buffer = nullptr;                 // Serial receive buffer
  int byte_counter = 0;                   // Index in serial receive buffer
  uint8_t last_button;
  bool low_power_mode = false;            // Normal or Low power mode protocol
  bool send_success_next_second = false;  // Second command success in low power mode
  uint32_t ignore_dimmer_cmd_timeout = 0; // Time until which received dimmer commands should be ignored
  bool ignore_tuyareceived = false;       // When a modeset changes ignore stat
  bool active;
  uint32_t time_last_cmd;                 // to compute timeout on response and not sending another message
  // TX queue, drained by TuyaTxDrain().
  struct {
    uint8_t len;
    uint8_t buf[TUYA_TX_FRAME_MAX];
  } tx_queue[TUYA_TX_QUEUE_LEN];
  uint8_t  tx_head = 0;                   // next slot to fill
  uint8_t  tx_tail = 0;                   // next slot to send
  uint8_t  tx_count = 0;                  // slots in use
  uint32_t tx_last_ms = 0;                // millis() of the last frame written
  uint32_t rx_last_ms = 0;                // millis() of the last byte received from the MCU
  uint32_t tx_hold_ms = 0;                // millis() when the head frame started waiting
  uint8_t  tx_ack_wait = TUYA_TX_ACK_NONE; // reply cmd expected from the MCU
} *Tuya = nullptr;                       // Allocated only if a TuyaMCU is selected

#define TUYA_CMD_TIMEOUT        200

#define D_JSON_TUYA_MCU_RECEIVED "TuyaReceived"

#define D_PRFX_TUYA "Tuya"
#define D_CMND_TUYA_MCU "MCU"
#define D_CMND_TUYA_MCU_SEND_STATE "Send"
#define D_CMND_TUYARGB "RGB"
#define D_CMND_TUYA_ENUM "Enum"
#define D_CMND_TUYA_ENUM_LIST "EnumList"
// #define D_CMND_TUYA_SET_TEMP "SetTemp"
// #define D_CMND_TUYA_SET_HUM "SetHum"
// #define D_CMND_TUYA_SET_TIMER "SetTimer"

const char kTuyaSensors[] PROGMEM = // List of available sensors (can be expanded in the future)
//          71              72          73            74            75
  "" D_JSON_TEMPERATURE "|TempSet|" D_JSON_HUMIDITY "|HumSet|" D_JSON_ILLUMINANCE
//         76            77             78              79                      80                     81     82     83     84
  "|" D_JSON_TVOC "|" D_JSON_ECO2 "|" D_JSON_CO2 "|" D_JSON_GAS "|" D_ENVIRONMENTAL_CONCENTRATION "|Timer1|Timer2|Timer3|TImer4";

const char kTuyaCommand[] PROGMEM = D_PRFX_TUYA "|"  // Prefix
  D_CMND_TUYA_MCU "|" D_CMND_TUYA_MCU_SEND_STATE "|" D_CMND_TUYARGB "|" D_CMND_TUYA_ENUM "|" D_CMND_TUYA_ENUM_LIST "|TempSetRes";

void (* const TuyaCommand[])(void) PROGMEM = {
  &CmndTuyaMcu, &CmndTuyaSend, &CmndTuyaRgb, &CmndTuyaEnum, &CmndTuyaEnumList, &CmndTuyaTempSetRes
};

const uint8_t TuyaExcludeCMDsFromMQTT[] PROGMEM = { // don't publish this received commands via MQTT if SetOption66 and SetOption137 is active (can be expanded in the future)
  TUYA_CMD_HEARTBEAT, TUYA_CMD_WIFI_STATE, TUYA_CMD_SET_TIME, TUYA_CMD_UPGRADE_PACKAGE, TUYA_CMD_GET_WIFI_STRENGTH, TUYA_CMD_GET_NETWORK_STATUS, TUYA_CMD_TEST_WIFI
};

/*********************************************************************************************\
 * Web Interface
\*********************************************************************************************/

bool IsModuleTuya(void) {
  bool is_tuya = Tuya && Tuya->active;
//#ifdef ESP8266
    // This is not a Tuya driven device. It uses a Tuya provided ESP8266. Why it was here is a mystery to me.
//  if (SK03_TUYA == TasmotaGlobal.module_type) {
//    is_tuya = true;
//  }
//#endif
  return is_tuya;
}

bool AsModuleTuyaMS(void) // ModeSet Layout
{
  return ((TasmotaGlobal.light_type > LT_RGB) && TuyaGetDpId(TUYA_MCU_FUNC_MODESET) != 0);
}

bool TuyaModeSet(void) // ModeSet Status
{
  return Tuya && Tuya->ModeSet;
}

/*********************************************************************************************\
 * Web Interface
\*********************************************************************************************/

/*
TuyaSend<x> dpId,data

TuyaSend0 -> Sends TUYA_CMD_QUERY_STATE
TuyaSend1 11,1 -> Sends boolean (Type 1) data 0/1 to dpId 11 (Max data length 1 byte)
TuyaSend2 11,100 -> Sends integer (Type 2) data 100 to dpId 11 (Max data length 4 bytes)
TuyaSend2 11,0xAABBCCDD -> Sends 4 bytes (Type 2) data to dpId 11 (Max data length 4 bytes)
TuyaSend3 11,ThisIsTheData -> Sends the supplied string (Type 3) to dpId 11 ( Max data length not-known)
TuyaSend4 11,1 -> Sends enum (Type 4) data 1 to dpId 11 (Max data length 1 bytes)
TuyaSend5 11,ABCD -> Sends an HEX string (Type 3) data to dpId
TuyaSend6 11,ABCD -> Sends raw (Type 0) data to dpId

*/

void CmndTuyaSend(void) {
  if (XdrvMailbox.index == 0) {
    TuyaRequestState(0);
    ResponseCmndDone();
  } else if (XdrvMailbox.index == 8) {
    TuyaRequestState(8);
    ResponseCmndDone();
  } else if (XdrvMailbox.index == 9) { // TuyaSend Topic Toggle
    Settings->tuyamcu_topic = !Settings->tuyamcu_topic;
    AddLog(LOG_LEVEL_INFO, PSTR("TYA: TuyaMCU Stat Topic %s"), (Settings->tuyamcu_topic ? PSTR("enabled") : PSTR("disabled")));
    ResponseCmndDone();
  } else {
    if (XdrvMailbox.data_len > 0) {
      char *p;
      char *data = nullptr;
      uint8_t i = 0;
      uint8_t dpId = 0;
      for (char *str = strtok_r(XdrvMailbox.data, ", ", &p); str && i < 2; str = strtok_r(nullptr, ", ", &p)) {
        if ( i == 0) {
          dpId = strtoul(str, nullptr, 0);
        } else {
          data = str;
        }
        i++;
      }

      if (data) {
        if (1 == XdrvMailbox.index) {
          TuyaSendBool(dpId, strtoul(data, nullptr, 0));
        } else if (2 == XdrvMailbox.index) {
          TuyaSendValue(dpId, strtoull(data, nullptr, 0));
        } else if (3 == XdrvMailbox.index) {
          TuyaSendString(dpId, data);
        } else if (5 == XdrvMailbox.index) {
          TuyaSendHexString(dpId, data);
        } else if (4 == XdrvMailbox.index) {
          TuyaSendEnum(dpId, strtoul(data, nullptr, 0));
        } else if (6 == XdrvMailbox.index) {
          TuyaSendRaw(dpId, data);
        } else if (7 == XdrvMailbox.index) {
          uint8_t cmd = dpId;
          // send ANY cmd with payload from hex string
          // calculates length and checksum for you.
          // like "0," to send a heartbeat, "3,4" to set wifi led mode,
          // "0x1c,0110041305060702" - set local time
          // sends immediately....
          uint16_t strSize = strlen(data);
          uint16_t len = strSize/2;
          uint8_t value[len];
          convertHexStringtoBytes(value, data, len);
          TuyaSendCmd(cmd, value, len);
        }
        ResponseCmndDone();
      }
    }
  }
//  {"TuyaSend":"error"}
}

// TuyaMcu fnid,dpid

void CmndTuyaMcu(void) {
  if (XdrvMailbox.data_len > 0) {
    char *p;
    uint8_t i = 0;
    uint8_t parm[3] = { 0 };
    for (char *str = strtok_r(XdrvMailbox.data, ", ", &p); str && i < 2; str = strtok_r(nullptr, ", ", &p)) {
      parm[i] = strtoul(str, nullptr, 0);
      i++;
    }

    if (TuyaFuncIdValid(parm[0])) {
      bool DualDim;
      if (TUYA_MCU_FUNC_DIMMER2 == parm[0] && parm[1] != 0) {
        if (TuyaGetDpId(TUYA_MCU_FUNC_DIMMER) != 0) { 
          DualDim = true;
        }
      } else if (TUYA_MCU_FUNC_DIMMER == parm[0] && parm[1] != 0) {
        if (TuyaGetDpId(TUYA_MCU_FUNC_DIMMER2) != 0) { 
          DualDim = true;
        }
      } else if ((TUYA_MCU_FUNC_DIMMER == parm[0] && parm[1] == 0) || (TUYA_MCU_FUNC_DIMMER2 == parm[0] && parm[1] == 0)) { 
        DualDim = false;
      };
      if (DualDim) { // If the second dimmer is enabled CT, RGB or WHITE function must be removed
        if (TuyaGetDpId(TUYA_MCU_FUNC_CT) != 0) { TuyaAddMcuFunc(TUYA_MCU_FUNC_CT, 0); }
        if (TuyaGetDpId(TUYA_MCU_FUNC_RGB) != 0) { TuyaAddMcuFunc(TUYA_MCU_FUNC_RGB, 0); }
        if (TuyaGetDpId(TUYA_MCU_FUNC_WHITE) != 0) { TuyaAddMcuFunc(TUYA_MCU_FUNC_WHITE, 0); }
        Settings->flag3.pwm_multi_channels = 1;
      } else { 
        Settings->flag3.pwm_multi_channels = 0;
      }
      TuyaAddMcuFunc(parm[0], parm[1]);
      TasmotaGlobal.restart_flag = 2;
    } else {
      AddLog(LOG_LEVEL_ERROR, PSTR("TYA: TuyaMcu Invalid function id=%d"), parm[0]);
    }
  }

  Response_P(PSTR("{\"%s\":["), XdrvMailbox.command);  // Builds TuyaMCU
  bool added = false;
  for (uint8_t i = 0; i < MAX_TUYA_FUNCTIONS; i++) {
    if (Settings->tuya_fnid_map[i].fnid != 0) {
      if (added) {
        ResponseAppend_P(PSTR(","));
      }
      ResponseAppend_P(PSTR("{\"fnId\":%d,\"dpId\":%d}" ), Settings->tuya_fnid_map[i].fnid, Settings->tuya_fnid_map[i].dpid);
      added = true;
    }
  }
  ResponseAppend_P(PSTR("]}"));
}

void CmndTuyaRgb(void) { // Command to control the RGB format

  uint16_t payload = XdrvMailbox.payload;

  if (XdrvMailbox.data_len > 0) {
    if (payload < 0 || payload > 3 || TuyaGetDpId(TUYA_MCU_FUNC_RGB) == 0) {
      return;
    } else {
/*
      if (payload != Settings->tuya_fnid_map[230].dpid) { // fnid 230 is reserved for RGB
        Settings->tuya_fnid_map[230].fnid = 230;
        Settings->tuya_fnid_map[230].dpid = payload;
      }
*/
      if (payload != TuyaGetDpId(230)) { // fnid 230 is reserved for RGB
        TuyaAddMcuFunc(230, payload);
      }
    }
  }
//  ResponseCmndNumber(Settings->tuya_fnid_map[230].dpid);
  ResponseCmndNumber(TuyaGetDpId(230));
}

void CmndTuyaTempSetRes(void)
{
  if ((XdrvMailbox.payload >= 0) && (XdrvMailbox.payload <= 3)) {
    Settings->mbflag2.temperature_set_res = XdrvMailbox.payload;
  }
  ResponseCmndNumber(Settings->mbflag2.temperature_set_res);
}

void CmndTuyaEnum(void) { // Command to control up to four type 4 Enum
  uint16_t EnumIdx = XdrvMailbox.index;
  int32_t payload = XdrvMailbox.payload;

  if (EnumIdx > 4 || TuyaGetDpId(TUYA_MCU_FUNC_ENUM1 + (EnumIdx-1)) == 0) {
    return;
  }

  if (XdrvMailbox.data_len > 0) {
//    if (payload < 0 || payload > Settings->tuya_fnid_map[EnumIdx + 230].dpid ) {
    if (payload < 0 || payload > TuyaGetDpId(EnumIdx + 230)) {
      return;
    } else {
      if (payload != Tuya->EnumState[EnumIdx-1]) {
        Tuya->EnumState[EnumIdx-1] = payload;
        TuyaSendEnum(TuyaGetDpId(TUYA_MCU_FUNC_ENUM1 + (EnumIdx-1)), payload);
      }
      ResponseCmndIdxNumber(Tuya->EnumState[EnumIdx-1]);
    }
  } else {
    Response_P(PSTR("{\"%s\":{"), XdrvMailbox.command);  // Builds TuyaEnum
    bool added = false;
    for (uint8_t i = 0; i <= 3; i++) {
      if (TuyaGetDpId(TUYA_MCU_FUNC_ENUM1 + i) != 0) {
        if (added) {
          ResponseAppend_P(PSTR(","));
        }
        ResponseAppend_P(PSTR("\"Enum%d\":%d"), i + 1, Tuya->EnumState[i]); // Returns the actual values of Enum as list
        added = true;
      }
    }
    ResponseAppend_P(PSTR("}}"));
  }
}

void CmndTuyaEnumList(void) { // Command to declare the number of items in list for up to four type 4 enum. Min = 0, Max = 31, Default = 0

  if (XdrvMailbox.data_len > 0) {
    char *p;
    uint8_t i = 0;
    uint8_t parm[3] = { 0 };
    for (char *str = strtok_r(XdrvMailbox.data, ", ", &p); str && i < 2; str = strtok_r(nullptr, ", ", &p)) {
      parm[i] = strtoul(str, nullptr, 0);
      i++;
    }
    if ((parm[0] >= 1 && parm[0] <= 4) && (parm[1] >= 1 && parm[1] <= 31)) {
      uint16_t idx = parm[0] + 230; // fnid 231, 232, 233 and 234 are reserved for enum
/*
      Settings->tuya_fnid_map[idx].fnid = idx;
      Settings->tuya_fnid_map[idx].dpid = parm[1];
*/
      TuyaAddMcuFunc(idx, parm[1]);
    }
  }
  if ((TuyaGetDpId(TUYA_MCU_FUNC_ENUM1) != 0) || (TuyaGetDpId(TUYA_MCU_FUNC_ENUM2) != 0) ||
      (TuyaGetDpId(TUYA_MCU_FUNC_ENUM3) != 0) || (TuyaGetDpId(TUYA_MCU_FUNC_ENUM4) != 0)) {
    Response_P(PSTR("{\"%s\":{"), XdrvMailbox.command);  // Builds TuyaEnumList
    bool added = false;
    for (uint8_t i = 0; i <= 3; i++) {
      if (TuyaGetDpId(TUYA_MCU_FUNC_ENUM1 + i) != 0) {
        if (added) {
          ResponseAppend_P(PSTR(","));
//          if ( Settings->tuya_fnid_map[i + 231].dpid > 31 ) { Settings->tuya_fnid_map[i + 231].dpid = 0; } // default to 0 it the value exceed the range
          if ( TuyaGetDpId(i + 231) > 31 ) { 
            TuyaAddMcuFunc(i + 231, 0);  // default to 0 it the value exceed the range
          }
        }
//        ResponseAppend_P(PSTR("\"Enum%d\":%d"), i + 1, Settings->tuya_fnid_map[i + 231].dpid); // fnid 231, 232, 233 and 234 are reserved for Enum
        ResponseAppend_P(PSTR("\"Enum%d\":%d"), i + 1, TuyaGetDpId(i + 231)); // fnid 231, 232, 233 and 234 are reserved for Enum
        added = true;
      }
    }
    ResponseAppend_P(PSTR("}}"));
  } else { return; }
}

int StrCmpNoCase(char const *Str1, char const *Str2) // Compare case sensistive RGB strings
{
  for (;; Str1++, Str2++) {
    int StrCmp = tolower((unsigned char)*Str1) - tolower((unsigned char)*Str2);
    if (StrCmp != 0 || !*Str1) { return StrCmp; }
  }
}

float TuyaAdjustedTemperature(int16_t packetValue, uint8_t res)
{
    switch (res)
    {
    case 1:
        return (float)packetValue / 10.0f;
        break;
    case 2:
        return (float)packetValue / 100.0f;
        break;
    case 3:
        return (float)packetValue / 1000.0f;
        break;
    default:
        return (float)packetValue;
        break;
    }
}

/*********************************************************************************************\
 * Internal Functions
\*********************************************************************************************/

void TuyaAddMcuFunc(uint8_t fnId, uint8_t dpId) {
  if (fnId == 0 || dpId == 0) { // Delete entry
    for (uint8_t i = 0; i < MAX_TUYA_FUNCTIONS; i++) {
      if ((dpId > 0 && Settings->tuya_fnid_map[i].dpid == dpId) ||
          (fnId > TUYA_MCU_FUNC_NONE && Settings->tuya_fnid_map[i].fnid == fnId)) {
        Settings->tuya_fnid_map[i].fnid = TUYA_MCU_FUNC_NONE;
        Settings->tuya_fnid_map[i].dpid = 0;
        break;
      }
    }
  } else {             // Add or update
    bool added = false;
    for (uint8_t i = 0; i < MAX_TUYA_FUNCTIONS; i++) {
      if (Settings->tuya_fnid_map[i].fnid == fnId || Settings->tuya_fnid_map[i].fnid == TUYA_MCU_FUNC_NONE) {
        if (!added) {  // Update entry if exisiting entry or add
          Settings->tuya_fnid_map[i].fnid = fnId;
          Settings->tuya_fnid_map[i].dpid = dpId;
          added = true;
        }
        else {         // Remove existing entry if added to empty place
          Settings->tuya_fnid_map[i].fnid = TUYA_MCU_FUNC_NONE;
          Settings->tuya_fnid_map[i].dpid = 0;
        }
      }
    }
  }
  UpdateDevices();
}

void UpdateDevices() {
  for (uint8_t i = 0; i < MAX_TUYA_FUNCTIONS; i++) {
    uint8_t fnId = Settings->tuya_fnid_map[i].fnid;
    if (fnId > TUYA_MCU_FUNC_NONE && Settings->tuya_fnid_map[i].dpid > 0) {

      if (fnId >= TUYA_MCU_FUNC_REL1 && fnId <= TUYA_MCU_FUNC_REL8) { //Relay
        bitClear(TasmotaGlobal.rel_inverted, fnId - TUYA_MCU_FUNC_REL1);
      } else if (fnId >= TUYA_MCU_FUNC_REL1_INV && fnId <= TUYA_MCU_FUNC_REL8_INV) { // Inverted Relay
        bitSet(TasmotaGlobal.rel_inverted, fnId - TUYA_MCU_FUNC_REL1_INV);
      }
    }
  }
}

inline bool TuyaFuncIdValid(uint8_t fnId) {
  return (fnId >= TUYA_MCU_FUNC_SWT1 && fnId <= TUYA_MCU_FUNC_SWT4) ||
          (fnId >= TUYA_MCU_FUNC_REL1 && fnId <= TUYA_MCU_FUNC_REL8) ||
          (fnId >= TUYA_MCU_FUNC_DIMMER && fnId <= TUYA_MCU_FUNC_REPORT2) ||
          (fnId >= TUYA_MCU_FUNC_POWER && fnId <= TUYA_MCU_FUNC_POWER_TOTAL) ||
          (fnId >= TUYA_MCU_FUNC_REL1_INV && fnId <= TUYA_MCU_FUNC_REL8_INV) ||
          (fnId >= TUYA_MCU_FUNC_ENUM1 && fnId <= TUYA_MCU_FUNC_ENUM4) ||
          (fnId >= TUYA_MCU_FUNC_MOTOR_DIR && fnId <= TUYA_MCU_FUNC_DUMMY) ||
          (fnId == TUYA_MCU_FUNC_LOWPOWER_MODE) ||
          (fnId >= TUYA_MCU_FUNC_TEMP && fnId <= TUYA_MCU_FUNC_HUMSET) ||
          (fnId >= TUYA_MCU_FUNC_LX && fnId <= TUYA_MCU_FUNC_PM25) ||
          (fnId >= TUYA_MCU_FUNC_TIMER1 && fnId <= TUYA_MCU_FUNC_TIMER4);
}
uint8_t TuyaGetFuncId(uint8_t dpid) {
  for (uint8_t i = 0; i < MAX_TUYA_FUNCTIONS; i++) {
    if (Settings->tuya_fnid_map[i].dpid == dpid) {
      return Settings->tuya_fnid_map[i].fnid;
    }
  }
  return TUYA_MCU_FUNC_NONE;
}

uint8_t TuyaGetDpId(uint8_t fnId) {
  for (uint8_t i = 0; i < MAX_TUYA_FUNCTIONS; i++) {
    if (Settings->tuya_fnid_map[i].fnid == fnId) {
      return Settings->tuya_fnid_map[i].dpid;
    }
  }
  return 0;
}

// millis(), with 0 mapped to 1 since 0 means unset. Not millis() | 1: a stamp
// ahead of millis() makes now - stamp wrap to ~49 days.
static inline uint32_t TuyaStamp(void)
{
  uint32_t now = millis();
  return now ? now : 1;
}

void TuyaTxWrite(const uint8_t *frame, uint8_t len)
{
  TuyaSerial->write(frame, len);
  TuyaSerial->flush();
  Tuya->tx_last_ms = TuyaStamp();
  Tuya->tx_ack_wait = TuyaTxAckFor(frame[3]);

  char log_data[700];                       // Was MAX_LOGSZ
  uint32_t pos = snprintf_P(log_data, sizeof(log_data), PSTR("TYA: Send \""));
  for (uint32_t i = 0; (i < len) && (pos + 4 < sizeof(log_data)); ++i) {
    pos += snprintf_P(log_data + pos, sizeof(log_data) - pos, PSTR("%02x"), frame[i]);
  }
  snprintf_P(log_data + pos, sizeof(log_data) - pos, PSTR("\""));
  AddLogData(LOG_LEVEL_DEBUG, log_data);
}

// Commands that need only one copy in the queue.
bool TuyaTxIsCollapsible(uint8_t cmd)
{
  return (cmd == TUYA_CMD_HEARTBEAT) ||
         (cmd == TUYA_CMD_QUERY_STATE) ||
         (cmd == TUYA_CMD_SET_TIME) ||
         (cmd == TUYA_CMD_WIFI_STATE);
}

// Command the MCU replies with, or TUYA_TX_ACK_NONE. The spec says 0x06 and
// 0x08 need no response.
uint8_t TuyaTxAckFor(uint8_t cmd)
{
  switch (cmd) {
    case TUYA_CMD_HEARTBEAT:
    case TUYA_CMD_WIFI_STATE: return cmd;
  }
  return TUYA_TX_ACK_NONE;
}

// False while any of these hold:
//   byte_counter  a frame is being received
//   tx_ack_wait   a reply is pending, up to TUYA_TX_ACK_TIMEOUT_MS
//   tx_last_ms    less than TUYA_TX_MIN_GAP_MS since the last send
//   rx_last_ms    less than TUYA_TX_QUIET_MS since the last byte in
bool TuyaTxMayWrite(void)
{
  if (Tuya->byte_counter) { return false; }
  uint32_t now = millis();
  if ((Tuya->tx_ack_wait != TUYA_TX_ACK_NONE) && ((now - Tuya->tx_last_ms) < TUYA_TX_ACK_TIMEOUT_MS)) { return false; }
  if (Tuya->tx_last_ms && ((now - Tuya->tx_last_ms) < TUYA_TX_MIN_GAP_MS)) { return false; }
  if (Tuya->rx_last_ms && ((now - Tuya->rx_last_ms) < TUYA_TX_QUIET_MS)) { return false; }
  return true;
}

// Datapoint id a queued frame writes, or 0 if it is not a datapoint write.
// Frame layout: 55 AA 00 cmd len_hi len_lo dpid type ...
uint8_t TuyaTxFrameDpId(const uint8_t *frame, uint8_t len)
{
  if ((len < 8) || (frame[3] != TUYA_CMD_SET_DP)) { return 0; }
  return frame[6];
}

// Sends at most one queued frame. Called from FUNC_LOOP.
void TuyaTxDrain(void)
{
  if (!Tuya->tx_count || !TuyaSerial) { return; }

  // Min gap is checked outside the hold timer.
  uint32_t now = millis();
  if (Tuya->tx_last_ms && ((now - Tuya->tx_last_ms) < TUYA_TX_MIN_GAP_MS)) {
    Tuya->tx_hold_ms = 0;
    return;
  }

  if (!TuyaTxMayWrite()) {
    if (!Tuya->tx_hold_ms) { Tuya->tx_hold_ms = TuyaStamp(); }
    uint32_t held = now - Tuya->tx_hold_ms;
    // Send anyway after TUYA_TX_MAX_HOLD_MS so a chatty MCU can't block us.
    if (held < TUYA_TX_MAX_HOLD_MS) { return; }
    AddLog(LOG_LEVEL_DEBUG_MORE, PSTR("TYA: Tx held %ums, sending anyway"), held);
  }
  Tuya->tx_hold_ms = 0;

  TuyaTxWrite(Tuya->tx_queue[Tuya->tx_tail].buf, Tuya->tx_queue[Tuya->tx_tail].len);
  Tuya->tx_tail = (Tuya->tx_tail + 1) % TUYA_TX_QUEUE_LEN;
  Tuya->tx_count--;
}

void TuyaSendCmd(uint8_t cmd, uint8_t payload[] = nullptr, uint16_t payload_len = 0)
{
  Tuya->time_last_cmd = TuyaStamp();         // issue time, frame may be queued
  uint8_t frame[TUYA_TX_FRAME_MAX];
  uint16_t frame_len = payload_len + 7;     // 55 AA 00 cmd len_hi len_lo <payload> checksum
  uint8_t checksum = (0xFF + cmd + (payload_len >> 8) + (payload_len & 0xFF));

  frame[0] = 0x55;                          // Tuya header 55AA
  frame[1] = 0xAA;
  frame[2] = 0x00;                          // version 00
  frame[3] = cmd;                           // Tuya command
  frame[4] = payload_len >> 8;              // following data length (Hi)
  frame[5] = payload_len & 0xFF;            // following data length (Lo)

  if (frame_len > TUYA_TX_FRAME_MAX) {
    // Too big for a queue slot (long string datapoints): write it directly.
    for (uint32_t i = 0; i < payload_len; ++i) { checksum += payload[i]; }
    TuyaSerial->write(frame, 6);
    TuyaSerial->write(payload, payload_len);
    TuyaSerial->write(checksum);
    TuyaSerial->flush();
    Tuya->tx_last_ms = TuyaStamp();
    Tuya->tx_ack_wait = TuyaTxAckFor(cmd);
    AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Send oversized frame unpaced, cmd %02x len %d"), cmd, payload_len);
    return;
  }

  for (uint32_t i = 0; i < payload_len; ++i) {
    frame[6 + i] = payload[i];
    checksum += payload[i];
  }
  frame[frame_len - 1] = checksum;

  // Send now if the line is clear, otherwise queue it.
  if (!Tuya->tx_count && TuyaTxMayWrite()) {
    TuyaTxWrite(frame, frame_len);
    return;
  }

  // Overwrite a matching queued frame in place. Datapoint writes match on dpid,
  // collapsible commands on cmd.
  uint8_t dpid = TuyaTxFrameDpId(frame, frame_len);
  for (uint32_t n = 0; n < Tuya->tx_count; n++) {
    uint8_t i = (Tuya->tx_tail + n) % TUYA_TX_QUEUE_LEN;
    bool collapse;
    if (dpid) {
      collapse = (TuyaTxFrameDpId(Tuya->tx_queue[i].buf, Tuya->tx_queue[i].len) == dpid);
    } else {
      collapse = (Tuya->tx_queue[i].buf[3] == cmd) && TuyaTxIsCollapsible(cmd);
    }
    if (collapse) {
      Tuya->tx_queue[i].len = frame_len;
      memcpy(Tuya->tx_queue[i].buf, frame, frame_len);
      return;
    }
  }

  if (Tuya->tx_count >= TUYA_TX_QUEUE_LEN) {
    // Queue full. Drop the oldest query state, set time or wifi state frame,
    // since those are resent periodically.
    int evict = -1;
    for (uint32_t n = 0; n < Tuya->tx_count; n++) {
      uint8_t i = (Tuya->tx_tail + n) % TUYA_TX_QUEUE_LEN;
      uint8_t qcmd = Tuya->tx_queue[i].buf[3];
      if ((qcmd == TUYA_CMD_QUERY_STATE) ||
          (qcmd == TUYA_CMD_SET_TIME) ||
          (qcmd == TUYA_CMD_WIFI_STATE)) { evict = i; break; }
    }
    if (evict < 0) {
      // None queued: drop the oldest frame and keep the new one.
      evict = Tuya->tx_tail;
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Tx queue full, evicting oldest cmd %02x for cmd %02x"),
             Tuya->tx_queue[evict].buf[3], cmd);
    }
    // Shift later frames down one slot.
    while (true) {
      uint8_t next = (evict + 1) % TUYA_TX_QUEUE_LEN;
      if (next == Tuya->tx_head) { break; }
      Tuya->tx_queue[evict].len = Tuya->tx_queue[next].len;
      memcpy(Tuya->tx_queue[evict].buf, Tuya->tx_queue[next].buf, Tuya->tx_queue[next].len);
      evict = next;
    }
    Tuya->tx_head = (Tuya->tx_head + TUYA_TX_QUEUE_LEN - 1) % TUYA_TX_QUEUE_LEN;
    Tuya->tx_count--;
  }

  Tuya->tx_queue[Tuya->tx_head].len = frame_len;
  memcpy(Tuya->tx_queue[Tuya->tx_head].buf, frame, frame_len);
  Tuya->tx_head = (Tuya->tx_head + 1) % TUYA_TX_QUEUE_LEN;
  Tuya->tx_count++;
}

void TuyaSendState(uint8_t id, uint8_t type, uint8_t* value)
{
  uint16_t payload_len = 4;
  uint8_t payload_buffer[8];
  payload_buffer[0] = id;
  payload_buffer[1] = type;
  switch (type) {
    case TUYA_TYPE_BOOL:
    case TUYA_TYPE_ENUM:
      payload_len += 1;
      payload_buffer[2] = 0x00;
      payload_buffer[3] = 0x01;
      payload_buffer[4] = value[0];
      break;
    case TUYA_TYPE_VALUE:
      payload_len += 4;
      payload_buffer[2] = 0x00;
      payload_buffer[3] = 0x04;
      payload_buffer[4] = value[3];
      payload_buffer[5] = value[2];
      payload_buffer[6] = value[1];
      payload_buffer[7] = value[0];
      break;

  }

  TuyaSendCmd(TUYA_CMD_SET_DP, payload_buffer, payload_len);
}

void TuyaSendBool(uint8_t id, bool value)
{
  TuyaSendState(id, TUYA_TYPE_BOOL, (uint8_t*)&value);
}

void TuyaSendValue(uint8_t id, uint32_t value)
{
  TuyaSendState(id, TUYA_TYPE_VALUE, (uint8_t*)(&value));
}

void TuyaSendEnum(uint8_t id, uint32_t value)
{
  TuyaSendState(id, TUYA_TYPE_ENUM, (uint8_t*)(&value));
}

static uint16_t convertHexStringtoBytes (uint8_t * dest, char src[], uint16_t src_len){
  if (NULL == dest || NULL == src || 0 == src_len){
    return 0;
  }

  char hexbyte[3];
  hexbyte[2] = 0;
  uint16_t i;

  for (i = 0; i < src_len; i++) {
    hexbyte[0] = src[2*i];
    hexbyte[1] = src[2*i+1];
    dest[i] = strtol(hexbyte, NULL, 16);
  }

  return i;
}

void TuyaSendHexString(uint8_t id, char data[]) {

  uint16_t len = strlen(data)/2;
  uint16_t payload_len = 4 + len;
  uint8_t payload_buffer[payload_len];
  payload_buffer[0] = id;
  payload_buffer[1] = TUYA_TYPE_STRING;
  payload_buffer[2] = len >> 8;
  payload_buffer[3] = len & 0xFF;

  (void) convertHexStringtoBytes(&payload_buffer[4], data, len);

  TuyaSendCmd(TUYA_CMD_SET_DP, payload_buffer, payload_len);
}

void TuyaSendString(uint8_t id, const char data[]) {

  uint16_t len = strlen(data);
  uint16_t payload_len = 4 + len;
  uint8_t payload_buffer[payload_len];
  payload_buffer[0] = id;
  payload_buffer[1] = TUYA_TYPE_STRING;
  payload_buffer[2] = len >> 8;
  payload_buffer[3] = len & 0xFF;

  for (uint16_t i = 0; i < len; i++) {
    payload_buffer[4+i] = data[i];
  }

  TuyaSendCmd(TUYA_CMD_SET_DP, payload_buffer, payload_len);
}

void TuyaSendRaw(uint8_t id, char data[]) {
  char* beginPos = strchr(data, 'x');
  if(!beginPos) {
    beginPos = strchr(data, 'X');
  }
  if(!beginPos) {
    beginPos = data;
  } else {
    beginPos += 1;
  }
  uint16_t strSize = strlen(beginPos);
  uint16_t len = strSize/2;
  uint16_t payload_len = 4 + len;
  uint8_t payload_buffer[payload_len];
  payload_buffer[0] = id;
  payload_buffer[1] = TUYA_TYPE_RAW;
  payload_buffer[2] = len >> 8;
  payload_buffer[3] = len & 0xFF;

  (void) convertHexStringtoBytes(&payload_buffer[4], beginPos, len);

  TuyaSendCmd(TUYA_CMD_SET_DP, payload_buffer, payload_len);
}
bool TuyaSetPower(void)
{
  bool status = false;

  uint8_t rpower = XdrvMailbox.index;
  int16_t source = XdrvMailbox.payload;

  uint8_t dpid = TuyaGetDpId(TUYA_MCU_FUNC_REL1 + TasmotaGlobal.active_device - 1);
  if (dpid == 0) dpid = TuyaGetDpId(TUYA_MCU_FUNC_REL1_INV + TasmotaGlobal.active_device - 1);

  if (source != SRC_SWITCH && TuyaSerial) {  // ignore to prevent loop from pushing state from faceplate interaction
    TuyaSendBool(dpid, bitRead(rpower, TasmotaGlobal.active_device-1) ^ bitRead(TasmotaGlobal.rel_inverted, TasmotaGlobal.active_device-1));
    delay(20); // Hack when power is off and dimmer is set then both commands go too soon to Serial out.
    status = true;
  }
  return status;
}

bool TuyaSetChannels(void)
{
  uint16_t hue, TuyaData;
  uint8_t sat, bri;
  uint8_t TuyaIdx = 0;
  char hex_char[15];
  bool noupd = false;
  bool LightMode = TuyaGetDpId(TUYA_MCU_FUNC_MODESET) != 0;
  uint8_t idx = 0;
  snprintf_P(hex_char, sizeof(hex_char), PSTR("000000000000"));

  if (LT_W == TasmotaGlobal.light_type) {
    Tuya->Snapshot[0] = light_state.getDimmer();
  }
  if (LT_CW == TasmotaGlobal.light_type || LT_RGBWC == TasmotaGlobal.light_type) {
    idx = 1;
    if (LT_CW == TasmotaGlobal.light_type && Settings->flag3.pwm_multi_channels && (TuyaGetDpId(TUYA_MCU_FUNC_DIMMER2) != 0)) {
      // Special setup for dual dimmer (like the MOES 2 Way Dimmer) emulating 2 PWM channels
      Tuya->Snapshot[0] = changeUIntScale(Light.current_color[0], 0, 255, 0, 100);
      Tuya->Snapshot[1] = changeUIntScale(Light.current_color[1], 0, 255, 0, 100);
    } else { // CT Light or RGBWC
      getCTRange(&Tuya->CTMin, &Tuya->CTMax); // SetOption82 - Reduce the CT range from 153..500 to 200..380 to accomodate with Alexa range
      Tuya->Snapshot[0] = light_state.getDimmer();
      Tuya->Snapshot[1] = light_state.getCT();
    }
  }
  if (LT_RGBW == TasmotaGlobal.light_type) {
    idx = 1;
    Tuya->Snapshot[0] = light_state.getDimmer(1);
    Tuya->Snapshot[1] = light_state.getDimmer(2);
  }

  if (TasmotaGlobal.light_type > LT_BASIC) {

    if (LT_RGB != TasmotaGlobal.light_type) {
      for (uint8_t i = 0; i <= idx; i++) {
        if (Tuya->Snapshot[i] != Tuya->Levels[i]) {
          if (i == 0 && LightMode && Tuya->ModeSet ) { noupd = true;}
          if (!noupd) {
            LightSerialDuty(Tuya->Snapshot[i], &hex_char[0], i+1);
            //Tuya->Levels[i] = Tuya->Snapshot[i];
          }
          noupd = false;
        }
      }
    }

    if (TasmotaGlobal.light_type >= LT_RGB) {

      // There are two types of rgb format, configure the correct one using TuyaRGB command.
      // The most common is 0HUE0SAT0BRI0 and the less common is RRGGBBFFFF6464 and sometimes both are case sensitive:
      // 0  type 1 Uppercase - 00DF00DC0244
      // 1  Type 1 Lowercase - 008003e8037a
      // 2  Type 2 Uppercase - 00FF00FFFF6464
      // 3  Type 2 Lowercase - 00e420ffff6464

//      uint8_t RGBType = Settings->tuya_fnid_map[230].dpid; // Select the type of RGB payload
      uint8_t RGBType = TuyaGetDpId(230); // Select the type of RGB payload
      char scolor[7];
      LightGetColor(scolor, 1); // Always get the color in hex format
      light_state.getHSB(&hue, &sat, &bri);
      sat = changeUIntScale(sat, 0, 255, 0, 100);
      bri = changeUIntScale(bri, 0, 255, 0, 100);

      if ((RGBType > 1 && (StrCmpNoCase(scolor, Tuya->RGBColor) != 0)) || (RGBType <= 1 && ((hue != Tuya->Snapshot[2]) ||
          (sat != Tuya->Snapshot[3]) || (bri != Tuya->Snapshot[4])))) {

        if ((LightMode && Tuya->ModeSet) || LT_RGB == TasmotaGlobal.light_type) {
          if (TuyaGetDpId(TUYA_MCU_FUNC_RGB) != 0) {
            switch (RGBType) {
            case 0: // Uppercase Type 1 payload
              snprintf_P(hex_char, sizeof(hex_char), PSTR("%04X%04X%04X"), hue, sat * 10, bri * 10);
              break;
            case 1: // Lowercase Type 1 payload
              snprintf_P(hex_char, sizeof(hex_char), PSTR("%04x%04x%04x"), hue, sat * 10, bri * 10);
              break;
            case 2: // Uppercase Type 2 payload
              snprintf_P(hex_char, sizeof(hex_char), PSTR("%sFFFF6464"), scolor);
              break;
            case 3: // Lowercase Type 2 payload
              snprintf_P(hex_char, sizeof(hex_char), PSTR("%sffff6464"), LowerCase(scolor, scolor));
              break;
            }
            memcpy_P(Tuya->RGBColor, scolor, strlen(scolor));
            Tuya->Snapshot[2] = hue;
            Tuya->Snapshot[3] = sat;
            Tuya->Snapshot[4] = bri;
          }
          LightSerialDuty(0, &hex_char[0], 3);
        }
      }
    }
  }
  return true;
}

void LightSerialDuty(uint16_t duty, char *hex_char, uint8_t TuyaIdx)
{
  uint8_t dpid = TuyaGetDpId(TUYA_MCU_FUNC_DIMMER);
  bool CTLight = false;

  if (TuyaIdx > 0 && TuyaIdx <= 2) {

    if (TuyaIdx == 2) {
      if (!Settings->flag3.pwm_multi_channels) {
      CTLight = true;
      dpid = TuyaGetDpId(TUYA_MCU_FUNC_CT);
      } else { dpid = TuyaGetDpId(TUYA_MCU_FUNC_DIMMER2); }
    }

    if (Tuya->ignore_dim && Tuya->ignore_dimmer_cmd_timeout < millis()) {
      Tuya->ignore_dim = false;
    }

    if (duty > 0 && !Tuya->ignore_dim && TuyaSerial && dpid > 0) {
      if (TuyaIdx == 2 && CTLight) {
        duty = changeUIntScale(duty, Tuya->CTMin, Tuya->CTMax, Settings->dimmer_hw_max, 0);
      } else { duty = changeUIntScale(duty, 0, 100, Settings->dimmer_hw_min, Settings->dimmer_hw_max); }

      if (duty < Settings->dimmer_hw_min) { duty = Settings->dimmer_hw_min; }  // dimming acts odd below 25(10%) - this mirrors the threshold set on the faceplate itself
        Tuya->ignore_dimmer_cmd_timeout = millis() + 250; // Ignore serial received dim commands for the next 250ms
        if (Tuya->ModeSet && (TuyaGetDpId(TUYA_MCU_FUNC_MODESET) != 0) && TasmotaGlobal.light_type > LT_RGB) {
          TuyaSendEnum(TuyaGetDpId(TUYA_MCU_FUNC_MODESET), 0);
        }
        TuyaSendValue(dpid, duty);

    } else if (dpid > 0 && TuyaIdx <= 2) {

      Tuya->ignore_dim = false;  // reset flag

      if (TuyaIdx == 2 && CTLight) {
        duty = changeUIntScale(duty, Tuya->CTMin, Tuya->CTMax, Settings->dimmer_hw_max, 0);
      } else {
        duty = changeUIntScale(duty, 0, 100, Settings->dimmer_hw_min, Settings->dimmer_hw_max);
      }
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Send dim skipped value %d for dpid %d"), duty, dpid);  // due to 0 or already set
    } else {
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Cannot set dimmer. Dimmer Id unknown"));
    }
  }

  if (TuyaIdx == 3) {
    dpid = TuyaGetDpId(TUYA_MCU_FUNC_RGB);
    if (!Tuya->ModeSet && (TuyaGetDpId(TUYA_MCU_FUNC_MODESET) != 0) && TasmotaGlobal.light_type > LT_RGB) {
        TuyaSendEnum(TuyaGetDpId(TUYA_MCU_FUNC_MODESET), 1);
    }
    TuyaSendString(dpid, hex_char);
    AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: TX RGB hex %s to dpId %d"), hex_char, dpid);
  }
}

void TuyaRequestState(uint8_t state_type)
{
  if (TuyaSerial) {
    // Get current status of MCU
    AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Read MCU state"));
    Tuya->SuspendTopic = true;
    Tuya->ignore_topic_timeout = millis() + 1000; // suppress /STAT topic for 1000ms to limit data
    switch (state_type) {
    case 0:
      TuyaSendCmd(TUYA_CMD_QUERY_STATE);
      break;
    case 8:
      TuyaSendCmd(TUYA_CMD_QUERY_PRODUCT);
      break;
    }
  }
}

void TuyaResetWifi(void)
{
  if (!Settings->flag.button_restrict) {  // SetOption1 - Control button multipress
    char scmnd[20];
    snprintf_P(scmnd, sizeof(scmnd), D_CMND_WIFICONFIG " %d", 2);
    ExecuteCommand(scmnd, SRC_BUTTON);
  }
}

void TuyaProcessStatePacket(void) {
  char scmnd[20];
  uint8_t dpidStart = 6;
  uint8_t fnId;
  uint16_t dpDataLen;
  bool PowerOff = false;
  bool tuya_energy_enabled = (XNRG_32 == TasmotaGlobal.energy_driver);

  while (dpidStart + 4 < Tuya->byte_counter) {
    dpDataLen = Tuya->buffer[dpidStart + 2] << 8 | Tuya->buffer[dpidStart + 3];
    fnId = TuyaGetFuncId(Tuya->buffer[dpidStart]);

    AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: fnId=%d is set for dpId=%d"), fnId, Tuya->buffer[dpidStart]);
    if (Tuya->buffer[dpidStart + 1] == 0) {
#ifdef USE_ENERGY_SENSOR
        if (tuya_energy_enabled && fnId == TUYA_MCU_FUNC_POWER_COMBINED) {
          if (dpDataLen >= 8) {
            uint16_t tmpVol = Tuya->buffer[dpidStart + 4] << 8 | Tuya->buffer[dpidStart + 5];
            uint16_t tmpCur = Tuya->buffer[dpidStart + 7] << 8 | Tuya->buffer[dpidStart + 8];
            uint16_t tmpPow = Tuya->buffer[dpidStart + 10] << 8 | Tuya->buffer[dpidStart + 11];
          Energy->voltage[0] = (float)tmpVol / 10;
          Energy->current[0] = (float)tmpCur / 1000;
          Energy->active_power[0] = (float)tmpPow;
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d Voltage=%d"), Tuya->buffer[dpidStart], tmpVol);
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d Current=%d"), Tuya->buffer[dpidStart], tmpCur);
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d Active_Power=%d"), Tuya->buffer[dpidStart], tmpPow);

          if (RtcTime.valid) {
            if (Tuya->lastPowerCheckTime != 0 && Energy->active_power[0] > 0) {
              Energy->kWhtoday[0] += (int32_t)(Energy->active_power[0] * (float)(Rtc.utc_time - Tuya->lastPowerCheckTime) / 36.0f);
              EnergyUpdateToday();
            }
            Tuya->lastPowerCheckTime = Rtc.utc_time;
          }
        } else {
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d INV_LEN=%d"), Tuya->buffer[dpidStart], dpDataLen);
        }
        }
        #endif // USE_ENERGY_SENSOR
    }
    else if (Tuya->buffer[dpidStart + 1] == 1) {  // Data Type 1

        if (fnId >= TUYA_MCU_FUNC_REL1 && fnId <= TUYA_MCU_FUNC_REL8) {
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX Relay-%d --> MCU State: %s Current State:%s"), fnId - TUYA_MCU_FUNC_REL1 + 1, Tuya->buffer[dpidStart + 4]?"On":"Off",bitRead(TasmotaGlobal.power, fnId - TUYA_MCU_FUNC_REL1)?"On":"Off");
          if (Tuya->buffer[dpidStart + 4] != bitRead(TasmotaGlobal.power, fnId - TUYA_MCU_FUNC_REL1)) {
            if (!Tuya->buffer[dpidStart + 4]) { PowerOff = true; }
            ExecuteCommandPower(fnId - TUYA_MCU_FUNC_REL1 + 1, Tuya->buffer[dpidStart + 4], SRC_SWITCH);  // send SRC_SWITCH? to use as flag to prevent loop from inbound states from faceplate interaction
          }
        } else if (fnId >= TUYA_MCU_FUNC_REL1_INV && fnId <= TUYA_MCU_FUNC_REL8_INV) {
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX Relay-%d-Inverted --> MCU State: %s Current State:%s"), fnId - TUYA_MCU_FUNC_REL1_INV + 1, Tuya->buffer[dpidStart + 4]?"Off":"On",bitRead(TasmotaGlobal.power, fnId - TUYA_MCU_FUNC_REL1_INV) ^ 1?"Off":"On");
          if (Tuya->buffer[dpidStart + 4] != bitRead(TasmotaGlobal.power, fnId - TUYA_MCU_FUNC_REL1_INV) ^ 1) {
            ExecuteCommandPower(fnId - TUYA_MCU_FUNC_REL1_INV + 1, Tuya->buffer[dpidStart + 4] ^ 1, SRC_SWITCH);  // send SRC_SWITCH? to use as flag to prevent loop from inbound states from faceplate interaction
            if (Tuya->buffer[dpidStart + 4]) { PowerOff = true; }
          }
        } else if (fnId >= TUYA_MCU_FUNC_SWT1 && fnId <= TUYA_MCU_FUNC_SWT4) {
          uint32_t switch_index = fnId - TUYA_MCU_FUNC_SWT1;
          uint32_t switch_state = SwitchGetState(switch_index);
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX Switch-%d --> MCU State: %d Current State:%d"), switch_index +1, Tuya->buffer[dpidStart + 4], switch_state);
          if (switch_state != Tuya->buffer[dpidStart + 4]) {
            SwitchSetState(switch_index, Tuya->buffer[dpidStart + 4]);
          }
        }
        if (PowerOff) { Tuya->ignore_dimmer_cmd_timeout = millis() + 250; }
      }
      else if (Tuya->buffer[dpidStart + 1] == 2) {  // Data Type 2
        uint32_t packetValue = Tuya->buffer[dpidStart + 4] << 24 | Tuya->buffer[dpidStart + 5] << 16 | Tuya->buffer[dpidStart + 6] << 8 | Tuya->buffer[dpidStart + 7]; // TYpe 2 is a 32 bit integer
        uint8_t dimIndex = 0xFF;  // Only valid for light functions
        bool SnsUpdate = false;

        if ((fnId >= TUYA_MCU_FUNC_TEMP) && (fnId <= TUYA_MCU_FUNC_TIMER4)) {      // Sensors start from fnId 71
          if (packetValue != Tuya->Sensors[fnId-71]) {
            Tuya->SensorsValid[fnId-71] = true;
            Tuya->Sensors[fnId-71] = packetValue;
            SnsUpdate = true;
          }
        }

        if (SnsUpdate) {
          char sname[20];
          char tempval[5];
          uint8_t res;
          bool dont_publish = Settings->flag5.tuyasns_no_immediate;

          if (TasmotaGlobal.uptime < 8) { // delay to avoid multiple topics at the same time at boot time
            return;
          } else {
            if (fnId > 80 || fnId == 74 || fnId == 72) {
              dont_publish = false;
            }
            if (fnId > 74) {
              res = 0;
            } else if (fnId > 72) {
              res = Settings->flag2.humidity_resolution;
            } else if (fnId == 72) {
              res = Settings->mbflag2.temperature_set_res;
            } else {
              res = Settings->flag2.temperature_resolution;
            }
            GetTextIndexed(sname, sizeof(sname), (fnId-71), kTuyaSensors);
            ResponseClear(); // Clear retained message
            Response_P(PSTR("{\"TuyaSNS\":{\"%s\":%s}}"), sname, dtostrfd(TuyaAdjustedTemperature(packetValue, res), res, tempval)); // sensor update is just on change
            if (dont_publish) {
              XdrvRulesProcess(0);
            } else {
              MqttPublishPrefixTopicRulesProcess_P(TELE, PSTR(D_CMND_SENSOR));
            }
          }
        }

        if (fnId == TUYA_MCU_FUNC_DIMMER || fnId == TUYA_MCU_FUNC_REPORT1) { dimIndex = 0; }

        if (fnId == TUYA_MCU_FUNC_DIMMER2 || fnId == TUYA_MCU_FUNC_REPORT2 || fnId == TUYA_MCU_FUNC_CT || fnId == TUYA_MCU_FUNC_WHITE) { dimIndex = 1; }

        if (dimIndex == 1 && fnId != TUYA_MCU_FUNC_WHITE && !Settings->flag3.pwm_multi_channels) {
          Tuya->Levels[1] = changeUIntScale(packetValue, 0, Settings->dimmer_hw_max, Tuya->CTMax, Tuya->CTMin);
        } else if (dimIndex <= 1) {
          Tuya->Levels[dimIndex] = changeUIntScale(packetValue, Settings->dimmer_hw_min, Settings->dimmer_hw_max, 0, 100);
        }

        AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX value %d from dpId %d "), packetValue, Tuya->buffer[dpidStart]);

        if ((fnId == TUYA_MCU_FUNC_DIMMER) || (fnId == TUYA_MCU_FUNC_REPORT1) ||
            (fnId == TUYA_MCU_FUNC_DIMMER2) || (fnId == TUYA_MCU_FUNC_REPORT2) ||
            (fnId == TUYA_MCU_FUNC_CT) || (fnId == TUYA_MCU_FUNC_WHITE)) {

          if (Tuya->ignore_dimmer_cmd_timeout < millis()) {
            if ((TasmotaGlobal.power || Settings->flag3.tuya_apply_o20) && ((Tuya->Levels[dimIndex] > 0 || Settings->flag5.tuya_allow_dimmer_0) && (Tuya->Levels[dimIndex] != Tuya->Snapshot[dimIndex]))) { // SetOption54 - Apply SetOption20 settings to Tuya device / SetOption131 Allow save dimmer = 0 receved by MCU
              Tuya->ignore_dim = true;
              TasmotaGlobal.skip_light_fade = true;

              scmnd[0] = '\0';
              if ((fnId == TUYA_MCU_FUNC_DIMMER) || (fnId == TUYA_MCU_FUNC_REPORT1)) {
                if (Settings->flag3.pwm_multi_channels && (abs(Tuya->Levels[0] - changeUIntScale(Light.current_color[0], 0, 255, 0, 100))) > 1) {
                  snprintf_P(scmnd, sizeof(scmnd), PSTR(D_CMND_CHANNEL "1 %d"), Tuya->Levels[0]);
                }
                else if ((abs(Tuya->Levels[0] - light_state.getDimmer())) > 1) {
                  snprintf_P(scmnd, sizeof(scmnd), PSTR(D_CMND_DIMMER "3 %d"), Tuya->Levels[0]);
                }
              }
              if (((fnId == TUYA_MCU_FUNC_DIMMER2) || (fnId == TUYA_MCU_FUNC_REPORT2)) &&
                    Settings->flag3.pwm_multi_channels && (abs(Tuya->Levels[1] - changeUIntScale(Light.current_color[1], 0, 255, 0, 100))) > 1) {
                snprintf_P(scmnd, sizeof(scmnd), PSTR(D_CMND_CHANNEL "2 %d"), Tuya->Levels[1]);
              }
              if ((fnId == TUYA_MCU_FUNC_CT) && (abs(Tuya->Levels[1] - light_state.getCT())) > 1) {
                snprintf_P(scmnd, sizeof(scmnd), PSTR(D_CMND_COLORTEMPERATURE " %d"), Tuya->Levels[1]);
              }
              if ((fnId == TUYA_MCU_FUNC_WHITE) && (abs(Tuya->Levels[1] - light_state.getDimmer(2))) > 1) {
                snprintf_P(scmnd, sizeof(scmnd), PSTR(D_CMND_WHITE " %d"), Tuya->Levels[1]);
              }
              if (scmnd[0] != '\0') {
                ExecuteCommand(scmnd, SRC_SWITCH);
              }
            }
            Tuya->Snapshot[dimIndex] = Tuya->Levels[dimIndex];
          }
        }
  #ifdef USE_ENERGY_SENSOR
        else if (tuya_energy_enabled && fnId == TUYA_MCU_FUNC_VOLTAGE) {
          Energy->voltage[0] = (float)packetValue / 10;
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d Voltage=%d"), Tuya->buffer[dpidStart], packetValue);
        } else if (tuya_energy_enabled && fnId == TUYA_MCU_FUNC_CURRENT) {
          Energy->current[0] = (float)packetValue / 1000;
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d Current=%d"), Tuya->buffer[dpidStart], packetValue);
        } else if (tuya_energy_enabled && fnId == TUYA_MCU_FUNC_POWER) {
          Energy->active_power[0] = (float)packetValue / 10;
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d Active_Power=%d"), Tuya->buffer[dpidStart], packetValue);

          if (RtcTime.valid) {
            if (Tuya->lastPowerCheckTime != 0 && Energy->active_power[0] > 0) {
              Energy->kWhtoday[0] += (int32_t)(Energy->active_power[0] * (float)(Rtc.utc_time - Tuya->lastPowerCheckTime) / 36.0f);
              EnergyUpdateToday();
            }
            Tuya->lastPowerCheckTime = Rtc.utc_time;
          }
        } else if (tuya_energy_enabled && fnId == TUYA_MCU_FUNC_POWER_TOTAL) {
          Energy->import_active[0] = (float)packetValue / 100;
          AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Rx ID=%d Total_Power=%d"), Tuya->buffer[dpidStart], packetValue);
          EnergyUpdateTotal();
        }
  #endif // USE_ENERGY_SENSOR
      }
      else if (Tuya->buffer[dpidStart + 1] == 3) {  // Data Type 3
        const unsigned char *dpData = (unsigned char*)&Tuya->buffer[dpidStart + 4];
        if ((TuyaGetDpId(TUYA_MCU_FUNC_RGB) != 0)) {

//          uint8_t RGBType = Settings->tuya_fnid_map[230].dpid; // Select the type of hex configured
          uint8_t RGBType = TuyaGetDpId(230); // Select the type of hex configured
          char RgbData[15];
          char RGB[7];
          char HSB1[5], HSB2[5], HSB3[5];
          scmnd[0] = '\0';
          snprintf_P(RgbData, sizeof(RgbData), PSTR("%.*s"), dpDataLen, dpData);

          if (RGBType <= 1 && dpDataLen == 12) {
            snprintf_P(HSB1, sizeof(HSB1), PSTR("%.4s\n"), &RgbData[0]);
            snprintf_P(HSB2, sizeof(HSB2), PSTR("%.4s\n"), &RgbData[4]);
            snprintf_P(HSB3, sizeof(HSB3), PSTR("%.4s\n"), &RgbData[8]);
            if ((Tuya->Snapshot[2] != ((int)strtol(HSB1, NULL, 16)) ||
              Tuya->Snapshot[3] != ((int)strtol(HSB2, NULL, 16)) / 10 || Tuya->Snapshot[4] !=((int)strtol(HSB3, NULL, 16)) / 10)) {
            Tuya->Snapshot[2] = ((int)strtol(HSB1, NULL, 16));
            Tuya->Snapshot[3] = ((int)strtol(HSB2, NULL, 16)) / 10;
            Tuya->Snapshot[4] = ((int)strtol(HSB3, NULL, 16)) / 10;
            snprintf_P(scmnd, sizeof(scmnd), PSTR(D_CMND_HSBCOLOR " %d,%d,%d"), ((int)strtol(HSB1, NULL, 16)),
                      ((int)strtol(HSB2, NULL, 16)) / 10, ((int)strtol(HSB3, NULL, 16)) / 10);
            }
          }
          if (RGBType > 1 && dpDataLen == 14) {
            snprintf_P(RGB, sizeof(RGB), PSTR("%.6s\n"), &RgbData[0]);
            if (StrCmpNoCase(RGB, Tuya->RGBColor) != 0) {
              snprintf_P(scmnd, sizeof(scmnd), PSTR(D_CMND_COLOR " %s"), RGB);
              memcpy_P(Tuya->RGBColor, RGB, strlen(RGB));
            }
          }
          if (scmnd[0] != '\0') {
            ExecuteCommand(scmnd, SRC_SWITCH);
          }
        }

      }
      else if (Tuya->buffer[dpidStart + 1] == 4) {  // Data Type 4
        const unsigned char *dpData = (unsigned char*)&Tuya->buffer[dpidStart + 4];

        if ((fnId == TUYA_MCU_FUNC_MODESET)) { // Toggle light type
          Tuya->ModeSet = dpData[0];
          Tuya->Levels[3] = dpData[0];
        }
        if ((fnId >= TUYA_MCU_FUNC_ENUM1) && (fnId <= TUYA_MCU_FUNC_ENUM4)) {
          for (uint8_t i = 0; i <= 3; i++) {
            bool noupdate = false;
            if ((TUYA_MCU_FUNC_ENUM1 + i) == fnId) {
              if (Tuya->EnumState[i] != dpData[0]) {
                Tuya->EnumState[i] = dpData[0];
                snprintf_P(scmnd, sizeof(scmnd), PSTR(D_PRFX_TUYA D_CMND_TUYA_ENUM "%d %d"), i+1, dpData[0]);
                ExecuteCommand(scmnd, SRC_SWITCH);
              }
            }
          }
        }
      }
      dpidStart += dpDataLen + 4;
  }
}
void TuyaLowPowerModePacketProcess(void) {
  switch (Tuya->buffer[3]) {
    case TUYA_CMD_QUERY_PRODUCT:
      TuyaHandleProductInfoPacket();
      TuyaSetWifiLed();
      break;

    case TUYA_LOW_POWER_CMD_STATE:
      TuyaProcessStatePacket();
      Tuya->send_success_next_second = true;
      break;
  }

}

void TuyaHandleProductInfoPacket(void) {
  uint16_t dataLength = Tuya->buffer[4] << 8 | Tuya->buffer[5];
  char *data = &Tuya->buffer[6];
  AddLog(LOG_LEVEL_INFO, PSTR("TYA: MCU Product ID: %.*s"), dataLength, data);
}

void TuyaSendLowPowerSuccessIfNeeded(void) {
  uint8_t success = 1;

  if (Tuya->send_success_next_second) {
    TuyaSendCmd(TUYA_LOW_POWER_CMD_STATE, &success, 1);
    Tuya->send_success_next_second = false;
  }
}

void TuyaNormalPowerModePacketProcess(void)
{
  switch (Tuya->buffer[3]) {
    case TUYA_CMD_QUERY_PRODUCT:
      TuyaHandleProductInfoPacket();
      TuyaSendCmd(TUYA_CMD_MCU_CONF);
      break;

    case TUYA_CMD_HEARTBEAT:
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Heartbeat"));
      if (Tuya->buffer[6] == 0) {
        AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Detected MCU restart"));
        Tuya->wifi_state = -2;
      }
      break;

    case TUYA_CMD_STATE:
      TuyaProcessStatePacket();
      break;

    case TUYA_CMD_WIFI_RESET:
    case TUYA_CMD_WIFI_SELECT:
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX WiFi Reset"));
      TuyaResetWifi();
      break;

    case TUYA_CMD_WIFI_STATE:
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX WiFi LED set ACK"));
      Tuya->wifi_state = TuyaGetTuyaWifiState();
      break;

    case TUYA_CMD_MCU_CONF:
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX MCU configuration Mode=%d"), Tuya->buffer[5]);

      if (Tuya->buffer[5] == 2) { // Processing by ESP module mode
        uint8_t led1_gpio = Tuya->buffer[6];
        uint8_t key1_gpio = Tuya->buffer[7];
        AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Mode=2 led:%d, key:%d"), led1_gpio, key1_gpio);
        bool key1_set = false;
        bool led1_set = false;
        // Check if LED_1 and KEY_1 are not already configured
        for (uint32_t i = 0; i < nitems(Settings->my_gp.io); i++) {
          if (Settings->my_gp.io[i] == AGPIO(GPIO_LED1)) led1_set = true;
          else if (Settings->my_gp.io[i] == AGPIO(GPIO_KEY1)) key1_set = true;
        }
        // If LED_1 not yet configured
        if (!led1_set) {
          // Check is the GPIO is not already in use and if it is valid
          if ((led1_gpio < nitems(Settings->my_gp.io)) &&
              !Settings->my_gp.io[led1_gpio] &&
              ValidPin(led1_gpio,GPIO_LED1, true)) {
            Settings->my_gp.io[led1_gpio] = AGPIO(GPIO_LED1);
            TasmotaGlobal.restart_flag = 2;
            AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Set LED1 on gpio%d, will restart"), led1_gpio);
          } else {
            AddLog(LOG_LEVEL_ERROR, PSTR("TYA: In use or illegal gpio%d for LED1, ignored"), led1_gpio);
          }
        }
        // If KEY_1 not yet configured
        if (!key1_set) {
          // Check is the GPIO is not already in use and if it is valid
          if ((key1_gpio < nitems(Settings->my_gp.io)) &&
              !Settings->my_gp.io[key1_gpio] &&
              ValidPin(key1_gpio,GPIO_KEY1, true)) {
            Settings->my_gp.io[key1_gpio] = AGPIO(GPIO_KEY1);
            TasmotaGlobal.restart_flag = 2;
            AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Set KEY1 on gpio%d, will restart"), key1_gpio);
          } else {
            AddLog(LOG_LEVEL_ERROR, PSTR("TYA: In use or illegal gpio%d for KEY1, ignored"), key1_gpio);
          }
        }
      }
      TuyaRequestState(0);
      break;
    case TUYA_CMD_GET_WIFI_STRENGTH:
      TuyaSetWifiStrength();
      break;
    case TUYA_CMD_TEST_WIFI:
      TuyaCheckTestWifi();
      break;
    case TUYA_CMD_GET_NETWORK_STATUS:
      TuyaSetNetworkState();
      break;
#ifdef USE_TUYA_TIME
    case TUYA_CMD_SET_TIME:
      // MCU requested local time
      TuyaSetTime();
      break;
#endif
    default:
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX unknown command"));
  }
}

/*********************************************************************************************\
 * API Functions
\*********************************************************************************************/

bool TuyaModuleSelected(void) {
#ifdef ESP8266
  if (TUYA_DIMMER != TasmotaGlobal.module_type) { return false; }

  if (!PinUsed(GPIO_TUYA_RX) || !PinUsed(GPIO_TUYA_TX)) {  // fallback to hardware-serial if not explicitly selected
    SetPin(1, AGPIO(GPIO_TUYA_TX));
    SetPin(3, AGPIO(GPIO_TUYA_RX));
    Settings->my_gp.io[1] = AGPIO(GPIO_TUYA_TX);
    Settings->my_gp.io[3] = AGPIO(GPIO_TUYA_RX);
    TasmotaGlobal.restart_flag = 2;
  }
#endif
  if (!PinUsed(GPIO_TUYA_RX) || !PinUsed(GPIO_TUYA_TX)) { return false; }

  if (!Tuya) { Tuya = new (std::nothrow) TUYA(); }  // Value-initialized so members without default are zero
  if (!Tuya) { return false; }

  if (TuyaGetDpId(TUYA_MCU_FUNC_DIMMER) == 0 && TUYA_DIMMER_ID > 0) {
    TuyaAddMcuFunc(TUYA_MCU_FUNC_DIMMER, TUYA_DIMMER_ID);
  }

  bool relaySet = false;

  for (uint8_t i = 0 ; i < MAX_TUYA_FUNCTIONS; i++) {
    if ((Settings->tuya_fnid_map[i].fnid >= TUYA_MCU_FUNC_REL1 && Settings->tuya_fnid_map[i].fnid <= TUYA_MCU_FUNC_REL8 ) ||
    (Settings->tuya_fnid_map[i].fnid >= TUYA_MCU_FUNC_REL1_INV && Settings->tuya_fnid_map[i].fnid <= TUYA_MCU_FUNC_REL8_INV )) {
      relaySet = true;
      UpdateDevicesPresent(1);
    }
  }

  if (!relaySet && TuyaGetDpId(TUYA_MCU_FUNC_DUMMY) == 0) { //by default the first relay is created automatically the dummy let remove it if not needed
    TuyaAddMcuFunc(TUYA_MCU_FUNC_REL1, 1);
    UpdateDevicesPresent(1);
    SettingsSaveAll();
  }

  // Possible combinations for Lights:
  // 0: NONE = LT_BASIC
  // 1: DIMMER = LT_W - Common one channel dimmer
  // 2: DIMMER, DIMMER2 = LT_CW - Two channels dimmer (special setup used with SetOption68)
  // 3: DIMMER, CT = LT_CW - Dimmable light and White Color Temperature
  // 4: DIMMER, RGB = LT_RGB - RGB Light
  // 5: DIMMER, RGB, CT = LT_RGBWC - RGB LIght and White Color Temperature
  // 6: DIMMER, RGB, WHITE = LT_RGBW - RGB LIght and White

  if (TuyaGetDpId(TUYA_MCU_FUNC_DIMMER) != 0) {
    if (TuyaGetDpId(TUYA_MCU_FUNC_RGB) != 0) {
      if (TuyaGetDpId(TUYA_MCU_FUNC_CT) != 0) {
        TasmotaGlobal.light_type = LT_RGBWC;
      } else if (TuyaGetDpId(TUYA_MCU_FUNC_WHITE) != 0) {
        TasmotaGlobal.light_type = LT_RGBW;
      } else { TasmotaGlobal.light_type = LT_RGB; }
    } else if (TuyaGetDpId(TUYA_MCU_FUNC_CT) != 0 || TuyaGetDpId(TUYA_MCU_FUNC_DIMMER2) != 0) {
      if (TuyaGetDpId(TUYA_MCU_FUNC_RGB) != 0) {
        TasmotaGlobal.light_type = LT_RGBWC;
      } else { TasmotaGlobal.light_type = LT_CW; }
    } else { TasmotaGlobal.light_type = LT_W; }
  } else {
    TasmotaGlobal.light_type = LT_BASIC;
  }

  if (TuyaGetDpId(TUYA_MCU_FUNC_LOWPOWER_MODE) != 0) {
    Tuya->low_power_mode = true;
    Settings->flag3.fast_power_cycle_disable = true;  // SetOption65 - Disable fast power cycle detection for device reset
  }

  UpdateDevices();
  return true;
}

void TuyaInit(void) {
  int baudrate = 9600;
  if (Settings->flag4.tuyamcu_baudrate) { baudrate = 115200; }  // SetOption97 - Set Baud rate for TuyaMCU serial communication (0 = 9600 or 1 = 115200)

  Tuya->buffer = (char*)(malloc(TUYA_BUFFER_SIZE));
  if (Tuya->buffer != nullptr) {
    TuyaSerial = new TasmotaSerial(Pin(GPIO_TUYA_RX), Pin(GPIO_TUYA_TX), 2);
    if (TuyaSerial->begin(baudrate)) {
      if (TuyaSerial->hardwareSerial()) { ClaimSerial(); }
#ifdef ESP32
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Serial UART%d"), TuyaSerial->getUart());
#endif  // ESP32
      // Get MCU Configuration
      Tuya->SuspendTopic = true;
      Tuya->ignore_topic_timeout = millis() + 1000; // suppress /STAT topic for 1000ms to avoid data overflow
      AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Request MCU configuration at %d bps"), baudrate);

      Tuya->heartbeat_timer = 0; // init heartbeat timer when dimmer init is done
      return;
    }
    free(Tuya->buffer);
  }
  Tuya->active = false;
}

void TuyaProcessMessage(void) {
  char hex_char[(Tuya->byte_counter * 2) + 2];
  uint16_t len = Tuya->buffer[4] << 8 | Tuya->buffer[5];

  Response_P(PSTR("{\"" D_JSON_TUYA_MCU_RECEIVED "\":{\"Data\":\"%s\",\"Cmnd\":%d"), ToHex_P((unsigned char*)Tuya->buffer, Tuya->byte_counter, hex_char, sizeof(hex_char)), Tuya->buffer[3]);

  uint16_t DataVal = 0;
  uint8_t dpId = 0;
  uint8_t dpDataType = 0;
  char DataStr[15];
  bool isCmdToSuppress = false;
  Tuya->time_last_cmd = 0;

  // expected reply received
  if ((Tuya->tx_ack_wait != TUYA_TX_ACK_NONE) && (Tuya->buffer[3] == Tuya->tx_ack_wait)) { Tuya->tx_ack_wait = TUYA_TX_ACK_NONE; }

  if (len > 0) {
    ResponseAppend_P(PSTR(",\"CmndData\":\"%s\""), ToHex_P((unsigned char*)&Tuya->buffer[6], len, hex_char, sizeof(hex_char)));
    if (TUYA_CMD_STATE == Tuya->buffer[3]) {
      //55 AA 03 07 00 0D 01 04 00 01 02 02 02 00 04 00 00 00 1A 40
      // 0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16 17 18 19
      uint8_t dpidStart = 6;
      while (dpidStart + 4 < Tuya->byte_counter) {
        dpId = Tuya->buffer[dpidStart];
        dpDataType = Tuya->buffer[dpidStart + 1];
        uint16_t dpDataLen = Tuya->buffer[dpidStart + 2] << 8 | Tuya->buffer[dpidStart + 3];
        const unsigned char *dpData = (unsigned char*)&Tuya->buffer[dpidStart + 4];
        const char *dpHexData = ToHex_P(dpData, dpDataLen, hex_char, sizeof(hex_char));

        if (TUYA_CMD_STATE == Tuya->buffer[3]) {
          ResponseAppend_P(PSTR(",\"DpType%uId%u\":"), dpDataType, dpId);
          if (TUYA_TYPE_BOOL == dpDataType && dpDataLen == 1) {
            ResponseAppend_P(PSTR("%u"), dpData[0]);
            DataVal = dpData[0];
          } else if (TUYA_TYPE_VALUE == dpDataType && dpDataLen == 4) {
            uint32_t dpValue = (uint32_t)dpData[0] << 24 | (uint32_t)dpData[1] << 16 | (uint32_t)dpData[2] << 8 | (uint32_t)dpData[3] << 0;
            ResponseAppend_P(PSTR("%u"), dpValue);
            DataVal = dpValue;
          } else if (TUYA_TYPE_STRING == dpDataType) {
            ResponseAppend_P(PSTR("\"%.*s\""), dpDataLen, dpData);
            snprintf_P(DataStr, sizeof(DataStr), PSTR("%.*s"), dpDataLen, dpData);
          } else if (TUYA_TYPE_ENUM == dpDataType && dpDataLen == 1) {
            ResponseAppend_P(PSTR("%u"), dpData[0]);
            DataVal = dpData[0];
          } else {
            ResponseAppend_P(PSTR("\"0x%s\""), dpHexData);
            snprintf_P(DataStr, sizeof(DataStr), PSTR("%s"), dpHexData);
          }
        }

        ResponseAppend_P(PSTR(",\"%d\":{\"DpId\":%d,\"DpIdType\":%d,\"DpIdData\":\"%s\""), dpId, dpId, dpDataType, dpHexData);
        if (TUYA_TYPE_STRING == dpDataType) {
          ResponseAppend_P(PSTR(",\"Type3Data\":\"%.*s\""), dpDataLen, dpData);
        }
        ResponseAppend_P(PSTR("}"));
        dpidStart += dpDataLen + 4;
      }
    }
  }
  ResponseAppend_P(PSTR("}}"));

  if (Settings->flag3.tuya_serial_mqtt_publish) {  // SetOption66 - Enable TuyaMcuReceived messages over Mqtt
    for (uint8_t cmdsID = 0; cmdsID < sizeof(TuyaExcludeCMDsFromMQTT); cmdsID++) {
      if (pgm_read_byte(TuyaExcludeCMDsFromMQTT +cmdsID) == Tuya->buffer[3]) {
        isCmdToSuppress = true;
        break;
      }
    }

    if (!(isCmdToSuppress && Settings->flag5.tuya_exclude_from_mqtt)) {  // SetOption137 - (Tuya) When Set, avoid the (MQTT-) publish of defined Tuya CMDs (see TuyaExcludeCMDsFromMQTT) if SetOption66 is active
      MqttPublishPrefixTopic_P(RESULT_OR_TELE, PSTR(D_JSON_TUYA_MCU_RECEIVED));
    } else {
      AddLog(LOG_LEVEL_DEBUG, ResponseData());
    }
  } else {
    AddLog(LOG_LEVEL_DEBUG, ResponseData());
  }
  XdrvRulesProcess(0);

  if (dpId != 0 && Settings->tuyamcu_topic) { // Publish a /STAT Topic ready to use for any home automation system
    if (!Tuya->SuspendTopic) {
      char scommand[13];
      snprintf_P(scommand, sizeof(scommand), PSTR("DpType%uId%u"), dpDataType, dpId);
      if (dpDataType != 3 && dpDataType != 5) { Response_P(PSTR("%u"), DataVal); }
      else { Response_P(PSTR("%s"), DataStr); }
      MqttPublishPrefixTopic_P(STAT, scommand);
    }
  }

  if (!Tuya->low_power_mode) {
    TuyaNormalPowerModePacketProcess();
  } else {
    TuyaLowPowerModePacketProcess();
  }
}

void TuyaSerialInput(void)
{
  /*       /-------------------------------- header 55
   *       |  /----------------------------- header AA
   *       |  |  /-------------------------- version, always 00
   *       |  |  |  /----------------------- command byte
   *       |  |  |  |  /--+----------------- data length in bytes, big endian (high then low)
   *       |  |  |  |  |  |  /-+-+-+-+------ data bytes
   *       |  |  |  |  |  |  | | | | |  /--- checksum (sum of all bytes except checksum)
   *      55 AA 00 cc lh ll dd .... dd xx
   *       0  1  2  3  4  5  6 ....          index in Tuya buffer
   *       0  1  2  2  2  2  3 3 3 3 3       Tuya->cmd_status
   */

  while (TuyaSerial->available()) {
    yield();
    uint8_t serial_in_byte = TuyaSerial->read();
    Tuya->rx_last_ms = millis();
    if (Tuya->byte_counter == 0) {
      if (serial_in_byte == 0x55) {            // Start TUYA Packet
        Tuya->buffer[Tuya->byte_counter++] = 0x55;
      }
    }
    else if (Tuya->byte_counter == 1) {
      if (serial_in_byte == 0xAA) { // Only packets with header 0x55AA are valid
        Tuya->buffer[Tuya->byte_counter++] = 0xAA;
        Tuya->cmd_checksum = 0xFF;
      } else {
        Tuya->byte_counter = 0; // if not received 0xAA right after the 0x55, reset the state machine
        AddLog(LOG_LEVEL_DEBUG_MORE,PSTR("TYA: 0x55 without 0xAA - resync"));
      }
    }
    else if (Tuya->byte_counter < 6) {
      Tuya->buffer[Tuya->byte_counter++] = serial_in_byte;
      Tuya->cmd_checksum += serial_in_byte;
      if (Tuya->byte_counter == 6) { 
        // Get length of data, max buffer is 256 bytes, so only taking into account lowest byte of length
        Tuya->data_len = serial_in_byte + 6;
      }
    }
    else if (Tuya->byte_counter == Tuya->data_len) {
      Tuya->buffer[Tuya->byte_counter++] = serial_in_byte;
      if (Tuya->cmd_checksum == serial_in_byte) { // Compare checksum and process packet
        AddLogBuffer(LOG_LEVEL_DEBUG_MORE,(uint8_t*)Tuya->buffer,Tuya->byte_counter);
        TuyaProcessMessage();
      } else {
        AddLog(LOG_LEVEL_DEBUG_MORE,PSTR("TYA: checksum error: 0x%02X instead of 0x%02X"), serial_in_byte, Tuya->cmd_checksum);
      }
      Tuya->byte_counter = 0;
    }
    else if (Tuya->byte_counter < TUYA_BUFFER_SIZE -1) {  // add char to string if it still fits
      Tuya->buffer[Tuya->byte_counter++] = serial_in_byte;
      Tuya->cmd_checksum += serial_in_byte;
    } 
    else { // buffer overflow, reset the state machine
      Tuya->byte_counter = 0;
    }
  }
  // reset the state machine if no bytes received since a long time
  if (Tuya->byte_counter > 0 && (millis() - Tuya->rx_last_ms) > TUYA_CMD_TIMEOUT) {
     Tuya->byte_counter = 0;
     AddLog(LOG_LEVEL_DEBUG_MORE,PSTR("TYA: serial receive timeout"));
   }
}

bool TuyaButtonPressed(void) {
  bool result = false;
  uint32_t button = XdrvMailbox.payload;
  if (!XdrvMailbox.index && ((PRESSED == button) && (NOT_PRESSED == Tuya->last_button))) {
    AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Reset GPIO triggered"));
    TuyaResetWifi();
    result = true;  // Reset GPIO served here
  }
  Tuya->last_button = button;
  return result;   // Don't serve other buttons
}

uint8_t TuyaGetTuyaWifiState(void) {

  uint8_t wifi_state = 0x02;
  switch(WifiState()){
    case WIFI_MANAGER:
      wifi_state = 0x01;
      break;
    case WIFI_RESTART:
      wifi_state =  0x03;
      break;
  }

  // When Wifi is connected, Say "connected to cloud" if mqtt is disabled or mqtt is connected
  // avoid MCU to resets ESP to desperately get state 4 while MQTT is not enabled
  if ((3 == wifi_state) && (!Settings->flag.mqtt_enabled || MqttIsConnected())) {
    wifi_state = 0x04;
  }

  return wifi_state;
}

void TuyaSetWifiLed(void)
{
  Tuya->wifi_state = TuyaGetTuyaWifiState();
  AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: Set WiFi LED %d (%d)"), Tuya->wifi_state, WifiState());

  if (Tuya->low_power_mode) {
    TuyaSendCmd(TUYA_LOW_POWER_CMD_WIFI_STATE, &Tuya->wifi_state, 1);
  } else {
    TuyaSendCmd(TUYA_CMD_WIFI_STATE, &Tuya->wifi_state, 1);
  }
}

void TuyaSetWifiStrength(void) {
  uint16_t payload_len = 1;
  uint8_t payload_buffer[1];
  int32_t rssi = WiFi.RSSI();
  payload_buffer[0] = (uint8_t)rssi;

  AddLog(LOG_LEVEL_DEBUG, PSTR("TYA: RX MCU Get Wifi Strength -> sending %d (0x%02X)"), rssi, payload_buffer[0]);

  TuyaSendCmd(TUYA_CMD_GET_WIFI_STRENGTH, payload_buffer, payload_len);
}

void TuyaCheckTestWifi(void){
  // MCU request the module if whose SSID is 'tuya_mdev_test' and returns the result and the signal strength in percentage.
  // Assuming that nobody uses this test wifi, the payload is hardcoded.
  uint8_t payload_buffer[2] = {
    0x00,   //'tuya_mdev_test' wifi not found
    0x00    //signal strength = 0
  };

  TuyaSendCmd(TUYA_CMD_TEST_WIFI, payload_buffer, 2);
}

void TuyaSetNetworkState (void) {
  //MCU requests the network state (this state should be consitent to the wifi state)
  uint8_t network_state = TuyaGetTuyaWifiState();
  TuyaSendCmd(TUYA_CMD_GET_NETWORK_STATUS, &network_state, 1);
}

#ifdef USE_TUYA_TIME
void TuyaSetTime(void) {
  if (!RtcTime.valid) { return; }

  uint16_t payload_len = 8;
  uint8_t payload_buffer[8];
  uint8_t tuya_day_of_week;
  if (RtcTime.day_of_week == 1) {
    tuya_day_of_week = 7;
  } else {
    tuya_day_of_week = RtcTime.day_of_week-1;
  }

  payload_buffer[0] = 0x01;
  payload_buffer[1] = RtcTime.year %100;
  payload_buffer[2] = RtcTime.month;
  payload_buffer[3] = RtcTime.day_of_month;
  payload_buffer[4] = RtcTime.hour;
  payload_buffer[5] = RtcTime.minute;
  payload_buffer[6] = RtcTime.second;
  payload_buffer[7] = tuya_day_of_week; //1 for Monday in TUYA Doc

  TuyaSendCmd(TUYA_CMD_SET_TIME, payload_buffer, payload_len);
}
#endif //USE_TUYA_TIME

/*********************************************************************************************\
 * Sensors
\*********************************************************************************************/

void TuyaSensorsShow(bool json)
{
  bool RootName = false;
  bool added = false;
  char sname[20];
  char tempval[5];
  uint8_t res;

  for (uint8_t sensor = TUYA_MCU_FUNC_TEMP; sensor <= TUYA_MCU_FUNC_TIMER4; sensor++) { // Sensors start from fnId 71
    if (json) {
      if (TuyaGetDpId(sensor) != 0) {

        if (!RootName) {
          ResponseAppend_P(PSTR(",\"TuyaSNS\":{"));
          RootName = true;
        }
        if (added) {
          ResponseAppend_P(PSTR(","));
        }
        if (sensor > 74) {
          res = 0;
        } else if (sensor > 72) {
          res = Settings->flag2.humidity_resolution;
        } else if (sensor == 72) {
          res = Settings->mbflag2.temperature_set_res;
        } else {
          res = Settings->flag2.temperature_resolution;
        }

        GetTextIndexed(sname, sizeof(sname), (sensor-71), kTuyaSensors);
        ResponseAppend_P(PSTR("\"%s\":%s"), sname,
                        (Tuya->SensorsValid[sensor-71] ? dtostrfd(TuyaAdjustedTemperature(Tuya->Sensors[sensor-71], res), res, tempval) : PSTR("null")));
        added = true;
      }
  #ifdef USE_WEBSERVER
    } else {
      if (TuyaGetDpId(sensor) != 0) {
        switch (sensor) {
          case 71:
            WSContentSend_Temp("", TuyaAdjustedTemperature(Tuya->Sensors[0], Settings->flag2.temperature_resolution));
            break;
          case 72:
            WSContentSend_PD(PSTR("{s}" D_TEMPERATURE " Set{m}%s " D_UNIT_DEGREE "%c{e}"),
                            dtostrfd(TuyaAdjustedTemperature(Tuya->Sensors[1], Settings->mbflag2.temperature_set_res), Settings->mbflag2.temperature_set_res, tempval), TempUnit());
            break;
          case 73:
            WSContentSend_PD(HTTP_SNS_HUM, "", dtostrfd(TuyaAdjustedTemperature(Tuya->Sensors[2], Settings->flag2.humidity_resolution), Settings->flag2.humidity_resolution, tempval));
            break;
          case 74:
            WSContentSend_PD(PSTR("{s}" D_HUMIDITY " Set{m}%s " D_UNIT_PERCENT "{e}"),
                            dtostrfd(TuyaAdjustedTemperature(Tuya->Sensors[3], Settings->flag2.humidity_resolution), Settings->flag2.humidity_resolution, tempval));
            break;
          case 75:
            WSContentSend_PD(HTTP_SNS_ILLUMINANCE, "", Tuya->Sensors[4]);
            break;
          case 76:
            WSContentSend_PD(PSTR("{s}" D_TVOC "{m}%d " D_UNIT_PARTS_PER_MILLION "{e}"), Tuya->Sensors[5]);
            break;
          case 77:
            WSContentSend_PD(HTTP_SNS_CO2, "", Tuya->Sensors[6]);
            break;
          case 78:
            WSContentSend_PD(HTTP_SNS_CO2EAVG, "", Tuya->Sensors[7]);
            break;
          case 79:
            WSContentSend_PD(HTTP_SNS_GAS, "", Tuya->Sensors[8]);
            break;
          case 80:
            WSContentSend_PD(PSTR("{s}" D_ENVIRONMENTAL_CONCENTRATION " 2.5 " D_UNIT_MICROMETER "{m}%d " D_UNIT_MICROGRAM_PER_CUBIC_METER "{e}"), Tuya->Sensors[9]);
            break;
          case 81:
          case 82:
          case 83:
          case 84:
            WSContentSend_PD(PSTR("{s}Timer%d{m}%u{e}"), (sensor-80), Tuya->Sensors[sensor-71]); // No UoM for timers since they can be sec or min
            break;
        }
      }

  #endif  // USE_WEBSERVER
    }
  }
#ifdef USE_WEBSERVER
  if (AsModuleTuyaMS()) {
    WSContentSend_P(PSTR("{s}" D_JSON_IRHVAC_MODE "{m}%d{e}"), Tuya->ModeSet);
  }
#endif  // USE_WEBSERVER

  if (RootName) { ResponseJsonEnd();}
}

#ifdef USE_WEBSERVER
#ifndef FIRMWARE_MINIMAL

#define WEB_HANDLE_TUYA "d16"

void TuyaAddButton(void) {
  if (AsModuleTuyaMS()) {
    WSContentSend_P(HTTP_TABLE100);
    char stemp[33];
    snprintf_P(stemp, sizeof(stemp), PSTR(D_JSON_IRHVAC_MODE));
    WSContentSend_P(PSTR("<tr><td><button onclick='la(\"&" WEB_HANDLE_TUYA "=1\");'>%s</button></td>"),  // &d16 is related to WebGetArg("d16", tmp, sizeof(tmp));
      (strlen(GetWebButton(TasmotaGlobal.devices_present))) ? HtmlEscape(GetWebButton(TasmotaGlobal.devices_present)).c_str() : stemp);
    WSContentSend_P(PSTR("</tr></table>"));
  }
}

void TuyaWebGetArg(void) {
  if (AsModuleTuyaMS()) {
    char tmp[8];                       // WebGetArg numbers only
    WebGetArg(PSTR(WEB_HANDLE_TUYA), tmp, sizeof(tmp));
    if (strlen(tmp)) {
      uint8_t dpId = TuyaGetDpId(TUYA_MCU_FUNC_MODESET);
      char svalue[32];
      snprintf_P(svalue, sizeof(svalue), PSTR("Tuyasend4 %d,%d"), dpId, !TuyaModeSet());
      ExecuteWebCommand(svalue);
    }
  }
}

#endif  // not FIRMWARE_MINIMAL
#endif  // USE_WEBSERVER

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

#ifdef USE_ENERGY_SENSOR

bool Xnrg32(uint32_t function)
{
  bool result = false;

  if (Tuya && Tuya->active) {
    if (FUNC_PRE_INIT == function) {
      if (TuyaGetDpId(TUYA_MCU_FUNC_POWER) != 0 || TuyaGetDpId(TUYA_MCU_FUNC_POWER_COMBINED) != 0) {
        if (TuyaGetDpId(TUYA_MCU_FUNC_CURRENT) == 0 && TuyaGetDpId(TUYA_MCU_FUNC_POWER_COMBINED) == 0) {
          Energy->current_available = false;
        }
        if (TuyaGetDpId(TUYA_MCU_FUNC_VOLTAGE) == 0 && TuyaGetDpId(TUYA_MCU_FUNC_POWER_COMBINED) == 0) {
          Energy->voltage_available = false;
        }
        TasmotaGlobal.energy_driver = XNRG_32;
      }
    }
  }
  return result;
}
#endif  // USE_ENERGY_SENSOR

bool Xdrv16(uint32_t function) {
  bool result = false;

  if (FUNC_MODULE_INIT == function) {
    result = TuyaModuleSelected();
    if (Tuya) { Tuya->active = result; }
    AddLog(LOG_LEVEL_DEBUG,PSTR("TYA: Active=%d"), result);
  }
  else if (Tuya && Tuya->active) {
    switch (function) {
      case FUNC_LOOP:
      case FUNC_SLEEP_LOOP:
        if (TuyaSerial) { TuyaSerialInput(); TuyaTxDrain(); }
        break;
      case FUNC_PRE_INIT:
        TuyaInit();
        break;
      case FUNC_SET_DEVICE_POWER:
        result = TuyaSetPower();
        break;
      case FUNC_BUTTON_PRESSED:
        result = TuyaButtonPressed();
        break;
      case FUNC_EVERY_SECOND:
        if (Tuya->time_last_cmd) {
          if ((millis()-Tuya->time_last_cmd) < TUYA_CMD_TIMEOUT)
            break; // don't send anything if we are already waiting for an answer
          else
            Tuya->time_last_cmd = 0;
        }
        if (TuyaSerial && Tuya->wifi_state != TuyaGetTuyaWifiState()) { TuyaSetWifiLed(); }
        if (!Tuya->low_power_mode) {
          Tuya->heartbeat_timer++;
          if (Tuya->heartbeat_timer > 10) {
            Tuya->heartbeat_timer = 0;
            TuyaSendCmd(TUYA_CMD_HEARTBEAT);
          }
#ifdef USE_TUYA_TIME
          if (!(TasmotaGlobal.uptime % 60)) {
            TuyaSetTime();
          }
#endif  //USE_TUYA_TIME
        } else {
          TuyaSendLowPowerSuccessIfNeeded();
        }
        if (Tuya->ignore_topic_timeout < millis()) { Tuya->SuspendTopic = false; }
        break;
      case FUNC_SET_CHANNELS:
        result = TuyaSetChannels();
        break;
      case FUNC_MQTT_INIT:
        TuyaSendCmd(TUYA_CMD_QUERY_PRODUCT);
        break;
      case FUNC_COMMAND:
        result = DecodeCommand(kTuyaCommand, TuyaCommand);
        break;
      case FUNC_JSON_APPEND:
        TuyaSensorsShow(1);
        break;
#ifdef USE_WEBSERVER
#ifndef FIRMWARE_MINIMAL
      case FUNC_WEB_ADD_MAIN_BUTTON:
        TuyaAddButton();
        break;
      case FUNC_WEB_GET_ARG:
        TuyaWebGetArg();
        break;
      case FUNC_WEB_SENSOR:
        TuyaSensorsShow(0);
        break;
#endif  // not FIRMWARE_MINIMAL
#endif  // USE_WEBSERVER
      case FUNC_ACTIVE:
        result = true;
        break;
    }
  }
  return result;
}

#endif  // USE_TUYA_MCU
#endif  // USE_LIGHT
