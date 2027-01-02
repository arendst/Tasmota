/*
 * Stubs to keep unused framework code out of ESP32 firmware.
 *
 * Based on ESPEasy commit b788cd5 by Ton Huisman.
 * Compiled by pio-tools/esp32_stubs.py for ESP32 builds.
 *
 * Define USE_PPP (build_flags) to keep the lwIP PPP stack.
 * Define USE_GLOBAL_DESTRUCTORS (build_flags) to keep the registration of
 * destructors of global objects.
 */

#ifdef ESP32

#include <sdkconfig.h>
#include <esp_err.h>
#include <stddef.h>

// NOLINTBEGIN(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp,readability-identifier-naming)

/*********************************************************************************************\
 * lwIP PPP stack
 *
 * The framework libs are built with CONFIG_LWIP_PPP_SUPPORT, so lwip_init() and esp_netif
 * always reference the PPP code. These are all functions of the PPP objects in liblwip.a and
 * libesp_netif.a which are referenced from other objects. With them defined here the linker
 * does not fetch the PPP objects.
 *
 * They are weak, so the real functions win if something else does fetch the PPP objects.
\*********************************************************************************************/

#if defined(CONFIG_LWIP_PPP_SUPPORT) && !defined(USE_PPP)

#define PPP_STUB __attribute__((weak, used))

extern "C" {

// Called from lwip_init()
PPP_STUB int ppp_init(void) { return 0; }

// Called from esp_netif for a PPP netif only. As no PPP netif can be created
// the other functions are never reached.
PPP_STUB void *esp_netif_new_ppp(void *, const void *) { return nullptr; }
PPP_STUB void esp_netif_destroy_ppp(void *) {}
PPP_STUB esp_err_t esp_netif_start_ppp(void *) { return ESP_ERR_NOT_SUPPORTED; }
PPP_STUB esp_err_t esp_netif_stop_ppp(void *) { return ESP_ERR_NOT_SUPPORTED; }
PPP_STUB esp_err_t esp_netif_ppp_set_auth_internal(void *, int, const char *, const char *) { return ESP_ERR_NOT_SUPPORTED; }
PPP_STUB esp_err_t esp_netif_ppp_set_default_netif(void *) { return ESP_ERR_NOT_SUPPORTED; }
PPP_STUB esp_err_t esp_netif_lwip_ppp_input(void *, void *, size_t, void *) { return ESP_ERR_NOT_SUPPORTED; }

}  // extern "C"

#endif  // CONFIG_LWIP_PPP_SUPPORT && !USE_PPP

/*********************************************************************************************\
 * Destructors of global and static objects
 *
 * The compiler registers these with __cxa_atexit() to be called on exit(). The firmware never
 * exits and a restart does not call them. With this empty version visible to LTO the calls
 * and the destructors which are not used elsewhere are removed.
 * Destructors of objects on stack or heap are not affected.
 *
 * Do NOT add attributes like used, weak or noinline, they prevent the optimization.
\*********************************************************************************************/

#ifndef USE_GLOBAL_DESTRUCTORS

extern "C" int __cxa_atexit(void (*)(void *), void *, void *) noexcept { return 0; }

#endif  // USE_GLOBAL_DESTRUCTORS

// NOLINTEND(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp,readability-identifier-naming)

#endif  // ESP32
