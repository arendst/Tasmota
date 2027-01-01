/*
  support_a_spi.ino - SPI support for Tasmota

  SPDX-FileCopyrightText: 2024 Theo Arends

  SPDX-License-Identifier: GPL-3.0-only
*/

#ifdef USE_SPI
/*********************************************************************************************\
 * Basic SPI routines supporting two busses
\*********************************************************************************************/

#ifdef ESP32      
SPIClass SPI_HSPI(HSPI);         // Uses HSPI
#endif  // ESP32

SPIClass *SpiBegin(uint32 bus = 1);
SPIClass *SpiBegin(uint32 bus);  // Prevent generated prototype
SPIClass *SpiBegin(uint32 bus) {
  SPIClass *spi;
  if (1 == bus) {                // SPI bus 1
    if (TasmotaGlobal.spi_enabled) {
      spi = &SPI;                // Uses VSPI on ESP32 or FSPI on all other ESP32 derivatives (See SPI.cpp)
#ifdef ESP8266
      spi->begin();
#endif // ESP8266
#ifdef ESP32      
      spi->begin(Pin(GPIO_SPI_CLK), Pin(GPIO_SPI_MISO), Pin(GPIO_SPI_MOSI), -1);
#endif  // ESP32
      return spi;
    }
  }
#ifdef ESP32
  if (2 == bus) {                // SPI bus 2
    if (TasmotaGlobal.spi_enabled2) {
      spi = new SPIClass(HSPI);  // See framework-arduinoespressif32 esp32-hal-spi.h
      spi->begin(Pin(GPIO_SPI_CLK, 1), Pin(GPIO_SPI_MISO, 1), Pin(GPIO_SPI_MOSI, 1), -1);
      return spi;
    }
  }
#endif  // ESP32
  return nullptr;
}

#ifdef ESP32
/*********************************************************************************************\
 * Wait for pending transfers of another driver before using a shared SPI bus
 *
 * Some drivers return while their transfer is still running in the background, after their
 * own SPI transaction has ended. Example: uDisplay with async DMA queues the pixels with the
 * ESP-IDF spi_master driver and returns immediately, so LVGL can render the next chunk.
 * Arduino SPI.beginTransaction() does not know about that transfer: another driver starting
 * a transaction at that moment (SD card, Berry `spi`, LoRa...) would reconfigure the SPI
 * peripheral while it is still sending.
 *
 * Only the driver owning the pending transfer knows how to wait for its completion, so it
 * registers a blocking "wait" function for its bus:
 *   SpiSetPendingWait(bus, MyDriverWaitDma);   // MyDriverWaitDma() returns when done
 *   SpiSetPendingWait(bus, nullptr);           // unregister, e.g. before deleting the driver
 *
 * Other drivers do not need to do anything: every Arduino SPI.beginTransaction() goes through
 * spiTransaction() in esp32-hal-spi.c, which is linker-wrapped below (-Wl,--wrap=spiTransaction
 * in platformio_tasmota32.ini) to call SpiWaitPending(bus) first. This includes the SD library,
 * which cannot be patched, and uDisplay's own command path before its next DMA transfer.
 *
 * Only one wait function per bus: a new registration replaces the previous one.
\*********************************************************************************************/

static void (*spi_pending_wait[2])(void) = { nullptr, nullptr };   // index 0 = bus 1, 1 = bus 2

// Register (or clear with nullptr) the function that blocks until pending transfers on `bus` are done
void SpiSetPendingWait(uint32_t bus, void (*wait_fn)(void)) {
  if ((bus >= 1) && (bus <= 2)) { spi_pending_wait[bus - 1] = wait_fn; }
}

// Block until the registered driver has no transfer running anymore on `bus`
void SpiWaitPending(uint32_t bus) {
  if ((bus >= 1) && (bus <= 2) && spi_pending_wait[bus - 1]) { spi_pending_wait[bus - 1](); }
}
#endif  // ESP32

#endif  // USE_SPI

#ifdef ESP32
// Linker wrap of the Arduino HAL spiTransaction(), called by every SPIClass::beginTransaction().
// Defined even without USE_SPI because the linker flag applies to all ESP32 builds.
// Bus 1 is the global `SPI` object; any other hardware SPI is HSPI, i.e. Tasmota bus 2.
extern "C" void __real_spiTransaction(spi_t *spi, uint32_t clockDiv, uint8_t dataMode, uint8_t bitOrder);
// Keep the linker-wrapped entry independent of neighboring LTO code (see __wrap_delay in support.ino)
// Signature must stay on one line starting with `extern "C"`, or the .ino prototype generator adds a C++ prototype
extern "C" __attribute__((noipa, used, section(".text.__wrap_spiTransaction"))) void __wrap_spiTransaction(spi_t *spi, uint32_t clockDiv, uint8_t dataMode, uint8_t bitOrder) {
#ifdef USE_SPI
  if (spi_pending_wait[0] || spi_pending_wait[1]) {     // fast path: nothing registered
    SpiWaitPending((spi == SPI.bus()) ? 1 : 2);          // block until the background transfer is done
  }
#endif  // USE_SPI
  __real_spiTransaction(spi, clockDiv, dataMode, bitOrder);
}
#endif  // ESP32

/********************************************************************************************/

void AddLogSpi(uint32_t hardware, int clk, int mosi, int miso) {
  uint32_t enabled = TasmotaGlobal.soft_spi_enabled;
  char hwswbus[8];
  if (hardware) {
#ifdef ESP8266
    strcpy_P(hwswbus, PSTR("Hard"));
    enabled = TasmotaGlobal.spi_enabled;
#endif      
#ifdef ESP32
    strcpy_P(hwswbus, PSTR("Bus0"));
    hwswbus[3] += (char)hardware;
    enabled = (1 == hardware) ? TasmotaGlobal.spi_enabled : TasmotaGlobal.spi_enabled2;
#endif
  } else {
    strcpy_P(hwswbus, PSTR("Soft"));
  }
  switch(enabled) {
    case SPI_MOSI:
      AddLog(LOG_LEVEL_INFO, PSTR("SPI: %s using GPIO%02d(CLK) and GPIO%02d(MOSI)"),
        hwswbus, clk, mosi);
      break;
    case SPI_MISO:
      AddLog(LOG_LEVEL_INFO, PSTR("SPI: %s using GPIO%02d(CLK) and GPIO%02d(MISO)"),
        hwswbus, clk, miso);
      break;
    case SPI_MOSI_MISO:
      AddLog(LOG_LEVEL_INFO, PSTR("SPI: %s using GPIO%02d(CLK), GPIO%02d(MOSI) and GPIO%02d(MISO)"),
        hwswbus, clk, mosi, miso);
      break;
  }
}
