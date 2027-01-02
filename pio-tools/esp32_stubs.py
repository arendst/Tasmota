# Compile pio-tools/esp32_stubs.cpp into ESP32 firmware. The stubs keep the
# unused lwIP PPP stack and the destructors of global objects out of the build.
#
# To opt out define USE_PPP and / or USE_GLOBAL_DESTRUCTORS in build_flags for
# the affected env.

import os

Import("env")

env.BuildSources(
    os.path.join("$BUILD_DIR", "esp32_stubs"),
    os.path.join(env.subst("$PROJECT_DIR"), "pio-tools"),
    src_filter=["-<*>", "+<esp32_stubs.cpp>"],
)
