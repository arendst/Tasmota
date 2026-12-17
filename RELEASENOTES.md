<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./tools/logo/TASMOTA_FullLogo_Vector_White.svg">
  <img alt="Logo" src="./tools/logo/TASMOTA_FullLogo_Vector.svg" align="right" height="76">
</picture>

# RELEASE NOTES

## Migration Information

**This version removes support for direct migration from versions before v8.1.0 (Doris)**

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

## Changelog v16.1.0 Tim
### Added
- Support for ESP32-S31
- Support for MCP41U83 10-bit digital potentiometer [#25397](https://github.com/arendst/Tasmota/issues/25397)
- Command `VRelay <0..32>` to add virtual relays to be used by rules, scripts, berry as trigger [#25380](https://github.com/arendst/Tasmota/issues/25380)
- Heap Map optional feature fur detailed memory usage at boot [#25186](https://github.com/arendst/Tasmota/issues/25186)
- Device location and local pose with commands `Location`, `LocationRot`, `LocationScale`, `LocationClear` and `SetOption166` stored as JSON in file system or packed in ESP8266 settings [#25244](https://github.com/arendst/Tasmota/issues/25244)
- BME680 IAQ (air quality index) to BMP sensor driver [#25175](https://github.com/arendst/Tasmota/issues/25175)
- SPS30 serial protocol (SHDLC) if enabled with `#define USE_SPS30_SHDLC`, disabled by default [#25326](https://github.com/arendst/Tasmota/issues/25326)
- TuyaMCU pace outgoing frames so the MCU is never written to back-to-back [#25151](https://github.com/arendst/Tasmota/issues/25151)
- Extend command `GPIO` with more different display options
- MQTT optional FileDownload and FileUpload transferring a file system file (`#define USE_UFILESYS_MQTT`) [#25278](https://github.com/arendst/Tasmota/issues/25278)
- MQTT OTA FileUpload to minimal/saveboot if enabled with `#define USE_MQTT_FILE_MINIMAL`, disabled by default [#25399](https://github.com/arendst/Tasmota/issues/25399)
- GPIOViewer labels to GPIOs using web app v2.3.4 [#25257](https://github.com/arendst/Tasmota/issues/25257)
- IR receive optional check every loop (`#define IR_RCV_IN_LOOP`)  and configurable save buffer (`#define IR_FULL_RCV_SAVE_BUFFER`) [#25268](https://github.com/arendst/Tasmota/issues/25268)
- uDisplay support for SPI QSPI displays [#25156](https://github.com/arendst/Tasmota/issues/25156)
- ESP8266 command `UfsServe` support if enabled with `#define UFILESYS_STATIC_SERVING`, disabled by default [#25401](https://github.com/arendst/Tasmota/issues/25401)
- ESP8266 WebUI HTTP/1.1 keep-alive with `#define USE_WEBSERVER_KEEPALIVE`, disabled by default [#25363](https://github.com/arendst/Tasmota/issues/25363)
- TasMesh keep known nodes reachable when MeshBroker is run again [#25352](https://github.com/arendst/Tasmota/issues/25352)
- Range Extender allow Ethernet as the uplink on ESP32, add command `RgxEthernet 0/1` [#25354](https://github.com/arendst/Tasmota/issues/25354)
- Optional filesystem favicon `/favicon.ico` with `#define USE_CUSTOM_FAVICON` [#25385](https://github.com/arendst/Tasmota/issues/25385)
- Zigbee support EZSP V13 [#25225](https://github.com/arendst/Tasmota/issues/25225)
- TLS support for SHA384 and Letsencrypt Root X2 CA [#25302](https://github.com/arendst/Tasmota/issues/25302)
- TLS handshake timeout configurable [#25309](https://github.com/arendst/Tasmota/issues/25309)
- BLE timeout and eQ3 TRV enhancements [#25173](https://github.com/arendst/Tasmota/issues/25173)
- Support MAC OUI wildcard for command MI32Keys in case multiple devices use same bindkey like IoTorero: `mi32keys 0C3D5EFFFFFF=48656c6c6f204254486f6d65210d0a00`
- LVGL add logging before crash when heap allocation fails [#25170](https://github.com/arendst/Tasmota/issues/25170)
- LVGL/HASPmota visual touch pointer (dot under finger) [#25158](https://github.com/arendst/Tasmota/issues/25158)
- Berry `tasmota.wakeup_cause()` mapped to `esp_sleep_get_wakeup_cause()` [#25251](https://github.com/arendst/Tasmota/issues/25251)
- Berry `crypto.SHA384` hash class [#25311](https://github.com/arendst/Tasmota/issues/25311)
- Berry `ULP.uart_init()` to configure the LP UART on ESP32-C6 [#25408](https://github.com/arendst/Tasmota/issues/25408)
- Matter Boolean State StateChange event for Contact, Rain and Water Leak sensors [#25286](https://github.com/arendst/Tasmota/issues/25286)
- Matter Doorbell (0x0148) device type mapped to a Button, with fabric-scoped Binding storage (Chime client not yet implemented) [#25187](https://github.com/arendst/Tasmota/issues/25187)
- Matter `MtrUpdate` accepts values with units for Temperature, Humidity, Pressure, Illuminance and HVAC [#25322](https://github.com/arendst/Tasmota/issues/25322)

### Breaking Changed
- Reduce max number of ZCDimmer PWM channels to 5 due to allocated persistent data size [#25222](https://github.com/arendst/Tasmota/issues/25222)
- BTHome un-reverse MAC address usage for command `MI32Keys` to make it consistent
- Matter lights Level Control MinLevel 1 and On/Off behavior aligned with Matter 1.6.1 [#25279](https://github.com/arendst/Tasmota/issues/25279)

### Changed
- ESP8266 platform update from 2026.09.00 to 2026.12.00 [#25395](https://github.com/arendst/Tasmota/issues/25395)
- ESP32 Platform from 2026.09.50 to 2026.12.50, Framework (Arduino Core) from v3.3.12 to v3.3.12-3 and IDF v5.5.5 [#25395](https://github.com/arendst/Tasmota/issues/25395)
- JPEGDEC library from v1.8.4 to v1.8.5 [#25282](https://github.com/arendst/Tasmota/issues/25282)
- GPIOViewer from v1.7.0 to v1.8.0
- GPIO pin definitions for new camera models
- Modify command args in settings.json for upload port
- OTA give up on a stalled OTA after 30s, not 300 reads [#25177](https://github.com/arendst/Tasmota/issues/25177)
- ADS1115 optimized driver and removed extensive waiting. [#25405](https://github.com/arendst/Tasmota/issues/25405)
- WiFi retry restart user configurable with `#define WIFI_MAX_RETRY_RESTART`, default is 100 [#25412](https://github.com/arendst/Tasmota/issues/25412)
- HttpClientLight keep read timeouts longer than 65s [#25180](https://github.com/arendst/Tasmota/issues/25180)
- GUI allow `;` or `{` in a password saved from the settings page [#25184](https://github.com/arendst/Tasmota/issues/25184)
- Refactor JPEG size retrieval function [#25226](https://github.com/arendst/Tasmota/issues/25226)
- OpenTherm use RMT on ESP32, add command `ot_report` [#25254](https://github.com/arendst/Tasmota/issues/25254)
- MiEL HVAC temperatures below 0 C wrapping to about 127 C [#25368](https://github.com/arendst/Tasmota/issues/25368)
- LoRa put radio into sleep before DeepSleep [#25417](https://github.com/arendst/Tasmota/issues/25417)
- ESP32 make ntp poll asynchronous [#25411](https://github.com/arendst/Tasmota/issues/25411)
- ESP32 compile NimBLE lib only when needed [#25330](https://github.com/arendst/Tasmota/issues/25330)
- ESP32 web login uses own Basic auth instead Arduino [#25210](https://github.com/arendst/Tasmota/issues/25210)
- Allow larger AsyncHttpClientLight response bodies [#25291](https://github.com/arendst/Tasmota/issues/25291)
- Zigbee serial receive buffer size user configurable with `#define ZIGBEE_SERIAL_RX_BUFFER`, default is 256 [#25413](https://github.com/arendst/Tasmota/issues/25413)
- BLE start without a network connection user configurable with `#define BLE_ESP32_NO_NETWORK_START_SEC`, disabled by default [#25414](https://github.com/arendst/Tasmota/issues/25414)
- BLE improve scan state handling and command responses [#25378](https://github.com/arendst/Tasmota/issues/25378)
- BLE EQ3-TRV avoid sending of empty status [#25182](https://github.com/arendst/Tasmota/issues/25182)
- BLE EQ3-TRV handle button and wheel events [#25358](https://github.com/arendst/Tasmota/issues/25358)
- BLE EQ3-TRV publish button and wheel events [#25379](https://github.com/arendst/Tasmota/issues/25379)
- Matter cluster and device type revisions aligned with Matter 1.6.1, fixed ReachableChanged for MQTT [#25292](https://github.com/arendst/Tasmota/issues/25292)

### Fixed
- Security issues caused by buffer overflows
- OTA and file upload security issue
- Function `subStr()` possible buffer overflow
- Rules MQTT event exception on `Subscribe` or `Unsubscribe`
- TuyaV1 and TuyaV2 out-of-bounds accessing `tuya_fnid_map[]` [#25222](https://github.com/arendst/Tasmota/issues/25222)
- QPC settings erase did not remove LastKnownGood file
- Boot loop when using a literal WIFI_DEFAULT_HOSTNAME [#25205](https://github.com/arendst/Tasmota/issues/25205)
- Configure Wi-Fi page hang when the Wi-Fi scan cannot start [#25267](https://github.com/arendst/Tasmota/issues/25267)
- WifiManager name the setup AP as it is turned on [#25169](https://github.com/arendst/Tasmota/issues/25169)
- MQTT 3.1.1 connection kept open after a short TCP write, causing broker `malformed packet` [#25364](https://github.com/arendst/Tasmota/issues/25364)
- MQTT connect waiting the full `MqttTimeout` after a short CONNECT write [#25387](https://github.com/arendst/Tasmota/issues/25387)
- WebUI incomplete or corrupt HTTP responses after a short TCP write [#25335](https://github.com/arendst/Tasmota/issues/25335)
- WebUI upload refused after a previous upload was cut off [#25367](https://github.com/arendst/Tasmota/issues/25367)
- CommandsReady() with USE_UFILESYS enabled [#25404](https://github.com/arendst/Tasmota/issues/25404)
- Filelog correct filesystem use and checks if both flash and SDCard is present [#25208](https://github.com/arendst/Tasmota/issues/25208)
- SDCard detection on systems using berry to control SDCard power supply [#25208](https://github.com/arendst/Tasmota/issues/25208)
- VEML7700 lux/white rounding, add new command [#25150](https://github.com/arendst/Tasmota/issues/25150)
- MPR121 sizeof [#25203](https://github.com/arendst/Tasmota/issues/25203)
- AHT20/AHT30 stale readings when used with deep sleep, with optional `#define USE_AHT_DIAG` [#25258](https://github.com/arendst/Tasmota/issues/25258)
- PAJ7620 gesture sensor not being detected after a cold boot (power-up) [#25388](https://github.com/arendst/Tasmota/issues/25388)
- PCF8574 Mode 1 out-of-bounds access and configuration handling [#25390](https://github.com/arendst/Tasmota/issues/25390)
- Flowratemeter usage on ESP32 [#25334](https://github.com/arendst/Tasmota/issues/25334)
- OpenTherm no silent cooldown after a lost connection (default 0) [#25296](https://github.com/arendst/Tasmota/issues/25296)
- Thermostat divide by zero in ramp-up gradient [#25409](https://github.com/arendst/Tasmota/issues/25409)
- SML ESP8266 serial mode [#25201](https://github.com/arendst/Tasmota/issues/25201)
- SML ESP32 memory leak when serial mode is changed with sml(-1 ...) [#25327](https://github.com/arendst/Tasmota/issues/25327)
- Ping result lost when a rule starts a ping from a Ping result [#25403](https://github.com/arendst/Tasmota/issues/25403)
- LoRaWan bridge deaf radio after downlinks and rejected rejoin due to repeated JoinNonce [#25407](https://github.com/arendst/Tasmota/issues/25407)
- TasMesh and WizMote ESP-NOW support for IDF v5.5.5 [#25289](https://github.com/arendst/Tasmota/issues/25289)
- TasMesh forward commands from the broker to the nodes again, regression from v15.4.0.2 [#25342](https://github.com/arendst/Tasmota/issues/25342)
- TasMesh do not publish the log of a node as MQTT [#25349](https://github.com/arendst/Tasmota/issues/25349)
- TasMesh do not run on the broker a command that is too long for its node [#25351](https://github.com/arendst/Tasmota/issues/25351)
- Display palette colors on monochrome universal displays [#25260](https://github.com/arendst/Tasmota/issues/25260)
- DisplayText [pN] command now works when followed by another [pN] [#25188](https://github.com/arendst/Tasmota/issues/25188)
- Missing NUL terminator for stored `ModbusBridgeSend` command data [#25218](https://github.com/arendst/Tasmota/issues/25218)
- ESP8266 OTA update corrupted by quick power cycle counter reset just after upload [#25369](https://github.com/arendst/Tasmota/issues/25369)
- ESP32 `Restart -1` fails to crash [#25223](https://github.com/arendst/Tasmota/issues/25223)
- ESP32 `PsrMode` displaying whether PSRAM is `QIO`/`OPI` [#25213](https://github.com/arendst/Tasmota/issues/25213)
- ESP32 `PWMFrequency` < 8 result in WDT exception after restart [#25155](https://github.com/arendst/Tasmota/issues/25155)
- ESP32 `UfsServe` (`UFILESYS_STATIC_SERVING`) compilation, and reject `..` in served paths [#25211](https://github.com/arendst/Tasmota/issues/25211)
- ESP32 steady 38 kHz IR carrier (fixes [#25168](https://github.com/arendst/Tasmota/issues/25168)) [#25176](https://github.com/arendst/Tasmota/issues/25176)
- ESP32 uninitialized relay GPIOs after restart [#25402](https://github.com/arendst/Tasmota/issues/25402)
- ESP32 shutter compilation without `USE_ENERGY_SENSOR` [#25356](https://github.com/arendst/Tasmota/issues/25356)
- ESP32 initial I2C timeout on restart [#25384](https://github.com/arendst/Tasmota/issues/25384)
- ESP32 fix boot loop in delay() with toolchain 15.3 (follow-up #25237) [#25393](https://github.com/arendst/Tasmota/issues/25393)
- Ethernet share SPI bus 1 with drivers already using it [#25299](https://github.com/arendst/Tasmota/issues/25299)
- MiEL HVAC Modbus no response timeouts now serves the RS485 slave from its own task [#25157](https://github.com/arendst/Tasmota/issues/25157)
- MiEL HVAC Modbus mirror total energy to holding register 40027 [#25214](https://github.com/arendst/Tasmota/issues/25214)
- MiEL HVAC set the vertical vane to auto for AirDirection and restore the vanes on off [#25391](https://github.com/arendst/Tasmota/issues/25391)
- MiEL HVAC offer air direction only while i-See control is active [#25396](https://github.com/arendst/Tasmota/issues/25396)
- ESP32-S3 RGB display permanent image shift after flash writes, DMA sync guard [#25194](https://github.com/arendst/Tasmota/issues/25194)
- Wireguard reconnect when a dynamic DNS `Endpoint` changes IP [#25204](https://github.com/arendst/Tasmota/issues/25204)
- WebAsync rare crash and race conditions [#25209](https://github.com/arendst/Tasmota/issues/25209)
- Berry console failing silently on code larger than about 2KB [#25346](https://github.com/arendst/Tasmota/issues/25346)
- Berry `lv.start()` raises an error instead of crashing when the display can't start [#25193](https://github.com/arendst/Tasmota/issues/25193)
- Berry `USE_BERRY_IRAM` no longer consumes internal heap on ESP32-S3 and other unified-RAM targets [#25334](https://github.com/arendst/Tasmota/issues/25334)
- Berry `tasmota.yield()` not feeding the watchdog and timeout lost after a nested Berry call [#25377](https://github.com/arendst/Tasmota/issues/25377)
- Matter event EpochTimestamp sent as seconds instead of milliseconds, using new Berry `tasmota.rtc_utc_ms()` [#25234](https://github.com/arendst/Tasmota/issues/25234)
- Matter Fan advertising the unsupported Auto mode [#25293](https://github.com/arendst/Tasmota/issues/25293)
- Matter Air Quality PM1, PM2.5 and PM10 reported in ppm instead of µg/m³, and TVOC in ppm instead of ppb [#25294](https://github.com/arendst/Tasmota/issues/25294)
- Matter MRP sending unacknowledged messages 7 times instead of 5 [#25295](https://github.com/arendst/Tasmota/issues/25295)
- Matter bridge remote Relay + Power always reporting OFF [#25328](https://github.com/arendst/Tasmota/issues/25328)
- LVGL Panel extension crash [#25165](https://github.com/arendst/Tasmota/issues/25165)
- LVGL Panel improved click handling [#25171](https://github.com/arendst/Tasmota/issues/25171)
- LVGL touch more responsive [#25172](https://github.com/arendst/Tasmota/issues/25172)
- LVGL FreeType fonts allocate memory in PSRAM instead of internal RAM [#25345](https://github.com/arendst/Tasmota/issues/25345)

### Removed
- Support for migration from versions below v9.1
