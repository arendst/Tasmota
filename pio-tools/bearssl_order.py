# Link the BearSSL of Tasmota instead of the one precompiled in the ESP8266 SDK.
#
# The linker takes a function from the first library after the one which needs it.
# PlatformIO sorts the libraries by their dependencies, so lib_ssl/bearssl-esp8266
# can come before tls_mini, which uses it. Most of BearSSL is then taken from the
# -lbearssl of the SDK, which is another version built with other settings.
# Move the library of Tasmota behind all others, directly before -lbearssl.

Import("env")

from os.path import basename

OWN_BEARSSL = "libbearssl-esp8266.a"
SDK_BEARSSL = "bearssl"

if env["PIOPLATFORM"] == "espressif8266":
    libs = env.Flatten(env.get("LIBS", []))
    own = [lib for lib in libs if basename(str(lib)) == OWN_BEARSSL]
    if own:
        libs = [lib for lib in libs if lib not in own]
        pos = libs.index(SDK_BEARSSL) if SDK_BEARSSL in libs else len(libs)
        libs[pos:pos] = own
        env.Replace(LIBS=libs)
