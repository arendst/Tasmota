/*
  xsns_62_esp32_mi.ino - MI-BLE-sensors via ESP32 support for Tasmota
  enabled by ESP32 && !USE_BLE_ESP32
  if (ESP32 && USE_BLE_ESP32) then xsns_62_esp32_mi_ble.ino is used

  Copyright (C) 2021  Christian Baars and Theo Arends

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
#ifndef USE_BLE_ESP32
#ifdef ESP32                       // ESP32 only. Use define USE_HM10 for ESP8266 support
#ifdef CONFIG_BT_NIMBLE_ENABLED

#ifdef USE_MI_ESP32

#ifdef USE_ENERGY_SENSOR
// #define USE_MI_ESP32_ENERGY //prepare for some GUI extensions
#endif

#define XSNS_62                    62

#include <atomic>
#include <vector>
#include "freertos/ringbuf.h"

#include <t_bearssl.h>

#include "include/xsns_62_esp32_mi.h"
#include "services/gap/ble_svc_gap.h"

#undef LOG_LEVEL_DEBUG
#undef LOG_LEVEL_INFO
#undef LOG_LEVEL_WARN
#undef LOG_LEVEL_ERROR
#undef LOG_LEVEL_CRITICAL
#undef LOG_LEVEL_NONE

void MI32notifyCB(NimBLERemoteCharacteristic* pRemoteCharacteristic, uint8_t* pData, size_t length, bool isNotify);
void MI32AddKey(mi_bindKey_t keyMAC);
void MI32HandleEveryDevice(const NimBLEAdvertisedDevice* advertisedDevice, uint8_t addr[6], int RSSI);
void MI32parseBTHomePacket(char * _buf, uint32_t length, uint8_t addr[6], int RSSI, std::string_view optionalName);
void MI32ServerSetAdv(NimBLEServer *pServer, std::vector<NimBLEService*>& servicesToStart, bool &shallStartServices);
void MI32ServerSetCharacteristic(NimBLEServer *pServer, std::vector<NimBLEService*>& servicesToStart, bool &shallStartServices);
void MI32ConnectionTask(void *pvParameters);
static void MI32EnsureServerInstance(NimBLEServer *&pServer);
static void MI32RunClientOp();
static bool MI32SetSubscription(NimBLERemoteCharacteristic *pChr, bool subscribe, bool response);
static void MI32QueueSend(const void *item, size_t size, TickType_t wait);

std::vector<mi_sensor_t> MIBLEsensors;
RingbufHandle_t BLERingBufferQueue = nullptr;
static std::atomic<bool> MI32ReadingDone{false};

static BLEScan* MI32Scan;
static NimBLEClient* MI32Client;

static void MI32QueueSend(const void *item, size_t size, TickType_t wait){
  if(BLERingBufferQueue == nullptr ||
     xRingbufferSend(BLERingBufferQueue, item, size, wait) != pdTRUE){
    __atomic_add_fetch(&MI32.queueDrops, 1, __ATOMIC_RELAXED);
  }
}

/*********************************************************************************************\
 * BLE Callback Classes
\*********************************************************************************************/

class MI32SensorCallback : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient* pclient) {
    if (MI32.role & MI32_ROLE_SERVER) { // accepted-link bridge: don't hijack client-mode dispatch
      MI32.connID = pclient->getConnHandle();
      return;
    }
    MI32.mode.willConnect = 0;
    MI32.mode.connected = 1;
    MI32.connID = pclient->getConnHandle();
    pclient->updateConnParams(8,16,0,1000);
  }
  void onDisconnect(NimBLEClient* pclient, int reason) {
    if (MI32.role & MI32_ROLE_SERVER) { // accepted-link bridge: server owns the connection lifecycle
      return;
    }
    MI32.mode.connected = 0;
    MI32.role &= ~MI32_ROLE_CLIENT;
    MI32.conCtx->error = reason;
    MI32.conCtx->operation = 5; //set for all disconnects that come from the remote device or connection loss
    MI32.mode.triggerBerryConnCB = 1;
    MI32.mode.updateScan = 1;
  }
  void onPassKeyEntry(NimBLEConnInfo& connInfo) {
    NimBLEDevice::injectPassKey(connInfo, MI32.conCtx->pin);
  }
};

class MI32AdvCallbacks: public NimBLEScanCallbacks {
  void onScanEnd(const NimBLEScanResults &results, int reason) {
    MI32.mode.runningScan = 0;
    MI32.mode.deleteScanTask = 1; // if scan ended dew to a BLE controller error, make sure we stop the task
  }

  void IRAM_ATTR onResult(const NimBLEAdvertisedDevice* advertisedDevice) {
    const int RSSI = advertisedDevice->getRSSI();
    alignas(4) uint8_t addr[6];
    memcpy(addr,advertisedDevice->getAddress().getVal(),6);
    MI32_ReverseMAC(addr);
    size_t ServiceDataLength = 0;

    if(MI32.beAdvCB != nullptr && MI32.mode.triggerBerryAdvCB == 0){
      berryAdvPacket_t *_packet = (berryAdvPacket_t *)MI32.beAdvBuf;
      memcpy(_packet->MAC,addr,6);
      _packet->addressType = advertisedDevice->getAddressType();
      _packet->RSSI = (uint8_t)RSSI;
      const auto &_payload = advertisedDevice->getPayload();
      size_t _payloadLength = _payload.size();
      if(_payloadLength > sizeof(_packet->payload)){
        _payloadLength = sizeof(_packet->payload);
      }
      _packet->length = (uint8_t)_payloadLength;
      if(_payloadLength != 0){
        memcpy(_packet->payload, _payload.data(), _payloadLength);
      }
      MI32.mode.triggerBerryAdvCB = 1;
    }

    if (advertisedDevice->getServiceDataCount() == 0) {
      if(MI32.option.handleEveryDevice == 1) {
        MI32HandleEveryDevice(advertisedDevice, addr, RSSI);
      }
      return;
    }

    uint16_t UUID = *(uint16_t*)advertisedDevice->getServiceDataUUID(0).getValue();
    ServiceDataLength = advertisedDevice->getServiceData(0).length();

    if(UUID==0xfe95) {
      MI32ParseResponse((char*)advertisedDevice->getServiceData(0).data(),ServiceDataLength, addr, RSSI);
    }
    else if(UUID==0xfcd2) {
      MI32parseBTHomePacket((char*)advertisedDevice->getServiceData(0).data(),ServiceDataLength, addr, RSSI, advertisedDevice->getNameView());
    }
    else if(UUID==0xfdcd) { // deprecated
      MI32parseCGD1Packet((char*)advertisedDevice->getServiceData(0).data(),ServiceDataLength, addr, RSSI);
    }
    else if(UUID==0x181a) { //ATC and PVVX - deprecated, change FW setting of these devices to BTHome V2
      MI32ParseATCPacket((char*)advertisedDevice->getServiceData(0).data(),ServiceDataLength, addr, RSSI);
    }
    else if(UUID==0x181b) { // Xiaomi Mi Body Composition Scale (MIBCS/MIBFS)
      MI32ParseMiScalePacket((char*)advertisedDevice->getServiceData(0).data(),ServiceDataLength, addr, RSSI);
    }
    else if(MI32.option.handleEveryDevice == 1) {
        MI32HandleEveryDevice(advertisedDevice, addr, RSSI);
    }
  };
};

class MI32ServerCallbacks: public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) {
        struct{
          BLERingBufferItem_t header;
          uint8_t buffer[6];
        } item;
        item.header.length = 6;
        item.header.type = BLE_OP_ON_CONNECT;
        item.header.returnCharUUID = 0;
        item.header.handle = 0;
        memcpy(item.buffer,connInfo.getAddress().getVal(),6);
        MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t) + 6, pdMS_TO_TICKS(1));
        MI32.role &= ~MI32_ROLE_ADVERTISER;
        if(MI32.conCtx == nullptr) return;
        MI32.conCtx->serverPeer = pServer->getClient(connInfo); // Singleton - do NOT delete via NimBLEDevice::deleteClient.
        if(MI32.conCtx->itvl_min != 0 && MI32.conCtx->itvl_max != 0){
          pServer->updateConnParams(connInfo.getConnHandle(), MI32.conCtx->itvl_min >> 1, MI32.conCtx->itvl_max >> 1, 0, 400);
        }
    };
    void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason) {
        struct{
          BLERingBufferItem_t header;
        } item;
        item.header.length = 0;
        item.header.type = BLE_OP_ON_DISCONNECT;
        item.header.returnCharUUID = 0;
        item.header.handle = 0;
        MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t), pdMS_TO_TICKS(1));
        if(MI32.conCtx == nullptr) return;
        memset(MI32.conCtx->MAC,0,6);
        // Reverse-role client cleanup: pServer owns the singleton, just drop our
        // borrowed pointer. Never call NimBLEDevice::deleteClient on it.
        MI32.conCtx->serverPeer = nullptr;
#ifdef CONFIG_BT_NIMBLE_EXT_ADV
        if(NimBLEDevice::startAdvertising(0)) MI32.role |= MI32_ROLE_ADVERTISER;
#else
        if(NimBLEDevice::startAdvertising()) MI32.role |= MI32_ROLE_ADVERTISER;
#endif
    };
    void onAuthenticationComplete(NimBLEConnInfo& connInfo) {
      constexpr size_t security_record_size = sizeof(ble_store_value_sec);
      struct{
        BLERingBufferItem_t header;
        uint8_t buffer[2 * security_record_size];
      } item;
      ble_store_value_sec our_security_record;
      ble_store_value_sec peer_security_record;
      memset(&our_security_record, 0, security_record_size);
      memset(&peer_security_record, 0, security_record_size);
      ble_gap_conn_desc connection_desc;
      if (ble_gap_conn_find(connInfo.getConnHandle(), &connection_desc) != 0) {
        return;
      }
      ble_store_key_sec security_key;
      memset(&security_key, 0, sizeof(security_key));
      security_key.peer_addr = connection_desc.peer_id_addr;
      ble_store_read_our_sec(&security_key, &our_security_record);
      ble_store_read_peer_sec(&security_key, &peer_security_record);
      memcpy(item.buffer, &our_security_record, security_record_size);
      memcpy(item.buffer + security_record_size, &peer_security_record, security_record_size);
      item.header.length = 2 * security_record_size;
      item.header.type = BLE_OP_ON_AUTHENTICATED;
      item.header.returnCharUUID = 0;
      item.header.handle = 0;
      MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t) + item.header.length, pdMS_TO_TICKS(1));
    }
};

class MI32CharacteristicCallbacks: public NimBLECharacteristicCallbacks {
    void onRead(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) {
        struct{
          BLERingBufferItem_t header;
        } item;
        item.header.length = 0;
        item.header.type = BLE_OP_ON_READ;
        item.header.returnCharUUID = *reinterpret_cast<const uint16_t*>(pCharacteristic->getUUID().getValue() + 12);
        item.header.handle = pCharacteristic->getHandle();
        MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t), pdMS_TO_TICKS(1));
    };

    void onWrite(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) {
        struct{
          BLERingBufferItem_t header;
          uint8_t buffer[255];
        } item;
        // Negotiated MTU can be > default 23, so cap to buffer size to prevent
        // stack overflow on peers that write a large value at once.
        size_t valSize = pCharacteristic->getValue().size();
        if(valSize > sizeof(item.buffer)) valSize = sizeof(item.buffer);
        item.header.length = valSize;
        item.header.type = BLE_OP_ON_WRITE;
        item.header.returnCharUUID = *reinterpret_cast<const uint16_t*>(pCharacteristic->getUUID().getValue() + 12);
        item.header.handle = pCharacteristic->getHandle();
        memcpy(item.buffer,pCharacteristic->getValue().data(),valSize);
        MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t) + item.header.length, pdMS_TO_TICKS(1));
    };

    /** The status returned in status is defined in NimBLECharacteristic.h.
     *  The value returned in code is the NimBLE host return code.
     */
    void onStatus(NimBLECharacteristic* pCharacteristic, int code) {
        struct{
          BLERingBufferItem_t header;
          uint8_t buffer[4];
        } item;
        item.header.length = sizeof(item.buffer);
        item.header.type = BLE_OP_ON_STATUS;
        item.header.returnCharUUID = *reinterpret_cast<const uint16_t*>(pCharacteristic->getUUID().getValue() + 12);
        item.header.handle = pCharacteristic->getHandle();
        memcpy(item.buffer,&code,item.header.length);
        MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t) + item.header.length, pdMS_TO_TICKS(1));
    };

    void onSubscribe(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo, uint16_t subValue) {
        struct{
          BLERingBufferItem_t header;
        } item;
        item.header.length = 0;
        // op = BLE_OP_ON_UNSUBSCRIBE + CCCD subValue: 224 = unsubscribe (0),
        // 225 = notify (1), 226 = indicate (2). Berry receives the raw op number.
        item.header.type = BLE_OP_ON_UNSUBSCRIBE + subValue;
        item.header.returnCharUUID = *reinterpret_cast<const uint16_t*>(pCharacteristic->getUUID().getValue() + 12);
        item.header.handle = pCharacteristic->getHandle();
        MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t), pdMS_TO_TICKS(1));
    };
};


void MI32notifyCB(NimBLERemoteCharacteristic* pRemoteCharacteristic, uint8_t* pData, size_t length, bool isNotify){
  const NimBLEUUID &uuid = pRemoteCharacteristic->getUUID();
  const uint8_t *uuidValue = uuid.getValue() + (uuid.bitSize() == BLE_UUID_TYPE_128 ? 12 : 0);
  const uint16_t uuid16 = *reinterpret_cast<const uint16_t*>(uuidValue);
  struct{
    BLERingBufferItem_t header;
    uint8_t buffer[255];
  } item;
  if(length > sizeof(item.buffer)) length = sizeof(item.buffer); // Cap notification payload
  item.header.length = length;
  item.header.type = BLE_OP_GET_NOTIFICATION;
  memcpy(item.buffer,pData,length);
  item.header.returnCharUUID = uuid16;
  item.header.handle = pRemoteCharacteristic->getHandle();
  MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t) + length, pdMS_TO_TICKS(5));
  MI32ReadingDone.store(true, std::memory_order_release);
}

static bool MI32SetSubscription(NimBLERemoteCharacteristic *pChr, bool subscribe, bool response){
  const bool notify = pChr->canNotify();
  if(!notify && !pChr->canIndicate()) return false;
  return subscribe ? pChr->subscribe(notify, MI32notifyCB, response)
                   : pChr->unsubscribe(response);
}

static MI32AdvCallbacks MI32ScanCallbacks;
static MI32SensorCallback MI32SensorCB;
static MI32CharacteristicCallbacks MI32ChrCallback;

/*********************************************************************************************\
 * Helper functions
\*********************************************************************************************/

/**
 * @brief Convert string that represents a hexadecimal number to a byte array
 *        Accepts formats like AABBCCDDEEFF or AA:BB:CC:DD:EE:FF, case insensitive.
 *        Colons are ignored during parsing.
 *
 * @param _string     Input string (modified in-place to uppercase)
 * @param _byteArray  Target byte array; must match correct size
 */
void MI32HexStringToBytes(char* _string, uint8_t* _byteArray) {
    UpperCase(_string, _string);
    uint8_t *out = _byteArray;
    bool high = true;
    while (*_string) {
        char c = *_string++;
        if (c == ':') continue;  // skip delimiters
        uint8_t value;
        if (c >= '0' && c <= '9')
            value = c - '0';
        else
            value = 10 + (c - 'A');
        if (high) {
            *out = value << 4;
            high = false;
        } else {
            *out++ |= value;
            high = true;
        }
    }
}

/**
 * @brief Reverse an array of 6 bytes
 *
 * @param _mac a byte array of size 6 (typically representing a MAC address)
 */
void MI32_ReverseMAC(uint8_t _mac[]) {
    for (uint8_t i = 0; i < 3; i++) {
        uint8_t tmp       = _mac[i];
        _mac[i]           = _mac[5 - i];
        _mac[5 - i]       = tmp;
    }
}

void MI32AddKey(mi_bindKey_t keyMAC){
  bool unknownMAC = true;
  uint32_t _slot = 0;
  for(auto &_sensor : MIBLEsensors){
    if(memcmp(keyMAC.MAC,_sensor.MAC,sizeof(keyMAC.MAC))==0){
      _sensor.key = new uint8_t[16];
      memcpy(_sensor.key,keyMAC.key,16);
      unknownMAC=false;
      _sensor.status.hasWrongKey = 0;
      AddLog(LOG_LEVEL_INFO,PSTR("add key to %s"),MI32getDeviceName(_slot));
    }
    _slot++;
  }
  if(unknownMAC){
    AddLog(LOG_LEVEL_ERROR,PSTR("M32: unknown MAC"));
  }
}


/**
 * @brief Decrypts payload in place
 *
 * @param _buf - pointer to the buffer at position of PID
 * @param _bufSize - buffersize (last position is two bytes behind last byte of TAG)
 * @param _payload - target buffer
 * @param _slot - sensor slot in the global vector
 * @return int - error code, 0 for success
 */
int MI32_decryptPacket(char * _buf, uint16_t _bufSize, uint8_t * _payload, uint32 _slot){
  // int32_t start = _getCycleCount();
  mi_beacon_t *_beacon = (mi_beacon_t *)_buf;

  uint8_t nonce[13]; //v3:13, v5:12
  uint32_t nonceLen = 12; // most devices are v5
  uint8_t tag[4] = {0};
  const unsigned char authData[1] = {0x11};
  size_t dataLen;

  if(MIBLEsensors[_slot].key == nullptr){
    // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: No Key found !!"));
    return -2;
  }

  uint32_t _version = (uint32_t)_beacon->frame.version;
  // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: encrypted msg from %s with version:%u"),MI32getDeviceName(_slot),_version);

  if(_version == 5){
    const uint8_t dataOffset = _beacon->frame.includesMAC ? 11 : 5;
    if(_bufSize < dataOffset + 10 || _bufSize > dataOffset + 7 + sizeof(mi_payload_t)) return -3;
    dataLen = _bufSize - dataOffset - 7;
    memcpy(_payload, _buf + dataOffset, dataLen);
    if(_beacon->frame.includesMAC){
      for (uint32_t i = 0; i<6; i++){
        nonce[i] = _beacon->MAC[i];
      }
      // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: has MAC"));
    }
    else{
      // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: has no MAC"));
      for (uint32_t i = 0; i<6; i++){
        nonce[i] = MIBLEsensors[_slot].MAC[5-i];
      }
      // AddLogBuffer(LOG_LEVEL_DEBUG,(uint8_t*) _payload, dataLen);
    }
    // nonce: device MAC, device type, frame cnt, ext. cnt
    memcpy((uint8_t*)&nonce+6,(uint8_t*)&_beacon->productID,2);
    nonce[8] = _beacon->counter;
    memcpy((uint8_t*)&nonce+9,(uint8_t*)&_buf[_bufSize-7],3);
    memcpy((uint8_t*)&tag,(uint8_t*)&_buf[_bufSize-4],4);
  }
  else if(_version == 3){
    if(!_beacon->frame.includesMAC || _bufSize < 18 || _bufSize > 15 + sizeof(mi_payload_t)) return -3;
    dataLen = _bufSize - 15;
    memcpy(_payload, (uint8_t*)&_beacon->capability, dataLen);
    // nonce:  frame_ctrl, device type, ext. cnt, frame cnt, device MAC(only first 5 bytes)
    nonceLen = 13;
    memcpy((uint8_t*)&nonce,(uint8_t*)&_beacon->frame,2);
    memcpy((uint8_t*)&nonce+2,(uint8_t*)&_beacon->productID,2);
    nonce[4] = _beacon->counter;
    memcpy((uint8_t*)&nonce+5,(uint8_t*)&_buf[_bufSize-4],3);
    for (uint32_t i = 0; i<5; i++){
      nonce[i+8] = _beacon->MAC[i];
    }
    // tag[0] = _buf[_bufSize-1]; // it is unclear, if this value is a checksum
  }
  else return -3;

  br_aes_small_ctrcbc_keys keyCtx;
  br_aes_small_ctrcbc_init(&keyCtx, MIBLEsensors[_slot].key, 16);

  br_ccm_context ctx;
  br_ccm_init(&ctx, &keyCtx.vtable);
  br_ccm_reset(&ctx, nonce, nonceLen, sizeof(authData), dataLen, sizeof(tag));
  br_ccm_aad_inject(&ctx, authData, sizeof(authData));
  br_ccm_flip(&ctx);
  br_ccm_run(&ctx, 0, _payload, dataLen);

  // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: decrypted in %2_f mSec"), &enctime);
  // AddLogBuffer(LOG_LEVEL_DEBUG,(uint8_t*) _payload, dataLen);
  if(!br_ccm_check_tag(&ctx, &tag) && !(_version == 3 && _payload[1] == 0x10)) return -1;
  if((size_t)_payload[2] + 3 > dataLen) return -3;
  return 0;
}

/*********************************************************************************************\
 * common functions
\*********************************************************************************************/

/**
 * @brief Return the slot number of a known sensor or return create new sensor slot
 *
 * @param _MAC        BLE address of the sensor
 * @param _type       Type number of the sensor
 * @return uint32_t   Known or new slot in the sensors-vector
 */
uint32_t MIBLEgetSensorSlot(uint8_t * _MAC, uint16_t _type, uint8_t counter){
  DEBUG_SENSOR_LOG(PSTR("%s: will test ID-type: %x"),D_CMND_MI32, _type);
  uint16_t _pid = _type; // save for unknown types
  bool _success = false;
  for (uint32_t i=0;i<MI32_TYPES;i++){ // i < sizeof(kMI32DeviceID) gives compiler warning
    if(_type == kMI32DeviceID[i]){
      DEBUG_SENSOR_LOG(PSTR("M32: ID is type %u"), i);
      _type = i+1;
      _success = true;
    }
  }
  if(!_success) _type = UNKNOWN_MI;

  DEBUG_SENSOR_LOG(PSTR("%s: vector size %u"),D_CMND_MI32, MIBLEsensors.size());
  for(uint32_t i=0; i<MIBLEsensors.size(); i++){
    if(memcmp(_MAC,MIBLEsensors[i].MAC,6)==0){
      DEBUG_SENSOR_LOG(PSTR("%s: known sensor at slot: %u"),D_CMND_MI32, i);
      MIBLEsensors[i].lastTime = Rtc.local_time;
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Counters: %x %x"),MIBLEsensors[i].lastCnt, counter);
      if(MIBLEsensors[i].lastCnt==counter && counter!=0) {
        // AddLog(LOG_LEVEL_DEBUG,PSTR("Old packet"));
        return 0xff; // packet received before, stop here
      }
      return i;
    }
    DEBUG_SENSOR_LOG(PSTR("%s: i: %x %x %x %x %x %x"),D_CMND_MI32, MIBLEsensors[i].MAC[5], MIBLEsensors[i].MAC[4],MIBLEsensors[i].MAC[3],MIBLEsensors[i].MAC[2],MIBLEsensors[i].MAC[1],MIBLEsensors[i].MAC[0]);
    DEBUG_SENSOR_LOG(PSTR("%s: n: %x %x %x %x %x %x"),D_CMND_MI32, _MAC[5], _MAC[4], _MAC[3],_MAC[2],_MAC[1],_MAC[0]);
  }
  if(MI32.mode.didGetConfig || MIBLEsensors.size() > 31){ // web UI is currently limited to 32
    DEBUG_SENSOR_LOG(PSTR("M32: ignore new sensor, because of loaded config"));
    return 0xff; //discard the data
  }
  DEBUG_SENSOR_LOG(PSTR("%s: found new sensor"),D_CMND_MI32);
  mi_sensor_t _newSensor{};
  memcpy(_newSensor.MAC,_MAC, 6);
  _newSensor.PID = _pid;
  _newSensor.type = _type;
  _newSensor.eventType.raw = 0;
  _newSensor.feature.raw = 0;
  _newSensor.status.raw = 0;
  _newSensor.temp = NAN;
  _newSensor.bat=0x00;
  _newSensor.RSSI=0;
  _newSensor.lux = 0x00ffffff;
  _newSensor.key = nullptr;
  _newSensor.lastTime = Rtc.local_time;
  switch (_type)
    {
    case UNKNOWN_MI: case BTHOME:
      _newSensor.feature.raw = 0;
      break;
    case FLORA:
      _newSensor.moisture =0xff;
      _newSensor.fertility =0xffff;
      _newSensor.firmware[0]='\0';
      _newSensor.feature.temp=1;
      _newSensor.feature.moist=1;
      _newSensor.feature.fert=1;
      _newSensor.feature.lux=1;
      _newSensor.feature.bat=1;
      break;
    case NLIGHT:
      _newSensor.events=0x00;
      _newSensor.feature.motion=1;
      _newSensor.feature.NMT=1;
      _newSensor.NMT=0;
      break;
    case MJYD2S:
      _newSensor.NMT=0;
      _newSensor.events=0x00;
      _newSensor.feature.motion=1;
      _newSensor.feature.NMT=1;
      _newSensor.feature.lux=1;
      _newSensor.feature.bat=1;
      _newSensor.NMT=0;
      break;
    case YLYK01: case YLKG08: case YLAI003:
      _newSensor.feature.Btn = 1;
      _newSensor.Btn = UINT8_MAX;
      if(_type == YLKG08){
        _newSensor.feature.knob = 1;
        _newSensor.dimmer = 0;
      }
      break;
    case MCCGQ02:
      _newSensor.events=0x00;
      _newSensor.feature.bat=1;
      _newSensor.feature.door=1;
      _newSensor.door = 255;
      break;
    case SJWS01L:
      _newSensor.feature.leak=1;
      _newSensor.feature.bat=1;
      _newSensor.feature.Btn=1;
      _newSensor.Btn=UINT8_MAX;
      break;
    case MIBCS:
      _newSensor.feature.weight=1;
      _newSensor.feature.impedance=1;
      _newSensor.weight=NAN;
      _newSensor.impedance=0;
      _newSensor.weightUnit=0;
      _newSensor.scaleState=0;
      _newSensor.scaleLastSeen=0;
      memset(_newSensor.weight_history,0,sizeof(_newSensor.weight_history));
      break;
    default:
      _newSensor.hum=NAN;
      _newSensor.feature.temp=1;
      _newSensor.feature.hum=1;
      _newSensor.feature.tempHum=1;
      _newSensor.feature.bat=1;
      break;
    }
  MIBLEsensors.push_back(_newSensor);
  AddLog(LOG_LEVEL_DEBUG,PSTR("M32: new %s at slot: %u"),MI32getDeviceName(MIBLEsensors.size()-1),MIBLEsensors.size()-1);
  MI32.mode.shallShowStatusInfo = 1;
  return MIBLEsensors.size()-1;
};

/**
 * @brief trigger real-time message for motion or RC
 *
 */
void MI32triggerTele(void){
  MI32.mode.triggeredTele = 1;
  MqttPublishSensor();
  XdrvRulesProcess(0);
}

#ifdef USE_MI_EXT_GUI
/**
 * @brief Saves a sensor value mapped to the graph range of 0–127.
 *        This function automatically reads the actual hour from system time.
 *
 * @param history - pointer to uint8_t[24]
 * @param value   - sensor value as int
 * @param type    - internal type. for BLE: 0 - temperature, 1 - humidity,
 *                  2 - illuminance, 3 - BLE sightings,
 *                  for internal sensors: 100 - wattage
 */
void MI32addHistory(uint8_t history[24], int value, const uint32_t type) {
  const uint32_t _hour = (LocalTime() % SECS_PER_DAY) / SECS_PER_HOUR;
  uint8_t scaled = 0;

  switch (type) {
    case 0: { // temperature, -20..60 °C
      scaled = changeIntScale((int16_t)value, -20, 60, 1, 127);
      break;
    }
    case 1: { // humidity, 0..100 %
      scaled = changeIntScale((int16_t)value, 0, 100, 1, 127);
      break;
    }
    case 2: { // light, 0..1000 lux
      scaled = changeIntScale((int16_t)value, 0, 1000, 1, 127);
      break;
    }
    case 4: { // weight, 0..200 kg
      scaled = changeIntScale((int16_t)value, 0, 200, 1, 127);
      break;
    }
    case 3: { // BLE sightings, count up to 127
      uint8_t sightings = history[_hour] & 0x7F;
      if (sightings < 127) {
        scaled = sightings + 1;
      } else {
        scaled = 127;
      }
      break;
    }
#ifdef USE_MI_ESP32_ENERGY
    case 100: { // energy/wattage, logarithmic mapping
      if (value <= 0) value = 1;
      int16_t lnval = MI32ln(value);
      scaled = changeIntScale(lnval, 0, 64, 1, 127);
      break;
    }
#endif
  }
  // Set MSB to mark “valid datapoint”
  history[_hour] = (scaled & 0x7F) | 0x80;
}


/**
 * @brief Returns a value between 0-21 for use as a data point in the history graph of the extended web UI
 *
 * @param history - pointer to uint8_t[23]
 * @param hour  - hour of datapoint
 * @return uint8_t  - value for the y-axis, should be between 0-21
 */
uint8_t MI32fetchHistory(uint8_t history[24], uint32_t hour) {
  if (hour > 23) return 0;
  uint8_t v = history[hour];
  if ((v & 0x80) == 0) {
    return 0; // no data received
  }
  return v & 0x7F; // strip MSB, return 1..127
}

/**
 * @brief Invalidates the history data of the following hour by setting MSB to 0, should be called at FUNC_JSON_APPEND
 *
 */
void Mi32invalidateOldHistory(){
  uint32_t _hour = (LocalTime()%SECS_PER_DAY)/SECS_PER_HOUR;
  static uint32_t _lastInvalidatedHour = 99;
  if (_lastInvalidatedHour == _hour){
    return;
  }
  uint32_t _nextHour = (_hour>22)?0:_hour+1;
  for(auto &_sensor:MIBLEsensors){
    if(_sensor.feature.temp == 1){
      bitClear(_sensor.temp_history[_nextHour],7);
    }
    if(_sensor.feature.hum == 1){
      bitClear(_sensor.hum_history[_nextHour],7);
    }
    if(_sensor.feature.lux == 1){
      bitClear(_sensor.lux_history[_nextHour],7);
    }
    if(_sensor.feature.payload == 1){
      bitClear(_sensor.temp_history[_nextHour],7);
    }
  }
  _lastInvalidatedHour = _hour;
}

#endif //USE_MI_EXT_GUI
/*********************************************************************************************\
 * init NimBLE
\*********************************************************************************************/

void MI32PreInit(void) {

  MI32.mode.init = false;

  //test section for options
  MI32.option.allwaysAggregate = 1;
  MI32.option.noSummary = 0;
  MI32.option.directBridgeMode = 0;
  MI32.option.ignoreBogusBattery = 1; // from advertisements
  MI32.option.handleEveryDevice = 0; // scan for every BLE device with a public address

  MI32loadCfg();
  if(MIBLEsensors.size()>0){
    MI32.mode.didGetConfig = 1;
  }

  MI32.beAdvCB = nullptr;
  AddLog(LOG_LEVEL_INFO,PSTR("M32: pre-init"));
}

void MI32Init(void) {
  if (MI32.mode.init) { return; }

  if (TasmotaGlobal.global_state.wifi_down && TasmotaGlobal.global_state.eth_down) {
    if (!(WIFI_MANAGER == Wifi.config_type || WIFI_MANAGER_RESET_ONLY == Wifi.config_type)) return;
  }

  if (!TasmotaGlobal.global_state.wifi_down) {
    TasmotaGlobal.wifi_stay_asleep = true;
    if (WiFi.getSleep() == false) {
      AddLog(LOG_LEVEL_DEBUG,PSTR("M32: Put WiFi modem in sleep mode"));
      WiFi.setSleep(true); // Sleep
    }
  }

  if (!MI32.mode.init) {
  #ifdef CONFIG_BTDM_BLE_SCAN_DUPL
    // NimBLEDevice::setScanFilterMode(2); //CONFIG_BTDM_SCAN_DUPL_TYPE_DATA_DEVICE
    // NimBLEDevice::setScanDuplicateCacheSize(10); // will not be perfect for every situation (few vs many BLE devices nearby)
  #endif
    const std::string name(TasmotaGlobal.hostname);
    NimBLEDevice::init(name);
    #ifdef CONFIG_BT_NIMBLE_NVS_PERSIST
      NimBLEDevice::setSecurityAuth(true, false, true); // with BLE_HS_IO_NO_INPUT_OUTPUT
    #else
      NimBLEDevice::setSecurityAuth(false, true, true);
      NimBLEDevice::setSecurityIOCap(BLE_HS_IO_KEYBOARD_DISPLAY);
    #endif

    AddLog(LOG_LEVEL_INFO,PSTR("M32: Init BLE device: %s"),TasmotaGlobal.hostname);
    MI32.mode.init = 1;
    MI32.mode.readyForNextJob = 1;
    MI32StartTask(MI32_TASK_SCAN); // Let's get started !!
  }

  return;
}

/*********************************************************************************************\
 * Berry section - partly used by HomeKit too
\*********************************************************************************************/
extern "C" {

  bool MI32checkBLEinitialization(){
    return (MI32.mode.init && Settings->flag5.mi32_enable);
  }

  void MI32BerryLoop(){
    MI32BLELoop();
  }

  void MI32setBerryStoreRec(uint8_t *buffer, size_t size){
    constexpr size_t security_record_size = sizeof(ble_store_value_sec);
    if(size != 2 * security_record_size){
      AddLog(LOG_LEVEL_ERROR,PSTR("BLE: bond blob size %u unexpected"), (unsigned)size);
      return;
    }
    // Layout matches onAuthenticationComplete: [our_sec][peer_sec].
    int our_result = ble_store_write_our_sec((const struct ble_store_value_sec*)buffer);
    int peer_result = ble_store_write_peer_sec((const struct ble_store_value_sec*)(buffer + security_record_size));
    AddLog(LOG_LEVEL_INFO,PSTR("BLE: restore bond our=%d peer=%d"), our_result, peer_result);
  }

  bool MI32runBerryConfig(uint16_t operation){
    bool success = false;
    #ifdef CONFIG_BT_NIMBLE_EXT_ADV
      NimBLEExtAdvertising *pAdvertising = NimBLEDevice::getAdvertising();
    #else
      NimBLEAdvertising *pAdvertising = NimBLEDevice::getAdvertising();
    #endif
    if(pAdvertising == nullptr){
      return success;
    }
    switch(operation){
      case 231: // set address
        pAdvertising->stop();
        if(MI32.conCtx->addrType > 0){
          ble_hs_id_set_rnd(MI32.conCtx->MAC);
        }
        NimBLEDevice::setOwnAddrType(MI32.conCtx->addrType);
        success = true;
        break;
      case 232: // set adv params via bytes() descriptor of size 5,
        #ifndef CONFIG_BT_NIMBLE_EXT_ADV
        if(MI32.conCtx->buffer[0] == 5){
          MI32.conCtx->itvl_min = MI32.conCtx->buffer[2] + (MI32.conCtx->buffer[3] << 8);
          MI32.conCtx->itvl_max = MI32.conCtx->buffer[4] + (MI32.conCtx->buffer[5] << 8);
          pAdvertising->setConnectableMode(MI32.conCtx->buffer[1]);
          pAdvertising->setMinInterval(MI32.conCtx->itvl_min);
          pAdvertising->setMaxInterval(MI32.conCtx->itvl_max);
          success = true;
        }
        #endif //CONFIG_BT_NIMBLE_EXT_ADV
        break;
      case 233:
        int ret = ble_svc_gap_device_name_set((const char*)MI32.conCtx->buffer + 1);
        success = (ret == 0);
        break;
    }
    return success;
  }

  // Shared conCtx allocation/buffer-update for both Berry CB setters.
  static void MI32ensureConCtx(uint8_t *buffer){
    if(MI32.conCtx == nullptr){
      MI32.conCtx = new MI32connectionContextBerry_t{};
    }
    MI32.conCtx->buffer = buffer;
  }

  // Single Berry entry point for both client- and server-side BLE ops.
  // The unified MI32ConnectionTask is launched once at conn_cb registration;
  // here we only stage conCtx fields and signal triggerNextJob.
  bool MI32runBerryConnection(uint8_t operation, bool response, bool hasArg1, int32_t arg1){
    if(MI32.conCtx == nullptr){
      return false;
    }
    MI32.conCtx->arg1 = arg1;
    MI32.conCtx->hasArg1 = hasArg1;
    MI32.conCtx->response = response;

    if(operation > 230){ // 231..233: runtime config helpers, executed inline
      return MI32runBerryConfig(operation);
    }
    if(operation > 200){ // server op (SET_ADV / SCAN_RESP / SET_CHARACTERISTIC)
      MI32.conCtx->operation = operation;
      MI32.conCtx->oneOp = false;
    }
    else{
      MI32.conCtx->oneOp = (operation > 9);
      MI32.conCtx->operation = operation%10;
      if(MI32.role & MI32_ROLE_SERVER){
        // accepted-link bridge: never tear down on oneOp completion
        MI32.conCtx->oneOp = false;
      }
    }
    if(MI32.ConnTask == nullptr){
      AddLog(LOG_LEVEL_ERROR,PSTR("BLE: connection task not running - register conn_cb first"));
      return false;
    }
    MI32.mode.triggerNextJob = 1;
    return true;
  }

  void MI32setBerryConnCB(void* function, uint8_t *buffer){
    if(function == nullptr || buffer == nullptr){
      MI32.beConnCB = nullptr;
      MI32.mode.deleteConnectionTask = 1; // request task teardown if alive
      return;
    }
    MI32ensureConCtx(buffer);
    MI32.beConnCB = function;
    if(MI32.ConnTask != nullptr){
      // re-registration: keep the running task, just refresh cb/buffer
      return;
    }
    if(BLERingBufferQueue == nullptr){
      BLERingBufferQueue = xRingbufferCreate(4096, RINGBUF_TYPE_NOSPLIT);
      if(!BLERingBufferQueue){
        AddLog(LOG_LEVEL_ERROR,PSTR("BLE: failed to create ringbuffer queue"));
        return;
      }
    }
    MI32.mode.readyForNextJob   = 0; // task will set to 1 on entry
    MI32.mode.triggerNextJob    = 0;
    MI32.mode.deleteConnectionTask = 0;
    BaseType_t taskResult = xTaskCreatePinnedToCore(
      MI32ConnectionTask,    /* Function to implement the task */
      "MI32ConnectionTask",  /* Name of the task */
      8192,                  /* Stack size in words */
      NULL,                  /* Task input parameter */
      2,                     /* Priority */
      &MI32.ConnTask,        /* Task handle */
      0);                    /* Core */
    if(taskResult != pdPASS){
      MI32.ConnTask = nullptr;
      AddLog(LOG_LEVEL_ERROR,PSTR("BLE: failed to create connection task"));
    }
  }

  void MI32setBerryServerCB(void* function, uint8_t *buffer){ //deprecated!
    MI32setBerryConnCB(function, buffer);
  }

  bool MI32setBerryCtxSvc(const char *Svc, bool discoverAttributes){
    if(MI32.conCtx != nullptr){
      MI32.conCtx->serviceUUID = NimBLEUUID(Svc);
      MI32.mode.discoverAttributes = discoverAttributes;
      return true;
    }
    return false;
  }

  bool MI32setBerryCtxChr(const char *Chr){
    if(MI32.conCtx != nullptr){
      MI32.conCtx->charUUID = NimBLEUUID(Chr).to128();
      uint16_t _uuid = *reinterpret_cast<const uint16_t*>(MI32.conCtx->charUUID.getValue() + 12); //if not "notify op" -> present requested characteristic as return UUID
      MI32.conCtx->returnCharUUID = _uuid;
      return true;
    }
    return false;
  }

  bool MI32setBerryCtxMAC(uint8_t *MAC, uint8_t type, uint32_t pin){
    if(MI32.conCtx != nullptr){
      memcpy(MI32.conCtx->MAC,MAC,6);
      if(type<4) MI32.conCtx->addrType = type;
        else MI32.conCtx->addrType = 0;
      MI32.conCtx->pin = pin;

      return true;
    }
    return false;
  }

  void MI32setBerryAdvCB(void* function, uint8_t *buffer){
    MI32.beAdvCB = function;
    MI32.beAdvBuf = buffer;
  }

  bool MI32addMACtoWatchList(uint8_t *MAC, uint8_t type){
    NimBLEAddress _newAddress = NimBLEAddress(MAC,type);
    if(MI32Scan==nullptr){
      if(!NimBLEDevice::whiteListAdd(_newAddress)){
        return false;
      }
    }
    else{
      bool _runningScan = MI32Scan->stop();
      if(NimBLEDevice::whiteListAdd(_newAddress)){
        MI32Scan->setFilterPolicy(BLE_HCI_SCAN_FILT_USE_WL);
        if(_runningScan) MI32Scan->start(0, false);
      }
      else {
        if(_runningScan) MI32Scan->start(0, false);
        return false;
      }
    }
    return true;
  }

  void MI32setBatteryForSlot(uint32_t slot, uint8_t value){
    if(slot >= MIBLEsensors.size()) return;
    if(MIBLEsensors[slot].feature.bat){
      MIBLEsensors[slot].bat = value;
    }
  }

  void MI32setHumidityForSlot(uint32_t slot, float value){
    if(slot >= MIBLEsensors.size()) return;
    if(MIBLEsensors[slot].feature.hum){
      MIBLEsensors[slot].hum = value;
    }
  }

  void MI32setTemperatureForSlot(uint32_t slot, float value){
    if(slot >= MIBLEsensors.size()) return;
    if(MIBLEsensors[slot].feature.temp){
      MIBLEsensors[slot].temp = value;
    }
  }

  uint32_t MI32numberOfDevices(){
    return MIBLEsensors.size();
  }

  uint8_t * MI32getDeviceMAC(uint32_t slot){
    if(slot >= MIBLEsensors.size()) return NULL;
    return MIBLEsensors[slot].MAC;
  }

  char * MI32getDeviceName(uint32_t slot){
    if(slot >= MIBLEsensors.size()) return (char*)"";
    if(MIBLEsensors[slot].name != nullptr){
      return MIBLEsensors[slot].name;
    }
    thread_local char _name[12];
    if( MIBLEsensors[slot].type == UNKNOWN_MI){
      if(MIBLEsensors[slot].PID == 0){
        snprintf_P(_name,sizeof(_name),PSTR("BLE_%02u"),slot);
      } else {
        snprintf_P(_name,sizeof(_name),PSTR("MI_%04X"),MIBLEsensors[slot].PID);
      }
    }
    else{
      GetTextIndexed(_name, sizeof(_name), MIBLEsensors[slot].type-1, kMI32DeviceType);
    }
    return _name;
  }

  bool MI32sendMetrics() {
    static uint32_t lastMetricsTime = UINT32_MAX; //we want an overlow in the first run
    uint32_t now = millis();
    if (now - lastMetricsTime < 10000) {
      return false;
    }
    lastMetricsTime = now;
    char metricsBuf[64];
    // Fields: RSSI (dBm), Channel, PHY Mode, Free Heap (bytes), Total Heap (bytes), Heap Fragmentation (%), PSRAM Total (bytes), PSRAM Free (bytes), Uptime (sec), MI32.role, BLE Sensors Count
    snprintf(metricsBuf, sizeof(metricsBuf),
      "%i,%u,%u,%d,%d,%d,%d,%d,%d,%d,%d",
      WiFi.RSSI(),
      WiFi.channel(),
      WiFiHelper::getPhyMode(),
      ESP.getFreeHeap(),
      ESP.getHeapSize(),
      ESP_getHeapFragmentation(),
      ESP.getPsramSize(),
      ESP.getFreePsram(),
      UpTime(),
      MI32.role,
      MIBLEsensors.size()
    );
    WSContentSend(metricsBuf, 64);
    return true;
  }

  void MI32sendBerryWidget() {
    if(be_MI32Widget.size != 0) {
      WSContentSend(be_MI32Widget.data, be_MI32Widget.size);
      be_MI32Widget.data = nullptr;
      be_MI32Widget.size = 0;
    }
  }

} //extern "C"

/*********************************************************************************************\
 * Config section
\*********************************************************************************************/

static constexpr size_t MI32_CFG_MAX_SENSORS = 32;
static constexpr size_t MI32_CFG_RECORD_SIZE = 139;
static constexpr size_t MI32_CFG_MAX_SIZE = 2 + MI32_CFG_MAX_SENSORS * MI32_CFG_RECORD_SIZE;

void MI32loadCfg(){
  if (TfsFileExists("/mi32cfg")){
    MIBLEsensors.reserve(10);
    const size_t _file_size = TfsFileSize("/mi32cfg");
    if (!_file_size || _file_size > MI32_CFG_MAX_SIZE) {
      AddLog(LOG_LEVEL_ERROR,PSTR("M32: invalid config size"));
      return;
    }
    char * _filebuf = (char*)calloc(_file_size + 1, 1);
    if (!_filebuf) {
      AddLog(LOG_LEVEL_ERROR,PSTR("M32: config allocation failed"));
      return;
    }
    if(TfsLoadFile("/mi32cfg",(uint8_t*)_filebuf,_file_size)){
      JsonParser parser(_filebuf);
      JsonParserToken root = parser.getRoot();
      if (!root) {
        AddLog(LOG_LEVEL_ERROR,PSTR("M32: invalid config root"));
        free(_filebuf);
        return;
      }
      JsonParserArray arr = root.getArray();
      if (!arr) {
        AddLog(LOG_LEVEL_ERROR,PSTR("M32: config root is not an array"));
        free(_filebuf);
        return;
      }
      bool _error = true;
      uint32_t _loadedDevices = 0;
      for (auto _dev  : arr) {
          int32_t _numberOfDevices = -1;
          JsonParserObject _device = _dev.getObject();
          uint8_t _mac[6];
          JsonParserToken _val = _device[PSTR("MAC")];
          _error = true;
          if (_val) {
              char *_macStr = (char *)_val.getStr();
              if(!_macStr || strlen(_macStr)!=12){
                AddLog(LOG_LEVEL_ERROR,PSTR("M32: invalid config MAC"));
                break;
              }
              MI32HexStringToBytes(_macStr,_mac);
              _val = _device[PSTR("PID")];
              if(_val){
                uint8_t _pid[2];
                char *_pidStr = (char *)_val.getStr();
                if(!_pidStr || strlen(_pidStr)!=4){
                  AddLog(LOG_LEVEL_ERROR,PSTR("M32: invalid config PID"));
                  break;
                }
                MI32HexStringToBytes(_pidStr,_pid);
                uint16_t _pid16 = _pid[0]*256 + _pid[1];
                _numberOfDevices = MIBLEgetSensorSlot(_mac,_pid16,0);
                if(_numberOfDevices == 0xff){
                  AddLog(LOG_LEVEL_ERROR,PSTR("M32: sensor allocation failed"));
                  _error = true;
                  break;
                }
                if (MIBLEsensors[_numberOfDevices].PID == 0) { // no Xiaomi sensor
                  MI32.option.handleEveryDevice = 1; // if in config, we assume to handle it
                }
                _error = false;
              } else {
                AddLog(LOG_LEVEL_ERROR,PSTR("M32: config PID missing"));
              }
          } else {
            AddLog(LOG_LEVEL_ERROR,PSTR("M32: config MAC missing"));
          }
          // Subsequent fields only valid if MAC+PID parsed successfully above.
          if(_numberOfDevices < 0) break;
          _val = _device[PSTR("key")];
          if (_val) {
            char *_keyStr = (char *)_val.getStr();
            if(!_keyStr){
              AddLog(LOG_LEVEL_ERROR,PSTR("M32: invalid config key"));
              _error = true;
              break;
            }
            if(strlen(_keyStr)>0){
              if(strlen(_keyStr)==32){
                uint8_t *_key = (uint8_t*) malloc(16);
                if(!_key){
                  AddLog(LOG_LEVEL_ERROR,PSTR("M32: key allocation failed"));
                  _error = true;
                  break;
                }
                MI32HexStringToBytes(_keyStr,_key);
                MIBLEsensors[_numberOfDevices].key = _key;
                if (MIBLEsensors[_numberOfDevices].PID == 0) { // no Xiaomi sensor
                  MI32.mode.IRKinCfg = 1; // key is treated as IRK for RPA
                }
              }
              else{
                AddLog(LOG_LEVEL_ERROR,PSTR("M32: invalid config key"));
                _error = true;
                break;
              }
            }
          }
          _val = _device[PSTR("name")];
          if (_val) {
            char *_name = (char *)_val.getStr();
            if(!_name){
              AddLog(LOG_LEVEL_ERROR,PSTR("M32: invalid config name"));
              _error = true;
              break;
            }
            MIBLEsensors[_numberOfDevices].name = strdup(_name);
            if(!MIBLEsensors[_numberOfDevices].name){
              AddLog(LOG_LEVEL_ERROR,PSTR("M32: name allocation failed"));
              _error = true;
              break;
            }
          }
          _val = _device[PSTR("feat")];
          if (_val) {
            MIBLEsensors[_numberOfDevices].feature.raw = _val.getUInt();
          }
          _loadedDevices++;
      }
      if(!_error){
        AddLog(LOG_LEVEL_INFO,PSTR("M32: loaded %u sensor configurations"), _loadedDevices);
      }
    } else {
      AddLog(LOG_LEVEL_ERROR,PSTR("M32: config read failed"));
    }
    free(_filebuf);
  }
}

bool MI32saveConfig(){
  const size_t _sensor_count = (MIBLEsensors.size() > MI32_CFG_MAX_SENSORS) ? MI32_CFG_MAX_SENSORS : MIBLEsensors.size();
  const size_t _buf_size = 2 + _sensor_count * MI32_CFG_RECORD_SIZE;
  char * _filebuf = (char*) malloc(_buf_size);
  if (!_filebuf) {
    AddLog(LOG_LEVEL_ERROR,PSTR("M32: config allocation failed"));
    return false;
  }
  _filebuf[0] = '[';
  size_t _pos = 1;
  bool _error = false;
  for(size_t i = 0; i < _sensor_count; i++){
    auto &_sensor = MIBLEsensors[i];
    char _MAC[13];
    ToHex_P(_sensor.MAC,6,_MAC,13);
    char _key[33];
    _key[0] = 0;
    if(_sensor.key != nullptr){
      ToHex_P(_sensor.key,16,_key,33);
    }
    char _name_feat[64];
    if(_sensor.name != nullptr){
      snprintf_P(_name_feat,64,PSTR(",\"name\":\"%.35s\",\"feat\":%u"),_sensor.name,_sensor.feature.raw);
    }
    else if(_sensor.type == BTHOME && _sensor.name == nullptr){
      snprintf_P(_name_feat,64,PSTR(",\"feat\":%u"),_sensor.feature.raw);
    }
    else{
      _name_feat[0] = 0;
    }
    const size_t _remaining = _buf_size - _pos;
    int32_t _inc = snprintf_P(_filebuf+_pos,_remaining,PSTR("{\"MAC\":\"%s\",\"PID\":\"%04x\",\"key\":\"%s\"%s},"),_MAC,_sensor.PID,_key,_name_feat);
    if (_inc < 0 || (size_t)_inc >= _remaining) {
      _error = true;
      break;
    }
    _pos += _inc;
  }
  bool _success = false;
  if (!_error && _pos>2){
    _filebuf[_pos-1] = ']';
    _filebuf[_pos] = '\0';
    _success = TfsSaveFile("/mi32cfg",(uint8_t*)_filebuf,_pos+1);
    if (_success) {
      AddLog(LOG_LEVEL_INFO,PSTR("M32: saved %u sensor configurations"), _sensor_count);
    } else {
      AddLog(LOG_LEVEL_ERROR,PSTR("M32: config save failed"));
    }
  }
  else{
    AddLog(LOG_LEVEL_ERROR,PSTR("M32: nothing written to config"));
  }
  free(_filebuf);
  return _success;
}

/*********************************************************************************************\
 * Task section
\*********************************************************************************************/

void MI32StartTask(uint32_t task){
  if (MI32.mode.willConnect == 1) return; // we are in the middle of connecting to something ... do not interrupt this.
  switch(task){
    case MI32_TASK_SCAN:
      if (MI32.mode.connected == 1) return;
      MI32StartScanTask();
      break;
    default:
      break;
  }
}

// Scan task section

void MI32StartScanTask(){
    if (MI32.mode.connected == 1) return;
    if(MI32.ScanTask != nullptr){
      MI32.mode.deleteScanTask = 1;
      uint32_t _waitMs = 0;
      while(MI32.ScanTask != nullptr && _waitMs < 1000){
        vTaskDelay(20 / portTICK_PERIOD_MS);
        _waitMs += 20;
      }
      if(MI32.ScanTask != nullptr) return; // bail rather than hard-kill
    }
    MI32.mode.runningScan = 1;
    MI32.mode.deleteScanTask = 0;
    MI32.role |= MI32_ROLE_SCAN;
    xTaskCreatePinnedToCore(
    MI32ScanTask,    /* Function to implement the task */
    "MI32ScanTask",  /* Name of the task */
    2048,             /* Stack size in words */
    NULL,             /* Task input parameter */
    0,                /* Priority of the task */
    &MI32.ScanTask,  /* Task handle. */
    0);               /* Core where the task should run */
}

void MI32ScanTask(void *pvParameters){
  if(MI32.mode.didGetConfig){
    vTaskDelay(5000/ portTICK_PERIOD_MS);
  }

  MI32Scan = NimBLEDevice::getScan();

  MI32Scan->setScanCallbacks(&MI32ScanCallbacks,true);
  if(NimBLEDevice::getWhiteListCount()>0){
    MI32Scan->setFilterPolicy(BLE_HCI_SCAN_FILT_USE_WL);
  }
  else {
    MI32Scan->setFilterPolicy(BLE_HCI_SCAN_FILT_NO_WL);
  }

  MI32Scan->setActiveScan(MI32.option.activeScan == 1);
  MI32Scan->setMaxResults(0);
  MI32Scan->setDuplicateFilter(0);
  // MI32Scan->setInterval(30);
  // MI32Scan->setWindow(25);
  MI32Scan->start(0, false); // never stop scanning, will pause automatically while connecting
  uint32_t timer = 0;
  for(;;){
    vTaskDelay(100/ portTICK_PERIOD_MS);
    if(MI32.mode.deleteScanTask == 1){
      MI32Scan->stop();
      MI32.mode.runningScan = 0;
      MI32.ScanTask = nullptr;
      break;
    }
    if(MI32.mode.updateScan == 1){
      MI32Scan->setActiveScan(MI32.option.activeScan == 1);
      MI32Scan->start(0, true);
      MI32.mode.updateScan = 0;
    }
  }
  MI32.mode.deleteScanTask = 0;
  MI32.role &= ~MI32_ROLE_SCAN;
  vTaskDelete( NULL );
}

// connection task section

/**
 * @brief Retrieves all services of the connected BLE device and stores the result into the transfer buffer of Berry's BLE module
 *        buffer format:
 *        first byte: number of services
 *        next byte: format of the UUID in bits, next N bytes: the UUID as 16-bit-uint or uint8_t buffer of 16 bytes
 *        ... next service
 */
void MI32ConnectionGetServices(){
  const bool refresh = MI32.conCtx->response || MI32Client->getServices(false).empty();
  const auto &srvvector = MI32Client->getServices(refresh);
  MI32.conCtx->buffer[1] = srvvector.size(); // number of services
  uint32_t i = 2;
  for (auto &srv: srvvector) {
    const NimBLEUUID &_uuid = srv->getUUID();
    const uint8_t _uuidBits = _uuid.bitSize();
    const uint8_t _uuidBytes = _uuidBits / 8;
    MI32.conCtx->buffer[i] = _uuidBits;
    memcpy(MI32.conCtx->buffer + i + 1, _uuid.getValue(), _uuidBytes);
    i += 1 + _uuidBytes;
  }
  MI32.conCtx->buffer[0] = i;
}

/**
 * @brief Retrieves all characteristics of the given service and stores the result into the transfer buffer of Berry's BLE module
 *         buffer format:
 *         first byte: number of characteristics
 *         next byte: format of the UUID in bits, next N bytes: the UUID as 16-bit-uint or uint8_t buffer of 16 bytes
 *         next byte: properties in a bitfield
 *         ... next characteristic
 *
 * @param pSvc
 */
void MI32ConnectionGetCharacteristics(NimBLERemoteService* pSvc);
void MI32ConnectionGetCharacteristics(NimBLERemoteService* pSvc){
  const bool refresh = MI32.conCtx->response || pSvc->getCharacteristics(false).empty();
  const auto &charvector = pSvc->getCharacteristics(refresh);
  MI32.conCtx->buffer[1] = charvector.size(); // number of characteristics
  uint32_t i = 2;
  for (auto &chr: charvector) {
    const NimBLEUUID &_uuid = chr->getUUID();
    const uint8_t _uuidBits = _uuid.bitSize();
    const uint8_t _uuidBytes = _uuidBits / 8;
    MI32.conCtx->buffer[i] = _uuidBits;
    memcpy(MI32.conCtx->buffer + i + 1, _uuid.getValue(), _uuidBytes);
    i += 1 + _uuidBytes;
    MI32.conCtx->buffer[i] = chr->getProperties(); // flags as bitfield
    MI32.conCtx->buffer[i+1] = chr->getHandle() & 0xff;
    MI32.conCtx->buffer[i+2] = chr->getHandle() >> 8;
    i += 3;
  }
  MI32.conCtx->buffer[0] = i;
}

/**
 * @brief Lazy server bring-up. Runs INSIDE MI32ConnectionTask on the first server op.
 *        Tears down the scan task to avoid a race with ble_gatts_start(), then creates
 *        the singleton NimBLEServer and sets MI32_ROLE_SERVER.
 */
static void MI32EnsureServerInstance(NimBLEServer *&pServer){
  if(pServer != nullptr) return;
  if(MI32.ScanTask != nullptr && MI32.mode.runningScan == 1){
    MI32.mode.deleteScanTask = 1;
    uint32_t _waitMs = 0;
    while(MI32.mode.runningScan == 1 && _waitMs < 1000){
      vTaskDelay(20 / portTICK_PERIOD_MS);
      _waitMs += 20;
    }
  }
  pServer = NimBLEDevice::createServer();
  pServer->setCallbacks(new MI32ServerCallbacks(), true);
  MI32.role |= MI32_ROLE_SERVER;
}

/**
 * @brief Single client GATT op handler. Replaces both MI32BridgeRunClientOp and the
 *        legacy in-task client switch. Behaviour differs in two minor ways depending
 *        on whether MI32_ROLE_SERVER is set ("bridge") or not ("legacy"):
 *          - legacy: stops scan, sets willConnect, polls mode.connected (≤1s)
 *          - bridge: server callback owns the link; just reuse/createClient(addr) +
 *            connect(false) without the mode.connected handshake.
 *        Sets MI32_ROLE_CLIENT on successful (re)use of MI32Client; clears it on op==5.
 */
static void MI32RunClientOp(){
  if(MI32.conCtx == nullptr) return;
  const bool bridge = (MI32.role & MI32_ROLE_SERVER) != 0;
  // Reverse-role borrowed singleton (bridge with an accepted central). When set,
  // we ride the existing accepted link instead of creating an outbound client.
  // Lifetime owned by NimBLEServer; never deleted here.
  NimBLEClient * const acceptedCentralClient = bridge ? MI32.conCtx->serverPeer : nullptr;
  NimBLEAddress _address = NimBLEAddress(MI32.conCtx->MAC, MI32.conCtx->addrType);

  // op==5: tear everything down. In bridge-active mode this also drops the
  // central link via the server-owned client; the actual freeing of serverPeer
  // happens in MI32ServerCallbacks::onDisconnect (we never free the singleton).
  if(MI32.conCtx->operation == 5){
    if(acceptedCentralClient != nullptr && acceptedCentralClient->isConnected()){
      acceptedCentralClient->disconnect();
    }
    if(MI32Client != nullptr){
      if(MI32Client->isConnected()){
        MI32Client->disconnect();
      }
      NimBLEDevice::deleteClient(MI32Client);
      MI32Client = nullptr;
    }
    MI32.mode.connected = 0;
    MI32.role &= ~MI32_ROLE_CLIENT;
    return;
  }

  // Pick the working client: bridge-active uses the accepted central link
  // (already connected, server owns lifecycle); otherwise use/allocate the
  // outbound MI32Client.
  NimBLEClient * activeClient = acceptedCentralClient;
  if(acceptedCentralClient == nullptr){
    // (re)acquire outbound client
    if(MI32Client != nullptr && !MI32Client->isConnected()){
      NimBLEDevice::deleteClient(MI32Client);
      MI32Client = nullptr;
    }
    if(MI32Client == nullptr){
      if(NimBLEDevice::getCreatedClientCount() > 0){
        MI32Client = NimBLEDevice::getClientByPeerAddress(_address);
      }
      if(MI32Client == nullptr){
        MI32Client = NimBLEDevice::createClient(_address);
        MI32Client->setClientCallbacks(&MI32SensorCB, false);
      }
    }
    if(!MI32Client->isConnected()){
      if(!bridge){
        if(MI32Scan) MI32Scan->stop();
        MI32.mode.willConnect = 1;
      }
      if(!MI32Client->connect(false)){
        NimBLEDevice::deleteClient(MI32Client);
        MI32Client = nullptr;
        MI32.mode.willConnect = 0;
        MI32.mode.updateScan = 1;
        MI32.conCtx->error = MI32_CONN_NO_CONNECT;
        return;
      }
      if(!bridge){
        uint32_t timer = 0;
        while(MI32.mode.connected == 0){
          if(timer > 100){ // 100 * 10ms = 1s
            MI32Client->disconnect();
            NimBLEDevice::deleteClient(MI32Client);
            MI32Client = nullptr;
            MI32.mode.willConnect = 0;
            MI32.conCtx->error = MI32_CONN_NO_CONNECT;
            return;
          }
          timer++;
          vTaskDelay(10 / portTICK_PERIOD_MS);
        }
      }
    }
    activeClient = MI32Client;
    MI32.role |= MI32_ROLE_CLIENT; // tracks outbound MI32Client only
  }

  // discoverAttributes() drops cached services + their notify callbacks
  // (CCCD stays on, but notifies get silently dropped). Only rediscover
  // when cache is empty or caller asked via hasArg1.
  if(MI32.conCtx->hasArg1){
    activeClient->discoverAttributes();
  } else if(MI32.mode.discoverAttributes && activeClient->getServices(false).empty()){
    activeClient->discoverAttributes();
  }

  if(MI32.conCtx->operation == 6){ // get remote services
    MI32ConnectionGetServices();
    return;
  }

  NimBLERemoteService* pSvc = nullptr;
  NimBLERemoteCharacteristic* pChr = nullptr;
  std::vector<NimBLERemoteCharacteristic*> charvector;

  if(MI32.conCtx->hasArg1){
    pSvc = nullptr;
  } else {
    pSvc = activeClient->getService(MI32.conCtx->serviceUUID);
  }
  if(pSvc){
    if(MI32.conCtx->operation == 7){ // get remote characteristics
      MI32ConnectionGetCharacteristics(pSvc);
      return;
    }
    pChr = pSvc->getCharacteristic(MI32.conCtx->charUUID);
  } else if(MI32.conCtx->hasArg1){
    pChr = activeClient->getCharacteristic(MI32.conCtx->arg1); // by handle
  } else {
    MI32.conCtx->error = MI32_CONN_NO_SERVICE;
  }

  if(pChr){
    switch(MI32.conCtx->operation){
      case 1: // read
        if(pChr->canRead()){
          NimBLEAttValue _val = pChr->readValue();
          MI32.conCtx->buffer[0] = _val.size();
          memcpy(MI32.conCtx->buffer + 1, _val.data(), MI32.conCtx->buffer[0]);
          MI32.conCtx->handle = pChr->getHandle();
        } else {
          MI32.conCtx->error = MI32_CONN_CAN_NOT_READ;
        }
        break;
      case 2: // write
        if(pChr->canWrite() || pChr->canWriteNoResponse()){
          uint8_t len = MI32.conCtx->buffer[0];
          if(pChr->writeValue(MI32.conCtx->buffer + 1, len,
                              MI32.conCtx->response ? pChr->canWrite() : !pChr->canWriteNoResponse())){
            MI32.conCtx->handle = pChr->getHandle();
          } else {
            MI32.conCtx->error = MI32_CONN_DID_NOT_WRITE;
          }
        } else {
          MI32.conCtx->error = MI32_CONN_CAN_NOT_WRITE;
        }
        break;
      case 3: // subscribe
      case 4: { // unsubscribe
        const bool subscribe = MI32.conCtx->operation == BLE_OP_SUBSCRIBE;
        if(subscribe && MI32.conCtx->oneOp) MI32ReadingDone.store(false, std::memory_order_relaxed);
        if(subscribe && !BLERingBufferQueue){
          MI32.conCtx->error = MI32_CONN_CAN_NOT_NOTIFY;
          break;
        }
        if(MI32.conCtx->hasArg1){
          if(!MI32SetSubscription(pChr, subscribe, MI32.conCtx->response)){
            MI32.conCtx->error = MI32_CONN_CAN_NOT_NOTIFY;
          } else {
            MI32.conCtx->handle = pChr->getHandle();
            MI32.conCtx->buffer[0] = 2;
            MI32.conCtx->buffer[1] = pChr->getHandle() >> 8;
            MI32.conCtx->buffer[2] = pChr->getHandle() & 0xff;
          }
        } else {
          // refresh=false: getCharacteristics(true) would wipe m_vChars and
          // kill prior subscribe callbacks (CCCD stays on, notifies drop).
          // Cache is already populated by getCharacteristic(...) above.
          charvector = pSvc->getCharacteristics(false);
          uint32_t position = 1;
          for(auto &it: charvector){
            if(it->getUUID() == MI32.conCtx->charUUID){
              if(!MI32SetSubscription(it, subscribe, MI32.conCtx->response)){
                MI32.conCtx->error = MI32_CONN_CAN_NOT_NOTIFY;
              } else {
                MI32.conCtx->buffer[position++] = it->getHandle() >> 8;
                MI32.conCtx->buffer[position++] = it->getHandle() & 0xff;
                MI32.conCtx->handle = it->getHandle();
              }
            }
          }
          MI32.conCtx->buffer[0] = position - 1;
          if(position == 1) MI32.conCtx->error = MI32_CONN_CAN_NOT_NOTIFY;
        }
        break;
      }
      default:
        break;
    }
  } else if(MI32.conCtx->operation < 5){
    MI32.conCtx->error = MI32_CONN_NO_CHARACTERISTIC;
  }

  // Legacy oneOp: only subscribe waits for a notification. Reads and writes
  // complete synchronously and can disconnect immediately.
  if(MI32.conCtx->oneOp && !bridge){
    if(MI32.conCtx->error == MI32_CONN_NO_ERROR && MI32.conCtx->operation == 3){
      uint32_t timer = 0;
      while(timer < 150){
        if(MI32ReadingDone.load(std::memory_order_acquire)) break;
        if(timer > 148){
          MI32.conCtx->error = MI32_CONN_NOTIFY_TIMEOUT;
        }
        timer++;
        vTaskDelay(100 / portTICK_PERIOD_MS);
      }
    }
    if(MI32Client != nullptr && MI32Client->isConnected()){
      MI32Client->disconnect();
    }
    MI32.role &= ~MI32_ROLE_CLIENT; // defensive; onDisconnect also clears it
  }
}

/**
 * @brief Unified BLE worker task. Launched once from MI32setBerryConnCB and survives
 *        until conn_cb is cleared (function==nullptr -> deleteConnectionTask=1).
 *        Handles both client (BLE_OP 1..7) and server (BLE_OP_SET_*) ops in the same
 *        loop. MI32.role is set lazily by op dispatch:
 *          - server bits flip in MI32EnsureServerInstance on first SET_ADV/CHARACTERISTIC
 *          - client bits flip in MI32RunClientOp on successful connect, cleared on op==5
 */
void MI32ConnectionTask(void *pvParameters){
  NimBLEServer *pServer = nullptr;
  std::vector<NimBLEService*> servicesToStart;
  bool shallStartServices = true;

  MI32.mode.readyForNextJob = 1;
  MI32.mode.deleteConnectionTask = 0;
  if(MI32.conCtx) MI32.conCtx->error = MI32_CONN_NO_ERROR;

  for(;;){
    while(MI32.mode.triggerNextJob == 0){
      if(MI32.mode.deleteConnectionTask == 1){
        goto cleanup;
      }
      vTaskDelay(50 / portTICK_PERIOD_MS);
    }
    MI32.mode.triggerNextJob  = 0;
    MI32.mode.readyForNextJob = 0;

    if(MI32.conCtx == nullptr){
      MI32.mode.readyForNextJob = 1;
      continue;
    }
    MI32.conCtx->error = MI32_CONN_NO_ERROR;

    switch(MI32.conCtx->operation){
      case BLE_OP_SET_ADV:
      case BLE_OP_SET_SCAN_RESP:
        MI32EnsureServerInstance(pServer);
        MI32ServerSetAdv(pServer, servicesToStart, shallStartServices);
        break;
      case BLE_OP_SET_CHARACTERISTIC:
        MI32EnsureServerInstance(pServer);
        MI32ServerSetCharacteristic(pServer, servicesToStart, shallStartServices);
        break;
      case 1: case 2: case 3: case 4: case 5: case 6: case 7: // client op
        MI32RunClientOp();
        MI32.mode.triggerBerryConnCB = 1;
        break;
      default:
        AddLog(LOG_LEVEL_DEBUG,PSTR("BLE: unhandled op %u"), MI32.conCtx->operation);
        break;
    }

    MI32.mode.readyForNextJob = 1;
  }

cleanup:
  if(pServer != nullptr){
    pServer->stopAdvertising();
  }
  if(MI32Client != nullptr){
    if(MI32Client->isConnected()){
      MI32Client->disconnect();
    }
    NimBLEDevice::deleteClient(MI32Client);
    MI32Client = nullptr;
  }
  // conCtx and the ring buffer are shared with the main loop and NimBLE
  // callbacks. Keep them for the BLE runtime and reuse them on registration;
  // the worker task and its stack are still released below.
  MI32.role &= ~(MI32_ROLE_SERVER | MI32_ROLE_CLIENT | MI32_ROLE_ADVERTISER);
  MI32.mode.connected            = 0;
  MI32.mode.willConnect          = 0;
  MI32.mode.deleteConnectionTask = 0;
  MI32.mode.triggerBerryConnCB   = 0;
  MI32.mode.readyForNextJob      = 0;
  MI32.ConnTask = nullptr;
  MI32StartTask(MI32_TASK_SCAN);
  vTaskDelete(NULL);
}

// server task section

/**
 * @brief Sets the advertisement message from the data of the context, could be regular advertisement or scan response
 *
 * @param pServer - our server instance
 * @param servicesToStart - for the first run, this vector holds all our services, would not be used for later modifications of the advertisement message
 * @param shallStartServices - true only for the first call, which will finish the construction of the server by starting all services
 */
void MI32ServerSetAdv(NimBLEServer *pServer, std::vector<NimBLEService*>& servicesToStart, bool &shallStartServices){
#ifdef CONFIG_BT_NIMBLE_EXT_ADV
  NimBLEExtAdvertising *pAdvertising = NimBLEDevice::getAdvertising();
#else
  NimBLEAdvertising *pAdvertising = NimBLEDevice::getAdvertising();
#endif
  /**  optional argument arg1
    BLE_GAP_CONN_MODE_NON (0) - not connectable advertising
    BLE_GAP_CONN_MODE_DIR (1) - directed connectable advertising
    BLE_GAP_CONN_MODE_UND (2) - undirected connectable advertising
   */
  if(MI32.conCtx->hasArg1){
#ifdef CONFIG_BT_NIMBLE_EXT_ADV
    //TODO
#else
    pAdvertising->setConnectableMode(MI32.conCtx->arg1);
#endif
  }
  struct{
    BLERingBufferItem_t header;
    uint8_t buffer[255];
  } item;
  item.header.length = 0;
  if(shallStartServices && MI32.conCtx->operation == BLE_OP_SET_ADV){
    for (auto & pService : servicesToStart) {
        pService->start();
    }
    shallStartServices = false; // only do this at the first run
    if(servicesToStart.size() != 0){
      pServer->start();         // only start server when svc and chr do exist
      uint32_t idx = 0;
      for (auto & pService : servicesToStart) {
        std::vector<NimBLECharacteristic *> characteristics = pService->getCharacteristics();
        for (auto & pCharacteristic : characteristics) {
          if (idx + 1 >= sizeof(item.buffer)) break; // limit to 127 characteristics
          uint16_t handle = pCharacteristic->getHandle(); // now we have handles, so pass them to Berry
          //AddLog(LOG_LEVEL_DEBUG,PSTR("BLE: characteristic started %s"),pCharacteristic->toString().c_str());
          item.buffer[idx] = (uint8_t)(handle >> 8);
          item.buffer[idx+1] = (uint8_t)handle&0xff;
          idx += 2;
        }
      }
      item.header.length = idx;
    }
    servicesToStart.clear(); // release vector
  }
#ifdef CONFIG_BT_NIMBLE_EXT_ADV
  NimBLEExtAdvertisement adv;
  adv.setLegacyAdvertising(true); // use legacy for the start
  adv.setData((const uint8_t*)&MI32.conCtx->buffer[1], MI32.conCtx->buffer[0]);
  pAdvertising->setInstanceData(0,adv); // instance id 0
  if(MI32.conCtx->operation == BLE_OP_SET_ADV){
    if(pAdvertising->isAdvertising() == false && !shallStartServices){ // first advertisement
      pAdvertising->start(0);
    }
  } else
  {
    pAdvertising->setScanResponseData(0, adv); // instance id 0
  }
#else
  NimBLEAdvertisementData adv;
  adv.addData((const uint8_t*)&MI32.conCtx->buffer[1], MI32.conCtx->buffer[0]);
  if(MI32.conCtx->operation == BLE_OP_SET_ADV){
    pAdvertising->setAdvertisementData(adv); // replace whole advertisement with our custom data from the Berry side
    if(pAdvertising->isAdvertising() == false && !shallStartServices){ // first advertisement
      pAdvertising->start();
    }
  } else
  {
    pAdvertising->setScanResponseData(adv);
    pAdvertising->enableScanResponse(true);
  }
#endif //CONFIG_BT_NIMBLE_EXT_ADV
  if(MI32.conCtx->operation == BLE_OP_SET_ADV && pAdvertising->isAdvertising()) MI32.role |= MI32_ROLE_ADVERTISER;

  item.header.type = MI32.conCtx->operation;
  item.header.returnCharUUID = 0;
  item.header.handle = 0;
  MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t) + item.header.length, pdMS_TO_TICKS(20));
}

/**
 * @brief Create a characteristic or modify its value with data of the context
 *
 * @param pServer - our server instance
 * @param servicesToStart - before the finish of the server construction, a characteristic and maybe the holding service will be created and added to this vector
 * @param shallStartServices - true, if the server construction is not finished by first setting of advertisement data
 */
void MI32ServerSetCharacteristic(NimBLEServer *pServer, std::vector<NimBLEService*>& servicesToStart, bool &shallStartServices){
  MI32.conCtx->error = MI32_CONN_NO_ERROR;
  NimBLEService *pService = pServer->getServiceByUUID(MI32.conCtx->serviceUUID); // retrieve ...
  if(pService == nullptr){
    pService = pServer->createService(MI32.conCtx->serviceUUID);  //... or create service.
    if(pService == nullptr){
      MI32.conCtx->error = MI32_CONN_NO_SERVICE;
      return;
    }

    if(shallStartServices){
      servicesToStart.push_back(pService);
    }
  }
  NimBLECharacteristic *pCharacteristic = pService->getCharacteristic(MI32.conCtx->charUUID); // again retrieve ...
  if(pCharacteristic == nullptr){
    uint32_t _writeRSP = MI32.conCtx->response ?  NIMBLE_PROPERTY::WRITE :  NIMBLE_PROPERTY::WRITE_NR;
    uint32_t _property = NIMBLE_PROPERTY::READ |
                         _writeRSP |
                         NIMBLE_PROPERTY::NOTIFY |
                         NIMBLE_PROPERTY::INDICATE; // default to "all"
    if(MI32.conCtx->hasArg1){
      _property = MI32.conCtx->arg1;    // override with optional argument
    }
    // AddLog(LOG_LEVEL_DEBUG,PSTR("BLE: createCharacteristic %s _property=0x%02X shallStartServices=%u"), MI32.conCtx->charUUID.toString().c_str(), _property, shallStartServices);
    pCharacteristic = pService->createCharacteristic(MI32.conCtx->charUUID,
                                                     _property);  //... or create characteristic.
    if(pCharacteristic == nullptr){
      MI32.conCtx->error = MI32_CONN_NO_CHARACTERISTIC;
      return;
    }
    pCharacteristic->setCallbacks(&MI32ChrCallback);
  }
  pCharacteristic->setValue(MI32.conCtx->buffer + 1, MI32.conCtx->buffer[0]); // set value
  MI32.conCtx->response ? pCharacteristic->indicate() : pCharacteristic->notify(); // use response to select indicate vs notification
  struct{
    BLERingBufferItem_t header;
  } item;
  item.header.length = 0;
  item.header.type = BLE_OP_SET_CHARACTERISTIC;
  item.header.returnCharUUID = *reinterpret_cast<const uint16_t*>(pCharacteristic->getUUID().getValue() + 12);
  item.header.handle = pCharacteristic->getHandle();
  MI32QueueSend((const void*)&item, sizeof(BLERingBufferItem_t), pdMS_TO_TICKS(1));
}

/*********************************************************************************************\
 * parse the response from advertisements
\*********************************************************************************************/

void MI32parseMiBeacon(char * _buf, uint32_t _slot, uint16_t _bufSize){

  float _tempFloat;
  mi_beacon_t* _beacon = (mi_beacon_t*)_buf;
  mi_payload_t _payload;

  MIBLEsensors[_slot].lastCnt = _beacon->counter;

#ifdef USE_MI_EXT_GUI
  bitSet(MI32.widgetSlot,_slot);
#endif //USE_MI_EXT_GUI
if(_beacon->frame.includesObj == 0){
  if(_bufSize > 11 && _beacon->capability == 0x28) MIBLEsensors[_slot].status.isUnbounded = 1;
  return; //nothing to parse
}

int decryptRet = 0;
if(_beacon->frame.isEncrypted){
    MIBLEsensors[_slot].feature.needsKey = 1;
    decryptRet = MI32_decryptPacket(_buf,_bufSize, (uint8_t*)&_payload,_slot);
    // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: decryptRet: %d"),decryptRet);
  }
else{
  // Short frames such as NLIGHT may omit the embedded MAC.
  const uint8_t _payloadOffset = 5 + (_beacon->frame.includesMAC ? 6 : 0)
                                  + (_beacon->frame.includesCapability ? 1 : 0);
  if(_bufSize < _payloadOffset + 3) return;
  const uint16_t _payloadLength = (uint8_t)_buf[_payloadOffset + 2] + 3;
  if(_payloadLength > sizeof(_payload) || _payloadLength > _bufSize - _payloadOffset) return;
  // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: offset %u, size: %u"),_payloadOffset,_payloadSize);
  memcpy((uint8_t*)&_payload,(uint8_t*)_buf + _payloadOffset, _payloadLength);
  // AddLogBuffer(LOG_LEVEL_DEBUG,(uint8_t*)&_payload,_payloadLength);
  }
if(decryptRet!=0){
  AddLog(LOG_LEVEL_DEBUG,PSTR("M32: Decryption failed with error: %d for %u"),decryptRet, _slot);
  if (decryptRet == -1) MIBLEsensors[_slot].status.hasWrongKey = 1;
  return;
}

  // AddLog(LOG_LEVEL_DEBUG,PSTR("%s at slot %u with payload type: %02x"), MI32getDeviceName(_slot),_slot,_payload.type);
  switch(_payload.type){
    case 0x0002:
      break;
    case 0x1001:
      MIBLEsensors[_slot].feature.Btn = 1;
      if(_payload.Btn.type == 4){     //dimmer knob rotation
        MIBLEsensors[_slot].eventType.knob = 1;
        if(_payload.Btn.num == 0){
          MIBLEsensors[_slot].pressed = 0;
          MIBLEsensors[_slot].dimmer = _payload.Btn.value;
        }
        else {
          MIBLEsensors[_slot].pressed = 1;
          MIBLEsensors[_slot].dimmer = _payload.Btn.num;
        }
      MI32.mode.shallTriggerTele = 1;
      break; //To-Do: Map to HomeKit somehow or wait for real support of this device class  in HomeKit
      }
      if(_payload.Btn.num == 1 && MIBLEsensors[_slot].feature.knob){ //dimmer knob long press
        MIBLEsensors[_slot].longpress = _payload.Btn.value;
        MI32.mode.shallTriggerTele = 1;
        MIBLEsensors[_slot].eventType.longpress = 1;
        break;
      }
      // single, double, long
      MIBLEsensors[_slot].Btn = _payload.Btn.num;
      if(MIBLEsensors[_slot].feature.knob){
        MIBLEsensors[_slot].BtnType = _payload.Btn.value - 1;
      }
      else{
        MIBLEsensors[_slot].BtnType = _payload.Btn.type;
      }
      MIBLEsensors[_slot].eventType.Btn = 1;
      MI32.mode.shallTriggerTele = 1;
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 1: U16:  %u Button"), MIBLEsensors[_slot].Btn );
    break;
    case 0x1004:
       MIBLEsensors[_slot].feature.temp = 1;
      _tempFloat=(float)(_payload.temp)/10.0f;
      if(_tempFloat<60){
        MIBLEsensors[_slot].temp=_tempFloat;
        MIBLEsensors[_slot].eventType.temp = 1;
        DEBUG_SENSOR_LOG(PSTR("Mode 4: temp updated"));
      }
#ifdef USE_MI_EXT_GUI
      MI32addHistory(MIBLEsensors[_slot].temp_history, _tempFloat, 0);
#endif //USE_MI_EXT_GUI
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 4: U16:  %u Temp"), _payload.temp );
    break;
    case 0x1006:
      MIBLEsensors[_slot].feature.hum = 1;
      _tempFloat=(float)(_payload.hum)/10.0f;
      if(_tempFloat<101){
        MIBLEsensors[_slot].hum=_tempFloat;
        MIBLEsensors[_slot].eventType.hum = 1;
        DEBUG_SENSOR_LOG(PSTR("Mode 6: hum updated"));
      }
#ifdef USE_MI_EXT_GUI
      MI32addHistory(MIBLEsensors[_slot].hum_history, _tempFloat, 1);
#endif //USE_MI_EXT_GUI
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 6: U16:  %u Hum"), _payload.hum);
    break;
    case 0x1007:
      MIBLEsensors[_slot].feature.lux = 1;
      MIBLEsensors[_slot].lux=_payload.lux & 0x00ffffff;
      if(MIBLEsensors[_slot].type==MJYD2S){
        MIBLEsensors[_slot].eventType.noMotion  = 1;
      }
      MIBLEsensors[_slot].eventType.lux  = 1;
#ifdef USE_MI_EXT_GUI
      MI32addHistory(MIBLEsensors[_slot].lux_history, MIBLEsensors[_slot].lux, 2);
#endif //USE_MI_EXT_GUI
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 7: U24: %u Lux"), _payload.lux & 0x00ffffff);
    break;
    case 0x1008:
      MIBLEsensors[_slot].feature.moist = 1;
      MIBLEsensors[_slot].moisture=_payload.moist;
      MIBLEsensors[_slot].eventType.moist  = 1;
      DEBUG_SENSOR_LOG(PSTR("Mode 8: moisture updated"));
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 8: U8: %u Moisture"), _payload.moist);
    break;
    case 0x1009:
      MIBLEsensors[_slot].feature.fert = 1;
      MIBLEsensors[_slot].fertility=_payload.fert;
      MIBLEsensors[_slot].eventType.fert  = 1;
      DEBUG_SENSOR_LOG(PSTR("Mode 9: fertility updated"));
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 9: U16: %u Fertility"), _payload.fert);
    break;
    case 0x100a: case 0x4803:
      MIBLEsensors[_slot].feature.bat = 1;
      if(MI32.option.ignoreBogusBattery){
        if(MIBLEsensors[_slot].type==LYWSD03MMC || MIBLEsensors[_slot].type==MHOC401){
          break;
        }
      }
      if(_payload.bat<101){
        MIBLEsensors[_slot].bat = _payload.bat;
        MIBLEsensors[_slot].eventType.bat  = 1;
        DEBUG_SENSOR_LOG(PSTR("Mode a: bat updated"));
      }
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode a: U8: %u %%"), _payload.bat);
    break;
    case 0x100d:
      _tempFloat=(float)(_payload.HT.temp)/10.0f;
      if(_tempFloat<60){
          MIBLEsensors[_slot].temp = _tempFloat;
          DEBUG_SENSOR_LOG(PSTR("Mode d: temp updated"));
      }
      _tempFloat=(float)(_payload.HT.hum)/10.0f;
      if(_tempFloat<100){
          MIBLEsensors[_slot].hum = _tempFloat;
          DEBUG_SENSOR_LOG(PSTR("Mode d: hum updated"));
      }
      MIBLEsensors[_slot].eventType.tempHum  = 1;
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode d: U16:  %x Temp U16: %x Hum"), _payload.HT.temp,  _payload.HT.hum);
    break;

    case 0x000f:
    // if (_payload.ten!=0) break;
      MIBLEsensors[_slot].feature.motion = 1;
      MIBLEsensors[_slot].feature.NMT = 1; //only driver based
      MIBLEsensors[_slot].eventType.motion = 1;
      MIBLEsensors[_slot].events++;
      MIBLEsensors[_slot].lux = _payload.lux & 0x00ffffff;
      MIBLEsensors[_slot].eventType.lux = 1;
      MIBLEsensors[_slot].NMT = 0;
      MI32.mode.shallTriggerTele = 1;
#ifdef USE_MI_EXT_GUI
      MI32addHistory(MIBLEsensors[_slot].lux_history, MIBLEsensors[_slot].lux, 2);
#endif //USE_MI_EXT_GUI
      // AddLog(LOG_LEVEL_DEBUG,PSTR("motion: primary"),MIBLEsensors[_slot].lux );
    break;
    case 0x1014:
      MIBLEsensors[_slot].feature.leak = 1;
      MIBLEsensors[_slot].leak = _payload.leak;
      MIBLEsensors[_slot].eventType.leak = 1;
      if(_payload.leak>0) MI32.mode.shallTriggerTele = 1;
      break;
    case 0x1017:
      MIBLEsensors[_slot].feature.NMT = 1;
      MIBLEsensors[_slot].NMT = _payload.NMT;
      MIBLEsensors[_slot].eventType.NMT = 1;
      MI32.mode.shallTriggerTele = 1;
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 17: NMT: %u seconds"), _payload.NMT);
    break;
    case 0x1019:
      MIBLEsensors[_slot].feature.door = 1;
      MIBLEsensors[_slot].door = _payload.door;
      MIBLEsensors[_slot].eventType.door = 1;
      MIBLEsensors[_slot].events++;
      MI32.mode.shallTriggerTele = 1;
      // AddLog(LOG_LEVEL_DEBUG,PSTR("Mode 19: %u"), _payload.door);
    break;
    case 0x4e0c:
      MIBLEsensors[_slot].feature.Btn = 1;
      MIBLEsensors[_slot].Btn = _payload.size; // a guess, makes sense for the XMWXKG01LM
      MIBLEsensors[_slot].BtnType = 0;
      MIBLEsensors[_slot].eventType.Btn = 1;
      MI32.mode.shallTriggerTele = 1;
      break;
    case 0x4e0d:
      MIBLEsensors[_slot].feature.Btn = 1;
      MIBLEsensors[_slot].Btn = _payload.size;
      MIBLEsensors[_slot].BtnType = 1;
      MIBLEsensors[_slot].eventType.Btn = 1;
      MI32.mode.shallTriggerTele = 1;
      break;
    case 0x4e0e:
      MIBLEsensors[_slot].feature.Btn = 1;
      MIBLEsensors[_slot].Btn = _payload.size;
      MIBLEsensors[_slot].BtnType = 2;
      MIBLEsensors[_slot].eventType.Btn = 1;
      MI32.mode.shallTriggerTele = 1;
      break;
    default:
      if (MIBLEsensors[_slot].type==NLIGHT){
        MIBLEsensors[_slot].eventType.motion = 1; //motion
        MIBLEsensors[_slot].events++;
        MIBLEsensors[_slot].NMT = 0;
        MI32.mode.shallTriggerTele = 1;
      }
      else{
        //unknown payload
        AddLogBuffer(LOG_LEVEL_DEBUG,(uint8_t*)_buf,_bufSize);
        AddLogBuffer(LOG_LEVEL_DEBUG,(uint8_t*)&_payload,_payload.size + 3);
      }
    break;
  }
  if(MIBLEsensors[_slot].eventType.raw == 0) return;
  MIBLEsensors[_slot].shallSendMQTT = 1;
  if(MI32.option.directBridgeMode == 1) MI32.mode.shallTriggerTele = 1;
}

void MI32parseBTHomePacket(char * _buf, uint32_t length, uint8_t addr[6], int RSSI, std::string_view optionalName){
  const uint32_t _slot = MIBLEgetSensorSlot(addr, 0xb770, 0); // fake ID, constant fake counter
  if(_slot==0xff) return;

  auto &_sensor =  MIBLEsensors[_slot];
  if (!optionalName.empty()){
    if(_sensor.name == nullptr){
      _sensor.name = (char*)calloc(optionalName.length() + 1, 1);
      memcpy(_sensor.name, optionalName.data(), optionalName.length());
    }
  }
  _sensor.RSSI = RSSI;

  BTHome_info_t info;
  info.byte_value = _buf[0];
  _sensor.feature.needsKey = info.encrypted;

  uint32_t idx = 1;
  while(idx < length - 1){
    switch(_buf[idx]){
      case 0x00:
        if(_buf[idx+1] == _sensor.lastCnt){
          return; // known packet
        }
        _sensor.lastCnt = _buf[idx+1];
        idx += 2;
        break;
      case 0x01:
        _sensor.bat = _buf[idx+1];
        _sensor.eventType.bat = 1;
        _sensor.feature.bat = 1;
        idx += 2;
      break;
      case 0x02:
        _sensor.temp = (int16_t)(_buf[idx+1]|_buf[idx+2] << 8)/100.0f;
        _sensor.eventType.temp = 1;
        _sensor.feature.temp = 1;
        MI32addHistory(_sensor.temp_history, _sensor.temp, 0);
        idx += 3;
        break;
      case 0x03:
       _sensor.hum = (uint16_t)(_buf[idx+1]|_buf[idx+2] << 8)/100.0f;
       _sensor.eventType.hum = 1;
       _sensor.feature.hum = 1;
       MI32addHistory(_sensor.hum_history, _sensor.hum, 1);
       idx += 3;
       break;
      case 0x0b:
        // power in W
        idx += 4;
        break;
      case 0x0c:
        //voltage
        idx += 3;
        break;
      case 0x10:
        // power on/off
        idx += 2;
        break;
      case 0x11:
        // opening closed=0/open=1
        idx += 2;
        break;
      default:
        AddLog(LOG_LEVEL_INFO,PSTR("M32: unknown BTHome data type: %x, discard rest of data buffer!"),_buf[idx]);
        AddLogBuffer(LOG_LEVEL_DEBUG,(uint8_t*)_buf,length);
        idx = length; // "break"
        break;
    }
  }
#ifdef USE_MI_EXT_GUI
  bitSet(MI32.widgetSlot,_slot);
#endif //USE_MI_EXT_GUI
 _sensor.shallSendMQTT = 1;
  if(MI32.option.directBridgeMode == 1) MI32.mode.shallTriggerTele = 1;
}

void MI32ParseATCPacket(char * _buf, uint32_t length, uint8_t addr[6], int RSSI){
  ATCPacket_t *_packet = (ATCPacket_t*)_buf;
  bool isATC = (length == 0x0d);
  uint32_t _slot;
  if (isATC)  _slot = MIBLEgetSensorSlot(_packet->MAC, 0x0a1c, _packet->A.frameCnt); // This must be a hard-coded fake ID
  else {
    MI32_ReverseMAC(_packet->MAC);
    _slot = MIBLEgetSensorSlot(_packet->MAC, 0x944a, _packet->P.frameCnt); // ... and again
  }
  if(_slot==0xff) return;
  // AddLog(LOG_LEVEL_DEBUG,PSTR("%s at slot %u"), MI32getDeviceName(_slot),_slot);

  MIBLEsensors[_slot].RSSI=RSSI;
  // MIBLEsensors[_slot].lastTime = Rtc.local_time;
  if(isATC){
    MIBLEsensors[_slot].temp = (float)(int16_t(__builtin_bswap16(_packet->A.temp)))/10.0f;
    MIBLEsensors[_slot].hum = (float)_packet->A.hum;
    MIBLEsensors[_slot].bat = _packet->A.batPer;
  }
  else{
    MIBLEsensors[_slot].temp = (float)(_packet->P.temp)/100.0f;
    MIBLEsensors[_slot].hum = (float)_packet->P.hum/100.0f;
    MIBLEsensors[_slot].bat = _packet->P.batPer;
  }

  MIBLEsensors[_slot].eventType.tempHum  = 1;
  MIBLEsensors[_slot].eventType.bat  = 1;
#ifdef USE_MI_EXT_GUI
  bitSet(MI32.widgetSlot,_slot);
  MI32addHistory(MIBLEsensors[_slot].temp_history, MIBLEsensors[_slot].temp, 0);
  MI32addHistory(MIBLEsensors[_slot].hum_history, MIBLEsensors[_slot].hum, 1);
#endif //USE_MI_EXT_GUI
  MIBLEsensors[_slot].shallSendMQTT = 1;
  if(MI32.option.directBridgeMode == 1) MI32.mode.shallTriggerTele = 1;
}

/**
 * @brief Parse the 13-byte body composition record broadcast by the Xiaomi Mi Body Composition Scale
 *        (MIBCS, XMTZC02HM) and Mi Body Composition Scale 2 (MIBFS, XMTZC05HM) as service data of UUID 0x181B.
 *        Weight is published once per weighing session as soon as the "stable" flag is set, impedance once
 *        its own "stable" flag is set. A session ends with the "finished" flag (user stepped off) or after
 *        MI32_SCALE_SESSION_TIMEOUT seconds of silence.
 */
void MI32ParseMiScalePacket(char * _buf, uint32_t length, uint8_t addr[6], int RSSI){
  if (length < sizeof(MiScalePacket_t)) return;
  MiScalePacket_t *_packet = (MiScalePacket_t*)_buf;
  uint32_t _slot = MIBLEgetSensorSlot(addr, 0x181b, 0); // fake ID, no frame counter on this device
  if(_slot==0xff) return;
  mi_sensor_t &_sensor = MIBLEsensors[_slot];

  const bool _stable    = (_packet->flagsB & 0x20) != 0;
  const bool _impStable = (_packet->flagsB & 0x02) != 0;
  const bool _finished  = (_packet->flagsB & 0x80) != 0;
  const bool _overload  = (_packet->weight == 0xfff0);
  const uint32_t _now = UpTime();

  // session handling: new session on silence, or on the first non-finished packet after a finished one
  if ((_now - _sensor.scaleLastSeen) > MI32_SCALE_SESSION_TIMEOUT) {
    _sensor.scaleState = 0;
  }
  else if ((_sensor.scaleState & MI32_SCALE_FINISHED) && !_finished) {
    _sensor.scaleState = 0;
  }
  _sensor.scaleLastSeen = _now;
  _sensor.RSSI = RSSI;
  if (_overload) return;

  // live values, always updated so the web UI can show the weight while the user is standing on the scale
  if (_packet->flagsB & 0x40) {        // jin
    _sensor.weightUnit = 2;
    _sensor.weight = (float)_packet->weight / 100.0f;
  } else if (_packet->flagsA & 0x01) { // lb
    _sensor.weightUnit = 1;
    _sensor.weight = (float)_packet->weight / 100.0f;
  } else {                             // kg
    _sensor.weightUnit = 0;
    _sensor.weight = (float)_packet->weight / 200.0f;
  }
  const bool _impValid = _impStable && (_packet->impedance != 0xfffe) && (_packet->impedance != 0xfffd) && (_packet->impedance != 0);

  bool _send = false;
  if (_stable && !(_sensor.scaleState & MI32_SCALE_WEIGHT_SENT)) {
    _sensor.scaleState |= MI32_SCALE_WEIGHT_SENT;
    _sensor.eventType.weight = 1;
    _send = true;
#ifdef USE_MI_EXT_GUI
    // history is kept in kg; convert lb and jin
    float _kg = _sensor.weight;
    if (_sensor.weightUnit == 1) _kg *= 0.45359237f;
    if (_sensor.weightUnit == 2) _kg *= 0.5f;
    MI32addHistory(_sensor.weight_history, (int)(_kg + 0.5f), 4);
#endif //USE_MI_EXT_GUI
  }
  if (_impValid && !(_sensor.scaleState & MI32_SCALE_IMPEDANCE_SENT)) {
    _sensor.impedance = _packet->impedance;
    _sensor.scaleState |= MI32_SCALE_IMPEDANCE_SENT;
    _sensor.eventType.impedance = 1;
    _sensor.eventType.weight = 1; // repeat the weight so the impedance message is self-contained
    _send = true;
  }
  if (_finished) {
    if (!(_sensor.scaleState & (MI32_SCALE_IMPEDANCE_SENT | MI32_SCALE_FAILED_SENT))) {
      _sensor.scaleState |= MI32_SCALE_FAILED_SENT;
      _sensor.eventType.impedanceFailed = 1;
      _sensor.eventType.weight = 1;
      _send = true;
    }
    _sensor.scaleState |= MI32_SCALE_FINISHED;
  }
  if (!_send) {
#ifdef USE_MI_EXT_GUI
    bitSet(MI32.widgetSlot,_slot);
#endif //USE_MI_EXT_GUI
    return;
  }
  // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: scale slot %u weight %1_f imp %u state %02x"), _slot, &_sensor.weight, _sensor.impedance, _sensor.scaleState);
#ifdef USE_MI_EXT_GUI
  bitSet(MI32.widgetSlot,_slot);
#endif //USE_MI_EXT_GUI
  _sensor.shallSendMQTT = 1;
  if(MI32.option.directBridgeMode == 1) MI32.mode.shallTriggerTele = 1;
}

void MI32parseCGD1Packet(char * _buf, uint32_t length, uint8_t addr[6], int RSSI){ // no MiBeacon
  uint32_t _slot = MIBLEgetSensorSlot(addr, 0x0576, 0); // This must be hard-coded, no object-id in Cleargrass-packet, we have no packet counter too
  if(_slot==0xff) return;
  // AddLog(LOG_LEVEL_DEBUG,PSTR("%s at slot %u"), MI32getDeviceName(_slot),_slot);
  MIBLEsensors[_slot].RSSI=RSSI;
  // MIBLEsensors[_slot].lastTime = Rtc.local_time;
  cg_packet_t _packet;
  memcpy((char*)&_packet,_buf,sizeof(_packet));
  switch (_packet.mode){
    case 0x0401:
      float _tempFloat;
      _tempFloat=(float)(_packet.temp)/10.0f;
      if(_tempFloat<60){
          MIBLEsensors[_slot].temp = _tempFloat;
          MIBLEsensors[_slot].eventType.temp  = 1;
          DEBUG_SENSOR_LOG(PSTR("CGD1: temp updated"));
#ifdef USE_MI_EXT_GUI
          MI32addHistory(MIBLEsensors[_slot].temp_history, MIBLEsensors[_slot].temp, 0);
#endif //USE_MI_EXT_GUI
      }
      _tempFloat=(float)(_packet.hum)/10.0f;
      if(_tempFloat<100){
          MIBLEsensors[_slot].hum = _tempFloat;
          MIBLEsensors[_slot].eventType.hum  = 1;
          DEBUG_SENSOR_LOG(PSTR("CGD1: hum updated"));
#ifdef USE_MI_EXT_GUI
          MI32addHistory(MIBLEsensors[_slot].hum_history, MIBLEsensors[_slot].hum, 1);
#endif //USE_MI_EXT_GUI
      }
      DEBUG_SENSOR_LOG(PSTR("CGD1: U16:  %x Temp U16: %x Hum"), _packet.temp,  _packet.hum);
      break;
    case 0x0102:
      if(_packet.bat<101){
      MIBLEsensors[_slot].bat = _packet.bat;
      MIBLEsensors[_slot].eventType.bat  = 1;
      DEBUG_SENSOR_LOG(PSTR("Mode a: bat updated"));
      }
      break;
    default:
      DEBUG_SENSOR_LOG(PSTR("M32: Unexpected CGD1-packet"));
  }
  if(MIBLEsensors[_slot].eventType.raw == 0) return;
  MIBLEsensors[_slot].shallSendMQTT = 1;
  if(MI32.option.directBridgeMode == 1) MI32.mode.shallTriggerTele = 1;
#ifdef USE_MI_EXT_GUI
  bitSet(MI32.widgetSlot,_slot);
#endif //USE_MI_EXT_GUI
}

void MI32ParseResponse(char *buf, uint16_t bufsize, uint8_t addr[6], int RSSI) {
    if(bufsize<9) {  //9 is from the NLIGHT
      return;
    }
    uint16_t _type= buf[3]*256 + buf[2];
    // AddLog(LOG_LEVEL_INFO, PSTR("%02x %02x %02x %02x"),(uint8_t)buf[0], (uint8_t)buf[1],(uint8_t)buf[2],(uint8_t)buf[3]);
    uint16_t _slot = MIBLEgetSensorSlot(addr, _type, buf[4]);
    if(_slot!=0xff) {
      MIBLEsensors[_slot].RSSI=RSSI;
      MI32parseMiBeacon(buf,_slot,bufsize);
    }
}

uint16_t MI32checkRPA(uint8_t *addr) {
  br_aes_small_cbcenc_keys cbc_ctx;
  size_t data_len = 16;
  int idx = -1;
  for (auto _sensor : MIBLEsensors) {
      idx += 1;
      if (_sensor.PID != 0) continue;
      if (_sensor.key == nullptr) continue;
      uint8_t  iv[16] = {0};
      uint8_t data[16] = {0,0,0,0,0,0,0,0,0,0,0,0,0,addr[0],addr[1],addr[2]};
      br_aes_small_cbcenc_init(&cbc_ctx, _sensor.key, 16);
      br_aes_small_cbcenc_run( &cbc_ctx, iv, data, data_len );
      if(data[13] == addr[3] && data[14] == addr[4] && data[15] == addr[5]) {
        MIBLEsensors[idx].lastTime = Rtc.local_time;
        return idx;
      }
  }
  return 0xff;
}

void MI32HandleEveryDevice(const NimBLEAdvertisedDevice* advertisedDevice, uint8_t addr[6], int RSSI) {

    uint16_t _slot;
    if (advertisedDevice->getAddressType() == BLE_ADDR_PUBLIC) { _slot = MIBLEgetSensorSlot(addr, 0, 0);}
    else if (advertisedDevice->getAddressType() == BLE_ADDR_RANDOM && MI32.mode.IRKinCfg == 1) { _slot = MI32checkRPA(addr);}
    else {return;}

    if(_slot==0xff) {
      return;
    }
    auto &_sensor = MIBLEsensors[_slot];
    if (advertisedDevice->haveName()){
      if(_sensor.name == nullptr){
        const std::string_view nameView = advertisedDevice->getNameView();
        _sensor.name = (char*)calloc(nameView.length() + 1, 1);
        memcpy(_sensor.name, nameView.data(), nameView.length());
      }
    }
    if(_sensor.payload == nullptr) {
      _sensor.payload = new uint8_t[64]();
    }
    if(_sensor.payload != nullptr) {
      const auto &payload = advertisedDevice->getPayload();
      size_t payload_len = payload.size();
#ifdef CONFIG_BT_NIMBLE_EXT_ADV
      if(payload_len > 63) payload_len = 63;
#endif
      memcpy(_sensor.payload, payload.data(), payload_len);
      _sensor.payload_len = payload_len;
      bitSet(MI32.widgetSlot,_slot);
      MI32addHistory(_sensor.temp_history, 0, 3); // reuse temp_history as sighting history
      _sensor.RSSI=RSSI;
      _sensor.feature.payload = 1;
      _sensor.eventType.payload = 1;
      if(MI32.option.directBridgeMode == 1){
        MI32.mode.shallTriggerTele = 1;
        _sensor.shallSendMQTT = 1;
      }
    }
}

/**
 * Called automatically every 50 milliseconds or can be triggered from Berry with BLE.loop() - useful from fast_loop
*/
void MI32BLELoop()
{
  if(MI32.mode.triggerBerryAdvCB == 1){
    if(MI32.beAdvCB != nullptr){
        // AddLogBuffer(LOG_LEVEL_DEBUG,MI32.beAdvBuf,40);
        uint16_t _index = 9; // is the first byte of payload in the advertisement buffer
        const uint16_t _end = _index + MI32.beAdvBuf[8];
        int _svc = 0;
        int _manu = 0;
        while(_index < _end){
          const uint8_t _fieldLength = MI32.beAdvBuf[_index];
          if(_fieldLength == 0 || _fieldLength > _end - _index - 1){
            break;
          }
          const uint16_t _next = _index + _fieldLength + 1;
          if(_fieldLength >= 3 && MI32.beAdvBuf[_index+1] == 0x16){
            _svc = _index + 2;
          }
          else if(_fieldLength >= 3 && MI32.beAdvBuf[_index+1] == 0xff){
            _manu = _index + 2;
          }
          _index = _next;
        }
      // AddLog(LOG_LEVEL_DEBUG,PSTR("M32: svc:%u , manu:%u"),_svc,_manu);
      void (*func_ptr)(int,int) = (void (*)(int,int))MI32.beAdvCB;
      func_ptr(_svc,_manu);
    }
    MI32.mode.triggerBerryAdvCB = 0;
  }

  // client callback
  // handle notification queue only if there is no message from read/write or subscribe, which is prioritized
  if(MI32.mode.connected == 1 && BLERingBufferQueue != nullptr && MI32.beConnCB != nullptr
     && MI32.mode.triggerBerryConnCB == 0 && MI32.mode.readyForNextJob == 1
     && MI32.mode.triggerNextJob == 0) {
    size_t size;
    BLERingBufferItem_t *q = (BLERingBufferItem_t *)xRingbufferReceive(BLERingBufferQueue, &size, pdMS_TO_TICKS(1));

    if(q != nullptr){
      if(q->length != 0){
        memcpy(MI32.conCtx->buffer,&q->length,q->length + 1);
      } else {
        MI32.conCtx->buffer[0] = 0;
      }
      MI32.conCtx->returnCharUUID = q->returnCharUUID;
      MI32.conCtx->handle = q->handle;
      MI32.conCtx->operation = 103;
      MI32.conCtx->error = 0;
      vRingbufferReturnItem(BLERingBufferQueue, (void *)q);
      MI32.mode.triggerBerryConnCB = 1;
    }
  }
  if(MI32.mode.triggerBerryConnCB == 1){
    if(MI32.beConnCB != nullptr){
      void (*func_ptr)(int, int, int, int) = (void (*)(int, int, int, int))MI32.beConnCB;
      if(MI32.conCtx->error){
        AddLog(LOG_LEVEL_DEBUG,PSTR("BLE: %s op %u failed %d, uuid %04x, handle %u"),
               NimBLEAddress(MI32.conCtx->MAC, MI32.conCtx->addrType).toString().c_str(),
               MI32.conCtx->operation, MI32.conCtx->error,
               MI32.conCtx->returnCharUUID, MI32.conCtx->handle);
      }
      func_ptr(MI32.conCtx->error, MI32.conCtx->operation , MI32.conCtx->returnCharUUID, MI32.conCtx->handle);
    }
    MI32.mode.triggerBerryConnCB = 0;
  }

  // Bridge mode (connected==0): drain ring buffer into conCtx and defer
  // dispatch via triggerBerryConnCB, same as the client branch above.
  // triggerNextJob==0 guard: don't clobber an op Berry just staged.
  if(MI32.mode.connected == 0 && BLERingBufferQueue != nullptr && MI32.beConnCB != nullptr
     && MI32.mode.triggerBerryConnCB == 0 && MI32.mode.readyForNextJob == 1
     && MI32.mode.triggerNextJob == 0){
    size_t size;
    BLERingBufferItem_t *q = (BLERingBufferItem_t *)xRingbufferReceive(BLERingBufferQueue, &size, pdMS_TO_TICKS(1));

    if(q != nullptr){
      if(q->length != 0){
        memcpy(MI32.conCtx->buffer,&q->length,q->length + 1);
      } else {
        MI32.conCtx->buffer[0] = 0; // empty payload framing (memcpy above is skipped)
      }
      MI32.conCtx->returnCharUUID = q->returnCharUUID;
      MI32.conCtx->handle = q->handle;
      MI32.conCtx->operation = q->type;
      MI32.conCtx->error = 0;
      vRingbufferReturnItem(BLERingBufferQueue, (void *)q);
      MI32.mode.triggerBerryConnCB = 1;
    }
  }
}

/**
 * @brief Launch functions from Core 1 to make race conditions less likely
 *
 */

void MI32Every50mSecond(){
  if(MI32.mode.shallTriggerTele == 1){
      MI32.mode.shallTriggerTele = 0;
      MI32triggerTele();
  }
  MI32BLELoop();
}

/**
 * @brief Main loop of the driver, "high level"-loop
 *
 */

void MI32EverySecond(bool restart){

  for (uint32_t i = 0; i < MIBLEsensors.size(); i++) {
    if(MIBLEsensors[i].type==NLIGHT || MIBLEsensors[i].type==MJYD2S){
      MIBLEsensors[i].NMT++;
    }
  }

  // should not be needed with a stable BLE stack
  if((MI32.role & MI32_ROLE_SCAN) && MI32.mode.runningScan == 0){
    AddLog(LOG_LEVEL_INFO,PSTR("BLE: restart scan"));
    MI32StartTask(MI32_TASK_SCAN);
  }
}

/*********************************************************************************************\
 * Commands
\*********************************************************************************************/

void CmndMi32Key(void) {
  if (44 == XdrvMailbox.data_len || 36 == XdrvMailbox.data_len) {  // a KEY-MAC-string
    mi_bindKey_t keyMAC;
    MI32HexStringToBytes(XdrvMailbox.data,keyMAC.buf);
    if(36 == XdrvMailbox.data_len){
      memmove(keyMAC.buf + 10, keyMAC.buf + 6, 12);
      const uint8_t _fillbytes[4] = {0x8d,0x3d,0x3c,0x97}; // only valid for YLKG08 and YLKG07 ??
      memcpy(keyMAC.buf + 6,_fillbytes,4);
    }
    MI32AddKey(keyMAC);
    ResponseCmndDone();
  }
}

void CmndMi32Name(void) {
  if(XdrvMailbox.index >= MIBLEsensors.size()){
    ResponseCmndDone();
    return;
  }
  if(MIBLEsensors[XdrvMailbox.index].name != nullptr){
    free(MIBLEsensors[XdrvMailbox.index].name);
  }
  if(XdrvMailbox.data_len==0){
    MIBLEsensors[XdrvMailbox.index].name = nullptr;
  }
  else{
    MIBLEsensors[XdrvMailbox.index].name = strdup(XdrvMailbox.data);
  }
  ResponseCmndChar((const char*)MI32getDeviceName(XdrvMailbox.index));
}

void CmndMi32Cfg(void) {
  if (MI32saveConfig()) {
    ResponseCmndDone();
  } else {
    ResponseCmndFailed();
  }
}

void CmndMi32Option(void){
  bool onOff = atoi(XdrvMailbox.data);
  switch(XdrvMailbox.index) {
    case 0:
      if(XdrvMailbox.data_len>0){
        MI32.option.allwaysAggregate = onOff;
      }
      else{
        onOff = MI32.option.allwaysAggregate;
      }
      break;
    case 1:
      if(XdrvMailbox.data_len>0){
        MI32.option.noSummary = onOff;
      }
      else{
        onOff = MI32.option.noSummary;
      }
      break;
    case 2:
      if(XdrvMailbox.data_len>0){
        MI32.option.directBridgeMode = onOff;
      }
      else{
        onOff = MI32.option.directBridgeMode;
      }
      break;
    case 3:
     if(XdrvMailbox.data_len>0){
        MI32.mode.didGetConfig = onOff;
      }
      else{
        onOff = MI32.mode.didGetConfig;
      }
      break;
    case 4:
      if(XdrvMailbox.data_len>0){
        if(MI32.option.activeScan != onOff){
          MI32.option.activeScan = onOff;
          if(MI32.mode.runningScan == 1){
            MI32.mode.updateScan = 1;
          }
          else{
            MI32StartTask(MI32_TASK_SCAN);
          }
        }
      }
      else{
        onOff = MI32.option.activeScan;
      }
      break;
    case 5:
     if(XdrvMailbox.data_len>0){
        MI32.option.handleEveryDevice = onOff;
      }
      else{
        onOff = MI32.option.handleEveryDevice;
      }
      break;
#ifdef CONFIG_BT_NIMBLE_NVS_PERSIST
    case 99: // TODO: should be moved to some reset command, i.e. "reset 6"
       NimBLEDevice::deleteAllBonds();
       AddLog(LOG_LEVEL_DEBUG,PSTR("NVS: deleteAllBonds"));
      break;
#endif //CONFIG_BT_NIMBLE_NVS_PERSIST
  }
  ResponseCmndIdxNumber(onOff?1:0);
}

/*********************************************************************************************\
 * Presentation
\*********************************************************************************************/
#ifdef USE_MI_EXT_GUI
bool MI32HandleWebGUIResponse(void){
  if(be_MI32Widget.callback != nullptr){
    ((void(*)())be_MI32Widget.callback)();
  }
  char tmp[16];
  WebGetArg(PSTR("wi"), tmp, sizeof(tmp));
  if (!tmp[0]) {
    return be_MI32Widget.callback != nullptr && Webserver->args();
  }

  if (atoi(tmp) == 0) {
    MI32ServeStaticPage();
    return true;
  }

  WSContentBegin(200, CT_PLAIN);
  if (MI32sendMetrics()) {
    WSContentEnd();
    return true;
  }
  static uint8_t cursor = 0;
  uint32_t pending = MI32.widgetSlot;
  uint8_t sent = 0;
  while (pending && sent < 4) {
    uint32_t bit = 1UL << cursor;
    uint8_t slot = cursor;
    cursor = (cursor + 1) & 31;
    if (!(pending & bit)) { continue; }
    pending &= ~bit;
    MI32.widgetSlot &= ~bit;
    MI32sendWidget(slot);
    sent++;
  }
  MI32sendBerryWidget();
  WSContentEnd();
  return true;
}

#ifdef USE_MI_ESP32_ENERGY
// ultra simple integer log2 using builtin CLZ
int MI32ln(uint32_t v) {
  return 31 - __builtin_clz(v);
}
#endif //USE_MI_ESP32_ENERGY

void MI32createGraph(char *buffer, uint8_t *history, uint8_t r, uint8_t g, uint8_t b) {
  constexpr size_t bufferSize = 256;  // total size of buffer
  uint32_t pos = 0;
  uint16_t w = 150;
  uint16_t h = 20;
  // Start compact DSL for a single-series histogram: "{h,width,height,(r,g,b):"
  if (pos < bufferSize - 20) {
    pos += snprintf_P(buffer + pos, bufferSize - pos,
                      PSTR("{h,%u,%u,(%u,%u,%u):"),
                      w, h, r, g, b);
  }

  // Emit 24 history values separated by commas
  for (uint8_t i = 0; i < 24 && pos < bufferSize - 10; i++) {
    uint8_t value = MI32fetchHistory(history, i);
    if (i > 0 && pos < bufferSize - 1) {
      buffer[pos++] = ',';      // add comma
      buffer[pos]   = '\0';
    }
    pos += snprintf_P(buffer + pos, bufferSize - pos,
                      PSTR("%u"),
                      value);
  }
  // Close the DSL block "}"
  if (pos < bufferSize - 2) {
    pos += snprintf_P(buffer + pos, bufferSize - pos,
                      PSTR("}"));
  }
}

#ifdef USE_MI_ESP32_ENERGY
void MI32sendEnergyWidget(){
  if (Energy->current_available && Energy->voltage_available) {
    // picolibc integer-only vfprintf: route floats through ext_snprintf_P (%*_f, pass-by-pointer)
    char _voltStr[16];
    char _currStr[16];
    char _powStr[16];
    ext_snprintf_P(_voltStr, sizeof(_voltStr), PSTR("%*_f"), -1, &Energy->voltage[0]);
    ext_snprintf_P(_currStr, sizeof(_currStr), PSTR("%*_f"), -3, &Energy->current[1]);
    ext_snprintf_P(_powStr,  sizeof(_powStr),  PSTR("%*_f"), -1, &Energy->active_power[0]);
    WSContentSend_P(HTTP_MI32_POWER_WIDGET, MIBLEsensors.size()+1, _voltStr, _currStr);
    char _graph[256];
    MI32createGraph(_graph, MI32.energy_history, 185, 124, 124);
    WSContentSend_P(PSTR("<p>" D_POWERUSAGE ": %s " D_UNIT_WATT "%s</p></div>"), _powStr, _graph);
  }
}
#endif //USE_MI_ESP32_ENERGY
#ifdef USE_WEBCAM
void MI32sendCamWidget(){
#ifndef USE_BERRY_CAM
    if (Wc.CamServer && Wc.up) {
      WSContentSend_P(PSTR("<div class='box"));
      if(Settings->webcam_config.resolution>7){
        WSContentSend_P(PSTR(" big"));
      }
      WSContentSend_P(PSTR("' id='cam' style='background-image:url(http://%_I:81/stream);background-repeat:no-repeat;background-size:cover;'></div>"),
        (uint32_t)WiFi.localIP());
    }
#endif //USE_BERRY_CAM
}
#endif //USE_WEBCAM

void MI32sendWidget(uint32_t slot){
  auto _sensor = MIBLEsensors[slot];
  char _MAC[13];
  ToHex_P(_sensor.MAC,6,_MAC,13);
  uint32_t _opacity = 1;
  if(_sensor.RSSI == 0){
    _opacity=0;
  }
  char _key[33] ={0};
  if(_sensor.key!=nullptr){
    ToHex_P(_sensor.key,16,_key,33);
  }
  else if(_sensor.feature.needsKey == 1){
    snprintf_P(_key,32,PSTR("!! needs key !!"));
    _opacity=0;
  }
  if (_sensor.status.hasWrongKey == 1){
    snprintf_P(_key,32,PSTR("!! wrong key !!"));
    _opacity=0;
  }
  if (_sensor.status.isUnbounded == 1){
    if(_sensor.type != CGD1){ //only exception atm
      snprintf_P(_key,32,PSTR("!! not paired !!"));
      _opacity=0;
    }
  }
  if(_sensor.feature.raw == 0){ //no known data types to show
    _opacity=0;
  }

  char _bat[24];
  snprintf_P(_bat,24,PSTR("&#128267;%u%%"), _sensor.bat);
  if(!_sensor.feature.bat) _bat[0] = 0;
  if (_sensor.bat == 0) _bat[9] = 0;
  WSContentSend_P(HTTP_MI32_WIDGET,slot+1,_opacity,_MAC,_sensor.RSSI,_bat,_key,MI32getDeviceName(slot));

  if(_sensor.feature.temp == 1 && _sensor.feature.hum == 1){
    float _temp = ConvertTempToFahrenheit(_sensor.temp);
    if(!isnan(_temp)){
      char _graph[256];
      MI32createGraph(_graph, _sensor.temp_history, 185, 124, 124);
      char _tempStr[16];
      ext_snprintf_P(_tempStr, sizeof(_tempStr), PSTR("%*_f"), -1, &_temp);
      WSContentSend_P(PSTR("<p>" D_JSON_TEMPERATURE ": %s °%c%s</p>"), _tempStr, TempUnit(), _graph);
    }
    if(!isnan(_sensor.hum)){
      char _graph[256];
      MI32createGraph(_graph, _sensor.hum_history, 151, 190, 216);
      char _humStr[16];
      ext_snprintf_P(_humStr, sizeof(_humStr), PSTR("%*_f"), -1, &_sensor.hum);
      WSContentSend_P(PSTR("<p>" D_JSON_HUMIDITY ": %s %%%s</p>"), _humStr, _graph);
    }
    if(!isnan(_temp) && !isnan(_sensor.hum)){
      char _dewStr[16];
      float _dewVal = CalcTempHumToDew(_temp, _sensor.hum);
      ext_snprintf_P(_dewStr, sizeof(_dewStr), PSTR("%*_f"), -1, &_dewVal);
      WSContentSend_P(PSTR("" D_JSON_DEWPOINT ": %s °%c"), _dewStr, TempUnit());
    }
  }
  else if(_sensor.feature.temp == 1){
    float _temp = ConvertTempToFahrenheit(_sensor.temp);
    if(!isnan(_temp)){
      char _graph[256];
      MI32createGraph(_graph, _sensor.temp_history, 185, 124, 124);
      char _tempStr[16];
      ext_snprintf_P(_tempStr, sizeof(_tempStr), PSTR("%*_f"), -1, &_temp);
      WSContentSend_P(PSTR("<p>" D_JSON_TEMPERATURE ": %s °%c%s</p>"), _tempStr, TempUnit(), _graph);
    }
  }
  if(_sensor.feature.lux == 1){
    if(_sensor.lux!=0x00ffffff){
      char _graph[256];
      MI32createGraph(_graph, _sensor.lux_history, 242, 240, 176);
      WSContentSend_P(PSTR("<p>" D_JSON_ILLUMINANCE ": %d Lux%s</p>"), _sensor.lux, _graph);
    }
  }
  if(_sensor.feature.knob == 1){
      if(_sensor.pressed == 0) {
        WSContentSend_P(PSTR("<p>Dimmer Steps: %d</p>"),_sensor.dimmer);
      }
      else {
        WSContentSend_P(PSTR("<p>Dimmer Steps pressed: %d</p>"),_sensor.dimmer);
      }
      WSContentSend_P(PSTR("<p>Hold: %u</p>"),_sensor.longpress);
  }
  if(_sensor.feature.Btn == 1){
      if(_sensor.Btn != UINT8_MAX) {
        if(_sensor.feature.knob) {
          WSContentSend_P(PSTR("<p>Button%u: %u</p>"),_sensor.Btn,_sensor.BtnType + 1);
        } else {
          char _message[16];
          GetTextIndexed(_message, sizeof(_message), _sensor.BtnType, kMI32_ButtonMsg);
          WSContentSend_P(PSTR("<p>Button%u: %s</p>"),_sensor.Btn,_message);
        }
      }
  }
  if(_sensor.feature.motion == 1){
      WSContentSend_P(PSTR("<p>Events: %u</p>"),_sensor.events);
      WSContentSend_P(PSTR("<p>No motion for > <span class='Ti'>%u</span> seconds</p>"),_sensor.NMT);
  }
  if(_sensor.feature.door == 1){
    if(_sensor.door!=255){
      if(_sensor.door==1){
        WSContentSend_P(PSTR("<p>Contact open</p>"));
      }
      else{
        WSContentSend_P(PSTR("<p>Contact closed</p>"));
      }
      WSContentSend_P(PSTR("<p>Events: %u</p>"),_sensor.events);
    }
  }
  if(_sensor.feature.leak == 1){
    if(_sensor.leak==1){
      WSContentSend_P(PSTR("<p>Leak !!!</p>"));
    }
    else{
      WSContentSend_P(PSTR("<p>No leak</p>"));
    }
  }
  if(_sensor.feature.weight == 1){
    if(!isnan(_sensor.weight)){
      char _graph[256];
      char _unit[8];
      char _weightStr[16];
      GetTextIndexed(_unit, sizeof(_unit), _sensor.weightUnit, kMI32_ScaleUnit);
      ext_snprintf_P(_weightStr, sizeof(_weightStr), PSTR("%*_f"), -2, &_sensor.weight);
      MI32createGraph(_graph, _sensor.weight_history, 185, 124, 124);
      WSContentSend_P(PSTR("<p>Weight: %s %s%s</p>"), _weightStr, _unit, _graph);
    }
    if(_sensor.impedance != 0){
      WSContentSend_P(PSTR("<p>Impedance: %u Ω</p>"), _sensor.impedance);
    }
  }
  if(_sensor.feature.payload == 1){
    if(_sensor.payload != nullptr){
      char _payload[128];
      char _graph[256];
      ToHex_P((const unsigned char*)_sensor.payload,_sensor.payload_len,_payload, (_sensor.payload_len * 2) + 1);
      MI32createGraph(_graph, _sensor.temp_history, 60, 240, 176);
      WSContentSend_P(PSTR("<p>Payload:%s</p><code>%s</code>"),_graph,_payload);
    }
  }
  WSContentSend_P(PSTR("<p>Timestamp: %s</p>"),GetDT(_sensor.lastTime).c_str());
  WSContentSend_P(PSTR("</div>"));
}

void MI32InitGUI(void){
  MI32.widgetSlot=0;
  WSContentStart_P("m32");
  WSContentSend_P(HTTP_MI32_BOOTSTRAP);
  WSContentSendStyle();
  WSContentSend_P("<div id='m'></div>");
  WSContentSpaceButton(BUTTON_MAIN);
  WSContentStop();
}

void MI32ServeStaticPage(void) {
  Webserver->sendHeader(F("Content-Encoding"), F("gzip"));
  Webserver->sendHeader(F("Cache-Control"), F("no-store, no-cache, must-revalidate, max-age=0"));
  Webserver->send_P(200, PSTR("text/html"), MI32_STATIC_PAGE, MI32_STATIC_PAGE_len);
}

void MI32HandleWebGUI(void){
  if (!HttpCheckPriviledgedAccess()) { return; }
  if (MI32HandleWebGUIResponse()) { return; }
  MI32InitGUI();
  size_t n = MIBLEsensors.size();
  MI32.widgetSlot = (n >= 32) ? UINT32_MAX : ((1u << n) - 1);
}
#endif //USE_MI_EXT_GUI

const char HTTP_MI32[] PROGMEM = "{s}Mi ESP32 {m} %u devices{e}";

#ifndef USE_MI_EXT_GUI
const char HTTP_BATTERY[] PROGMEM = "{s}%s " D_BATTERY "{m}%u %%{e}";
const char HTTP_LASTBUTTON[] PROGMEM = "{s}%s Last Button{m}%u {e}";
const char HTTP_MI32_WEIGHT[] PROGMEM = "{s}%s Weight{m}%*_f %s{e}";
const char HTTP_MI32_IMPEDANCE[] PROGMEM = "{s}%s Impedance{m}%u Ω{e}";
const char HTTP_EVENTS[] PROGMEM = "{s}%s Events{m}%u {e}";
const char HTTP_NMT[] PROGMEM = "{s}%s No motion{m}> %u seconds{e}";
const char HTTP_DOOR[] PROGMEM = "{s}%s Door{m}> %u open/closed{e}";
const char HTTP_MI32_FLORA_DATA[] PROGMEM = "{s}%s" " Fertility" "{m}%u us/cm{e}";
#endif //USE_MI_EXT_GUI
const char HTTP_MI32_MAC[] PROGMEM = "{s}%s %s{m}%s{e}";
const char HTTP_MI32_HL[] PROGMEM = "{s}<hr>{m}<hr>{e}";
const char HTTP_RSSI[] PROGMEM = "{s}%s " D_RSSI "{m}%d dBm{e}";

void MI32ShowContinuation(bool *commaflg) {
  if (*commaflg) {
    ResponseAppend_P(PSTR(","));
  } else {
    *commaflg = true;
  }
}

void MI32Show(bool json)
{
  if (json) {
    if(MI32.mode.triggeredTele == 0){
      if(MI32.option.noSummary == 1) return; // no message at TELEPERIOD
      }
    if(TasmotaGlobal.masterlog_level == LOG_LEVEL_DEBUG_MORE) return; // we want to announce sensors unlinked to the ESP, check for LOG_LEVEL_DEBUG_MORE is medium-safe
    for (uint32_t i = 0; i < MIBLEsensors.size(); i++) {
      if(MI32.mode.triggeredTele == 1 && MIBLEsensors[i].eventType.raw == 0) continue;
      if(MI32.mode.triggeredTele == 1 && MIBLEsensors[i].shallSendMQTT==0) continue;

      bool commaflg = false;
      if( MIBLEsensors[i].name == nullptr){
        ResponseAppend_P(PSTR(",\"%s-%02x%02x%02x\":{"),
          MI32getDeviceName(i),
          MIBLEsensors[i].MAC[3], MIBLEsensors[i].MAC[4], MIBLEsensors[i].MAC[5]);
      }
      else{
        ResponseAppend_P(PSTR(",\"%s\":{"),
          MI32getDeviceName(i));
      }

      if(MI32.mode.triggeredTele == 1){
        bool tempHumSended = false;
        if(MIBLEsensors[i].feature.tempHum == 1){
          if(MIBLEsensors[i].eventType.tempHum == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1){
            if (!isnan(MIBLEsensors[i].hum) && !isnan(MIBLEsensors[i].temp)) {
              MI32ShowContinuation(&commaflg);
              ResponseAppendTHD(ConvertTempToFahrenheit(MIBLEsensors[i].temp), MIBLEsensors[i].hum);
              tempHumSended = true;
            }
          }
        }
        if(MIBLEsensors[i].feature.temp == 1 && !tempHumSended){
          if(MIBLEsensors[i].eventType.temp == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1) {
            if (!isnan(MIBLEsensors[i].temp)) {
              MI32ShowContinuation(&commaflg);
              float temp = ConvertTempToFahrenheit(MIBLEsensors[i].temp);
              ResponseAppend_P(PSTR("\"" D_JSON_TEMPERATURE "\":%*_f"),
                Settings->flag2.temperature_resolution, &temp);
            }
          }
        }
        if(MIBLEsensors[i].feature.hum == 1 && !tempHumSended){
          if(MIBLEsensors[i].eventType.hum == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1) {
            if (!isnan(MIBLEsensors[i].hum)) {
              char hum[FLOATSZ];
              dtostrfd(MIBLEsensors[i].hum, Settings->flag2.humidity_resolution, hum);
              MI32ShowContinuation(&commaflg);
              ResponseAppend_P(PSTR("\"" D_JSON_HUMIDITY "\":%s"), hum);
            }
          }
        }
        if (MIBLEsensors[i].feature.lux == 1){
          if(MIBLEsensors[i].eventType.lux == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1){
            if ((MIBLEsensors[i].lux != 0x0ffffff)) { // this is the error code -> no lux
              MI32ShowContinuation(&commaflg);
              ResponseAppend_P(PSTR("\"" D_JSON_ILLUMINANCE "\":%u"), MIBLEsensors[i].lux);
            }
          }
        }
        if (MIBLEsensors[i].feature.moist == 1){
          if(MIBLEsensors[i].eventType.moist == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1){
            if ((MIBLEsensors[i].moisture != 0xff)) {
              MI32ShowContinuation(&commaflg);
              ResponseAppend_P(PSTR("\"" D_JSON_MOISTURE "\":%u"), MIBLEsensors[i].moisture);
            }
          }
        }
        if (MIBLEsensors[i].feature.fert){
          if(MIBLEsensors[i].eventType.fert || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1){
            if ((MIBLEsensors[i].fertility != 0xffff)) {
              MI32ShowContinuation(&commaflg);
              ResponseAppend_P(PSTR("\"Fertility\":%u"), MIBLEsensors[i].fertility);
            }
          }
        }
        if (MIBLEsensors[i].feature.Btn == 1){
          if(MIBLEsensors[i].eventType.Btn == 1){
            MI32ShowContinuation(&commaflg);
            ResponseAppend_P(PSTR("\"Button%u\":%u"),MIBLEsensors[i].Btn,MIBLEsensors[i].BtnType + 1); //internal type is Xiaomi/Homekit 0,1,2 -> Tasmota 1,2,3
          }
        }
        if (MIBLEsensors[i].feature.knob == 1){
          if(MIBLEsensors[i].eventType.knob == 1){
            MI32ShowContinuation(&commaflg);
            char _pressed[3] = {'_','P',0};
            if (MIBLEsensors[i].pressed == 0){
              _pressed[0] = 0;
            }
            ResponseAppend_P(PSTR("\"Dimmer%s\":%d"),_pressed, MIBLEsensors[i].dimmer);
          }
          if(MIBLEsensors[i].eventType.longpress == 1){
            MI32ShowContinuation(&commaflg);
            ResponseAppend_P(PSTR("\"Hold\":%d"), MIBLEsensors[i].longpress);
          }
        }
      } // minimal summary
      if (MIBLEsensors[i].feature.motion == 1){
        if(MIBLEsensors[i].eventType.motion == 1 || MI32.mode.triggeredTele == 0){
          if(MI32.mode.triggeredTele == 1) {
            MI32ShowContinuation(&commaflg);
            ResponseAppend_P(PSTR("\"Motion\":1")); // only real-time
          }
          MI32ShowContinuation(&commaflg);
          ResponseAppend_P(PSTR("\"Events\":%u"),MIBLEsensors[i].events);
        }
        else if(MIBLEsensors[i].eventType.noMotion && MI32.mode.triggeredTele){
          MI32ShowContinuation(&commaflg);
          ResponseAppend_P(PSTR("\"Motion\":0"));
        }
      }

      if (MIBLEsensors[i].feature.door == 1){
        if(MIBLEsensors[i].eventType.door == 1 || MI32.mode.triggeredTele == 0){
          if(MI32.mode.triggeredTele == 1) {
            MI32ShowContinuation(&commaflg);
            ResponseAppend_P(PSTR("\"Door\":%u"),MIBLEsensors[i].door);
          }
          MI32ShowContinuation(&commaflg);
          ResponseAppend_P(PSTR("\"Events\":%u"),MIBLEsensors[i].events);
        }
      }

      if (MIBLEsensors[i].type == FLORA && MI32.mode.triggeredTele == 0) {
        if (MIBLEsensors[i].firmware[0] != '\0') { // this is the error code -> no firmware
          MI32ShowContinuation(&commaflg);
          ResponseAppend_P(PSTR("\"Firmware\":\"%s\""), MIBLEsensors[i].firmware);
        }
      }

      if (MIBLEsensors[i].feature.NMT  == 1|| MI32.mode.triggeredTele == 0){
        if(MIBLEsensors[i].eventType.NMT == 1){
          MI32ShowContinuation(&commaflg);
          ResponseAppend_P(PSTR("\"NMT\":%u"), MIBLEsensors[i].NMT);
        }
      }
      if (MIBLEsensors[i].feature.bat == 1){
        if(MIBLEsensors[i].eventType.bat == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1){
          if ((MIBLEsensors[i].bat != 0x00)) {
            MI32ShowContinuation(&commaflg);
            ResponseAppend_P(PSTR("\"Battery\":%u"), MIBLEsensors[i].bat);
          }
        }
      }
      if (MIBLEsensors[i].feature.weight == 1){
        if(MIBLEsensors[i].eventType.weight == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1){
          if (!isnan(MIBLEsensors[i].weight)) {
            char _unit[8];
            GetTextIndexed(_unit, sizeof(_unit), MIBLEsensors[i].weightUnit, kMI32_ScaleUnit);
            MI32ShowContinuation(&commaflg);
            ResponseAppend_P(PSTR("\"Weight\":%*_f,\"Unit\":\"%s\""), -2, &MIBLEsensors[i].weight, _unit);
          }
        }
        if(MIBLEsensors[i].eventType.impedance == 1 || ((MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1) && MIBLEsensors[i].impedance != 0)){
          MI32ShowContinuation(&commaflg);
          ResponseAppend_P(PSTR("\"Impedance\":%u"), MIBLEsensors[i].impedance);
        }
        if(MIBLEsensors[i].eventType.impedanceFailed == 1){
          MI32ShowContinuation(&commaflg);
          ResponseAppend_P(PSTR("\"ImpedanceFailed\":1"));
        }
      }
      if (MIBLEsensors[i].feature.payload == 1){
        if(MIBLEsensors[i].eventType.payload == 1 || MI32.mode.triggeredTele == 0 || MI32.option.allwaysAggregate == 1){
          if ((MIBLEsensors[i].payload != nullptr)) {
            MI32ShowContinuation(&commaflg);
            char _payload[128];
            ToHex_P((const unsigned char*)MIBLEsensors[i].payload,MIBLEsensors[i].payload_len,_payload, (MIBLEsensors[i].payload_len * 2) + 1);
            ResponseAppend_P(PSTR("\"Payload\":\"%s\""),_payload);
          }
        }
      }
      MI32ShowContinuation(&commaflg);
      ResponseAppend_P(PSTR("\"RSSI\":%d,"), MIBLEsensors[i].RSSI);
      if(MI32.mode.triggeredTele == 0){
        ResponseAppend_P(PSTR("\"Time\":%d,"), MIBLEsensors[i].lastTime);
      }
      ResponseAppend_P(PSTR("\"MAC\":\"%02X%02X%02X%02X%02X%02X\""),MIBLEsensors[i].MAC[0],MIBLEsensors[i].MAC[1],MIBLEsensors[i].MAC[2],MIBLEsensors[i].MAC[3],MIBLEsensors[i].MAC[4],MIBLEsensors[i].MAC[5]);
      ResponseJsonEnd();

      MIBLEsensors[i].eventType.raw = 0;
      if(MIBLEsensors[i].shallSendMQTT==1){
        MIBLEsensors[i].shallSendMQTT = 0;
        continue;
      }
    }
    MI32.mode.triggeredTele = 0;
#ifdef USE_MI_EXT_GUI
    Mi32invalidateOldHistory();
#ifdef USE_MI_ESP32_ENERGY
    MI32addHistory(MI32.energy_history,Energy->active_power[0],100); //TODO: which value??
#endif //USE_MI_ESP32_ENERGY
#endif //USE_MI_EXT_GUI
#ifdef USE_WEBSERVER
    } else {
      WSContentSend_P(HTTP_MI32, MIBLEsensors.size());

#ifndef USE_MI_EXT_GUI
      for (uint32_t i = 0; i<MIBLEsensors.size(); i++) {
        WSContentSend_PD(HTTP_MI32_HL);
        char _MAC[18];
        ToHex_P(MIBLEsensors[i].MAC,6,_MAC,18,':');
        const char * _sensorName = MI32getDeviceName(i);
        WSContentSend_P(HTTP_MI32_MAC, _sensorName, D_MAC_ADDRESS, _MAC);
        WSContentSend_P(HTTP_RSSI, _sensorName, MIBLEsensors[i].RSSI);
        if (MIBLEsensors[i].type==FLORA) {
          if (!isnan(MIBLEsensors[i].temp)) {
            WSContentSend_Temp(_sensorName, ConvertTempToFahrenheit(MIBLEsensors[i].temp));
          }
          if (MIBLEsensors[i].moisture!=0xff) {
            WSContentSend_PD(HTTP_SNS_MOISTURE, _sensorName, MIBLEsensors[i].moisture);
          }
          if (MIBLEsensors[i].fertility!=0xffff) {
            WSContentSend_PD(HTTP_MI32_FLORA_DATA, _sensorName, MIBLEsensors[i].fertility);
          }
        }
        if (MIBLEsensors[i].type>FLORA) { // everything "above" Flora
          if (!isnan(MIBLEsensors[i].hum) && !isnan(MIBLEsensors[i].temp)) {
            WSContentSend_THD(_sensorName, ConvertTempToFahrenheit(MIBLEsensors[i].temp), MIBLEsensors[i].hum);
          }
        }
        if (MIBLEsensors[i].feature.needsKey == 1) {
          if(MIBLEsensors[i].key == nullptr){
            WSContentSend_PD(PSTR("{s}No known Key!!{m} can not decrypt messages{e}"));
          }
          else if(MIBLEsensors[i].status.hasWrongKey == 1){
            WSContentSend_PD(PSTR("{s}Wrong Key!!{m} can not decrypt messages{e}"));
          }
        }
        if (MIBLEsensors[i].type==NLIGHT || MIBLEsensors[i].type==MJYD2S) {
          WSContentSend_PD(HTTP_EVENTS, _sensorName, MIBLEsensors[i].events);
          if(MIBLEsensors[i].NMT>0) WSContentSend_PD(HTTP_NMT, _sensorName, MIBLEsensors[i].NMT);
        }
        if(MIBLEsensors[i].door != 255 && MIBLEsensors[i].type==MCCGQ02){
          WSContentSend_PD(HTTP_DOOR, _sensorName, MIBLEsensors[i].door);
        }
        if (MIBLEsensors[i].lux!=0x00ffffff) { // this is the error code -> no valid value
          WSContentSend_PD(HTTP_SNS_ILLUMINANCE, _sensorName, MIBLEsensors[i].lux);
        }
        if(MIBLEsensors[i].bat!=0x00){
            WSContentSend_PD(HTTP_BATTERY, _sensorName, MIBLEsensors[i].bat);
        }
        if (MIBLEsensors[i].type==YLYK01){
          WSContentSend_PD(HTTP_LASTBUTTON, _sensorName, MIBLEsensors[i].Btn);
        }
        if (MIBLEsensors[i].type==MIBCS){
          if (!isnan(MIBLEsensors[i].weight)) {
            char _unit[8];
            GetTextIndexed(_unit, sizeof(_unit), MIBLEsensors[i].weightUnit, kMI32_ScaleUnit);
            WSContentSend_PD(HTTP_MI32_WEIGHT, _sensorName, -2, &MIBLEsensors[i].weight, _unit);
          }
          if (MIBLEsensors[i].impedance != 0) {
            WSContentSend_PD(HTTP_MI32_IMPEDANCE, _sensorName, MIBLEsensors[i].impedance);
          }
        }
      }
#endif //USE_MI_EXT_GUI
#endif  // USE_WEBSERVER
    }
}

int ExtStopBLE(){
      if(Settings->flag5.mi32_enable == 0) return 0;
      if (MI32.ScanTask != nullptr){
        MI32.mode.deleteScanTask = 1;
        MI32.role &= ~MI32_ROLE_SCAN;
        AddLog(LOG_LEVEL_INFO,PSTR("M32: stop BLE"));
        uint32_t _waitMs = 0;
        while (MI32.mode.runningScan == 1 && _waitMs < 1000){
          delay(5);
          _waitMs += 5;
        }
      }
      return 0;
}

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xsns62(uint32_t function)
{

#ifdef USE_WEBSERVER
#ifdef USE_MI_EXT_GUI
  switch (function) {
    case FUNC_WEB_ADD_MAIN_BUTTON:
      WSContentSend_P(HTTP_BTN_MENU_MI32);
      break;
    case FUNC_WEB_ADD_HANDLER:
      WebServer_on(PSTR("/m32"), MI32HandleWebGUI);
      break;
  }
  #endif  //USE_MI_EXT_GUI
#endif  //USE_WEBSERVER

  if (!Settings->flag5.mi32_enable) { return false; }  // SetOption115 - Enable ESP32 MI32 BLE

  bool result = false;

  if (FUNC_INIT == function){
    MI32PreInit();
  }

  if (!MI32.mode.init) {
    if (function == FUNC_EVERY_250_MSECOND) {
      MI32Init();
    }
    return result;
  }
  switch (function) {
    case FUNC_EVERY_50_MSECOND:
      MI32Every50mSecond();
      break;
    case FUNC_EVERY_SECOND:
      MI32EverySecond(false);
      break;
    case FUNC_SAVE_BEFORE_RESTART:
    case FUNC_INTERRUPT_STOP:
      ExtStopBLE();
      break;
    case FUNC_COMMAND:
      result = DecodeCommand(kMI32_Commands, MI32_Commands);
      break;
/*
    case FUNC_INTERRUPT_START:
      break;
*/
    case FUNC_JSON_APPEND:
      MI32Show(1);
      break;
#ifdef USE_WEBSERVER
    case FUNC_WEB_SENSOR:
      MI32Show(0);
      break;
#endif  // USE_WEBSERVER
    }
  return result;
}
#endif  // USE_MI_ESP32
#endif  // CONFIG_BT_NIMBLE_ENABLED
#endif  // ESP32
#endif  // USE_BLE_ESP32
