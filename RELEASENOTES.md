<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./tools/logo/TASMOTA_FullLogo_Vector_White.svg">
  <img alt="Logo" src="./tools/logo/TASMOTA_FullLogo_Vector.svg" align="right" height="76">
</picture>

# RELEASE NOTES

## Migration Information

**This version removes support for direct migration from versions before v9.1.0 (Imogen)**

See [migration path](https://tasmota.github.io/docs/Upgrading#migration-path) for instructions how to migrate to a major version.

**Do not upgrade from minimal to minimal version. It will most likely fail at some point and will require flashing via serial.** If you do have to use minimal versions, always OTA to a full version of the same release before applying next minimal version.

Pay attention to the following version breaks due to dynamic settings updates:

1. Migrate to **Sonoff-Tasmota 3.9.x**
2. Migrate to **Sonoff-Tasmota 4.x**
3. Migrate to **Sonoff-Tasmota 5.14** (http://ota.tasmota.com/tasmota/release_5.14.0/sonoff.bin) - NOTICE underscore as a dash is not supported in older versions
4. Migrate to **Sonoff-Tasmota 6.7.1** (http://ota.tasmota.com/tasmota/release_6.7.1/sonoff.bin) - NOTICE underscore as a dash is not supported in older versions
5. Migrate to **Tasmota 7.2.0** (http://ota.tasmota.com/tasmota/release-7.2.0/tasmota.bin)

--- Major change in parameter storage layout ---

6. Migrate to **Tasmota 8.5.1** (http://ota.tasmota.com/tasmota/release-8.5.1/tasmota.bin)

--- Major change in internal GPIO function representation ---

7. Migrate to **Tasmota 9.1** (http://ota.tasmota.com/tasmota/release-9.1.0/tasmota.bin.gz)
8. Upgrade to **latest release** (http://ota.tasmota.com/tasmota/release/tasmota.bin.gz)

While fallback or downgrading is common practice it was never supported due to Settings additions or changes in newer releases. Starting with release **v9.1.0 Imogen** the internal GPIO function representation has changed in such a way that fallback is only possible to the latest GPIO configuration before installing **v9.1.0**.

## Supported Core versions

This release will be supported from ESP8266/Arduino library Core version **2.7.8** due to reported security and stability issues on previous Core version. This will also support gzipped binaries.

This release will be supported from ESP32/Arduino library Core version **v3.3.12**.

Support of ESP8266 Core versions before 2.7.8 and ESP32 Core versions before v3.3.12 have been removed.

## Initial configuration tools

For initial configuration this release supports Webserver based **WifiManager** or **Serial** based command interface.

## Initial installation

Easy initial installation of Tasmota can be performed using the [Tasmota WebInstaller](https://tasmota.github.io/install/).

## Provided Binary Downloads

### ESP8266 or ESP8285 based
The following binary downloads have been compiled with ESP8266/Arduino library core version **2.7.8**.

- **tasmota.bin** = The Tasmota version with most drivers for 1M+ flash. **RECOMMENDED RELEASE BINARY**
- **tasmota-4M.bin** = The Tasmota version with most drivers and filesystem for 4M+ flash.
- **tasmota-AD.bin** to **tasmota-VN.bin** = The Tasmota version in different languages for 1M+ flash.
- **tasmota-lite.bin** = The Lite version without most drivers and sensors for 1M+ flash.
- **tasmota-knx.bin** = The Knx version without some features but adds KNX support for 1M+ flash.
- **tasmota-sensors.bin** = The Sensors version adds more useful sensors for 1M+ flash.
- **tasmota-ir.bin** = The InfraRed Receiver and transmitter version allowing all available protocols provided by library IRremoteESP8266 but without most other features for 1M+ flash.
- **tasmota-display.bin** = The Display version without Energy Monitoring but adds display support for 1M+ flash.
- **tasmota-zbbridge.bin** = The dedicated Sonoff Zigbee Bridge version for 2M+ flash.
- **tasmota-zigbee.bin** = The dedicated cc25xx Zigbee Bridge version for 4M+ flash.

Above binaries are also available as gzipped version allowing faster uploads.

Latest released binaries can be downloaded from
- https://github.com/arendst/Tasmota-firmware/tree/firmware/release-firmware
- http://ota.tasmota.com/tasmota/release

Historical binaries can be downloaded from
- http://ota.tasmota.com/tasmota/release-16.1.0

The latter links can be used for OTA upgrades too like ``OtaUrl http://ota.tasmota.com/tasmota/release/tasmota.bin.gz``

### ESP32, ESP32-C2, ESP32-C3, ESP32-C5, ESP32-C6, ESP32-C61, ESP32-P4, ESP32-P4R3, ESP32-S2, ESP32-S3 and ESP32-S31 based
The following binary downloads have been compiled with ESP32/Arduino library core version **v3.3.12**.

- **tasmota32.bin** = The Tasmota version with most drivers including additional sensors and KNX for 4M+ flash.  **RECOMMENDED RELEASE BINARY**
- **tasmota32solo1.bin** = The Tasmota version with most drivers including additional sensors and KNX for single core ESP32 and 4M+ flash.
- **tasmota32c2.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-C2 with serial and 4M+ flash.
- **tasmota32c3.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-C3 with USB HWCDC and fallback to serial and 4M+ flash.
- **tasmota32c5.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-C5 with USB HWCDC and fallback to serial and 4M+ flash.
- **tasmota32c6.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-C6 with USB HWCDC and fallback to serial and 4M+ flash.
- **tasmota32c61.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-C61 with USB HWCDC and fallback to serial and 4M+ flash.
- **tasmota32p4.bin** = The Tasmota version with most drivers including additional sensors and KNX for first generation ESP32-P4 with USB HWCDC and fallback to serial and 4M+ flash.
- **tasmota32p4r3.bin** = The Tasmota version with most drivers including additional sensors and KNX for new generation ESP32-P4 with USB HWCDC and fallback to serial and 4M+ flash.
- **tasmota32s2.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-S2 with serial and 4M+ flash.
- **tasmota32s2cdc.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-S2 with serial over embedded USB CDC only and 4M+ flash.
- **tasmota32s3.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-S3 with USB HWCDC and fallback to serial and 4M+ flash.
- **tasmota32-AD.bin** to **tasmota32-VN.bin** = The Tasmota version in different languages for 4M+ flash.
- **tasmota32-bluetooth.bin** = The Bluetooth version adds BLE support for 4M+ flash.
- **tasmota32-display.bin** = The Display version without Energy Monitoring but adds display support for 4M+ flash.
- **tasmota32-ir.bin** = The InfraRed Receiver and transmitter version allowing all available protocols provided by library IRremoteESP8266 but without most other features for 4M+ flash.
- **tasmota32-lvgl.bin** = The LVGL version adds Light and Versatile Graphics Library (LVGL) display support for 4M+ flash.
- **tasmota32-nspanel.bin** = The Sonoff NSPanel Smart Scene Wall Switch version with HASPmota display support.
- **tasmota32-webcam.bin** = The Webcam version adds webcam support for 4M+ flash.
- **tasmota32-zbbridgepro.bin** - The Sonoff Zigbee Bridge Pro version with CC2652P firmware load support.

The following binary download has been compiled with ESP32/Arduino library core version **v4.0.0**.
- **tasmota32s31.bin** = The Tasmota version with most drivers including additional sensors and KNX for ESP32-S31 with USB HWCDC and fallback to serial and 4M+ flash.

Latest released binaries can be downloaded from
- https://github.com/arendst/Tasmota-firmware/tree/firmware/release-firmware
- https://ota.tasmota.com/tasmota32/release

Historical binaries can be downloaded from
- https://ota.tasmota.com/tasmota32/release-16.1.0

The latter links can be used for OTA upgrades too like ``OtaUrl https://ota.tasmota.com/tasmota32/release/tasmota32.bin``

## Additional information

[List](MODULES.md) of embedded modules.

[Complete list](BUILDS.md) of available feature and sensors.

## Changelog v16.1.0.2
### Added
- Command `TCPStatus` to report TCP bridge listener and client state [#25492](https://github.com/arendst/Tasmota/issues/25492)
- Command `EthSpiFreq 0..63` to set SPI Ethernet clock in MHz, 0 = default 20MHz [#25449](https://github.com/arendst/Tasmota/issues/25449)
- Command `DisplayChar` for HD44780 LCD and MAX7219 8x8 matrix custom characters [#25497](https://github.com/arendst/Tasmota/issues/25497) and [#25502](https://github.com/arendst/Tasmota/issues/25502)
- Support for commands `FriendlyNames9` to `FriendlyName32` (persistent if filesystem is present)
- Support for SONOFF Dongle-M profile using Tasmota32 and Autoconf [#25493](https://github.com/arendst/Tasmota/issues/25493)
- Support for PCA9538 8-bit I/O expander to xdrv_69 [#25426](https://github.com/arendst/Tasmota/issues/25426)
- Show AP number and SSID in WiFi connect failure messages [#25530](https://github.com/arendst/Tasmota/issues/25530)
- KNX an optional Read flag for relay status group addresses [#25481](https://github.com/arendst/Tasmota/issues/25481)
- LoRa command `LoRaOption6 1` to receive with inverted IQ (LoRaWan end device downlinks) [#25448](https://github.com/arendst/Tasmota/issues/25448)
- LoRaWan bridge EU433 region with commands `LoRaConfig 31` and `LoRaConfig 32` [#25447](https://github.com/arendst/Tasmota/issues/25447)
- Berry `spi` module [#25359](https://github.com/arendst/Tasmota/issues/25359)
- Berry `light.scheme()` to get or set the light scheme [#25503](https://github.com/arendst/Tasmota/issues/25503)
- Berry `crypto.AES_GCM` AAD support for tag verification [#25528](https://github.com/arendst/Tasmota/issues/25528)

### Breaking Changed

### Changed
- VID6608 library from v1.2 to v1.3 fixing several craches using RMT [#25436](https://github.com/arendst/Tasmota/issues/25436)
- LVGL library from v9.6.0 to v9.6.1 [#25444](https://github.com/arendst/Tasmota/issues/25444)
- Support for persistent commands `WebButton16` to `WebButton32` if filesystem is present
- JsonParser safely handle malformed and deeply nested JSON [#25473](https://github.com/arendst/Tasmota/issues/25473)
- Skip WiFi restart on failure while Ethernet has link and IP [#25522](https://github.com/arendst/Tasmota/issues/25522)
- RTC wrong `#define USE_RX8030` into `#define USE_RX8130`
- Optional `#define WIFI_NO_RESTART_ON_ETHERNET` to prevent restart when wifi not conigured and ethernet working [#25522](https://github.com/arendst/Tasmota/issues/25522)
- Allocate shutter data only if enabled and fix saved relay of shutter 1 [#25500](https://github.com/arendst/Tasmota/issues/25500)
- Allocate TuyaMCU data only when used and fix level index [#25512](https://github.com/arendst/Tasmota/issues/25512)
- Allocate KNX data only when used [#25511](https://github.com/arendst/Tasmota/issues/25511)
- Streaming STORE-only UFS ZIP backup and restore [#25452](https://github.com/arendst/Tasmota/issues/25452)
- ESP8266 reduce flash and IRAM usage [#25474](https://github.com/arendst/Tasmota/issues/25474)
- ESP8266 reduce flash usage up to 9k with optional drivers [#25546](https://github.com/arendst/Tasmota/issues/25546)
- ESP8266 double to float math [#25478](https://github.com/arendst/Tasmota/issues/25478)
- ESP32 reduce flash usage by about 22k [#25544](https://github.com/arendst/Tasmota/issues/25544)
- ESP32 use integer math for the WS2812 gradient range [#25479](https://github.com/arendst/Tasmota/issues/25479)
- ESP32 reduce flash and IRAM usage [#25501](https://github.com/arendst/Tasmota/issues/25501)
- EQ3-TRV reduce RAM/heap usage and improve bounds safety [#25477](https://github.com/arendst/Tasmota/issues/25477)

### Fixed
- Command `AdcGpio` storing wrong parameters on ESP8266 [#25460](https://github.com/arendst/Tasmota/issues/25460)
- Command `Power0 2` is switching an interlocked relay on before the other is off [#25431](https://github.com/arendst/Tasmota/issues/25431)
- Missing command arguments read as the last one given [#25462](https://github.com/arendst/Tasmota/issues/25462)
- WiFi shutdown when network is already down [#25430](https://github.com/arendst/Tasmota/issues/25430)
- Discovery relay function order [#25440](https://github.com/arendst/Tasmota/issues/25440)
- Buffers for `ArgV()` one byte too small [#25466](https://github.com/arendst/Tasmota/issues/25466)
- Potential memory corruption in Modbus [#25542](https://github.com/arendst/Tasmota/issues/25542)
- Too small command buffers in INA219, TM1650 and LD2402 [#25470](https://github.com/arendst/Tasmota/issues/25470)
- Unauthenticated UFS file read via Scripter [#25543](https://github.com/arendst/Tasmota/issues/25543)
- Unauthenticated UDP stack overflow [#25545](https://github.com/arendst/Tasmota/issues/25545)
- ADC joystick divide by zero [#25459](https://github.com/arendst/Tasmota/issues/25459)
- WebUI bug in root actions and Referer validation for mDNS hostnames and custom ports [#25514](https://github.com/arendst/Tasmota/issues/25514)
- Dew point, heat index and absolute humidity with `SetOption8 1` [#25540](https://github.com/arendst/Tasmota/issues/25540)
- Temperature conversions [#25551](https://github.com/arendst/Tasmota/issues/25551)
- RX8010/RX8130 RTC register order [#25531](https://github.com/arendst/Tasmota/issues/25531)
- DS18x20 alias storage after sensor reconfiguration [#25465](https://github.com/arendst/Tasmota/issues/25465)
- DS18x20 initialization with non-contiguous bus indices [#25467](https://github.com/arendst/Tasmota/issues/25467)
- DS18x20 handling of failed bus resets and invalid scratchpads [#25469](https://github.com/arendst/Tasmota/issues/25469)
- DS18x20 ESP32 read retry counter overflow [#25468](https://github.com/arendst/Tasmota/issues/25468)
- DS18x20 ESP32 ROM sorting and cached temperature lookup [#25495](https://github.com/arendst/Tasmota/issues/25495)
- MCP23xxx array bounds and memory safety [#25453](https://github.com/arendst/Tasmota/issues/25453)
- MCP23xxx device detection and input polarity initialization [#25454](https://github.com/arendst/Tasmota/issues/25454)
- MCP23xxx prevent false input states on I2C read failure [#25456](https://github.com/arendst/Tasmota/issues/25456)
- MCP23xxx GPIO validation, register updates and SPI device detection [#25461](https://github.com/arendst/Tasmota/issues/25461)
- ADS1115 minor optimization and issue fix [#25527](https://github.com/arendst/Tasmota/issues/25527)
- Shutter command lost while another one waits for the motor to stop [25486](https://github.com/arendst/Tasmota/issues/25486)
- Hue crash in `HueNotImplemented()` [#25445](https://github.com/arendst/Tasmota/issues/25445)
- Hue emulation for split RGB/white lights (SetOption37 128) [#25471](https://github.com/arendst/Tasmota/issues/25471)
- KNX relay readback after power restoration [#25472](https://github.com/arendst/Tasmota/issues/25472)
- HRG15 stops reporting data some minutes after a restart [#25422](https://github.com/arendst/Tasmota/issues/25422)
- TuyaMCU out-of-bounds causes boot loop and module reset, regression from v16.0.0.2 [#25489](https://github.com/arendst/Tasmota/issues/25489)
- TuyaMCU `TuyaEnumList 1,1` overwrites Relay1 mapping (fnId 11/dpId 1), regression from v16.0.0.2 [#25490](https://github.com/arendst/Tasmota/issues/25490)
- Shutter relay stays on after a restart during a movement [#25487](https://github.com/arendst/Tasmota/issues/25487)
- iFan03 relay 2 stays on after a change from speed 1 to 3 [#25488](https://github.com/arendst/Tasmota/issues/25488)
- LoRa RadioLib SX126x/SX127x driver memory leak on every radio re-init (after each LoRaWan RX2 downlink) [#25450](https://github.com/arendst/Tasmota/issues/25450)
- LoRa RadioLib SX127x driver dropping LoRaWan downlinks (no payload CRC) when receiving with inverted IQ [#25448](https://github.com/arendst/Tasmota/issues/25448)
- ESP8266 MQTT late CONNECT after timeout taking over the newer session [#25458](https://github.com/arendst/Tasmota/issues/25458)
- ESP8266 TLS crash on `br_ec_keygen()` [#25535](https://github.com/arendst/Tasmota/issues/25535)
- ESP8266 PipSolar compilation and flash string access [#25547](https://github.com/arendst/Tasmota/issues/25547)
- ESP32 `GlobalTemp` taking the internal temperature from stale sensor data with `SetOption146 1` [#25552](https://github.com/arendst/Tasmota/issues/25552)
- ESP32 USB CDC/JTAG serial port missing after power on until several resets [#25507](https://github.com/arendst/Tasmota/issues/25507)
- ESP32 compile with idf 6.x based framework and warnings with newer toolchain [#25442](https://github.com/arendst/Tasmota/issues/25442)
- ESP32 SPI transactions compatible with uDisplay async DMA (SD card, Berry `spi`, display commands) [#25475](https://github.com/arendst/Tasmota/issues/25475)
- ESP32-P4 CSI webcam WebRTC crash on malformed DTLS handshake and missing web password check on offer [#25515](https://github.com/arendst/Tasmota/issues/25515)
- Berry security fixes [#25536](https://github.com/arendst/Tasmota/issues/25536)
- Berry TFLite crash in esp_nn int8 softmax from uninitialized scratch buffer index [#25410](https://github.com/arendst/Tasmota/issues/25410)
- Berry `Leds.push_pixels_buffer_argb()` colors turning grey at low brightness [#25526](https://github.com/arendst/Tasmota/issues/25526)




### Removed
