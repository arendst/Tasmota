/*
  xdrv_52_3_berry_spi.ino - Atomic hardware SPI transactions for Berry

  SPDX-FileCopyrightText: 2026 Tasmota contributors
  SPDX-License-Identifier: GPL-3.0-only
*/

#if defined(USE_BERRY) && defined(USE_SPI)

#include <berry.h>
#include <SPI.h>
#include <driver/gpio.h>
#include <new>

/*********************************************************************************************\
 * Berry `spi` module
 *
 * `import spi`
 * `var dev = spi.device(cs:int [, hz:int, mode:int])`
 * `var dev = spi.device({'cs':5, 'hz':1000000, 'ready_pin':19})`
 * `dev.transfer(tx:bytes) -> bytes`
 * `dev.close()`
 *
 * Uses the Arduino `SPI` object on the configured bus 1. SPI.beginTransaction() first waits
 * for a background transfer of another driver on the same bus (uDisplay async DMA) to finish,
 * through the spiTransaction() linker wrap in support_a_spi.ino.
 *
 * No radio protocol or interrupt handler belongs here. In particular, CC1101
 * GDO0 can be configured as Counter1_n and observed with gpio.counter_read(0).
\*********************************************************************************************/

struct BerrySpiDevice {
  BerrySpiDevice *next = nullptr;
  uint32_t hz = 1000000;
  uint32_t ready_timeout_us = 2000;
  int cs = -1;
  int ready_pin = -1;
  uint8_t mode = 0;
  uint8_t ready_level = 0;
  bool lsb_first = false;
  bool open = false;
};

static BerrySpiDevice *berry_spi_devices = nullptr;

// Keep this declaration here so the .ino preprocessor does not insert it before BerrySpiDevice is defined.
static void BerrySpiClose(BerrySpiDevice *device);
static void BerrySpiClose(BerrySpiDevice *device) {
  if (!device || !device->open) { return; }
  digitalWrite(device->cs, HIGH);
  BerrySpiDevice **entry = &berry_spi_devices;
  while (*entry && *entry != device) { entry = &(*entry)->next; }
  if (*entry) { *entry = device->next; }
  device->open = false;
  device->next = nullptr;
  // Leave CS high; never end the shared SPI bus.
}

extern "C" {
  static int BerrySpiDestroy(bvm *vm) {
    BerrySpiDevice *device = static_cast<BerrySpiDevice *>(be_tocomptr(vm, 1));
    BerrySpiClose(device);
    delete device;
    be_return_nil(vm);
  }

  static BerrySpiDevice *BerrySpiGet(bvm *vm) {
    be_getmember(vm, 1, ".p");
    BerrySpiDevice *device = static_cast<BerrySpiDevice *>(be_tocomptr(vm, -1));
    be_pop(vm, 1);
    return device;
  }

  // Read an option from the internal map at stack index `map_idx`; int options also accept real.
  static int32_t BerrySpiOption(bvm *vm, int map_idx, const char *name, int32_t fallback, bool boolean) {
    be_pushstring(vm, name);
    be_getindex(vm, map_idx);
    int32_t result = fallback;
    if (!be_isnil(vm, -1)) {
      if (boolean) {
        if (!be_isbool(vm, -1)) { be_raisef(vm, "type_error", "spi option '%s' must be bool", name); }
        result = be_tobool(vm, -1);
      } else if (be_isint(vm, -1)) {
        result = be_toint(vm, -1);
      } else if (be_isreal(vm, -1)) {
        result = (int32_t)be_toreal(vm, -1);
      } else {
        be_raisef(vm, "type_error", "spi option '%s' must be int", name);
      }
    }
    be_pop(vm, 2);
    return result;
  }

  // Berry: `init(cs:int [, hz:int, mode:int])` or `init(options:map)`
  int b_spi_init(bvm *vm);
  int b_spi_init(bvm *vm) {
    int32_t argc = be_top(vm);
    // Calling init() manually must not orphan an existing claim.
    if (BerrySpiGet(vm)) {
      be_raise(vm, "value_error", "SPI device is already initialized");
    }
    int32_t bus = 1;
    int32_t cs = -1;
    int32_t hz = 1000000;
    int32_t mode = 0;
    bool lsb_first = false;
    int32_t ready_pin = -1;
    int32_t ready_level = 0;
    int32_t timeout = 2000;
    if (argc == 2 && be_ismapinstance(vm, 2)) {
      be_getmember(vm, 2, ".p");
      const int32_t map_idx = be_absindex(vm, -1);
      if (!be_ismap(vm, map_idx)) { be_raise(vm, "type_error", "invalid options map"); }
      bus = BerrySpiOption(vm, map_idx, "bus", bus, false);
      cs = BerrySpiOption(vm, map_idx, "cs", cs, false);
      hz = BerrySpiOption(vm, map_idx, "hz", hz, false);
      mode = BerrySpiOption(vm, map_idx, "mode", mode, false);
      lsb_first = BerrySpiOption(vm, map_idx, "lsb_first", lsb_first, true);
      ready_pin = BerrySpiOption(vm, map_idx, "ready_pin", ready_pin, false);
      ready_level = BerrySpiOption(vm, map_idx, "ready_level", ready_level, false);
      timeout = BerrySpiOption(vm, map_idx, "ready_timeout_us", timeout, false);
      be_pop(vm, 1);
    } else if (argc >= 2 && argc <= 4 && be_isint(vm, 2) &&
               (argc < 3 || be_isint(vm, 3)) && (argc < 4 || be_isint(vm, 4))) {
      cs = be_toint(vm, 2);
      if (argc >= 3) { hz = be_toint(vm, 3); }
      if (argc >= 4) { mode = be_toint(vm, 4); }
    } else {
      be_raise(vm, "type_error", "spi.device expects (cs [, hz, mode]) or an options map");
    }
    if (bus != 1 || hz < 100000 || hz > 40000000 || mode < 0 || mode > 3 ||
        ready_level < 0 || ready_level > 1 || timeout < 1 || timeout > 10000) {
      be_raise(vm, "value_error", "invalid SPI bus, frequency, mode or ready timeout/level");
    }
    if (TasmotaGlobal.spi_enabled != SPI_MOSI_MISO) {
      be_raise(vm, "configuration_error", "configure SPI CLK, MOSI and MISO on bus 1");
    }
    // Output Hi reserves CS in the GPIO template and keeps it inactive at boot.
    // Do not borrow a pin owned by another native driver (including generic CS).
    if (cs < 0 || cs >= MAX_GPIO_PIN || !GPIO_IS_VALID_OUTPUT_GPIO(cs) ||
        FlashPin(cs) || BGPIO(GetPin(cs)) != GPIO_OUTPUT_HI) {
      be_raise(vm, "configuration_error", "CS must be a valid GPIO configured as Output Hi");
    }
    if (cs == Pin(GPIO_SPI_CLK) || cs == Pin(GPIO_SPI_MOSI) || cs == Pin(GPIO_SPI_MISO)) {
      be_raise(vm, "configuration_error", "CS overlaps the SPI bus");
    }
    if (ready_pin != -1 &&
        (ready_pin < 0 || ready_pin >= MAX_GPIO_PIN || !GPIO_IS_VALID_GPIO(ready_pin) ||
         FlashPin(ready_pin) || ready_pin == cs ||
         (ready_pin != Pin(GPIO_SPI_MISO) && BGPIO(GetPin(ready_pin)) != GPIO_INPUT))) {
      be_raise(vm, "configuration_error", "ready_pin must be SPI MISO or an Input GPIO");
    }
    for (BerrySpiDevice *other = berry_spi_devices; other; other = other->next) {
      if (other->cs == cs) { be_raise(vm, "configuration_error", "SPI CS is already in use"); }
    }
    // begin() is needed when no native peripheral initialized the configured bus.
    // Never reinitialize an already running bus or use its default GPIO mapping.
    if (!SPI.bus()) {
      SPI.begin(Pin(GPIO_SPI_CLK), Pin(GPIO_SPI_MISO), Pin(GPIO_SPI_MOSI), -1);
      if (!SPI.bus()) { be_raise(vm, "io_error", "cannot initialize SPI bus"); }
    }
    BerrySpiDevice *device = new (std::nothrow) BerrySpiDevice;
    if (!device) { be_raise(vm, "memory_error", "cannot allocate SPI device"); }
    // A managed common object runs its destructor on GC and VM deletion too.
    // If be_newcomobj() itself runs out of memory, the few bytes of `device` are lost.
    be_newcomobj(vm, device, BerrySpiDestroy);
    be_setmember(vm, 1, ".p");
    be_pop(vm, 1);
    device->cs = cs;
    device->hz = hz;
    device->mode = mode;
    device->lsb_first = lsb_first;
    device->ready_pin = ready_pin;
    device->ready_level = ready_level;
    device->ready_timeout_us = timeout;
    digitalWrite(cs, HIGH);   // already Output Hi; keep CS inactive
    device->open = true;
    device->next = berry_spi_devices;
    berry_spi_devices = device;
    be_return_nil(vm);
  }

  // Berry: `close() -> nil`, idempotent
  int b_spi_close(bvm *vm);
  int b_spi_close(bvm *vm) {
    BerrySpiClose(BerrySpiGet(vm));
    be_return_nil(vm);
  }

  // Berry: `transfer(tx:bytes) -> bytes` full-duplex, same length as tx
  int b_spi_transfer(bvm *vm);
  int b_spi_transfer(bvm *vm) {
    if (be_top(vm) != 2 || !be_isbytes(vm, 2)) {
      be_raise(vm, "type_error", "transfer expects bytes");
    }
    BerrySpiDevice *device = BerrySpiGet(vm);
    if (!device || !device->open) { be_raise(vm, "io_error", "SPI device is closed"); }
    if (!SPI.bus()) { be_raise(vm, "io_error", "SPI bus is not initialized"); }
    size_t length = 0;
    const uint8_t *tx = static_cast<const uint8_t *>(be_tobytes(vm, 2, &length));
    // Allocate the result before the transaction: no Berry allocation, exception or
    // callback may happen while CS is asserted. Berry buffers do not move, so `tx` stays valid.
    uint8_t *rx = static_cast<uint8_t *>(be_pushbytes(vm, nullptr, length));
    if (!length) { be_return(vm); }
    bool ready = true;
    SPI.beginTransaction(SPISettings(device->hz, device->lsb_first ? LSBFIRST : MSBFIRST, device->mode));
    digitalWrite(device->cs, LOW);
    if (device->ready_pin >= 0) {
      const uint32_t start = micros();
      while (digitalRead(device->ready_pin) != device->ready_level) {
        if (static_cast<uint32_t>(micros() - start) >= device->ready_timeout_us) {
          ready = false;
          break;
        }
      }
    }
    if (ready) { SPI.transferBytes(tx, rx, length); }
    digitalWrite(device->cs, HIGH);
    SPI.endTransaction();
    if (!ready) { be_raise(vm, "timeout_error", "SPI device ready timeout"); }
    be_return(vm);
  }
}

#endif  // USE_BERRY && USE_SPI
