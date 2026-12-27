# Animation DSL (work in progress)

A DSL for LED strip animations, transpiled to Berry. It was written from scratch and replaces the earlier animation framework and its DSL.

This directory is the same in two repositories:

- Tasmota, where it is a firmware library, compiled only with `#define USE_BERRY_ANIM_1D` (and `USE_BERRY_ANIM_1D_DSL` for the transpiler);
- the Tasmota Berry emulator, where it is developed and tested. The scripts (`*.sh`) and `tools/` exist only there.

| Path | Content |
|---|---|
| `docs/Quick_Start.md` | the language in 12 steps, each with a complete program; how to run a program and keep it on a device |
| `docs/Writing_Effects.md` | how to design an effect: method, idioms, what goes wrong and its fix, the first DSL translated, the limits |
| `docs/Dsl_Reference.md` | language reference, and the contract of the runtime the generated code calls |
| `src/anim_1d_dsl.be` | single-pass transpiler: DSL source to Berry source |
| `src/anim_1d.be` | runtime: the engine (animations, fades, sequences, triggers, inputs, performance counters) |
| `src/anim_1d_webui.be` | web page of the Tasmota web interface: edit a program, transpile it, run it |
| `src/be_anim_1d_ntv.c` | runtime: the kernels in C, class `anim_1d_ntv`. Everything that loops over LEDs is here |
| `src/be_anim_1d.c` | includes the solidified transpiler and engine (`src/solidify/*.h`, generated) |
| `src/berry_anim_1d.h`, `library.json` | make this directory a PlatformIO library |
| `solidify_all.be`, `solidify_all_python.be` | generate `src/solidify/*.h` from `src/*.be` |
| `src/tests/` | tests of the transpiler, of the runtime, and comparison of the C kernels with the Berry ones |
| `src/tests/anim_1d_ref.be` | the kernels in Berry: the reference for the C ones. Not in the firmware |
| `anim_tutorials/` | the tutorial: 33 programs in 8 chapters |
| `anim_tutorials/compiled/` | the Berry code generated for each tutorial, with its source as comments |
| `anim_examples/` | one effect per file |

## Use

In Berry:

```berry
import anim_1d_dsl
var berry_code = anim_1d_dsl.transpile(dsl_source)      # raises "dsl_error" with "line N: message"
compile(berry_code)()                         # replaces the running program
```

`import anim_1d` gives the engine, for Berry code that feeds inputs, fires events or reads the state (see section 12 and Appendix A of the reference).

## In Tasmota

| Option | Flash | Adds |
|---|---|---|
| `#define USE_BERRY_ANIM_1D` | 16.4 KB | module `anim_1d` (the engine) and class `anim_1d_ntv` (the kernels): what a transpiled program needs to run |
| `#define USE_BERRY_ANIM_1D_DSL` | +34.3 KB | module `anim_1d_dsl` (the transpiler), to transpile on the device, and module `anim_1d_webui` (its web page). It has no effect without the first option |

The sizes were measured on an ESP32 firmware. For comparison, `my_user_config.h` gives 81 KB for the earlier framework (`USE_BERRY_ANIMATION`) and +98 KB for its transpiler (`USE_BERRY_ANIMATION_DSL`).

Add them to `user_config_override.h`. They need `USE_BERRY` and `USE_WS2812`, on ESP32. They do not depend on `USE_BERRY_ANIMATION` (the earlier framework): the modules and the C symbols of the two have different names.

The engine is created by the first `import anim_1d`, and the transpiler is only used when a program is transpiled. With the transpiler, the firmware imports `anim_1d_webui` at boot, which adds the web page and loads nothing else.

On the WS2812 strip of Tasmota (GPIO `WS2812 - 1`), a program selects the light scheme that leaves the strip to Berry, follows `Dimmer`, and pauses on `Power OFF`. It uses `light.scheme()` of the Berry module `light`, added to Tasmota for it: `light.scheme()` gives the current scheme, `light.scheme(n)` selects one, and `light.scheme("berry")` selects the one that leaves the strip to Berry. Other strips, given with `anim_1d.use_strip()`, are independent of the light. See "Strip and brightness" in `docs/Dsl_Reference.md`.

### Web page

With `USE_BERRY_ANIM_1D_DSL` (and the web server), the Tools menu of the web interface has a button **LED Anim-1D Editor**. Its page, `/anim_1d`, has an editor for the program, the buttons **Transpile & Run**, **Transpile Only** and **Stop Animation**, and shows the generated Berry code. Both texts can be copied: the generated code is what a firmware without the transpiler needs.

The button **Open LED Anim-1D Studio** opens the studio, a web page outside of the device where programs are tried on a simulated strip. Its button **Send to** the device sends the program back to this page, with the Berry code that the studio generated from it, and this page runs that code at once. The page accepts a program only from the studio window that it opened itself, and the request to the device comes from the page: no password leaves the device page and `SetOption128` stays off. The address of the studio is `BERRY_ANIM_1D_STUDIO_URL` (`src/be_anim_1d_ntv.c`), which `user_config_override.h` can define. Its default is `https://ota.tasmota.com/led/ledstudio.html`. Whoever controls that address can run Berry code on a device while its page has the studio open.

The page runs code on the device, so it answers only after `webserver.check_privileged_access()`, as the other Tasmota pages that change something: when a web password is set, the browser has to be logged in. The page chooses the strip (`WS2812 - 1` or another configured one, with its number of LEDs) and keeps the program it runs for the boot, in `anim_1d.be` or `anim_1d_ch<N>_<LEDS>.be`; **Stop Animation** removes it. The firmware starts it after `autoexec.be` (`xdrv_52_7_berry_embedded.ino`, `xdrv_52_9_berry.ino`), see "Program kept for the boot" in `docs/Dsl_Reference.md`.

Without the transpiler, transpile on another machine (`tools/transpile.be` in the emulator repository, or the browser simulator) and copy the generated Berry file to the device.

What is outside of this directory:

| File | Change |
|---|---|
| `lib/libesp32/berry/default/be_modtab.c` | modules `anim_1d`, `anim_1d_dsl` and `anim_1d_webui`, class `anim_1d_ntv` |
| `tasmota/tasmota_xdrv_driver/xdrv_52_7_berry_embedded.ino` | imports `anim_1d_webui` at boot, when the firmware has the transpiler and the web server |
| `pio-tools/gen-berry-structures.py` | this directory is solidified, and scanned for constant objects |
| `pio-tools/compare-berry-solidify.py` | this directory is in the comparison of the two solidifiers |
| `tasmota/tasmota_xdrv_driver/xdrv_52_9_berry.ino` | includes `berry_anim_1d.h`, so that the library is linked |
| `tasmota/my_user_config.h` | the two options, commented out |

The engine writes its performance counters to the log every 5 seconds at log level 3 (`WebLog 3`): see Appendix A of the reference.

## In the emulator repository

Run from the root of the repository.

```
lib/libesp32/berry_anim_1d/run_tests.sh             # all tests; must end with 0 failures and 0 differences
lib/libesp32/berry_anim_1d/test_solidified.sh       # same tests on the solidified code, as in the firmware
lib/libesp32/berry_anim_1d/measure_size.sh          # solidify, and count instructions and constants
lib/libesp32/berry_anim_1d/compile_tutorials.sh     # regenerate anim_tutorials/compiled/
lib/libesp32/berry_anim_1d/render.sh IN.anim OUT.png [leds=60] [seconds=20] [fps=25]
```

`render.sh` draws a timeline without a browser: each row of the image is one frame, time goes down.

After changing `src/*.be`, `anim_examples/` or `anim_tutorials/`, regenerate the bundles of the browser simulator:

```
python3 scripts/bundle-berry-modules.py
python3 scripts/bundle-animation-examples.py
```

After changing `src/be_anim_1d_ntv.c`, rebuild the interpreter. `make clean` is not needed.

```
make -C berry-lang                                               # native: ./berry
source emsdk/emsdk_env.sh && make -C berry-lang BUILD_MODE=emsdk   # browser: dist/berry.js, and the bundles
```

The browser caches `berry.js`: reload without cache after a rebuild.

### Copy to Tasmota

```
rsync -a --delete --exclude .DS_Store --exclude '*.sh' --exclude tools --exclude 'src/solidify/*.h' --exclude '*.png' \
  lib/libesp32/berry_anim_1d/ TASMOTA/lib/libesp32/berry_anim_1d/
```

## Status

- The transpiler implements the whole language of the reference.
- The runtime works in the emulator, natively and in the browser, with the kernels in C.
- The solidified transpiler, engine and web page pass the tests in the emulator (`test_solidified.sh`). The web page was also tried in a browser, served by a test server that calls the Berry handler.
- In Tasmota, both solidifiers give the same output, and a firmware with both options was built and runs on an ESP32. It takes 16.4 KB of flash for the engine and the kernels, and 34.3 KB more with the transpiler and the web page. Its RAM use has not been measured.
- A running program allocates no Berry object, so that the garbage collector has nothing to collect; a test checks it on every example and tutorial.
- Generated programs call `anim_1d.begin(0x0200)` to require runtime contract version 2.00 or newer before they replace the current program. One animation is limited to 256 total array elements at startup and 256 total DSL-loop iterations per frame; excessive runtime parameter values stop only that animation.
- `every` uses fixed-step deadlines, catches up at most five updates after a late frame, then discards the remaining backlog.
- `rotate(field, count)` carries state across the join of a closed 1-D ring without changing the open-edge behavior of `shift` or `blur`. Retriggering a waiting `on` handler cancels its old wait and restarts that handler once.
