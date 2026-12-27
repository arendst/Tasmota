# Tests of the web page (anim_1d_webui), with a stand-in for the Tasmota web server
#
# Run from the repository root with:
#   lib/libesp32/berry_anim_1d/run_tests.sh

import sys
sys.path().push("lib/libesp32/berry_anim_1d/src")
sys.path().push("lib/libesp32/berry_anim_1d/src/tests")

import global
import tasmota
import string
import json
import webserver
import anim_1d
import anim_1d_webui
import os
import gpio
import light
import path

var failures = 0
var checks = 0
def ok(cond, label)
  checks += 1
  if !cond
    failures += 1
    print("FAIL: " + label)
  end
end
def has(s, sub)  return string.find(s, sub) >= 0  end
def post(args)  return json.load(webserver.request("/anim_1d", args))  end

var ui = anim_1d_webui
anim_1d.use_strip(global.Leds(10))
# the program kept for the boot goes to a directory of the tests, emptied first
var dir = "/tmp/anim_1d_webui_test/"
if !path.exists(dir)  os.mkdir(dir)  end
for f : path.listdir(dir)  path.remove(dir + f)  end
anim_1d.dir = dir
def files()  return path.listdir(dir).concat(" ")  end
tasmota.set_millis(1000)

ok(classname(ui) == "anim_1d_webui", "import gives the page object")
ui.web_add_handler()
ok(webserver.routes.contains("/anim_1d"), "the route is registered")

webserver.out = ""
ui.web_add_console_button()
ok(has(webserver.out, "action='anim_1d'") && has(webserver.out, "LED Anim-1D Editor"), "button of the Tools menu")

# the page
var page = webserver.request("/anim_1d", {})
ok(has(page, "<textarea id='dsl'") && has(page, "<textarea id='out'"), "page: editor and generated code")
ok(has(page, "anim eye {"), "page: default program")
ok(has(page, "'/anim_1d'"), "page: posts to its own address")

# without access: nothing is sent, nothing is run
webserver.allow = false
ok(webserver.request("/anim_1d", {}) == "", "no access: no page")
ok(webserver.request("/anim_1d", {"action": "run", "dsl": "anim a { draw 0xFF0000 }  run a"}) == "", "no access: no answer")
ok(size(anim_1d.anims) == 0, "no access: nothing runs")
ok(has(ui.dsl, "anim eye {"), "no access: the program is not stored")
webserver.allow = true

# the default program transpiles
var r = post({"action": "transpile", "dsl": ui.DEFAULT})
ok(r.find("error") == nil && r["message"] == "Transpiled", "transpile: message")
ok(webserver.mime == "application/json", "the answer is JSON")
ok(has(r["berry"], "class eye_c : anim_1d.anim"), "transpile: generated code")
ok(size(anim_1d.anims) == 0, "transpile: nothing runs")

# run
r = post({"action": "run", "dsl": "anim a { draw 0xFF0000 }  run a"})
ok(r.find("error") == nil && r["message"] == "Animation started on WS2812-1", "run: message")
ok(has(r["berry"], "anim_1d.play(a_,0)"), "run: generated code")
ok(size(anim_1d.anims) == 1, "run: the animation runs")
tasmota.set_millis(1100)
anim_1d.tick(1100)
ok(anim_1d.strip.get_pixel_color(0) == 0xFF0000, "run: the strip is lit")
ok(files() == "anim_1d.be" && r["kept"] == "anim_1d.be", "run: the program is kept for the boot")
ok(has(webserver.request("/anim_1d", {}), "Kept for the boot: <span id='kp'>anim_1d.be</span>"), "page: the kept program")

# the editor shows the last program, escaped
r = post({"action": "transpile", "dsl": "anim a { draw 0x00FF00 * (x < 50%) }  # </textarea><b>"})
ok(r.find("error") == nil, "transpile: a program with HTML characters")
page = webserver.request("/anim_1d", {})
ok(has(page, "x &lt; 50%") && has(page, "&lt;/textarea&gt;&lt;b&gt;") && !has(page, "</textarea><b>"), "page: the program is escaped")
ok(size(anim_1d.anims) == 1, "transpile: the running animation is not touched")

# errors
r = post({"action": "run", "dsl": "anim a { draw }"})
ok(r.find("message") == nil && has(r["error"], "dsl_error: line 1"), "transpile error: reported with its line")
ok(r.find("berry") == nil, "transpile error: no code")
ok(size(anim_1d.anims) == 1, "transpile error: the running animation is not touched")
r = post({"action": "run", "dsl": 'berry "raise \'value_error\', \'boom\'"'})
ok(has(r["error"], "value_error: boom") && has(r["berry"], "boom"), "run error: reported, with the code")

# stop
post({"action": "run", "dsl": "anim a { draw 0xFF0000 }  run a"})
r = post({"action": "stop"})
ok(r["message"] == "Animation stopped", "stop: message")
ok(size(anim_1d.anims) == 0, "stop: nothing runs")
tasmota.set_millis(1200)
anim_1d.tick(1200)
ok(anim_1d.strip.get_pixel_color(0) == 0x000000, "stop: the strip is black")
ok(files() == "" && r["kept"] == "", "stop: the kept program is removed")

# the studio: its button, and the address it opens
page = webserver.request("/anim_1d", {})
ok(has(page, "<button id='os' data-u='https://ota.tasmota.com/led/ledstudio.html' onclick='os()'"), "studio: button with the address of the firmware")
ok(has(page, "e.source!==sw||e.origin!==so"), "studio: a message is checked against the window and the origin of the studio")
ui.studio = "http://127.0.0.1:1/s.html?a='b\"<c>"
page = webserver.request("/anim_1d", {})
ok(has(page, "data-u='http://127.0.0.1:1/s.html?a=&#39;b&quot;&lt;c&gt;'"), "studio: the address can be replaced, and is escaped")
ui.studio = nil

# Berry code from the studio: run as it is, and the program is kept for the editor
var green = "anim g { draw 0x00FF00 }  run g"
var code = post({"action": "transpile", "dsl": green})["berry"]
r = post({"action": "berry", "code": code, "dsl": green})
ok(r.find("error") == nil && r["message"] == "Animation started on WS2812-1", "berry: message")
ok(r.find("berry") == nil, "berry: the code is not sent back")
ok(size(anim_1d.anims) == 1, "berry: the animation runs")
tasmota.set_millis(1300)
anim_1d.tick(1300)
ok(anim_1d.strip.get_pixel_color(0) == 0x00FF00, "berry: the strip is lit")
ok(ui.dsl == green && has(webserver.request("/anim_1d", {}), "anim g {"), "berry: the editor shows the program")
ok(files() == "anim_1d.be", "berry: the program is kept for the boot")
r = post({"action": "berry", "code": "raise 'value_error', 'boom'", "dsl": green})
ok(r.find("message") == nil && has(r["error"], "value_error: boom"), "berry error: reported")
r = post({"action": "berry", "code": "anim x {", "dsl": green})
ok(r.find("message") == nil && has(r["error"], "syntax_error"), "berry: code that does not compile is reported")
post({"action": "stop"})
webserver.allow = false
ok(webserver.request("/anim_1d", {"action": "berry", "code": code, "dsl": green}) == "", "berry, no access: no answer")
ok(size(anim_1d.anims) == 0, "berry, no access: nothing runs")
webserver.allow = true

# the strip: WS2812-2 is configured, WS2812-3 is not
gpio.configure(gpio.WS2812, 1, 5)
page = webserver.request("/anim_1d", {})
ok(has(page, "<option value='1' selected>WS2812-1</option><option value='2'>WS2812-2</option></select>"), "page: the configured strips")
r = post({"action": "run", "dsl": green, "ch": "2", "leds": "12"})
ok(r["message"] == "Animation started on WS2812-2" && r["kept"] == "anim_1d_ch2_12.be", "run on WS2812-2: message")
ok(anim_1d.ch == 2 && anim_1d.strip.length() == 12 && !!anim_1d.strip._p, "run on WS2812-2: a strip of 12 LEDs on its GPIO")
ok(files() == "anim_1d_ch2_12.be", "run on WS2812-2: kept instead of the program of WS2812-1")
page = webserver.request("/anim_1d", {})
ok(has(page, "<option value='2' selected>WS2812-2</option>") && has(page, "value='12'"), "page: the strip of the kept program")
r = post({"action": "run", "dsl": green, "ch": "3", "leds": "12"})
ok(has(r["error"], "WS2812-3 is not configured") && files() == "anim_1d_ch2_12.be", "run on a strip not configured: error, nothing kept")
r = post({"action": "run", "dsl": green, "ch": "2"})
ok(has(r["error"], "number of LEDs expected"), "run on WS2812-2 without a number of LEDs: error")
# boot: the kept program starts again
anim_1d.begin()
anim_1d.boot()
ok(size(anim_1d.anims) == 1 && anim_1d.ch == 2 && anim_1d.strip.length() == 12, "boot: the program of WS2812-2 starts on its strip")
gpio.configure(gpio.WS2812, 1, nil)
anim_1d.begin()
anim_1d.boot()
ok(size(anim_1d.anims) == 0, "boot: not started when its GPIO is not configured")
post({"action": "run", "dsl": green})
anim_1d.begin()
light.scheme("berry")
anim_1d.boot()
ok(size(anim_1d.anims) == 1 && anim_1d.ch == 1, "boot: the program of WS2812-1 starts in the Berry scheme")
anim_1d.begin()                  # Stop: back to scheme 0
tasmota.set_millis(1400)
anim_1d.tick(1400)
anim_1d.boot()
ok(size(anim_1d.anims) == 0, "boot: not started on WS2812-1 when the scheme is not 'berry'")
ok(light.scheme() == 0, "boot: the light keeps its scheme")
# names: only the exact names are a kept program
for f : path.listdir(dir)  path.remove(dir + f)  end
for f : ["anim_1d_ch2_012.be", "anim_1d_ch1_10.be", "anim_1d_ch2_0.be", "anim_1d_chx_5.be", "anim_1d_ch2_10.bec", "anim_1d_test.be"]
  var h = open(dir + f, "w")  h.close()
end
ok(anim_1d.kept() == nil, "names: other files are not a kept program")
post({"action": "stop"})
ok(size(path.listdir(dir)) == 6, "stop: other files are left")
for f : path.listdir(dir)  path.remove(dir + f)  end
os.remove(dir)
print(f"{checks} checks of the web page, {failures} failures")
if failures  raise "test_failed", "web page tests failed"  end
