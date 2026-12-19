#pragma once

#include <array>
#include <atomic>
#include <stdint.h>
#include <driver/gpio.h>
#include <WString.h>
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "esp_netif.h"
#include "esp_sleep.h"
#include "esp_wifi.h"
#include "esp32-hal-bt.h"
#include "esp32-hal-periman.h"
#include "sdkconfig.h"
#include "soc/soc_caps.h"

// ESP32-S31 uses a comparator ADC instead of the 12-bit analogRead() API.
#if SOC_ADC_SUPPORTED && !defined(CONFIG_IDF_TARGET_ESP32S31)
#define GPIOVIEWER_SUPPORTS_ADC
#endif

#ifndef NO_PIN_FUNCTIONS
#if SOC_TOUCH_SENSOR_SUPPORTED
// IDF 5.x and earlier: soc/touch_sensor_periph.h; IDF 6.x+: moved to hal/touch_sensor_periph.h
#if __has_include("soc/touch_sensor_periph.h")
#include "soc/touch_sensor_periph.h"
#else
#include "hal/touch_sensor_periph.h"
#endif
#define GPIOVIEWER_SUPPORTS_TOUCH
#endif

#if SOC_GPIO_SUPPORT_HP_PERIPH_PD_SLEEP_WAKEUP && defined(GPIO_IS_HP_PERIPH_PD_WAKEUP_VALID_IO)
#define GPIOVIEWER_V4_SUPPORTS_GPIO_WAKEUP
#endif
#endif

namespace gpio_viewer_detail
{
    constexpr uint32_t maxLedcDuty(uint8_t resolution)
    {
        return 1UL << resolution;
    }

#if ESP_ARDUINO_VERSION_MAJOR >= 4
    // Arduino core 4.x can be built on IDF 5.5 or IDF 6.x; some IDF APIs below are 6.x-only.
    inline const char *imageFlashMode()
    {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
        // The descriptor uses ESP-IDF's CONFIG_ESPTOOLPY_FLASHMODE_VAL encoding.
        switch (esp_app_get_description()->spi_flash_mode)
        {
        case 1:
            return "QIO";
        case 2:
            return "QOUT";
        case 3:
            return "DIO";
        case 4:
            return "DOUT";
        case 5:
            return "OPI";
        default:
            return nullptr;
        }
#else
        return nullptr;  // IDF 5.x: esp_app_desc_t has no spi_flash_mode
#endif
    }

    inline const char *bluetoothControllerStatus()
    {
#if SOC_BT_SUPPORTED && CONFIG_BT_CONTROLLER_ENABLED && __has_include("esp_bt.h") && \
    (defined(CONFIG_BLUEDROID_ENABLED) || defined(CONFIG_NIMBLE_ENABLED))
        switch (btGetMode())
        {
        case BT_MODE_BLE:
            return "BLE";
        case BT_MODE_CLASSIC_BT:
            return "Classic";
        case BT_MODE_BTDM:
            return "Dual mode";
        default:
            if (!btStarted())
            {
                return "Idle";
            }
#if SOC_BLE_SUPPORTED && !SOC_BT_CLASSIC_SUPPORTED
            // NimBLE can start the controller without recording its mode in the HAL.
            return "BLE";
#else
            return "Mode unavailable";
#endif
        }
#else
        return nullptr;
#endif
    }

    struct StationNetworkInfo
    {
        uint16_t mtu = 0;
        int rssi = 0;
        uint8_t channel = 0;
        bool hasApInfo = false;
    };

    inline StationNetworkInfo readStationNetworkInfo(esp_netif_t *station)
    {
        StationNetworkInfo info;
        if (station == nullptr || !esp_netif_is_netif_up(station))
        {
            return info;
        }

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
        if (esp_netif_get_mtu(station, &info.mtu) != ESP_OK)
        {
            info.mtu = 0;
        }
#endif

        wifi_ap_record_t accessPoint{};
        if (esp_wifi_sta_get_ap_info(&accessPoint) == ESP_OK)
        {
            info.hasApInfo = true;
            info.rssi = accessPoint.rssi;
            info.channel = accessPoint.primary;
        }
        return info;
    }

    inline String lastWakeSourcesJson(uint32_t causes)
    {
        // Undefined and All are sentinel values rather than wake sources.
        static constexpr struct
        {
            esp_sleep_source_t source;
            const char *label;
        } wakeSources[] = {
            {ESP_SLEEP_WAKEUP_TIMER, "Timer"},
            {ESP_SLEEP_WAKEUP_GPIO, "GPIO"},
            {ESP_SLEEP_WAKEUP_EXT0, "EXT0"},
            {ESP_SLEEP_WAKEUP_EXT1, "EXT1"},
            {ESP_SLEEP_WAKEUP_TOUCHPAD, "Touch"},
            {ESP_SLEEP_WAKEUP_ULP, "ULP"},
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
            {ESP_SLEEP_WAKEUP_UART0, "UART0"},
#else
            {ESP_SLEEP_WAKEUP_UART, "UART0"},
#endif
            {ESP_SLEEP_WAKEUP_UART1, "UART1"},
#if (SOC_UART_HP_NUM > 2) && !SOC_PM_RTC_NOT_SUPPORT_UART2_WAKEUP
            {ESP_SLEEP_WAKEUP_UART2, "UART2"},
#endif
#if (SOC_UART_HP_NUM > 3) && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0))
            {ESP_SLEEP_WAKEUP_UART3, "UART3"},
#endif
#if (SOC_UART_HP_NUM > 4) && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0))
            {ESP_SLEEP_WAKEUP_UART4, "UART4"},
#endif
            {ESP_SLEEP_WAKEUP_WIFI, "Wi-Fi"},
            {ESP_SLEEP_WAKEUP_COCPU, "Coprocessor interrupt"},
            {ESP_SLEEP_WAKEUP_COCPU_TRAP_TRIG, "Coprocessor trap"},
            {ESP_SLEEP_WAKEUP_BT, "Bluetooth"},
            {ESP_SLEEP_WAKEUP_VAD, "Voice activity"},
            {ESP_SLEEP_WAKEUP_VBAT_UNDER_VOLT, "Low battery voltage"},
            {ESP_SLEEP_WAKEUP_USB, "USB"},
        };

        String json;
        for (const auto &wake : wakeSources)
        {
            if ((causes & (uint32_t{1} << wake.source)) == 0)
            {
                continue;
            }
            json += json.isEmpty() ? "[\"" : ",\"";
            json += wake.label;
            json += '"';
        }
        if (!json.isEmpty())
        {
            json += ']';
        }
        return json;
    }

#if SOC_SDMMC_HOST_SUPPORTED
    struct SDMMCBusStatus
    {
        int clockKHz = 0;
        bool ddr = false;
        bool uhs1 = false;
    };

    template <typename SdmmcCard>
    SDMMCBusStatus readSDMMCBusStatus(SdmmcCard &card)
    {
        const int clockKHz = card.cardClockKHz();
        if (clockKHz <= 0)
        {
            return {};
        }
        return {clockKHz, card.cardIsDDR(), card.cardIsUHS1()};
    }
#endif
#endif  // ESP_ARDUINO_VERSION_MAJOR >= 4

    inline peripheral_bus_type_t readPinOwner(int pin)
    {
        return perimanPinIsValid(pin) ? perimanGetPinBusType(pin) : ESP32_BUS_TYPE_MAX;
    }

    constexpr bool canReadAdc(peripheral_bus_type_t owner)
    {
#ifdef GPIOVIEWER_SUPPORTS_ADC
        return owner == ESP32_BUS_TYPE_INIT || owner == ESP32_BUS_TYPE_ADC_ONESHOT;
#else
        return false;
#endif
    }

    constexpr bool skipPinSampling(peripheral_bus_type_t owner, bool skipPeripheralPins)
    {
        if (owner == ESP32_BUS_TYPE_MAX)
        {
            return true;
        }
        return skipPeripheralPins && owner != ESP32_BUS_TYPE_INIT && owner != ESP32_BUS_TYPE_GPIO &&
               owner != ESP32_BUS_TYPE_LEDC && !canReadAdc(owner);
    }

    template <size_t PinCount>
    std::array<peripheral_bus_type_t, PinCount> readPinOwners()
    {
        std::array<peripheral_bus_type_t, PinCount> owners;
        for (size_t pin = 0; pin < PinCount; ++pin)
        {
            owners[pin] = readPinOwner(pin);
        }
        return owners;
    }

    template <size_t PinCount>
    String pinOwnersJson(const std::array<peripheral_bus_type_t, PinCount> &owners)
    {
        String json = "{";
        for (size_t pin = 0; pin < PinCount; ++pin)
        {
            const auto owner = owners[pin];
            if (owner == ESP32_BUS_TYPE_INIT || owner == ESP32_BUS_TYPE_MAX)
            {
                continue;
            }
            if (json.length() > 1)
            {
                json += ',';
            }
            String label = perimanGetTypeName(owner);
            label.replace('_', ' ');
            json += "\"" + String(pin) + "\":\"" + label + "\"";
        }
        json += '}';
        return json;
    }

#ifdef GPIOVIEWER_SUPPORTS_TOUCH
    inline uint8_t readTouchPins(uint8_t *pins, uint8_t capacity)
    {
        // The SDK map lists physical GPIOs. The channel bounds exclude internal channels.
        uint8_t count = 0;
        for (unsigned int channel = SOC_TOUCH_MIN_CHAN_ID; channel <= SOC_TOUCH_MAX_CHAN_ID && count < capacity; ++channel)
        {
            const int pin = touch_sensor_channel_io_map[channel];
            if (GPIO_IS_VALID_GPIO(pin))
            {
                pins[count++] = pin;
            }
        }
        return count;
    }
#endif

#ifdef GPIOVIEWER_V4_SUPPORTS_GPIO_WAKEUP
    constexpr bool isWakeCapablePin(int pin)
    {
        return GPIO_IS_HP_PERIPH_PD_WAKEUP_VALID_IO(pin);
    }
#endif
}
