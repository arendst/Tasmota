/*
  xdrv_121_gpioviewer.ino - GPIOViewer for Tasmota

  SPDX-FileCopyrightText: 2024 Theo Arends, Stephan Hadinger and Charles Giguere

  SPDX-License-Identifier: GPL-3.0-only
*/

#ifdef USE_GPIO_VIEWER
/*********************************************************************************************\
 * GPIOViewer support based on work by Charles Giguere
 * 
 * Resources:
 *       GPIO Viewer: https://github.com/thelastoutpostworkshop/gpio_viewer
 * Server Sent Event: https://github.com/esp8266/Arduino/issues/7008
 *    Tasmota hosted: https://ota.tasmota.com/tasmota/release-13.4.0/gpio_viewer_1_5/
 * 
 * Supported commands:
 *   GvViewer               - Show current viewer state
 *   GvViewer 0             - Turn viewer off
 *   GvViewer 1             - Turn viewer on
 *   GvViewer 2             - Toggle viewer state
 *   GvSampling             - Show current sampling interval in milliseconds
 *   GvSampling 1           - Select default sampling interval (GV_SAMPLING_INTERVAL)
 *   GvSampling 20 .. 1000  - Set sampling interval
 *   GvPort                 - Show current port
 *   GvPort 1               - Select default port (GV_PORT)
 *   GvPort 5557            - Set port
 *   GvUrl                  - Show current url
 *   GvUrl 1                - Select default url (GV_BASE_URL)
 *   GvUrl https://thelastoutpostworkshop.github.io/microcontroller_devkit/gpio_viewer_1_5/
 *
 * Note 20261211
 * - GVRelease 1.8.0
 * - Add support for Arduino Core 4
 *
 * Note 20261114
 * - Add label to pinmodes request - Needs Web application >= v2.3.4
 *
 * Note 20251025
 * - GVRelease 1.7.0
 * - Add APP partition info
 * - Add more Information
 * 
 * Note 20250503
 * - GVRelease 1.6.3 (No code change)
 * 
 * Note 20250223
 * - GVRelease 1.6.2 (No code change)
 * 
 * Note 20250126
 * - GVRelease 1.6.1 (No code change)
 * 
 * Note 20250116
 * - GVRelease 1.6.0 (No code change)
 * 
 * Note 20250109
 * - GVRelease 1.5.9 (No code change)
 * 
 * Note 20241221
 * - GVRelease 1.5.8 (No code change)
 * 
 * Note 20240821
 * - GVRelease 1.5.6
 * - Add ADC pin function information
 * - Add ESP32 Touch pin function information
 * 
 * Note 20240717
 * - GVRelease 1.5.5
 * 
 * Note 20240602
 * - GVRelease 1.5.4
 * 
 * Note 20240518
 * - GVRelease 1.5.3
 * 
 * Note 20240506
 * - Tasmota v14.0.0
 * - GVRelease 1.5.2
 * - Function pinmode is not fully implemented by gpio_viewer_1_5:
 *   Only INPUT_PULLUP and INPUT_PULLDOWN are reported as INPUT
 *   Only OUTPUT and OUTPUT_OPEN_DRAIN are reported as OUTPUT
 *   All other pin modes are reported as UNKNOWN
 * - This driver is forcing INPUT_PULLUP for ANALOG and INPUT
 * - Execute once command GvUrl https://thelastoutpostworkshop.github.io/microcontroller_devkit/gpio_viewer_1_5/
 * - Clear browser cache to use new functionality
\*********************************************************************************************/

#define XDRV_121              121

//#define GV_USE_ESPINFO                   // Add ESP8266 info
//#define GV_DEBUG

#ifndef GV_PORT
#define GV_PORT               5557         // [GvPort] SSE webserver port
#endif
#ifndef GV_SAMPLING_INTERVAL
#define GV_SAMPLING_INTERVAL  100          // [GvSampling] milliseconds - Use Tasmota Scheduler (100) or Ticker (20..99,101..1000)
#endif
#ifndef GV_BASE_URL
#define GV_BASE_URL           "https://thelastoutpostworkshop.github.io/microcontroller_devkit/gpio_viewer_1_5/"  // [GvUrl]
//#define GV_BASE_URL           "https://ota.tasmota.com/tasmota/gpioviewer/gpio_viewer_13_4_0/"  // [GvUrl]
#endif

#define GV_KEEP_ALIVE         1000         // milliseconds - If no activity after this do a heap size event anyway

const char *GVRelease = "1.8.0";

/*********************************************************************************************/

// GPIO FUNCTIONS as defined by esp32-hal-gpio.h to be used by ESP8266 too, which uses different numbers
// Also defined in gpio_viewer_1_5 const.ts
#define GV_UNAVAILABLE        -2           // Addition by gpio_viewer_1_5
#define GV_NOT_SET            -1           // Addition by gpio_viewer_1_5
#define GV_NOT_USED           0            // Addition by this driver
#define GV_INPUT              0x01         // Not defined in gpio_viewer_1_5 !?!
#define GV_OUTPUT             0x03
#define GV_PULLUP             0x04
#define GV_INPUT_PULLUP       0x05
#define GV_PULLDOWN           0x08
#define GV_INPUT_PULLDOWN     0x09
#define GV_OPEN_DRAIN         0x10
#define GV_OUTPUT_OPEN_DRAIN  0x13
#define GV_ANALOG             0xC0

#if ESP_ARDUINO_VERSION_MAJOR >= 4
#include "include/gpio_viewer_core_v4.h"
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4

#ifdef USE_UNISHOX_COMPRESSION
#include "./html_compressed/HTTP_GV_PAGE.h"
#else
#include "./html_uncompressed/HTTP_GV_PAGE.h"
#endif  // USE_UNISHOX_COMPRESSION

const char HTTP_GV_EVENT[] PROGMEM =
  "HTTP/1.1 200 OK\n"
  "Content-Type: text/event-stream;\n"     // Server Sent Event protocol
  "Connection: keep-alive\n"               // Permanent connection
  "Cache-Control: no-cache\n"              // Do not store data into local cache
  "Access-Control-Allow-Origin: *\n\n";    // Enable CORS

enum GVPinTypes {
  GV_DigitalPin = 0,
  GV_PWMPin = 1,
  GV_AnalogPin = 2
};

#if ESP_ARDUINO_VERSION_MAJOR >= 4
#if SOC_SDMMC_HOST_SUPPORTED
  gpio_viewer_detail::SDMMCBusStatus sdmmcBusStatus;
  portMUX_TYPE sdmmcBusStatusMux = portMUX_INITIALIZER_UNLOCKED;
#endif  // SOC_SDMMC_HOST_SUPPORTED
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4

typedef struct {
  TasmotaWebServer *WebServer;
  Ticker ticker;
  String baseUrl;
  int lastPinStates[MAX_GPIO_PIN];
  int pinmode[MAX_GPIO_PIN];
  uint32_t lastSentWithNoActivity;
  uint32_t freeHeap;
  uint32_t freePSRAM;
  uint32_t eventsCount;
  uint16_t sampling;
  uint16_t init_done;
  uint16_t port;
  uint8_t ADCPinsCount;
#ifdef ESP8266
  uint8_t ADCPins[1];
#else  // ESP32
  uint8_t ADCPins[MAX_GPIO_PIN];
  uint8_t TouchPins[MAX_GPIO_PIN];
  uint8_t TouchPinsCount;

  bool skipPeripheralPins;
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  std::array<peripheral_bus_type_t, MAX_GPIO_PIN> lastPinOwners{};
  uint32_t lastPinOwnershipSent;
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4

#endif  // ESP32
  bool mutex;
  bool sse_ready;
} tGV;
tGV* GV = nullptr;
WiFiClient GVWebClient;

/*********************************************************************************************/

int GetPinMode(uint32_t pin) {
#ifdef ESP8266  
//  if (17 == pin) { return GV_ANALOG; }    
  if (17 == pin) { return GV_INPUT_PULLUP; }  // See Note 20240506
  if (16 == pin) { return GV_NOT_USED; }      // Skip GPIO16
#endif  // ESP8266

  uint32_t bit = digitalPinToBitMask(pin);
  uint32_t port = digitalPinToPort(pin);
  volatile uint32_t *reg = portModeRegister(port);
  if (*reg & bit) { return GV_OUTPUT; }       // ESP8266 = 0x01, ESP32 = 0x03
  // Detecting INPUT_PULLUP doesn't function consistently
//  volatile uint32_t *out = portOutputRegister(port);
//  return ((*out & bit) ? GV_INPUT_PULLUP : GV_INPUT);  // ESP8266 = 0x02 : 0x00, ESP32 = 0x05 : x01
  return GV_INPUT_PULLUP;                     // ESP8266 = 0x02 : 0x00, ESP32 = 0x05 : x01
}

/*-------------------------------------------------------------------------------------------*/

#ifdef ESP32
#ifdef SOC_ADC_SUPPORTED
// IDF 5.x and earlier: soc/adc_periph.h; IDF 6.x+: moved to hal/adc_periph.h
#if __has_include("soc/adc_periph.h")
#include "soc/adc_periph.h"
#else
#include "hal/adc_periph.h"
#endif

#ifndef SOC_ADC_MAX_CHANNEL_NUM
#define SOC_ADC_MAX_CHANNEL_NUM ADC_LL_MAX_CHANNEL_NUM
#endif

int8_t GVDigitalPinToAnalogChannel(uint8_t pin) {
  uint8_t channel = 0;
  if (pin < SOC_GPIO_PIN_COUNT) {
    for (uint8_t j = 0; j < SOC_ADC_MAX_CHANNEL_NUM; j++) {
      if (adc_channel_io_map[0][j] == pin) {  // Tasmota supports ADC1 only
        return channel;
      }
      channel++;
    }
  }
  return -1;
}
#endif  // SOC_ADC_SUPPORTED

#ifndef NO_PIN_FUNCTIONS
#if SOC_GPIO_SUPPORT_HP_PERIPH_PD_SLEEP_WAKEUP && defined(GPIO_IS_HP_PERIPH_PD_WAKEUP_VALID_IO)
#define GPIOVIEWER_V4_SUPPORTS_GPIO_WAKEUP
#endif
#endif

#ifdef GPIOVIEWER_V4_SUPPORTS_GPIO_WAKEUP
constexpr bool GVisWakeCapablePin(int pin)
{
  return GPIO_IS_HP_PERIPH_PD_WAKEUP_VALID_IO(pin);
}
#endif  // GPIOVIEWER_V4_SUPPORTS_GPIO_WAKEUP

/*
#if ESP_ARDUINO_VERSION_MAJOR >= 4 && SOC_SDMMC_HOST_SUPPORTED
// Call from the sketch's card-management code after mounting or unmounting.
template <typename SdmmcCard>
void updateSDMMCBusStatus(SdmmcCard &card)
{
  const auto status = gpio_viewer_detail::readSDMMCBusStatus(card);
  portENTER_CRITICAL(&sdmmcBusStatusMux);
  sdmmcBusStatus = status;
  portEXIT_CRITICAL(&sdmmcBusStatusMux);
}
#endif  // SOC_SDMMC_HOST_SUPPORTED
*/

#endif  // ESP32

/*********************************************************************************************/

bool GVInit(void) {
  if (!GV) {
    // Executed once
    GV = (tGV*)calloc(1, sizeof(tGV));
    if (GV) {
      GV->sampling = (GV_SAMPLING_INTERVAL < 20) ? 20 : GV_SAMPLING_INTERVAL;
      GV->baseUrl = GV_BASE_URL;
      GV->port = GV_PORT;
#ifdef ESP8266
      GV->ADCPins[0] = 17;
      GV->ADCPinsCount = 1;
#else  // ESP32
      int8_t channel;
      for (int i = 0; i < MAX_GPIO_PIN; i++) {
#ifdef SOC_ADC_SUPPORTED
        channel = GVDigitalPinToAnalogChannel(i);
        if (channel != -1) {
          GV->ADCPins[GV->ADCPinsCount++] = i;
        }
#endif  // SOC_ADC_SUPPORTED
        channel = digitalPinToTouchChannel(i);
        if (channel != -1) {
          GV->TouchPins[GV->TouchPinsCount++] = i;
        }
      }
      GV->skipPeripheralPins = true;
#endif  // ESP32
      return true;
    }
    return false;
  }
  return true;
}

/*-------------------------------------------------------------------------------------------*/

void GVBegin(void) {
  if (GV->WebServer == nullptr) {
    GV->WebServer = new TasmotaWebServer(GV->port);
    // Set CORS headers for global responses
  //  GV->WebServer->sendHeader(F("Access-Control-Allow-Origin"), F("*"));
  //  GV->WebServer->sendHeader(F("Access-Control-Allow-Methods"), F("GET, POST, OPTIONS"));
  //  GV->WebServer->sendHeader(F("Access-Control-Allow-Headers"), F("Content-Type"));
    GV->WebServer->on("/", GVHandleRoot);
    GV->WebServer->on("/events", GVHandleEvents);
    GV->WebServer->on("/release", GVHandleRelease);
    GV->WebServer->on("/free_psram", GVHandleFreePSRam);
    GV->WebServer->on("/sampling", GVHandleSampling);
    GV->WebServer->on("/espinfo", GVHandleEspInfo);
    GV->WebServer->on("/partition", GVHandlePartition);
    GV->WebServer->on("/pinmodes", GVHandlePinModes);
    GV->WebServer->on("/pinfunctions", GVHandlePinFunctions);
    GV->WebServer->begin();
    GV->eventsCount = 0;
  }
}

/*-------------------------------------------------------------------------------------------*/

void GVStop(void) {
  GV->sse_ready = false;
  GV->ticker.detach();

  GV->WebServer->stop();
  GV->WebServer = nullptr;
}

/*********************************************************************************************/

void GVHandleRoot(void) {
  GVCloseEvent();

  GV->init_done = 2000 / GV->sampling;     // Allow 2 seconds to stabilize on GPIO usage fixing slow browsers
  GV->mutex = false;

  char* content = ext_snprintf_malloc_P(HTTP_GV_PAGE, 
                                        SettingsTextEscaped(SET_DEVICENAME).c_str(),
                                        GV->baseUrl.c_str(),
                                        NetworkAddress().toString().c_str(),
                                        GV->port,
                                        ESP_getFreeSketchSpace() / 1024);
  if (content == nullptr) { return; }      // Avoid crash
  GV->WebServer->send_P(200, "text/html", content);
  free(content);
}

void GVWebserverSendJson(String &jsonResponse) {
#ifdef GV_DEBUG
  AddLog(LOG_LEVEL_DEBUG, PSTR("IOV: GVWebserverSendJson '%s'"), jsonResponse.c_str());
#endif  // GV_DEBUG
  GV->WebServer->send(200, "application/json", jsonResponse);
}

/*-------------------------------------------------------------------------------------------*/

void GVHandleEvents(void) {
  GVWebClient = GV->WebServer->client();
  GVWebClient.setNoDelay(true);
//  GVWebClient.setSync(true);

  GV->WebServer->setContentLength(CONTENT_LENGTH_UNKNOWN);  // The payload can go on forever
  GV->WebServer->sendContent_P(HTTP_GV_EVENT);
#ifdef ESP32
  GVWebClient.setSSE(true);
#endif
  GV->sse_ready = true;                                     // Ready for async updates

  if (GV->sampling != 100) {
    GV->ticker.attach_ms(GV->sampling, GVMonitorTask);      // Use Tasmota Scheduler (100) or Ticker (20..99,101..1000)
  }
  AddLog(LOG_LEVEL_DEBUG, PSTR("IOV: Connected"));
}

/*********************************************************************************************/

void GVHandleRelease(void) {
  String jsonResponse = "{\"release\":\"" + String(GVRelease) + "\"}";
  GVWebserverSendJson(jsonResponse);
}

/*-------------------------------------------------------------------------------------------*/

void GVHandleFreePSRam(void) {
  String jsonResponse = "{\"freePSRAM\":\"";
#ifdef ESP32
  if (UsePSRAM()) {
    jsonResponse += String(ESP.getFreePsram() / 1024) + " KB\"}";
  } else
#endif  // ESP32
    jsonResponse += "No PSRAM\"}";
  GVWebserverSendJson(jsonResponse);
}

/*-------------------------------------------------------------------------------------------*/

void GVHandleSampling(void) {
  String jsonResponse = "{\"sampling\":\"" + String(GV->sampling) + "\"}";
  GVWebserverSendJson(jsonResponse);
}

/*-------------------------------------------------------------------------------------------*/

void GVHandleEspInfo(void) {
#ifdef GV_USE_ESPINFO
  String jsonResponse = "{";
  auto appendField = [&](const char *key, const String &value, bool quoted) {
    if (jsonResponse.length() > 1) {
      jsonResponse += ",";
    }
    jsonResponse += "\"";
    jsonResponse += key;
    jsonResponse += "\":";
    if (quoted) {
      jsonResponse += "\"";
    }
    jsonResponse += value;
    if (quoted) {
      jsonResponse += "\"";
    }
  };
  appendField("chip_model", GetDeviceHardware(), true);
  appendField("cores_count", String(ESP_getChipCores()), true);
  appendField("chip_revision", String(ESP_getChipRevision()), true);
  appendField("cpu_frequency", String(ESP.getCpuFreqMHz()), true);
  appendField("cycle_count", String(ESP.getCycleCount()), false);
  appendField("mac", ESP_getEfuseMac(), true);
  appendField("flash_mode", D_TASMOTA_FLASHMODE, true);

#ifdef ESP32
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  if (const char *imageFlashModeText = gpio_viewer_detail::imageFlashMode()) {
    appendField("image_flash_mode", imageFlashModeText, true);
  }
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4
  appendField("flash_chip_size", String(ESP.getFlashChipSize()), false);
#else  // ESP8266
  appendField("flash_chip_size", String(ESP.getFlashChipRealSize()), false);
#endif

  appendField("flash_chip_speed", String(ESP_getFlashChipSpeed()), false);
  appendField("heap_size", String(ESP_getHeapSize()), false);
  appendField("heap_max_alloc", String(ESP_getMaxAllocHeap()), false);
  appendField("psram_size", String(ESP_getPsramSize()), false);
  appendField("free_psram", String(ESP_getFreePsram()), false);
  appendField("psram_max_alloc", String(ESP_getMaxAllocPsram()), false);
  appendField("free_heap", String(ESP_getFreeHeap()), false);

#ifdef ESP32
  size_t heapFree8bit = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  appendField("heap_free_8bit", String(heapFree8bit), false);
  size_t heapFree32bit = heap_caps_get_free_size(MALLOC_CAP_32BIT);
  appendField("heap_free_32bit", String(heapFree32bit), false);
  size_t heapLargestBlock = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  appendField("heap_largest_free_block", String(heapLargestBlock), false);
#endif  // ESP32

  appendField("up_time", String(UpTime() * 1000), true);

#ifdef ESP32
  uint64_t uptimeUs = static_cast<uint64_t>(esp_timer_get_time());
  appendField("uptime_us", String(static_cast<unsigned long long>(uptimeUs)), false);
#endif  // ESP32

  appendField("sketch_size", String(ESP_getSketchSize()), false);
  appendField("free_sketch", String(ESP_getFreeSketchSpace()), false);
  String arduinoCoreVersion = ARDUINO_CORE_RELEASE;
  arduinoCoreVersion.replace("_", ".");
  appendField("arduino_core_version", arduinoCoreVersion, true);

#ifdef ESP32
  appendField("sdk_version", String(ESP.getSdkVersion()), true);
  appendField("idf_version", String(esp_get_idf_version()), true);
#endif  // ESP32

  String sketchMD5 = ESP.getSketchMD5();   // This takes some time
  if (sketchMD5.length() > 0) {
    appendField("sketch_md5", sketchMD5, true);
  }

#ifdef ESP32
  appendField("chip_features", GetDeviceFeatures(), false);
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  if (const char *bluetoothController = gpio_viewer_detail::bluetoothControllerStatus())
  {
    appendField("bluetooth_controller", bluetoothController, true);
  }
  const auto network = gpio_viewer_detail::readStationNetworkInfo(WiFi.STA.netif());
  if (network.mtu > 0)
  {
    appendField("network_mtu", String(network.mtu), false);
  }
  if (network.hasApInfo)
  {
    appendField("wifi_rssi", String(network.rssi), false);
  }
  if (network.channel > 0)
  {
    appendField("wifi_channel", String(network.channel), false);
  }

#if SOC_SDMMC_HOST_SUPPORTED
  portENTER_CRITICAL(&sdmmcBusStatusMux);
  const auto storage = sdmmcBusStatus;
  portEXIT_CRITICAL(&sdmmcBusStatusMux);
  if (storage.clockKHz > 0)
  {
    appendField("sdmmc_clock_khz", String(storage.clockKHz), false);
    appendField("sdmmc_ddr", storage.ddr ? "true" : "false", false);
    appendField("sdmmc_uhs1", storage.uhs1 ? "true" : "false", false);
  }
#endif  // SOC_SDMMC_HOST_SUPPORTED

  const String lastWakeSources = gpio_viewer_detail::lastWakeSourcesJson(esp_sleep_get_wakeup_causes());
  if (!lastWakeSources.isEmpty())
  {
    appendField("last_wake_sources", lastWakeSources, false);
  }
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4
#endif  // ESP32

  appendField("reset_reason_code", String(ResetReason()), false);
  appendField("reset_reason", String(GetResetReason()), true);

#if defined(CONFIG_IDF_TARGET_ESP32) || (defined(SOC_TEMP_SENSOR_SUPPORTED) && SOC_TEMP_SENSOR_SUPPORTED)
  float temperatureC = temperatureRead();
  if (!isnan(temperatureC)) {
    appendField("temperature_c", String(temperatureC, 2), false);
  }
#endif

  jsonResponse += "}";
#else   // No GV_USE_ESPINFO
  String jsonResponse = "{\"chip_model\":\"" + GetDeviceHardware() + "\"}";
#endif  // GV_USE_ESPINFO
  GVWebserverSendJson(jsonResponse);
}

/*-------------------------------------------------------------------------------------------*/

void GVHandlePartition(void) {
  String jsonResponse = "["; // Start of JSON array
#ifdef ESP8266
#ifdef GV_USE_ESPINFO
  int fl_tasmota = 0x0;
  int fl_settings = (SETTINGS_LOCATION - CFG_ROTATES) * SPI_FLASH_SEC_SIZE;
  int fl_filesystem = (FLASH_FS_SIZE) ? FLASH_FS_START * SPI_FLASH_SEC_SIZE : -1;
  int fl_eeprom = EEPROM_LOCATION * SPI_FLASH_SEC_SIZE;  // eeprom, rfcal, wifi
  int fl_end = ESP.getFlashChipSize();
  int fl_ota = ((fl_filesystem > 0x100000) || (fl_eeprom > 0x100000)) ? 0x100000 : -1;

  int fl_settings_pend = fl_eeprom;
  if (fl_ota > 0) { 
    fl_settings_pend = fl_ota;
  }
  else if (fl_filesystem > 0) {
    fl_settings_pend = fl_filesystem;
  }
  int fl_ota_end = fl_eeprom;
  if (fl_filesystem > 0) {
    fl_ota_end = fl_filesystem;
  }

  struct Partition {
    String label;       // Label, zero-terminated ASCII string
    uint8_t type;       // 0 = Application, 1 = Data
    uint8_t subtype;    // 0 = OTA selection, 1 = PHY init data, 16 = OTA0, 17 = OTA1, 131 = LITTLEFS
    int address;        // Starting address in flash
    int size;           // Size in bytes
  };

  static const Partition part_info[] = {
    { "tasmota", 0, 16, fl_tasmota, fl_settings - fl_tasmota },
    { "settings", 1, 0, fl_settings, fl_settings_pend - fl_settings },
    { "ota1", 0, 17, fl_ota, fl_ota_end - fl_ota },
    { "littlefs", 1, 131, fl_filesystem, fl_eeprom - fl_filesystem  },
    { "rfcal", 1, 1, fl_eeprom, fl_end - fl_eeprom }
  };

  for (uint32_t i = 0; i < 5; i++) {
    if (part_info[i].address != -1) {
      if (jsonResponse.length() > 2) {
        jsonResponse += ",";
      }
      jsonResponse += "{\"label\":\"" + String(part_info[i].label);
      jsonResponse += "\",\"type\":" + String(part_info[i].type);
      jsonResponse += ",\"subtype\":" + String(part_info[i].subtype);
      jsonResponse += ",\"address\":\"0x" + String(part_info[i].address, HEX);
      jsonResponse += "\",\"size\":" + String(part_info[i].size) + "}";
    }
  }
#endif  // GV_USE_ESPINFO
#endif  // ESP8266
#ifdef ESP32
  bool firstEntry = true;    // Used to format the JSON array correctly
  const esp_partition_t *cur_part = esp_ota_get_running_partition();

  auto appendPartitions = [&](esp_partition_type_t type) {
    esp_partition_iterator_t iter = esp_partition_find(type, ESP_PARTITION_SUBTYPE_ANY, NULL);

    while (iter != NULL) {
      const esp_partition_t *partition = esp_partition_get(iter);

      if (!firstEntry) {
        jsonResponse += ",";
      }
      firstEntry = false;

      // Append partition information in JSON format
      jsonResponse += "{";

//      jsonResponse += "\"label\":\"" + String(partition->label) + "\",";
      String label = partition->label;
      if (label == "spiffs") {
        label = "littlefs";
      }
      else if ((label == "app0") || (label == "app1")) {
        if (label = String(cur_part->label)) {
          label = "tasmota";
        }
      }
      jsonResponse += "\"label\":\"" + label + "\",";
      jsonResponse += "\"type\":" + String(partition->type) + ",";
      jsonResponse += "\"subtype\":" + String(partition->subtype) + ",";
      jsonResponse += "\"address\":\"0x" + String(partition->address, HEX) + "\",";
      jsonResponse += "\"size\":" + String(partition->size);
      jsonResponse += "}";

      iter = esp_partition_next(iter); // Move to next partition
    }

    esp_partition_iterator_release(iter); // Clean up iterator
  };

  appendPartitions(ESP_PARTITION_TYPE_DATA);
  appendPartitions(ESP_PARTITION_TYPE_APP);
#endif  // ESP32

  jsonResponse += "]"; // End of JSON array
  GVWebserverSendJson(jsonResponse);
}

/*-------------------------------------------------------------------------------------------*/

char* GpioLabel(char* out, size_t out_size, int pin) {
  out[0] = 0;
  if ((pin >= nitems(Settings->my_gp.io)) || FlashPin(pin)) { return out; }
  myio template_gp;
  TemplateGpios(&template_gp);
  uint32_t sensor_type = Settings->my_gp.io[pin];  // Module config
  if (!ValidGPIO(pin, template_gp.io[pin])) {
    sensor_type = template_gp.io[pin];             // Template config
    if (AGPIO(GPIO_USER) == sensor_type) {         // A user GPIO equals a not connected (=GPIO_NONE) GPIO here
      sensor_type = GPIO_NONE;
    }
  }
  if (GPIO_NONE == sensor_type) { return out; }

  uint32_t sensor_name_idx = BGPIO(sensor_type);
  const char *sensor_names = kSensorNames;
  if (sensor_name_idx > GPIO_FIX_START) {
    sensor_name_idx = sensor_name_idx - GPIO_FIX_START -1;
    sensor_names = kSensorNamesFixed;
  }
  GetTextIndexed(out, out_size, sensor_name_idx, sensor_names);

  uint32_t nice_list_search = sensor_type & 0xFFE0;
  for (uint32_t j = 0; j < nitems(kGpioNiceList); j++) {
    uint32_t nls_idx = pgm_read_word(&kGpioNiceList[j]);
    if (((nls_idx & 0xFFE0) == nice_list_search) && ((nls_idx & 0x001F) > 0)) {
      snprintf_P(out, out_size, PSTR("%s%d"), out, (sensor_type & 0x001F) +1);
      break;
    }
  }

  return out;
}

/*-------------------------------------------------------------------------------------------*/

void GVHandlePinModes(void) {
  String jsonResponse = "["; // Start of JSON array
  bool firstEntry = true;    // Used to format the JSON array correctly

  for (int i = 0; i < MAX_GPIO_PIN; i++) {
    if (GV->pinmode[i] != GV_NOT_USED) {
      if (!firstEntry)
      {
        jsonResponse += ",";
      }
      firstEntry = false;
      jsonResponse += "{";
      jsonResponse += "\"pin\":\"" + String(i) + "\",";
      jsonResponse += "\"mode\":\"" + String(GV->pinmode[i]) + "\"";
      char gpio_label[32];
      if (strlen(GpioLabel(gpio_label, sizeof(gpio_label), i)) > 0) {
        jsonResponse += ",\"label\":\"" + String(gpio_label) + "\"";
      }

      jsonResponse += "}";
    }
  }
  jsonResponse += "]"; // End of JSON array
  GVWebserverSendJson(jsonResponse);
}

/*-------------------------------------------------------------------------------------------*/

void GVStartPinFunction(const char *pinFunction, String *json) {
  *json += "{\"name\":\"" + String(pinFunction) + "\",\"functions\":[";
}

void GVAddPinFunction(const char *pinName, int pin, String *json) {
  if (!json->endsWith("["))
  {
     *json += ",";
  }

  *json += "{\"function\":\"" + String(pinName) + "\",\"pin\":" + String(pin) + "}";
}

void GVHandlePinFunctions(void) {
  String jsonResponse = "{\"boardpinsfunction\":[";

  // ADC pins
  GVStartPinFunction("ADC", &jsonResponse);
  for (int i = 0; i < GV->ADCPinsCount; i++)
  {
    GVAddPinFunction("ADC", GV->ADCPins[i], &jsonResponse);
  }
  jsonResponse += "]}";

#ifdef ESP32
  // Touch pins
  jsonResponse += ",";
  GVStartPinFunction("Touch", &jsonResponse);
  for (int i = 0; i < GV->TouchPinsCount; i++)
  {
    GVAddPinFunction("Touch", GV->TouchPins[i], &jsonResponse);
  }
  jsonResponse += "]}";

#ifdef GPIOVIEWER_V4_SUPPORTS_GPIO_WAKEUP
  // Wakeup pins
  jsonResponse += ",";
  GVStartPinFunction("Wake-capable", &jsonResponse);
  for (int i = 0; i < MAX_GPIO_PIN; i++)
  {
    GVAddPinFunction("Wake-capable", GVisWakeCapablePin(i), &jsonResponse);
  }
  jsonResponse += "]}";
#endif  // GPIOVIEWER_V4_SUPPORTS_GPIO_WAKEUP
#endif  // ESP32

  jsonResponse += "]}";
  GVWebserverSendJson(jsonResponse);
}

/*********************************************************************************************/

void GVEventDisconnected(void) {
  if (GV->sse_ready) {
    AddLog(LOG_LEVEL_DEBUG, PSTR("IOV: Disconnected"));
  }
  GV->sse_ready = false;                                    // This just stops the event to be restarted by opening root page again
  GV->ticker.detach();
}

/*-------------------------------------------------------------------------------------------*/

void GVCloseEvent(void) {
  if (GV->WebServer && GVWebClient.connected()) {
    GVEventSend("{}", "close", millis());                   // Closes web page
    GVEventDisconnected();
  }
}

/*-------------------------------------------------------------------------------------------*/

//void GVEventSend(const char *message, const char *event=NULL, uint32_t id=0, uint32_t reconnect=0);
void GVEventSend(const char *message, const char *event, uint32_t id) {
  if (GVWebClient.connected()) {
    // generateEventMessage() in AsyncEventSource.cpp
//    GVWebClient.printf_P(PSTR("retry:1000\nid:%u\nevent:%s\ndata:%s\n\n"), id, event, message);
    GVWebClient.printf_P(PSTR("id:%u\nevent:%s\ndata:%s\n\n"), id, event, message);
    GV->eventsCount++;
#ifdef GV_DEBUG
//    AddLog(LOG_LEVEL_DEBUG, PSTR("IOV: GVEventSend id:%u, event:'%s', data:'%s'"), id, event, message);
#endif  // GV_DEBUG
  } else {
    GVEventDisconnected();
  }
}

/*********************************************************************************************/

#if ESP_ARDUINO_VERSION_MAJOR >= 4
bool GVcheckPinOwnership(void) {
  const auto owners = gpio_viewer_detail::readPinOwners<MAX_GPIO_PIN>();
  const auto now = millis();

  // Refresh periodically so clients also recover from a missed event.
  if (owners == GV->lastPinOwners && now - GV->lastPinOwnershipSent < 5000UL) {
    return false;
  }
  if (GV->eventsCount == 0) {
    return false;
  }

  GVEventSend(gpio_viewer_detail::pinOwnersJson(owners).c_str(), "pin-ownership", now);
  GV->lastPinOwners = owners;
  GV->lastPinOwnershipSent = now;
  return true;
}
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4

/*-------------------------------------------------------------------------------------------*/

void GVMonitorTask(void) {
  // Monitor GPIO Values
  if (GV->mutex) { return; }
  GV->mutex = true;

  uint32_t originalValue;
  uint32_t pintype;
  bool hasChanges = false;

  String jsonMessage = "{";
  for (uint32_t pin = 0; pin < MAX_GPIO_PIN; pin++) {
    int pinmode = GV_NOT_USED;
    int currentState = 0;

#ifdef ESP32
    // Read PWM GPIO
    int pwm_resolution = ledcReadDutyResolution(pin);
    if (pwm_resolution > 0) {
      pintype = GV_PWMPin;
      pinmode = GV_OUTPUT;
      originalValue = ledcRead2(pin);
      currentState = changeUIntScale(originalValue, 0, pwm_resolution, 0, 255);   // Bring back to 0..255
    }
#endif  // ESP32

#ifdef ESP8266
    // Read PWM GPIO
    int pwm_value = AnalogRead(pin);
    if (pwm_value > -1) {
      pintype = GV_PWMPin;
      pinmode = GV_OUTPUT;
      originalValue = pwm_value;
      currentState = changeUIntScale(originalValue, 0, Settings->pwm_range, 0, 255);  // Bring back to 0..255
    }
#endif  // ESP8266

#ifdef USE_ADC
    else if (AdcPin(pin)) {
      // Read Analog (ADC) GPIO
      pintype = GV_AnalogPin;
//      pinmode = GV_ANALOG;
      pinmode = GV_INPUT_PULLUP;  // See Note 20240506
/*
#ifdef ESP32
      originalValue = AdcRead(pin, 2);
#endif  // ESP32
#ifdef ESP8266
      // Fix exception 9 if using ticker - GV.sampling != 100 caused by delay(1) in AdcRead() (CallChain: (phy)pm_wakeup_init, (adc)test_tout, ets_timer_arm_new, delay, AdcRead, String6concat, MonitorTask)
      originalValue = (GV.sampling != 100) ? analogRead(pin) : AdcRead(pin, 1);
#endif  // ESP8266
*/
      originalValue = AdcRead1(pin);
      currentState = changeUIntScale(originalValue, 0, AdcRange(), 0, 255);   // Bring back to 0..255
    }
#endif  // USE_ADC

    else {
      // Read digital GPIO
      int value = digitalRead(pin);
      originalValue = value;
      if (value == 1) {
        currentState = 256;
//      } else {
//        currentState = 0;
      }
      pintype = GV_DigitalPin;
      pinmode = GetPinMode(pin);
    }

    if (GV->init_done) {
      uint32_t pin_type = GetPin(pin) / 32;
      GV->lastPinStates[pin] = (pin_type != GPIO_NONE) ? -1 : originalValue;  // During init provide configured GPIOs fixing slow browsers
    }
    if (originalValue != GV->lastPinStates[pin]) { 
      GV->pinmode[pin] = pinmode;
      if (hasChanges) { jsonMessage += ","; }
      jsonMessage += "\"" + String(pin) + "\":{\"s\":" + currentState + ",\"v\":" + originalValue + ",\"t\":" + pintype + "}";
      GV->lastPinStates[pin] = originalValue;
      hasChanges = true;
    }
  }
  jsonMessage += "}";
  if (hasChanges) {
    GVEventSend(jsonMessage.c_str(), "gpio-state", millis());
  }

#if ESP_ARDUINO_VERSION_MAJOR >= 4
  if (GVcheckPinOwnership()) {
    hasChanges = true;
  }
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4

  if (GV->init_done) {
    GV->init_done--;
  }

  uint32_t heap = ESP_getFreeHeap();
  if (heap != GV->freeHeap) {
    // Send freeHeap
    GV->freeHeap = heap;
    char temp[20];
    snprintf_P(temp, sizeof(temp), PSTR("%d KB"), heap / 1024);
    GVEventSend(temp, "free_heap", millis());
    hasChanges = true;
  }

#ifdef ESP32
  if (UsePSRAM()) {
    // Send freePsram
    uint32_t psram = ESP.getFreePsram();
    if (psram != GV->freePSRAM) {
      GV->freePSRAM = psram;
      char temp[20];
      snprintf_P(temp, sizeof(temp), PSTR("%d KB"), psram / 1024);
      GVEventSend(temp, "free_psram", millis());
      hasChanges = true;
    }
  }
#endif  // ESP32

  if (!hasChanges) {
    // Send freeHeap as keepAlive
    uint32_t last_sent = millis() - GV->lastSentWithNoActivity;
    if (last_sent > GV_KEEP_ALIVE) {
      // No activity, resending for pulse
      char temp[20];
      snprintf_P(temp, sizeof(temp), PSTR("%d KB"), heap / 1024);
      GVEventSend(temp, "free_heap", millis());
      GV->lastSentWithNoActivity = millis();
    }
  } else {
    GV->lastSentWithNoActivity = millis();
  }

  GV->mutex = false;
}

/*********************************************************************************************\
 * Commands
\*********************************************************************************************/

const char kGVCommands[] PROGMEM = "GV|"   // Prefix
  "Viewer|Sampling|Port|Url";

void (* const GVCommand[])(void) PROGMEM = {
  &CmndGvViewer, &CmndGvSampling, &CmndGvPort, &CmndGvUrl };

void CmndGvViewer(void) {
  /* GvViewer    - Show current viewer state
     GvViewer 0  - Turn viewer off
     GvViewer 1  - Turn viewer on
     GvViewer 2  - Toggle viewer state
  */
  if (!GVInit()) { return; }
  if ((XdrvMailbox.payload >= 0) && (XdrvMailbox.payload <= 2)) {
    uint32_t state = XdrvMailbox.payload;
    if (2 == state) {                      // Toggle
      state = (GV->WebServer == nullptr) ^1;
    }
    if (state) {                           // On
      GVBegin();
    } else {                               // Off
      GVCloseEvent();                      // Stop current updates
      GVStop();
    }
  }
  if (GV->WebServer) {
    Response_P(PSTR("{\"%s\":\"Active on http://%s:%d/\"}"), XdrvMailbox.command, NetworkAddress().toString().c_str(), GV->port);
  } else {
    ResponseCmndChar_P(PSTR("Stopped"));
  }
}

void CmndGvSampling(void) {
  /* GvSampling             - Show current sampling interval
     GvSampling 1           - Set default sampling interval
     GvSampling 20 .. 1000  - Set sampling interval
  */
  if (!GVInit()) { return; }
  if ((SC_DEFAULT == XdrvMailbox.payload) || ((XdrvMailbox.payload >= 20) && (XdrvMailbox.payload <= 1000))) {
    GVCloseEvent();                        // Stop current updates
    GV->sampling = (SC_DEFAULT == XdrvMailbox.payload) ? GV_SAMPLING_INTERVAL : XdrvMailbox.payload;  // 20 - 1000 milliseconds
  }
  ResponseCmndNumber(GV->sampling);
}

void CmndGvPort(void) {
  /* GvPort      - Show current port
     GvPort 1    - Select default port
     GvPort 5557 - Set port
  */
  if (!GVInit()) { return; }
  if ((XdrvMailbox.payload > 0) && (XdrvMailbox.payload < 65536)) {
    GVCloseEvent();                        // Stop current updates
    GV->port = (SC_DEFAULT == XdrvMailbox.payload) ? GV_PORT : XdrvMailbox.payload;
  }
  ResponseCmndNumber(GV->port);
}

void CmndGvUrl(void) {
  /* GvUrl       - Show current url
     GvUrl 1     - Select default url
     GvUrl https://thelastoutpostworkshop.github.io/microcontroller_devkit/gpio_viewer_1_5/
  */
  if (!GVInit()) { return; }
  if (XdrvMailbox.data_len > 0) {
    GVCloseEvent();                        // Stop current updates
    GV->baseUrl = (SC_DEFAULT == XdrvMailbox.payload) ? GV_BASE_URL : XdrvMailbox.data;
  }
  ResponseCmndChar(GV->baseUrl.c_str());
}

/*********************************************************************************************\
 * GUI
\*********************************************************************************************/
#ifdef USE_WEBSERVER
#define WEB_HANDLE_GV "gv"

const char HTTP_BTN_MENU_GV[] PROGMEM =
  "<p></p><form action='" WEB_HANDLE_GV "' method='get' target='_blank'><button>" D_GPIO_VIEWER "</button></form>";

void GVSetupAndStart(void) {
  if (!HttpCheckPriviledgedAccess()) { return; }

  AddLog(LOG_LEVEL_DEBUG, PSTR(D_LOG_HTTP D_GPIO_VIEWER));

  if (!GVInit()) { return; }
  GVBegin();                               // Start WebServer

  char redirect[100];
  snprintf_P(redirect, sizeof(redirect), PSTR("http://%s:%d/"), NetworkAddress().toString().c_str(), GV->port);
  Webserver->sendHeader(F("Location"), redirect);
  Webserver->send(303);
}
#endif  // USE_WEBSERVER

/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv121(uint32_t function) {
  bool result = false;

  switch (function) {
    case FUNC_COMMAND:
      result = DecodeCommand(kGVCommands, GVCommand);
      break;
#ifdef USE_WEBSERVER
    case FUNC_WEB_ADD_MANAGEMENT_BUTTON:
      if (XdrvMailbox.index) {
        XdrvMailbox.index++;
      } else {
        WSContentSend_PD(HTTP_BTN_MENU_GV);
      }
      break;
    case FUNC_WEB_ADD_HANDLER:
      WebServer_on(PSTR("/" WEB_HANDLE_GV), GVSetupAndStart);
      break;
#endif  // USE_WEBSERVER
  }
  if (GV && (GV->WebServer)) {
    switch (function) {
      case FUNC_LOOP:
        GV->WebServer->handleClient();
        break;
      case FUNC_EVERY_100_MSECOND:
        if (GV->sse_ready && (100 == GV->sampling)) {
          GVMonitorTask();
        }
        break;
      case FUNC_SAVE_BEFORE_RESTART:
        GVCloseEvent();                    // Stop current updates
        break;
      case FUNC_ACTIVE:
        result = true;
        break;
    }
  }
  return result;
}

#endif  // USE_GPIO_VIEWER
