# Script editor for the Scripter page

Optional add-on for `/s10` ("Configure script"). It turns the plain text field into a small
editor. **Off by default**; without the define the firmware is unchanged.

```c
#define USE_SCRIPT_WEB_EDITOR   // about 6.9k flash on an ESP8266, 7.6k without a file system
```

With a file system it needs `USE_SCRIPT_WEB_DISPLAY`, otherwise the compiler warns and leaves it
out. An ESP8266 without a file system (1M) is supported too, see below. Tested on an ESP8266 with
4M (Safari/WebKit and Chromium) and 1M (WebKit) and on an ESP32-C3 (Chromium). Not tested:
Firefox, phones, a device with a web password.

## What it does

- Highlighting: numbers, numeric variables and functions in red/orange, text, string variables
  and functions in green. The type comes from the `>D` section; unknown names stay plain.
- The commented source is kept on the device as `/<name>.tas`. The stripped version (no comment
  lines, empty lines, indents) becomes `/script.txt`, so comments do not count against the
  script buffer. Its second line `;<name>.tas` names the source. The rules are those of the Mac editor:
  comments behind a statement stay.
- "Load ..." lists the `*.tas` files on the device and, on request, the examples in
  `gemu2015/Sonoff-Tasmota`. The browser fetches those itself, only when that entry is picked.
- "Load ... / Computer" opens a local file, the arrow button saves a copy on the computer.
- Saving stays on the page.

| Function | Keys |
|---|---|
| Search, next / previous | Ctrl/Cmd+F, Enter / Shift+Enter, Ctrl/Cmd+G |
| Go to line 120 | `:120` in the search field |
| Replace one / all | buttons |
| Comment on/off | `;` button, Ctrl/Cmd+`/` or `#` |
| Move / duplicate a line | Alt+Up, Alt+Down / Ctrl/Cmd+D |
| Save | Ctrl/Cmd+S |

## ESP8266 without a file system (1M)

For builds with `EEP_SCRIPT_SIZE 8192` (or 4096). The browser packs the commented source (gzip) and
the device keeps it in two flash sectors at `0xEF000`, below the script. There is room for one
source, up to 8186 bytes packed. The device never unpacks it. Address: `/se.src`.

**An OTA update overwrites both the source and the active script** (the script also without this
editor). Save a copy on the computer first.

## Firmware side

All of it is inside `#ifdef USE_SCRIPT_WEB_EDITOR` in `xdrv_10_scripter.ino`: one script tag on
the page and the address `/se.js`, without a file system also `/se.src`.

## Changing it

Edit `sedit.js`, then run `python3 build.py`. It writes `tasmota/include/script_editor.h`.
