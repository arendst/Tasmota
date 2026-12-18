/*
  xdrv_52_3_berry_spi.ino - Atomic hardware SPI transactions for Berry

  SPDX-FileCopyrightText: 2026 Tasmota contributors
  SPDX-License-Identifier: GPL-3.0-only
*/

#if defined(USE_BERRY) && defined(USE_BERRY_SPI) && defined(USE_SPI)

#include <berry.h>
#include <be_mapping.h>
#include <SPI.h>
#include <driver/gpio.h>
#include <new>

// No radio protocol or interrupt handler belongs here. In particular, CC1101
// GDO0 can be configured as Counter1_n and observed with gpio.counter_read(0).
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

  // Map instance's internal map is at stack index 3 during init().
  static int32_t BerrySpiOption(bvm *vm, const char *name, int32_t fallback, bool boolean) {
    be_pushstring(vm, name);
    be_getindex(vm, 3);
    int32_t result = fallback;
    if (!be_isnil(vm, -1)) {
      if (boolean ? !be_isbool(vm, -1) : !be_isint(vm, -1)) {
        be_raisef(vm, "type_error", "spi option '%s' has invalid type", name);
      }
      result = boolean ? be_tobool(vm, -1) : be_toint(vm, -1);
    }
    be_pop(vm, 2);
    return result;
  }

  int b_spi_init(bvm *vm);
  int b_spi_init(bvm *vm) {
    if (be_top(vm) != 2 || !be_isinstance(vm, 2) ||
        strcmp(be_classname(vm, 2), "map") != 0) {
      be_raise(vm, "type_error", "spi.device expects an options map");
    }
    // Calling init() manually must not orphan an existing claim.
    if (BerrySpiGet(vm)) {
      be_raise(vm, "value_error", "SPI device is already initialized");
    }
    be_getmember(vm, 2, ".p");
    if (!be_ismap(vm, 3)) { be_raise(vm, "type_error", "invalid options map"); }
    const int32_t bus = BerrySpiOption(vm, "bus", 1, false);
    const int32_t cs = BerrySpiOption(vm, "cs", -1, false);
    const int32_t hz = BerrySpiOption(vm, "hz", 1000000, false);
    const int32_t mode = BerrySpiOption(vm, "mode", 0, false);
    const bool lsb_first = BerrySpiOption(vm, "lsb_first", false, true);
    const int32_t ready_pin = BerrySpiOption(vm, "ready_pin", -1, false);
    const int32_t ready_level = BerrySpiOption(vm, "ready_level", 0, false);
    const int32_t timeout = BerrySpiOption(vm, "ready_timeout_us", 2000, false);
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
    be_newcomobj(vm, device, BerrySpiDestroy);
    be_setmember(vm, 1, ".p");
    device->cs = cs;
    device->hz = hz;
    device->mode = mode;
    device->lsb_first = lsb_first;
    device->ready_pin = ready_pin;
    device->ready_level = ready_level;
    device->ready_timeout_us = timeout;
    digitalWrite(cs, HIGH);
    pinMode(cs, OUTPUT);
    device->open = true;
    device->next = berry_spi_devices;
    berry_spi_devices = device;
    be_return_nil(vm);
  }

  int b_spi_close(bvm *vm);
  int b_spi_close(bvm *vm) {
    BerrySpiClose(BerrySpiGet(vm));
    be_return_nil(vm);
  }

  int b_spi_transfer(bvm *vm);
  int b_spi_transfer(bvm *vm) {
    if (be_top(vm) != 2 || !be_isbytes(vm, 2)) {
      be_raise(vm, "type_error", "transfer expects bytes");
    }
    BerrySpiDevice *device = BerrySpiGet(vm);
    if (!device || !device->open) { be_raise(vm, "io_error", "SPI device is closed"); }
    size_t length = 0;
    const uint8_t *tx = static_cast<const uint8_t *>(be_tobytes(vm, 2, &length));
    if (length > 256) { be_raise(vm, "value_error", "SPI transfer exceeds 256 bytes"); }
    if (!length) {
      be_pushbytes(vm, nullptr, 0);
      be_return(vm);
    }
    if (!SPI.bus()) { be_raise(vm, "io_error", "SPI bus is not initialized"); }
    uint8_t rx[256];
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
    // No Berry allocation, exception or callback while the transaction is open.
    if (!ready) { be_raise(vm, "timeout_error", "SPI device ready timeout"); }
    be_pushbytes(vm, rx, length);
    be_return(vm);
  }
}

#endif  // USE_BERRY && USE_BERRY_SPI && USE_SPI
