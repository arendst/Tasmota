/*
  xdrv_69_pca9557.ino - PCA9557, PCA9538 or TCA9554 GPIO Expander support for Tasmota

  SPDX-FileCopyrightText: 2023 @cctweaker and Theo Arends

  SPDX-License-Identifier: GPL-3.0-only
*/

#ifdef USE_I2C
#if defined(USE_PCA9557) || defined(USE_TCA9554) || defined(USE_PCA9538)
#if (defined(USE_PCA9557) && defined(USE_TCA9554)) || (defined(USE_PCA9557) && defined(USE_PCA9538)) || (defined(USE_TCA9554) && defined(USE_PCA9538))
#if defined(USE_PCA9538)
#warning Dropped PCA9557/TCA9554 in favour of PCA9538
#undef USE_PCA9557
#undef USE_TCA9554
#elif defined(USE_TCA9554)
#warning Dropped PCA9557 in favour of TCA9554
#undef USE_PCA9557
#endif
#endif
/*********************************************************************************************\
 * 8-bit PCA9557/PCA9538/TCA9554 I2C GPIO Expander to be used as virtual relay
 *
 * Docs at https://www.nxp.com/products/interfaces/ic-spi-i3c-interface-devices/general-purpose-i-o-gpio/8-bit-ic-bus-and-smbus-i-o-port-with-reset:PCA9557
 *     and https://www.ti.com/product/PCA9538 (PCA9538)
 *
 * I2C Addresses: 0x18 - 0x1F (PCA9557), 0x20 - 0x27 (TCA9554), 0x70 - 0x73 (PCA9538)
 *
 * The goal of the driver is to provide a sequential list of pins configured as Tasmota template
 * and handle any input and output as configured GPIOs.
 *
 * Restrictions:
 * - Uses incremental I2C addresses until template pin count reached
 * - PCA9538 uses fixed slots: template pins 1-8 map to 0x70, 9-16 to 0x71, 17-24 to 0x72 and 25-32 to 0x73.
 *   A missing chip keeps its slot so pin numbering does not shift. Outputs get their safe state
 *   (relay off / Output_Hi / Output_lo) before the pin is switched to output; on a warm restart
 *   the current output latch is kept.
 * - Max support for 32  buttons (input) / 28 switches (input) / 32 relays (output)
 *
 * Supported template fields:
 * NAME  - Template name
 * BASE  - Optional. 0 = use relative relays (default), 1 = use absolute relays
 * GPIO  - Sequential list of pin 1 and up with configured GPIO function
 *         Function             Code      Description
 *         -------------------  --------  ----------------------------------------
 *         None                 0         Not used
 *         Button_n1..32   Bn   64..95    Button to Gnd without internal pullup
 *         Button_in1..32  Bin  128..159  Button inverted to Vcc without internal pullup
 *         Switch_n1..28   Sn   192..219  Switch to Gnd without internal pullup
 *         Relay1..32      R    224..255  Relay
 *         Relay_i1..32    Ri   256..287  Relay inverted
 *         Output_Hi       Oh   3840      Fixed output high
 *         Output_lo       Ol   3872      Fixed output low
 *
 * Prepare a template to be loaded either by:
 * - a rule like: rule3 on file#pca9557.dat do {"NAME":"PCA9557","GPIO":[224,225,226,227,228,229,230,231]} endon
 * - a rule like: rule3 on file#tca9554.dat do {"NAME":"TCA9554","GPIO":[224,225,226,227,228,229,230,231]} endon
 * - a rule like: rule3 on file#pca9538.dat do {"NAME":"PCA9538","GPIO":[224,225,226,227,228,229,230,231]} endon
 * - a script like: -y{"NAME":"PCA9557","GPIO":[224,225,226,227,228,229,230,231]}
 * - a script like: -y{"NAME":"TCA9554","GPIO":[224,225,226,227,228,229,230,231]}
 * - file called pca9557.dat with contents: {"NAME":"PCA9557","GPIO":[224,225,226,227,228,229,230,231]}
 * - file called tca9554.dat with contents: {"NAME":"TCA9554","GPIO":[224,225,226,227,228,229,230,231]}
 * - file called pca9538.dat with contents: {"NAME":"PCA9538","GPIO":[224,225,226,227,228,229,230,231]}
 *
 * Inverted relays           Ri1 Ri2 Ri3 Ri4 Ri5 Ri6 Ri7 Ri8
 * {"NAME":"PCA9557","GPIO":[256,257,258,259,260,261,262,263]}
 * 
 * Inverted relays and buttons               Ri8 Ri7 Ri6 Ri5 Ri4 Ri3 Ri2 Ri1 B1 B2 B3 B4 B5 B6 B7 B8
 * {"NAME":"PCA9557 A=Ri8-1, B=B1-8","GPIO":[263,262,261,260,259,258,257,256,32,33,34,35,36,37,38,39]}
 *
 * Buttons and relays                       B1 B2 B3 B4 R1  R2  R3  R4
 * {"NAME":"PCA9557 A=B1-8, B=R1-8","GPIO":[32,33,34,35,224,225,226,227]}
 * 
 * 16 relays                 R1  R2  R3  R4  R5  R6  R7  R8  R9  R10 R11 R12 R13 R14 R15 R16
 * {"NAME":"PCA9557","GPIO":[224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239]}
 *
 * Waveshare ESP32-S3-POE-ETH-8DI-8RO TCA9554 configuration:
 * 8 relays                  R1  R2  R3  R4  R5  R6  R7  R8
 * {"NAME":"TCA9554","GPIO":[224,225,226,227,228,229,230,231]}
 * 
\*********************************************************************************************/

#define XDRV_69                  69
#define XI2C_81                  81       // See I2CDEVICES.md

#define PCA9557_ADDR_START       0x18     // 24
#define PCA9557_ADDR_END         0x20     // 32 (not included)
#define PCA9557_LOG              "PCA: "
#define PCA9557_NAME             "PCA9557"
#define PCA9557_NAME_LC          "pca9557"

#ifdef USE_PCA9538
#undef PCA9557_ADDR_START
#undef PCA9557_ADDR_END
#undef PCA9557_LOG
#undef PCA9557_NAME
#undef PCA9557_NAME_LC
#define PCA9557_ADDR_START       0x70
#define PCA9557_ADDR_END         0x74
#define PCA9557_LOG              "P38: "
#define PCA9557_NAME             "PCA9538"
#define PCA9557_NAME_LC          "pca9538"
#ifndef PCA9557_FIXED_SLOTS
#define PCA9557_FIXED_SLOTS      1
#endif
#endif  // USE_PCA9538

#ifdef USE_TCA9554
#undef PCA9557_ADDR_START
#undef PCA9557_ADDR_END
#undef PCA9557_LOG
#undef PCA9557_NAME
#undef PCA9557_NAME_LC
#define PCA9557_ADDR_START       0x20     // 32
#define PCA9557_ADDR_END         0x28     // 40 (not included)
#define PCA9557_LOG              "TCA: "
#define PCA9557_NAME             "TCA9554"
#define PCA9557_NAME_LC          "tca9554"
#endif

#ifndef PCA9557_FIXED_SLOTS
#define PCA9557_FIXED_SLOTS      0
#endif

#define PCA9557_MAX_DEVICES      8        

/*********************************************************************************************\
 * PCA9557 support
\*********************************************************************************************/

enum PCA9557Registers {
  PCA9557_R0 = 0x00, // (R/ ) Register 0 - Input port register
  PCA9557_R1 = 0x01, // (R/W) Register 1 - Output port register
  PCA9557_R2 = 0x02, // (R/W) Register 2 - Polarity inversion register
  PCA9557_R3 = 0x03, // (R/W) Register 3 - Configuration register
};

typedef struct {
  uint8_t r1;
  uint8_t address;
  uint8_t pins;                                        // 8 (PCA9557)
  uint8_t r3;
  uint8_t safe_r1;
  uint8_t input_mask;
  bool present;
} tPca9557Device;

struct PCA9557 {
  tPca9557Device device[PCA9557_MAX_DEVICES];
  uint32_t relay_inverted;
  uint32_t button_inverted;
  uint8_t chip;
  uint8_t max_devices;
  uint8_t max_pins;
  uint8_t relay_max;
  uint8_t relay_offset;
  uint8_t button_max;
  uint8_t switch_max;
  int8_t button_offset;
  int8_t switch_offset;
  bool base;
} Pca9557;

uint16_t *Pca9557_gpio_pin = nullptr;

/*********************************************************************************************\
 * PCA9557 - I2C
\*********************************************************************************************/

bool PCA9557ValidRead(uint8_t reg, uint8_t *data);

void PCA9557DumpRegs(void) {
  for (Pca9557.chip = 0; Pca9557.chip < Pca9557.max_devices; Pca9557.chip++) {
    if (!Pca9557.device[Pca9557.chip].present) { continue; }
    uint8_t data[4];
    bool valid = true;
    for (uint8_t reg = 0; reg < sizeof(data); reg++) {
      if (!PCA9557ValidRead(reg, &data[reg])) {
        valid = false;
        break;
      }
    }
    if (valid) {
      AddLog(LOG_LEVEL_DEBUG, PSTR(PCA9557_LOG "Address %02X, Regs %*_H"), Pca9557.device[Pca9557.chip].address, sizeof(data), data);
    }
  }
}

uint32_t PCA9557Read(uint8_t reg) {
  if (Pca9557.chip >= Pca9557.max_devices) { return 0xFF; }
  if (!Pca9557.device[Pca9557.chip].present) {
    return (PCA9557_R0 == reg) ? 0xFF : Pca9557.device[Pca9557.chip].r1;
  }
  uint32_t value = I2cRead8(Pca9557.device[Pca9557.chip].address, reg);
  return value;
}

bool PCA9557ValidRead(uint8_t reg, uint8_t *data) {
  if ((Pca9557.chip >= PCA9557_MAX_DEVICES) || !Pca9557.device[Pca9557.chip].present) { return false; }
  return I2cValidRead8(data, Pca9557.device[Pca9557.chip].address, reg);
}

bool PCA9557Write(uint8_t reg, uint8_t value) {
  if ((Pca9557.chip >= PCA9557_MAX_DEVICES) || !Pca9557.device[Pca9557.chip].present) { return false; }
  return I2cWrite8(Pca9557.device[Pca9557.chip].address, reg, value);
}

/*********************************************************************************************/

void PCA9557Update(uint8_t pin, bool pin_value, uint8_t reg_addr) {
  // pin = 0 - 7
  uint8_t bit = pin % 8;
  uint8_t reg_value = 0;
  if (reg_addr == PCA9557_R1) {
    reg_value = Pca9557.device[Pca9557.chip].r1;
  } else {
    reg_value = PCA9557Read(reg_addr);
  }
  if (pin_value) {
    reg_value |= 1 << bit;
  } else {
    reg_value &= ~(1 << bit);
  }
  PCA9557Write(reg_addr, reg_value);
  if (reg_addr == PCA9557_R1) {
    Pca9557.device[Pca9557.chip].r1 = reg_value;
  }
}

/*********************************************************************************************/

uint32_t PCA9557SetChip(uint8_t pin) {
#if PCA9557_FIXED_SLOTS
  Pca9557.chip = pin / 8;
  return pin % 8;
#else
  // Calculate chip based on number of pins per chip. 8 for PCA9557
  // pin 0 - 63
  for (Pca9557.chip = 0; Pca9557.chip < Pca9557.max_devices; Pca9557.chip++) {
    if (Pca9557.device[Pca9557.chip].pins > pin) { break; }
    pin -= Pca9557.device[Pca9557.chip].pins;
  }
  return pin;                                          // relative pin number within chip (0 ... 7)
#endif
}

void PCA9557PinMode(uint8_t pin, uint8_t flags) {
  // pin 0 - 63
  pin = PCA9557SetChip(pin);
  uint8_t iodir = PCA9557_R3;
  switch (flags) {
    case INPUT:
      PCA9557Update(pin, true, iodir);
      break;
    case OUTPUT:
      PCA9557Update(pin, false, iodir);
      break;
  }

//  AddLog(LOG_LEVEL_DEBUG, PSTR("DBG: PCA9557PinMode chip %d, pin %d, flags %d, regs %d"), Pca9557.chip, pin, flags, iodir);
}


void PCA9557SetPinModes(uint8_t pin, uint8_t flags) {
  // pin 0 - 63
  PCA9557PinMode(pin, flags);
}

bool PCA9557DigitalRead(uint8_t pin) {
  // pin 0 - 63
  pin = PCA9557SetChip(pin);
  uint8_t bit = pin % 8;
  uint8_t reg_addr = PCA9557_R0;
  uint8_t value = PCA9557Read(reg_addr);
  return value & (1 << bit);
}

void PCA9557DigitalWrite(uint8_t pin, bool value) {
  // pin 0 - 63
  pin = PCA9557SetChip(pin);
  uint8_t reg_addr = PCA9557_R1;

//  AddLog(LOG_LEVEL_DEBUG, PSTR("DBG: PCA9557DigitalWrite chip %d, pin %d, state %d, reg %d"), Pca9557.chip, pin, value, reg_addr);

  PCA9557Update(pin, value, reg_addr);
}

/*********************************************************************************************\
 * Tasmota
\*********************************************************************************************/

int PCA9557Pin(uint32_t gpio, uint32_t index = 0);
int PCA9557Pin(uint32_t gpio, uint32_t index) {
  uint16_t real_gpio = gpio << 5;
  uint16_t mask = 0xFFE0;
  if (index < GPIO_ANY) {
    real_gpio += index;
    mask = 0xFFFF;
  }
  for (uint32_t i = 0; i < Pca9557.max_pins; i++) {
    if ((Pca9557_gpio_pin[i] & mask) == real_gpio) {
      return i;                                        // Pin number configured for gpio
    }
  }
  return -1;                                           // No pin used for gpio
}

bool PCA9557PinUsed(uint32_t gpio, uint32_t index = 0);
bool PCA9557PinUsed(uint32_t gpio, uint32_t index) {
  return (PCA9557Pin(gpio, index) >= 0);
}

uint32_t PCA9557GetPin(uint32_t lpin) {
  if (lpin < Pca9557.max_pins) {
    return Pca9557_gpio_pin[lpin];
  } else {
    return GPIO_NONE;
  }
}

/*********************************************************************************************/

String PCA9557TemplateLoadFile(void) {
  String pcatmplt = "";
#ifdef USE_UFILESYS
  pcatmplt = TfsLoadString("/" PCA9557_NAME_LC ".dat");
#endif  // USE_UFILESYS
#ifdef USE_RULES
  if (!pcatmplt.length()) {
    pcatmplt = RuleLoadFile(PCA9557_NAME ".DAT");
  }
#endif  // USE_RULES
#ifdef USE_SCRIPT
  if (!pcatmplt.length()) {
    pcatmplt = ScriptLoadSection(">y");
  }
#endif  // USE_SCRIPT
  return pcatmplt;
}

#ifdef USE_PCA9538
void PCA9538TemplatePin(uint8_t pin, uint16_t gpio) {
  uint8_t chip = pin / 8;
  uint8_t bit = pin % 8;
  uint8_t mask = 1 << bit;
  tPca9557Device &device = Pca9557.device[chip];

  if (((gpio >= AGPIO(GPIO_SWT1_NP)) && (gpio < (AGPIO(GPIO_SWT1_NP) + MAX_SWITCHES_SET))) ||
      ((gpio >= AGPIO(GPIO_KEY1_NP)) && (gpio < (AGPIO(GPIO_KEY1_NP) + MAX_KEYS_SET))) ||
      ((gpio >= AGPIO(GPIO_KEY1_INV_NP)) && (gpio < (AGPIO(GPIO_KEY1_INV_NP) + MAX_KEYS_SET)))) {
    device.input_mask |= mask;
  } else if (((gpio >= AGPIO(GPIO_REL1)) && (gpio < (AGPIO(GPIO_REL1) + MAX_RELAYS_SET))) ||
             ((gpio >= AGPIO(GPIO_REL1_INV)) && (gpio < (AGPIO(GPIO_REL1_INV) + MAX_RELAYS_SET))) ||
             (gpio == AGPIO(GPIO_OUTPUT_HI)) || (gpio == AGPIO(GPIO_OUTPUT_LO))) {
    device.r3 &= ~mask;
    if ((gpio >= AGPIO(GPIO_REL1_INV)) && (gpio < (AGPIO(GPIO_REL1_INV) + MAX_RELAYS_SET))) {
      device.safe_r1 |= mask;
    } else if ((gpio >= AGPIO(GPIO_REL1)) && (gpio < (AGPIO(GPIO_REL1) + MAX_RELAYS_SET))) {
      device.safe_r1 &= ~mask;
    } else if (gpio == AGPIO(GPIO_OUTPUT_HI)) {
      device.safe_r1 |= mask;
    } else {
      device.safe_r1 &= ~mask;
    }
  }
}

bool PCA9538InitChip(uint8_t chip) {
  Pca9557.chip = chip;
  tPca9557Device &device = Pca9557.device[chip];
  uint8_t config = 0xFF;
  uint8_t output = 0xFF;
  if (!PCA9557ValidRead(PCA9557_R3, &config)) { return false; }
  bool warm_start = (config == device.r3) && (device.r3 != 0xFF);
  if (warm_start && !PCA9557ValidRead(PCA9557_R1, &output)) { return false; }

  if (warm_start) {
    device.r1 = (output & ~device.r3) | (device.safe_r1 & device.r3);
  } else {
    device.r1 = device.safe_r1;
  }

  if (!PCA9557Write(PCA9557_R2, 0x00) ||
      !PCA9557Write(PCA9557_R1, device.r1) ||
      !PCA9557Write(PCA9557_R3, device.r3)) {
    return false;
  }
  if (!PCA9557ValidRead(PCA9557_R3, &config) || (config != device.r3)) { return false; }
  if (warm_start) {
    AddLog(LOG_LEVEL_INFO, PSTR(PCA9557_LOG "Slot %d (0x%02X) warm start, Latch %02X"),
           chip, device.address, device.r1);
  } else {
    AddLog(LOG_LEVEL_INFO, PSTR(PCA9557_LOG "Slot %d (0x%02X) cold start, Latch %02X"),
           chip, device.address, device.r1);
  }
  return true;
}
#endif  // USE_PCA9538

bool PCA9557LoadTemplate(void) {
  String pcatmplt = PCA9557TemplateLoadFile();
  uint32_t len = pcatmplt.length() +1;
  if (len < 7) { return false; }                       // No PcaTmplt found

  JsonParser parser((char*)pcatmplt.c_str());
  JsonParserObject root = parser.getRootObject();
  if (!root) { return false; }

  // rule3 on file#tca9554.dat do {"NAME":"TCA9554","GPIO":[224,225,226,227,228,229,230,231]} endon
  // rule3 on file#pca9557.dat do {"NAME":"PCA9557","GPIO":[32,33,34,35,36,37,38,39,224,225,226,227,228,229,230,231]} endon
  // rule3 on file#pca9557.dat do {"NAME":"PCA9557","GPIO":[263,262,261,260,259,258,257,256,32,33,34,35,36,37,38,39]} endon
  // rule3 on file#pca9557.dat do {"NAME":"PCA9557 A=Ri8-1, B=B1-8","GPIO":[263,262,261,260,259,258,257,256,32,33,34,35,36,37,38,39]} endon
  // rule3 on file#pca9557.dat do {"NAME":"PCA9557 A=Ri8-1, B=B1-8, C=Ri16-9, D=B9-16","GPIO":[263,262,261,260,259,258,257,256,32,33,34,35,36,37,38,39,271,270,269,268,267,266,265,264,40,41,42,43,44,45,46,47]} endon

  // {"NAME":"PCA9557","GPIO":[32,33,34,35,36,37,38,39,224,225,226,227,228,229,230,231]}
  // {"NAME":"PCA9557","GPIO":[32,33,34,35,36,37,38,39,224,225,226,227,228,229,230,231,40,41,42,43,44,45,46,47,232,233,234,235,236,237,238,239]}
  JsonParserToken val = root[PSTR(D_JSON_BASE)];
  if (val) {
    Pca9557.base = (val.getUInt()) ? true : false;
  }
  val = root[PSTR(D_JSON_NAME)];
  if (val) {
    AddLog(LOG_LEVEL_DEBUG, PSTR(PCA9557_LOG "Base %d, Template '%s'"), Pca9557.base, val.getStr());
  }
  JsonParserArray arr = root[PSTR(D_JSON_GPIO)];
  if (arr) {
    uint32_t pin = 0;
#ifdef USE_PCA9538
    for (uint32_t chip = 0; chip < Pca9557.max_devices; chip++) {
      Pca9557.device[chip].r1 = 0xFF;
      Pca9557.device[chip].safe_r1 = 0xFF;
      Pca9557.device[chip].r3 = 0xFF;
      Pca9557.device[chip].input_mask = 0;
    }
#endif
    for (pin; pin < Pca9557.max_pins; pin++) {          // Max number of detected chip pins
      JsonParserToken val = arr[pin];
      if (!val) { break; }
      uint16_t mpin = val.getUInt();
#ifdef USE_PCA9538
      PCA9538TemplatePin(pin, mpin);
#endif
      if (mpin) {                                      // Above GPIO_NONE
        if ((mpin >= AGPIO(GPIO_SWT1_NP)) && (mpin < (AGPIO(GPIO_SWT1_NP) + MAX_SWITCHES_SET))) {
          mpin -= (AGPIO(GPIO_SWT1_NP) - AGPIO(GPIO_SWT1));
          Pca9557.switch_max++;
#ifndef USE_PCA9538
          PCA9557SetPinModes(pin, INPUT);
#endif
        }
        else if ((mpin >= AGPIO(GPIO_KEY1_NP)) && (mpin < (AGPIO(GPIO_KEY1_NP) + MAX_KEYS_SET))) {
          mpin -= (AGPIO(GPIO_KEY1_NP) - AGPIO(GPIO_KEY1));
          Pca9557.button_max++;
#ifndef USE_PCA9538
          PCA9557SetPinModes(pin, INPUT);
#endif
        }
        else if ((mpin >= AGPIO(GPIO_KEY1_INV_NP)) && (mpin < (AGPIO(GPIO_KEY1_INV_NP) + MAX_KEYS_SET))) {
          bitSet(Pca9557.button_inverted, mpin - AGPIO(GPIO_KEY1_INV_NP));
          mpin -= (AGPIO(GPIO_KEY1_INV_NP) - AGPIO(GPIO_KEY1));
          Pca9557.button_max++;
#ifndef USE_PCA9538
          PCA9557SetPinModes(pin, INPUT);
#endif
        }
        else if ((mpin >= AGPIO(GPIO_REL1)) && (mpin < (AGPIO(GPIO_REL1) + MAX_RELAYS_SET))) {
          Pca9557.relay_max++;
#ifndef USE_PCA9538
          PCA9557PinMode(pin, OUTPUT);
#endif
        }
        else if ((mpin >= AGPIO(GPIO_REL1_INV)) && (mpin < (AGPIO(GPIO_REL1_INV) + MAX_RELAYS_SET))) {
          bitSet(Pca9557.relay_inverted, mpin - AGPIO(GPIO_REL1_INV));
          mpin -= (AGPIO(GPIO_REL1_INV) - AGPIO(GPIO_REL1));
          Pca9557.relay_max++;
#ifndef USE_PCA9538
          PCA9557PinMode(pin, OUTPUT);
#endif
        }
        else if (mpin == AGPIO(GPIO_OUTPUT_HI)) {
#ifndef USE_PCA9538
          PCA9557PinMode(pin, OUTPUT);
          PCA9557DigitalWrite(pin, 1);
#endif
        }
        else if (mpin == AGPIO(GPIO_OUTPUT_LO)) {
#ifndef USE_PCA9538
          PCA9557PinMode(pin, OUTPUT);
          PCA9557DigitalWrite(pin, 0);
#endif
        }
        else { mpin = 0; }
        Pca9557_gpio_pin[pin] = mpin;
      }
      if ((Pca9557.switch_max >= MAX_SWITCHES_SET) ||
          (Pca9557.button_max >= MAX_KEYS_SET) ||
          (Pca9557.relay_max >= MAX_RELAYS_SET)) {
        AddLog(LOG_LEVEL_INFO, PSTR(PCA9557_LOG "Max reached (S%d/B%d/R%d)"), Pca9557.switch_max, Pca9557.button_max, Pca9557.relay_max);
        break;
      }
    }
    Pca9557.max_pins = pin;                             // Max number of configured pins
  }

//  AddLog(LOG_LEVEL_DEBUG, PSTR(PCA9557_LOG "Pins %d, Pca9557_gpio_pin %*_V"), Pca9557.max_pins, Pca9557.max_pins, (uint8_t*)Pca9557_gpio_pin);

  return true;
}

uint32_t PCA9557TemplateGpio(void) {
  String pcatmplt = PCA9557TemplateLoadFile();
  uint32_t len = pcatmplt.length() +1;
  if (len < 7) { return 0; }                           // No PcaTmplt found

  JsonParser parser((char*)pcatmplt.c_str());
  JsonParserObject root = parser.getRootObject();
  if (!root) { return 0; }

  JsonParserArray arr = root[PSTR(D_JSON_GPIO)];
  if (arr.isArray()) {
    return arr.size();                                // Number of requested pins
  }
  return 0;
}

void PCA9557ModuleInit(void) {
  int32_t pins_needed = PCA9557TemplateGpio();
  if (!pins_needed) {
    AddLog(LOG_LEVEL_DEBUG_MORE, PSTR(PCA9557_LOG "Invalid template"));
    return;
  }

#if PCA9557_FIXED_SLOTS
  uint32_t slots_needed = (pins_needed + 7) / 8;
  uint32_t slots_available = PCA9557_ADDR_END - PCA9557_ADDR_START;
  if (slots_needed > slots_available) {
    AddLog(LOG_LEVEL_ERROR, PSTR(PCA9557_LOG "Template needs %d slots, maximum is %d"),
           slots_needed, slots_available);
    return;
  }
  Pca9557.max_devices = slots_needed;
  Pca9557.max_pins = slots_needed * 8;
  for (Pca9557.chip = 0; Pca9557.chip < slots_needed; Pca9557.chip++) {
    tPca9557Device &device = Pca9557.device[Pca9557.chip];
    device.address = PCA9557_ADDR_START + Pca9557.chip;
    device.pins = 8;
    device.present = false;
    if (I2cSetDevice(device.address)) {
      device.present = true;
      uint8_t polarity;
      uint8_t config;
      if (PCA9557ValidRead(PCA9557_R2, &polarity) &&
          PCA9557ValidRead(PCA9557_R3, &config)) {
        I2cSetActiveFound(device.address, PCA9557_NAME);
      } else {
        device.present = false;
        AddLog(LOG_LEVEL_INFO, PSTR(PCA9557_LOG "Slot %d (0x%02X) absent"),
               Pca9557.chip, device.address);
      }
    } else {
      AddLog(LOG_LEVEL_INFO, PSTR(PCA9557_LOG "Slot %d (0x%02X) absent"),
             Pca9557.chip, device.address);
    }
  }
#else
  uint8_t pca9557_address = PCA9557_ADDR_START;
  while ((Pca9557.max_devices < PCA9557_MAX_DEVICES) && (pca9557_address < PCA9557_ADDR_END)) {
    Pca9557.chip = Pca9557.max_devices;
    if (I2cSetDevice(pca9557_address)) {
      Pca9557.device[Pca9557.chip].address = pca9557_address;
      Pca9557.device[Pca9557.chip].present = true;

      uint8_t buffer;
      if (PCA9557ValidRead(PCA9557_R2, &buffer)) {
        I2cSetActiveFound(pca9557_address, PCA9557_NAME);
        Pca9557.device[Pca9557.chip].pins = 8;
#ifdef USE_TCA9554
        if (ResetReasonPowerOn()) {               // Fix power on relay toggle
          PCA9557Write(PCA9557_R1, 0x00);         // Output state (TCA9554 power on is 0xFF, PCA9557 is 0x00)
//          PCA9557Write(PCA9557_R3, 0x00);       // Config direction as output
        }
#endif  // USE_TCA9554
        PCA9557Write(PCA9557_R2, 0b00000000);     // Disable polarity inversion
        Pca9557.max_devices++;

        Pca9557.max_pins += Pca9557.device[Pca9557.chip].pins;
        pins_needed -= Pca9557.device[Pca9557.chip].pins;
      } else {
        Pca9557.device[Pca9557.chip].present = false;
      }
    }
    if (pins_needed) {
      pca9557_address++;
    } else {
      pca9557_address = PCA9557_ADDR_END;
    }
  }
#endif

  if (!Pca9557.max_devices) { return; }

  Pca9557_gpio_pin = (uint16_t*)calloc(Pca9557.max_pins, 2);
  if (!Pca9557_gpio_pin) { return; }

  if (!PCA9557LoadTemplate()) {
    AddLog(LOG_LEVEL_INFO, PSTR(PCA9557_LOG "No valid template found"));  // Too many GPIO's
    Pca9557.max_devices = 0;
    return;
  }

#ifdef USE_PCA9538
  for (uint8_t chip = 0; chip < Pca9557.max_devices; chip++) {
    if (Pca9557.device[chip].present) {
      if (!PCA9538InitChip(chip)) {
        Pca9557.device[chip].present = false;
        AddLog(LOG_LEVEL_ERROR, PSTR(PCA9557_LOG "Slot %d (0x%02X) initialization failed"),
               chip, Pca9557.device[chip].address);
      }
    }
  }
#endif

  Pca9557.relay_offset = TasmotaGlobal.devices_present;
  Pca9557.relay_max -= UpdateDevicesPresent(Pca9557.relay_max);

  Pca9557.button_offset = -1;
  Pca9557.switch_offset = -1;
}

void PCA9557ServiceInput(void) {
  // I found no reliable way to receive interrupts; noise received at undefined moments - unstable usage
  // Pca9557.interrupt = false;
  // This works with no interrupt
  uint32_t pin_offset = 0;
  uint32_t gpio;
  for (Pca9557.chip = 0; Pca9557.chip < Pca9557.max_devices; Pca9557.chip++) {
    if (!Pca9557.device[Pca9557.chip].present) {
      pin_offset += Pca9557.device[Pca9557.chip].pins;
      continue;
    }
    gpio = PCA9557Read(PCA9557_R0);             // Read PCA9557 gpio

//    AddLog(LOG_LEVEL_DEBUG_MORE, PSTR(PCA9557_LOG "Chip %d, State %02X"), Pca9557.chip, gpio);

    uint32_t mask = 1;
    for (uint32_t pin = 0; pin < Pca9557.device[Pca9557.chip].pins; pin++) {
      uint32_t state = ((gpio & mask) != 0);
      uint32_t lpin = PCA9557GetPin(pin_offset + pin);  // 0 for None, 32 for KEY1, 160 for SWT1, 224 for REL1
      uint32_t index = lpin & 0x001F;                  // Max 32 buttons or switches
      lpin = BGPIO(lpin);                              // UserSelectablePins number
      if (GPIO_KEY1 == lpin) {
        ButtonSetVirtualPinState(Pca9557.button_offset + index, (state != bitRead(Pca9557.button_inverted, index)));
      }
      else if (GPIO_SWT1 == lpin) {
        SwitchSetVirtualPinState(Pca9557.switch_offset + index, state);
      }
      mask <<= 1;
    }
    pin_offset += Pca9557.device[Pca9557.chip].pins;
  }
}

void PCA9557Power(void) {
  // XdrvMailbox.index = 32-bit rpower bit mask
  // Use absolute relay indexes unique with main template
  power_t rpower = XdrvMailbox.index;
  uint32_t relay_max = TasmotaGlobal.devices_present;
  if (!Pca9557.base) {
    // Use relative and sequential relay indexes
    rpower >>= Pca9557.relay_offset;
    relay_max = Pca9557.relay_max;
  }
  for (uint32_t index = 0; index < relay_max; index++) {
    power_t state = rpower &1;
    if (PCA9557PinUsed(GPIO_REL1, index)) {
      uint32_t pin = PCA9557Pin(GPIO_REL1, index) & 0x3F;   // Fix possible overflow over 63 gpios
      PCA9557DigitalWrite(pin, bitRead(Pca9557.relay_inverted, index) ? !state : state);
    }
    rpower >>= 1;                                      // Select next power
  }
}


bool PCA9557AddButton(void) {
  // XdrvMailbox.index = button/switch index
  uint32_t index = XdrvMailbox.index;
  if (!Pca9557.base) {
    // Use relative and sequential button indexes
    if (Pca9557.button_offset < 0) { Pca9557.button_offset = index; }
    index -= Pca9557.button_offset;
    if (index >= Pca9557.button_max) { return false; }
  } else {
    // Use absolute button indexes unique with main template
    if (!PCA9557PinUsed(GPIO_KEY1, index)) { return false; }
    Pca9557.button_offset = 0;
  }
  XdrvMailbox.index = (PCA9557DigitalRead(PCA9557Pin(GPIO_KEY1, index)) != bitRead(Pca9557.button_inverted, index));
  return true;
}

bool PCA9557AddSwitch(void) {
  // XdrvMailbox.index = button/switch index
  uint32_t index = XdrvMailbox.index;
  if (!Pca9557.base) {
    // Use relative and sequential switch indexes
    if (Pca9557.switch_offset < 0) { Pca9557.switch_offset = index; }
    index -= Pca9557.switch_offset;
    if (index >= Pca9557.switch_max) { return false; }
  } else {
    // Use absolute switch indexes unique with main template
    if (!PCA9557PinUsed(GPIO_SWT1, index)) { return false; }
    Pca9557.switch_offset = 0;
  }
  XdrvMailbox.index = PCA9557DigitalRead(PCA9557Pin(GPIO_SWT1, index));
  return true;
}
/*********************************************************************************************\
 * Interface
\*********************************************************************************************/

bool Xdrv69(uint32_t function) {
  bool i2c_enabled = false;
  i2c_enabled = I2cEnabled(XI2C_81);
  if (!i2c_enabled) { return false; }

  bool result = false;

  if (FUNC_SETUP_RING2 == function) {
    PCA9557ModuleInit();
  } else if (Pca9557.max_devices) {
    switch (function) {
      case FUNC_EVERY_100_MSECOND:
        if (Pca9557.button_max || Pca9557.switch_max) {
          PCA9557ServiceInput();
        }
        break;
      case FUNC_SET_POWER:
        PCA9557Power();
        break;
      case FUNC_ADD_BUTTON:
        result = PCA9557AddButton();
        break;
      case FUNC_ADD_SWITCH:
        result = PCA9557AddSwitch();
        break;
      case FUNC_ACTIVE:
        result = true;
        break;
    }
  }
  return result;
}

#endif  // USE_PCA9557, USE_PCA9538 or USE_TCA9554
#endif  // USE_I2C
