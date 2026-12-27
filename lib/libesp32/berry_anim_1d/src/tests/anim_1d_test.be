# Tests of the `anim_1d` runtime: kernels, then the engine driven by transpiled programs
#
# Run from the repository root with:
#   lib/libesp32/berry_anim_1d/run_tests.sh

import sys
sys.path().push("lib/libesp32/berry_anim_1d/src")
sys.path().push("lib/libesp32/berry_anim_1d/src/tests")

# first argument "ref": run the engine with the Berry kernels (anim_1d_ref) instead of the native ones
var use_ref = size(_argv) > 1 && _argv[1] == "ref"

import global
import tasmota
import anim_1d_ref
import introspect
import light                  # tasmota_env/light.be: the light of the WS2812-1 strip
if use_ref  global.anim_1d_ntv = anim_1d_ref  end           # before the first `import anim_1d`
import anim_1d_dsl
import anim_1d

var kernels = use_ref ? "Berry" : "native"

var failures = 0
var checks = 0

def eq(got, want, label)
  checks += 1
  if got != want
    failures += 1
    print(f"FAIL: {label}: got {got}, expected {want}")
  end
end

def ok(cond, label)
  checks += 1
  if !cond
    failures += 1
    print(f"FAIL: {label}")
  end
end

# Helpers of the engine tests. They are here, and not next to the engine tests, because of
# a defect of the Berry compiler with `-g`: in a function that has more than 255 constants
# (the main function of this script), a global whose name is first seen after the 255th
# constant is read as its own name.
var strip = global.Leds(4)
# strip that records the calls made to send a frame. Its null pointer `_p` makes it, for the
# engine, the WS2812-1 strip of Tasmota
class DimmedStrip
  var calls, _p, pixel
  def init()  self.calls = []  self._p = introspect.toptr(0)  end
  def length()  return 4  end
  def can_show()  return true  end
  def set_bri(bri)  self.calls.push(f"bri {bri}")  end
  def push_pixels_buffer_argb(f)  self.pixel = f.get(0, 4) & 0xFFFFFF  self.calls.push("push")  end
  def show()  self.calls.push("show")  end
end
var dimmed = DimmedStrip()
var other = global.Leds(4, 5) # a strip on another GPIO: not driven by the light
var real_tasmota = tasmota
class LogSpy                  # stand-in for `tasmota` that shows log level 3 and keeps the last line
  var line
  def loglevel(l)  return true  end
  def log(m, l)  self.line = m  end
end
var spy = LogSpy()
var clock = 1000
var elapsed = 0
var f, counters               # declared early: see the >255-constants compiler defect below

def load(src)
  clock += elapsed + 1000
  elapsed = 0
  tasmota.set_millis(clock)
  anim_1d.errors = 0
  compile(anim_1d_dsl.transpile(src))()
end

def at(ms)                    # run frames every 10 ms, up to `ms` after the program was loaded
  while true
    tasmota.set_millis(clock + elapsed)
    anim_1d.tick(clock + elapsed)
    if elapsed >= ms  break  end
    elapsed += 10
  end
end

def frame_at(ms)              # deliver exactly one frame at `ms` after the program was loaded
  elapsed = ms
  tasmota.set_millis(clock + elapsed)
  anim_1d.tick(clock + elapsed)
end

def led(i)                    # color of LED i
  return strip.get_pixel_color(i)
end

#############################################################
# Integer helpers
#############################################################
eq(anim_1d_ref.frac16(0, 1000), 0, "frac16 zero")
eq(anim_1d_ref.frac16(500, 1000), 32768, "frac16 half")
eq(anim_1d_ref.frac16(999, 1000), 65470, "frac16 near one")
eq(anim_1d_ref.frac16(1800000, 3600000), 32768, "frac16 large")
eq(anim_1d_ref.frac16(5, 0), 0, "frac16 by zero")
eq(anim_1d_ref.lerp16(0, 10, 20), 10, "lerp16 start")
eq(anim_1d_ref.lerp16(65536, 10, 20), 20, "lerp16 end")
eq(anim_1d_ref.lerp16(32768, 0, 15360), 7680, "lerp16 half")
eq(anim_1d_ref.lerp16(32768, 100, -100), 0, "lerp16 down")
eq(anim_1d_ref.lerp16(65536, 0, 3600000), 3600000, "lerp16 large")

eq(anim_1d_ref.wav16(0, 12345), 12345, "sawtooth")
eq(anim_1d_ref.wav16(0, 65536 + 7), 7, "phase wraps")
eq(anim_1d_ref.wav16(1, 0), 0, "sine starts at 0")
eq(anim_1d_ref.wav16(1, 32768), 65535, "sine top at half a turn")
ok(anim_1d_ref.wav16(1, 16384) > 32000 && anim_1d_ref.wav16(1, 16384) < 33500, "sine middle at a quarter")
eq(anim_1d_ref.wav16(2, 0), 0, "triangle start")
eq(anim_1d_ref.wav16(2, 32768), 65535, "triangle top")
eq(anim_1d_ref.wav16(2, 16384), 32768, "triangle quarter")
eq(anim_1d_ref.wav16(3, 100), 65535, "square first half")
eq(anim_1d_ref.wav16(3, 40000), 0, "square second half")
eq(anim_1d_ref.wav16(4, 0), 0, "ease start")
ok(anim_1d_ref.wav16(4, 65535) > 65000, "ease end")
ok(anim_1d_ref.wav16(4, 32768) > 32000 && anim_1d_ref.wav16(4, 32768) < 33500, "ease middle")
ok(anim_1d_ref.wav16(4, 8192) < 8192, "ease starts slowly")

# the hash covers the 16 bits range evenly enough
do
  var sum = 0, lo = 65535, hi = 0
  for i : 0 .. 999
    var h = anim_1d_ref.hash16(7, i)
    sum += h >> 4
    if h < lo  lo = h  end
    if h > hi  hi = h  end
  end
  ok(sum / 1000 > 1900 && sum / 1000 < 2200, f"hash16 mean {sum / 1000}")
  ok(lo < 1000 && hi > 64500, f"hash16 range {lo}..{hi}")
  eq(anim_1d_ref.hash16(7, 3), anim_1d_ref.hash16(7, 3), "hash16 is a function")
  ok(anim_1d_ref.hash16(7, 3) != anim_1d_ref.hash16(8, 3), "hash16 depends on the seed")
end

#############################################################
# Numbers and colors
#############################################################
eq(anim_1d.saw(0, 4000), 0, "saw start")
eq(anim_1d.saw(1000, 4000), 16384, "saw quarter")
eq(anim_1d.saw(5000, 4000), 16384, "saw wraps")
eq(anim_1d.saw(2000, 4000, 100), 50, "saw with hi")
eq(anim_1d.saw(2000, 4000, 100, 200), 150, "saw with lo and hi")
eq(anim_1d.saw(2000, 0), 0, "saw without period")

anim_1d.seed(1)
do
  var prev = anim_1d.drift(0, 1, 2000, 0, 10000), jump = 0, lo = 10000, hi = 0
  for t : 1 .. 60000
    var v = anim_1d.drift(t, 1, 2000, 0, 10000)
    var d = v > prev ? v - prev : prev - v
    if d > jump  jump = d  end
    if v < lo  lo = v  end
    if v > hi  hi = v  end
    prev = v
  end
  ok(jump <= 10, f"drift is continuous (largest step {jump})")
  ok(lo >= 0 && hi <= 10000, "drift stays in range")
  ok(lo < 1500 && hi > 8500, f"drift uses the range ({lo}..{hi})")
  eq(anim_1d.drift(1234, 1, 2000), anim_1d.drift(1234, 1, 2000), "drift is a function of time")
  ok(anim_1d.drift(1234, 1, 2000) != anim_1d.drift(1234, 2, 2000), "drift depends on the seed")
end

eq(anim_1d.wav(2, 16384), 32768, "wav")
eq(anim_1d.wav(2, 32768, 10, 20), 20, "wav with range reaches hi")
eq(anim_1d.wav(1, 0, 3840, 15360), 3840, "wav with range starts at lo")

do
  var lo = 1000, hi = 0
  for i : 0 .. 999
    var r = anim_1d.rand(10, 20)
    if r < lo  lo = r  end
    if r > hi  hi = r  end
  end
  eq(lo, 10, "rand lowest")
  eq(hi, 19, "rand highest")
  ok(anim_1d.rand(5) >= 0 && anim_1d.rand(5) < 5, "rand with hi only")
end

eq(anim_1d.scale(15, 10, 20, 0, 255), 127, "scale middle")
eq(anim_1d.scale(5, 10, 20, 0, 255), 0, "scale clamps low")
eq(anim_1d.scale(25, 10, 20, 0, 255), 255, "scale clamps high")
eq(anim_1d.scale(15, 20, 10, 0, 200), 100, "scale reversed input")
eq(anim_1d.scale(900000, 0, 1800000, 0, 255), 127, "scale large input")
eq(anim_1d.min(3, 5), 3, "min")
eq(anim_1d.max(3, 5), 5, "max")
eq(anim_1d.abs(-4), 4, "abs")

var pal = bytes("00FF0000" "8000FF00" "FF0000FF")
eq(anim_1d.pal(pal, 0), 0xFFFF0000, "palette first color")
eq(anim_1d.pal(pal, 128), 0xFF00FF00, "palette middle color")
eq(anim_1d.pal(pal, 255), 0xFF0000FF, "palette last color")
eq(anim_1d.pal(pal, 64), 0xFF807F00, "palette interpolation")
eq(anim_1d.pal(pal, 256), 0xFFFF0000, "palette index wraps")
eq(anim_1d.pal(bytes("40FF0000" "C00000FF"), 0), 0xFFFF0000, "palette before the first position")
eq(anim_1d.pal(bytes("40FF0000" "C00000FF"), 255), 0xFF0000FF, "palette after the last position")
eq(anim_1d.pal(anim_1d.rainbow, 0), anim_1d.pal(anim_1d.rainbow, 255), "rainbow loops")
eq(anim_1d.pick(pal, 1), 0xFF00FF00, "pick")
eq(anim_1d.pick(pal, 3), 0xFFFF0000, "pick wraps")
eq(anim_1d.pick(pal, -1), 0xFF0000FF, "pick wraps below 0")

eq(anim_1d.hsv(0, 255, 255), 0xFFFF0000, "hsv red")
eq(anim_1d.hsv(85, 255, 255), 0xFF01FF00, "hsv green")
eq(anim_1d.hsv(0, 0, 200), 0xFFC8C8C8, "hsv grey")
eq(anim_1d.hsv(40, 255, 0), 0xFF000000, "hsv black")
eq(anim_1d.blend(0xFF000000, 0xFFFFFFFF, 0), 0xFF000000, "blend 0%")
eq(anim_1d.blend(0xFF000000, 0xFFFFFFFF, 255), 0xFFFFFFFF, "blend 100%")
eq(anim_1d.blend(0xFF000000, 0xFF806432, 128), 0xFF403219, "blend 50%")
eq(anim_1d.abi, 0x0200, "generated/runtime ABI version 2.00")
anim_1d.array_left = anim_1d.array_max
eq(anim_1d.arr(3, 7), [7, 7, 7], "arr")
eq(anim_1d.arr(0, 7), [], "empty arr")
do
  var message
  try
    anim_1d.arr(-1, 7)
  except "value_error" as e, m
    message = m
  end
  eq(message, "negative animation array size", "negative array size is rejected")
end
anim_1d.array_left = anim_1d.array_max
eq(size(anim_1d.arr(128, 0)), 128, "first array uses half the budget")
eq(size(anim_1d.arr(128, 0)), 128, "second array reaches the budget")
do
  var message
  try
    anim_1d.arr(1, 0)
  except "value_error" as e, m
    message = m
  end
  eq(message, "animation array budget 256 exceeded", "total array budget is enforced")
end
anim_1d.loop_left = anim_1d.loop_max
eq(anim_1d.loop_count(0), 0, "empty loop count")
eq(anim_1d.loop_count(256), 256, "loop count reaches the budget")
do
  var message
  try
    anim_1d.loop_count(1)
  except "value_error" as e, m
    message = m
  end
  eq(message, "animation loop budget 256 exceeded", "total loop budget is enforced")
end
anim_1d.loop_left = anim_1d.loop_max
do
  var message
  try
    anim_1d.loop_count(-1)
  except "value_error" as e, m
    message = m
  end
  eq(message, "negative animation loop count", "negative loop count is rejected")
end

#############################################################
# Fields
#############################################################
var a = bytes(-8), b = bytes(-8), c = bytes(-8)

anim_1d.wave(a, 0, 256, 0)
eq(a, bytes("0020406080A0C0E0"), "ramp along the strip")
anim_1d.wave(a, 0, 512, 0)
eq(a, bytes("004080C0004080C0"), "two turns")
anim_1d.wave(a, 0, 256, 32768)
eq(a, bytes("80A0C0E000204060"), "ramp with offset")
anim_1d.wave(a, 0, -256, 0)
eq(a, bytes("00E0C0A080604020"), "reversed ramp")
anim_1d.wave(a, 2, 256, 0)
eq(a, bytes("004080C0FFBF7F3F"), "triangle along the strip")
anim_1d.wave(a, 3, 256, 0, 10, 20)
eq(a, bytes("141414140A0A0A0A"), "square with range")

anim_1d.copy(b, 128)
eq(b, bytes("8080808080808080"), "copy level")
anim_1d.wave(a, 0, 256, 0)
anim_1d.copy(b, a)
eq(b, a, "copy field")
anim_1d.map(b, a, 2)
eq(b, bytes("004080C0FEBE7E3E"), "map through a triangle")

anim_1d.blob(a, 4 * 256, 2 * 256, 0)
eq(a, bytes("000000FFFF000000"), "blob on LED boundaries")
anim_1d.blob(a, 4 * 256 + 128, 256, 0)
eq(a, bytes("00000000FF000000"), "blob on one LED")
anim_1d.blob(a, 4 * 256, 256, 0)
eq(a, bytes("0000007F7F000000"), "blob between two LEDs")
anim_1d.blob(a, 0, 4 * 256, 0)
eq(a, bytes("FFFF000000000000"), "blob at the start")
anim_1d.blob(a, 4 * 256, 0, 3 * 256)
ok(a[3] == a[4] && a[2] == a[5] && a[1] == a[6] && a[0] == 0 && a[7] == 0, "soft blob is symmetric")
ok(a[3] > a[2] && a[2] > a[1] && a[1] > 0, "soft blob decreases")

anim_1d.bar(a, 2 * 256, 5 * 256)
eq(a, bytes("0000FFFFFF000000"), "bar")
anim_1d.bar(a, 0, 3 * 256 + 128)
eq(a, bytes("FFFFFF7F00000000"), "bar with a fractional end")
anim_1d.bar(a, 5 * 256, 5 * 256)
eq(a, bytes("0000000000000000"), "empty bar")
eq(anim_1d.tile(8, 4 * 256), 512, "tile: 2 turns on 8 LEDs")
eq(anim_1d.tile(30, 4 * 256), 1920, "tile: 7.5 turns on 30 LEDs")
eq(anim_1d.tile(8, 0), 0, "tile of size 0")
eq(anim_1d.tile(31, 3 * 256), 2646, "tile: rounded up when the length does not divide")
do
  # one LED on, two off, on a strip that 3 LEDs do not divide
  var m = bytes(-31)
  anim_1d.wave(m, 0, anim_1d.tile(31, 3 * 256), 0)
  var good = true
  for i : 0 .. 30
    if (m[i] < 85) != (i % 3 == 0)  good = false  end
  end
  ok(good, "tile: a period of 3 LEDs stays 3 LEDs to the end of the strip")
end
anim_1d.wave(a, 0, anim_1d.tile(8, 4 * 256), 0)
eq(a, bytes("004080C0004080C0"), "ramp of one turn every 4 LEDs")

anim_1d.seed(1)
anim_1d.randx(a, 10, 20)
do
  var lo = 255, hi = 0
  for i : 0 .. 7
    if a[i] < lo  lo = a[i]  end
    if a[i] > hi  hi = a[i]  end
  end
  ok(lo >= 10 && hi < 20 && lo != hi, "randx range")
end
anim_1d.spark(a, 0)
eq(a, bytes("0000000000000000"), "spark density 0")
anim_1d.spark(a, 256)
eq(a, bytes("FFFFFFFFFFFFFFFF"), "spark density above 100%")

a = bytes("0000006400000000")
anim_1d.blur(b, a, 128)
eq(b, bytes("0000193119000000"), "blur")
anim_1d.blur(a, a, 128)
eq(a, b, "blur in place")

a = bytes("0102030405060708")
anim_1d.shift(b, a, 2)
eq(b, bytes("0000010203040506"), "shift toward the end")
anim_1d.shift(b, a, -3)
eq(b, bytes("0405060708000000"), "shift toward the start")
anim_1d.shift(a, a, 1)
eq(a, bytes("0001020304050607"), "shift in place")
anim_1d.shift(a, a, -1)
eq(a, bytes("0102030405060700"), "shift back in place")

a = bytes("0102030405060708")
anim_1d.rotate(b, a, 2)
eq(b, bytes("0708010203040506"), "rotate toward the end")
anim_1d.rotate(b, a, -3)
eq(b, bytes("0405060708010203"), "rotate toward the start")
anim_1d.rotate(b, a, 10)
eq(b, bytes("0708010203040506"), "rotate count wraps")
anim_1d.rotate(b, a, 8)
eq(b, a, "rotate by the field length")
anim_1d.rotate(a, a, 3)
eq(a, bytes("0607080102030405"), "rotate in place")
anim_1d.rotate(a, a, -3)
eq(a, bytes("0102030405060708"), "rotate back in place")
do
  var one = bytes("2A"), empty = bytes()
  anim_1d.rotate(one, one, 100)
  anim_1d.rotate(empty, empty, -3)
  eq(one, bytes("2A"), "rotate one LED")
  eq(empty, bytes(), "rotate an empty field")
end

a = bytes("00406080A0C0E0FF")
b = bytes("FF80402010080402")
anim_1d.op(c, a, b, 0)
eq(c, bytes("FFC0A0A0B0C8E4FF"), "op add saturates")
anim_1d.op(c, a, b, 1)
eq(c, bytes("0000206090B8DCFD"), "op subtract saturates")
anim_1d.op(c, a, 128, 2)
eq(c, bytes("0020304050607080"), "op scale by a level")
anim_1d.op(c, a, b, 3)
eq(c, bytes("FF806080A0C0E0FF"), "op max")
anim_1d.op(c, a, b, 4)
eq(c, bytes("0040402010080402"), "op min")
anim_1d.op(c, 255, a, 1)
eq(c, bytes("FFBF9F7F5F3F1F00"), "op level minus field")
anim_1d.op(c, a, 128, 5)
eq(c, bytes("FFFFFF0000000000"), "op less than")
anim_1d.op(c, a, 128, 6)
eq(c, bytes("00000000FFFFFFFF"), "op greater than")
anim_1d.op(c, a, 128, 7)
eq(c, bytes("FFFFFFFF00000000"), "op less or equal")
anim_1d.op(c, a, b, 8)
eq(c, bytes("0000FFFFFFFFFFFF"), "op greater or equal, two fields")

eq(anim_1d.get(a, 1), 0x40, "get")
eq(anim_1d.get(a, -1), 0, "get before the strip")
eq(anim_1d.get(a, 8), 0, "get after the strip")
anim_1d.put(a, 1, 300)
anim_1d.put(a, 9, 5)
anim_1d.add(a, 2, -200)
anim_1d.add(a, 3, 10)
anim_1d.add(a, -1, 10)
eq(a, bytes("00FF008AA0C0E0FF"), "put and add")

#############################################################
# Paint
#############################################################
def frame(n)
  var f = bytes(-4 * n)
  for i : 0 .. n - 1  f.set(i * 4, 0xFF000000, 4)  end
  return f
end

f = frame(4)
anim_1d.paint(f, 0xFFFF0000)
eq(f, bytes("0000FFFF0000FFFF0000FFFF0000FFFF"), "paint a color")
anim_1d.paint(f, 0xFF0000FF, 128)
eq(f, bytes("80007FFF80007FFF80007FFF80007FFF"), "paint with opacity")
f = frame(4)
anim_1d.paint(f, 0xFFFFFFFF, nil, bytes("004080FF"))
eq(f, bytes("000000FF404040FF808080FFFFFFFFFF"), "paint with an opacity field")
anim_1d.paint(f, 0xFF800000, nil, nil, 1)
eq(f, bytes("000080FF4040C0FF8080FFFFFFFFFFFF"), "paint in add mode")
f = frame(4)
anim_1d.paint(f, pal, nil, nil, nil, bytes("0080FF40"))
eq(f, bytes("0000FFFF00FF00FFFF0000FF007F80FF"), "paint a palette indexed by a field")
f = frame(4)
anim_1d.paint(f, pal, nil, nil, nil, 256, 0)
eq(f, bytes("0000FFFF007F80FF00FE01FF7F8000FF"), "paint a palette indexed by a ramp")
f = frame(4)
anim_1d.paint(f, 0x80FFFFFF)
eq(f, bytes("808080FF808080FF808080FF808080FF"), "paint a translucent color")
f = frame(4)
anim_1d.set_ma(128)
anim_1d.paint(f, 0xFFFFFFFF)
anim_1d.set_ma(255)
eq(f, bytes("808080FF808080FF808080FF808080FF"), "paint with the master opacity")

#############################################################
# Noise
#############################################################
do
  var n1 = bytes(-60), n2 = bytes(-60), jump = 0, lo = 255, hi = 0, i
  anim_1d.seed(1)
  for t : 0 .. 199
    anim_1d.noise(n1, t * 100, 3, 256 * 4, 0, 3000, 20000)
    for j : 0 .. 59
      if n1[j] < lo  lo = n1[j]  end
      if n1[j] > hi  hi = n1[j]  end
      if j > 0
        var d = n1[j] > n1[j - 1] ? n1[j] - n1[j - 1] : n1[j - 1] - n1[j]
        if d > jump  jump = d  end
      end
    end
  end
  ok(jump < 40, f"noise is smooth along the strip (largest step {jump})")
  ok(lo < 40 && hi > 215, f"noise uses the range ({lo}..{hi})")
  # continuity in time, also when the scroll passes a whole turn
  jump = 0
  anim_1d.noise(n1, 19990, 3, 256 * 4, 0, 3000, 20000)
  for t : 19991 .. 20010
    anim_1d.noise(n2, t, 3, 256 * 4, 0, 3000, 20000)
    for j : 0 .. 59
      var d = n1[j] > n2[j] ? n1[j] - n2[j] : n2[j] - n1[j]
      if d > jump  jump = d  end
    end
    n1.setbytes(0, n2)
  end
  ok(jump <= 2, f"noise is continuous in time (largest step {jump})")
end

#############################################################
# Engine, with transpiled programs
#############################################################

anim_1d.use_strip(strip)
anim_1d.seed(1)
anim_1d.tick_ms = 0

# begin() checks a generated file's minimum runtime version before resetting the program.
load("anim abi_running { draw 0xFF0000 }  run abi_running")
at(0)
do
  var running = anim_1d.anims[0], message
  try
    anim_1d.begin(0x0201)
  except "version_error" as e, m
    message = m
  end
  eq(message, "anim_1d 0x0201 required, runtime 0x0200", "minimum runtime version is reported")
  eq(size(anim_1d.anims), 1, "ABI mismatch preserves the running program")
  ok(anim_1d.anims[0] == running, "ABI mismatch preserves the running animation")
end
anim_1d.begin(0x0100)
eq(size(anim_1d.anims), 0, "an older minimum version is accepted")
anim_1d.begin()
eq(size(anim_1d.anims), 0, "begin without a version remains a manual stop")

# Array and loop counts can be changed by parameters and sequences. Invalid values fail
# before allocation or iteration, stop only that animation, and leave the engine responsive.
load("anim a(count = 256) { var values[count] }  run a")
eq(anim_1d.errors, 0, "array budget boundary starts")
eq(size(anim_1d.anims), 1, "array budget boundary animation runs")
load("anim a(count = 257) { var values[count] }  run a")
eq(anim_1d.errors, 1, "excessive startup array is caught")
eq(size(anim_1d.anims), 0, "excessive startup array is not run")
load("anim a(count = 1) { var values[count] }  seq s { set a.count -= 2  play a }  run s")
at(0)
eq(anim_1d.errors, 1, "negative array count from a sequence is caught")
eq(size(anim_1d.anims), 0, "negative array count leaves the animation stopped")
load("anim a(count = 256) { var done = 0  for i in count { done += 1 } }  run a")
at(0)
eq(global.a_.done_, 256, "loop budget boundary runs")
eq(anim_1d.errors, 0, "loop budget boundary has no error")
load("anim a { for i in 128 { }  for j in 128 { } }  run a")
at(0)
eq(anim_1d.errors, 0, "consecutive loops share and can reach the budget")
load("anim a { for i in 128 { }  for j in 129 { } }  run a")
at(0)
eq(anim_1d.errors, 1, "consecutive loops cannot exceed the shared budget")
load("anim a(count = 257) { for i in count { } }  run a")
at(0)
eq(anim_1d.errors, 1, "excessive loop count is caught")
eq(size(anim_1d.anims), 0, "excessive loop stops only its animation")
load("anim a(count = 1) { for i in count { } }  seq s { set a.count -= 2  play a }  run s")
at(0)
eq(anim_1d.errors, 1, "negative loop count from a sequence is caught")
eq(size(anim_1d.anims), 0, "negative loop count leaves the animation stopped")

# `every` keeps a fixed-step deadline. It catches up at most five state updates after a
# late frame, then resynchronizes instead of building an unbounded backlog.
load("anim cadence(value0 = 0) { every 20ms { value0 += 1 } }  run cadence")
frame_at(0)
eq(global.cadence_.value0_, 1, "every runs on the first frame")
frame_at(20)
eq(global.cadence_.value0_, 2, "every runs at its period")
frame_at(25)
eq(global.cadence_.value0_, 2, "every keeps the remainder of a late frame")
frame_at(100)
eq(global.cadence_.value0_, 6, "every catches up elapsed fixed steps")
frame_at(300)
eq(global.cadence_.value0_, 11, "every catch-up is bounded to five steps")
frame_at(320)
eq(global.cadence_.value0_, 12, "every resynchronizes after dropping backlog")
load("anim cadence0(value0 = 0) { every 0ms { value0 += 1 } }  run cadence0")
frame_at(0)
frame_at(1)
eq(global.cadence0_.value0_, 2, "every zero runs once per delivered frame")

load("anim a { draw 0xFF0000 }  anim b { draw 0x0000FF * blob(0, 4px, 0) }  run a, b")
at(0)
eq(led(0), 0x0000FF, "layers: the last one is on top")
eq(led(3), 0xFF0000, "layers: the first one shows where the last is transparent")

load("anim a { draw 0xFF0000 }  seq s { play a 1s fade 500ms  wait 1s  play a }  run s")
at(0)
eq(led(0), 0x000000, "fade in starts black")
at(250)
eq(led(0), 0x7F0000, "fade in at half")
at(600)
eq(led(0), 0xFF0000, "fade in done")
at(1250)
eq(led(0), 0x800000, "fade out at half")
at(1600)
eq(led(0), 0x000000, "fade out done")
eq(size(anim_1d.anims), 0, "the animation is stopped after the fade out")
at(1900)
eq(led(0), 0x000000, "wait")
at(2100)
eq(led(0), 0xFF0000, "play without duration")
at(9000)
eq(led(0), 0xFF0000, "the animation keeps running when the sequence is over")
eq(size(anim_1d.seqs), 0, "the sequence is over")

load("anim a(c = 0x00FF00) { draw c }  seq s loop { repeat 3 { play a 100ms  wait 100ms }  set a.c = 0x0000FF  wait 400ms }  run s")
at(0)
eq(led(0), 0x00FF00, "repeat: first play")
at(150)
eq(led(0), 0x000000, "repeat: first wait")
at(450)
eq(led(0), 0x00FF00, "repeat: third play")
at(650)
eq(led(0), 0x000000, "after the repeat")
at(1050)
eq(led(0), 0x0000FF, "loop: the sequence restarts, with the parameter set")

load('anim a(c = 0xFF0000) { draw c }  seq s { wait event "go"  play a }  on event "color" { set a.c = 0x00FF00 }  on rule "Button1#State=10" { stop }  run s')
at(0)
at(5000)
eq(led(0), 0x000000, "wait for a trigger")
anim_1d.event("other", 1)
at(5100)
eq(led(0), 0x000000, "another event does not resume")
anim_1d.event("go", 1)
at(5200)
eq(led(0), 0xFF0000, "the event resumes the sequence")
anim_1d.event("color", 1)
at(5300)
eq(led(0), 0x00FF00, "a trigger sets a parameter")
anim_1d.fire("rule", "Button1#State=10", 10)
at(5400)
eq(led(0), 0x000000, "stop without a name stops everything")

load('anim a(latest = 0, count = 0) { }  on event "go" { wait event "done"  set a.latest = value  set a.count += 1 }')
anim_1d.event("go", 1)
eq(size(anim_1d.waits), 1, "handler has one trigger wait")
anim_1d.event("go", 2)
eq(size(anim_1d.waits), 1, "retrigger replaces the previous wait")
eq(size(anim_1d.seqs), 1, "retrigger keeps one handler execution")
anim_1d.event("done", 0)
eq(global.a_.latest_, 2, "retriggered handler keeps the latest trigger value")
eq(global.a_.count_, 1, "one event resumes the retriggered handler once")
eq(size(anim_1d.waits), 0, "resumed handler removes its wait")
eq(size(anim_1d.seqs), 0, "resumed handler completes once")
anim_1d.event("go", 3)
eq(size(anim_1d.waits), 1, "handler can wait again")
anim_1d.stop(anim_1d.handlers[0][2], 0)
eq(size(anim_1d.waits), 0, "stopping a handler removes its wait")

load('anim a(v = 0%) { draw 0xFFFFFF * v }  on event "set" { set a.v = scale(value, 0, 100, 0%, 100%) }  anim b { draw 0x0000FF * input("level") add }  run a, b')
anim_1d.event("set", 50)
at(0)
eq(led(0), 0x7F7F7F, "the trigger value reaches the animation")
anim_1d.set_input("level", 255)
at(100)
eq(led(0), 0x7F7FFF, "an input is read by an expression")
anim_1d.set_input("level", 0)

load("anim a { field h  var p[2] = 1px  h[p[5] / 1px] = 100%  draw 0xFF0000 * h }  anim b { draw 0x00FF00 }  run b, a")
at(0)
eq(anim_1d.errors, 1, "an error in an animation is caught")
eq(size(anim_1d.anims), 1, "the faulty animation is stopped")
at(100)
eq(led(0), 0x00FF00, "the other animations keep running")

load("anim a { field h  h = x  draw 0xFFFFFF * h }  run a")
at(0)
eq(led(2), 0x808080, "field sized for 4 LEDs")
anim_1d.use_strip(global.Leds(8))
at(100)
eq(anim_1d.strip.get_pixel_color(2), 0x404040, "the strip length changed")
eq(anim_1d.strip.get_pixel_color(7), 0xE0E0E0, "the field follows the new length")
anim_1d.use_strip(strip)

load("anim a { draw 0xFF0000 }  run a")
at(0)
load("anim b { draw 0x0000FF * 50% }  run b")
at(100)
eq(led(0), 0x000080, "a new program replaces the previous one")
eq(size(anim_1d.anims), 1, "only the new animation runs")

# the WS2812-1 strip of Tasmota follows the light: the Berry scheme is selected, `set_bri()`
# without argument takes the brightness (Dimmer), and Power OFF pauses the programs
anim_1d.use_strip(dimmed)
light.scheme(0)
load("anim a { draw 0xFF0000 }  run a")
at(0)
eq(light.scheme(), "berry", "a program selects the Berry scheme")
eq(dimmed.calls.concat(", "), "bri nil, push, show", "the brightness is taken before the frame is sent")
eq(dimmed.pixel, 0xFF0000, "power on: the frame is sent")
light.scheme(0)                   # as a `Color` command would
at(10)
eq(light.scheme(), 0, "the scheme is selected once, not at each frame")
# red for 1 s, then blue: Power OFF for 5 s in the middle of the first second
load("anim a(c = 0xFF0000) { draw c }  seq s { play a  wait 1s  set a.c = 0x0000FF }  run s")
at(500)
eq(dimmed.pixel, 0xFF0000, "before Power OFF")
light.set({"power": false})
dimmed.calls.clear()
at(5500)
eq(dimmed.calls.concat(", "), "push, show", "power off: one frame, then nothing is sent")
eq(dimmed.pixel, 0, "power off: that frame is black")
light.set({"power": true})
at(5600)
eq(dimmed.pixel, 0xFF0000, "power on: the sequence did not move while paused")
at(6100)
eq(dimmed.pixel, 0x0000FF, "power on: the sequence goes on where it was")
# a program started while the light is off selects the Berry scheme, and waits for Power ON
light.set({"power": false})
light.scheme(0)
dimmed.calls.clear()
load("anim a { draw 0x00FF00 }  run a")
at(100)
eq(light.scheme(), "berry", "started with power off: the Berry scheme is selected")
eq(light.get(0, "power"), false, "started with power off: the light stays off")
eq(dimmed.pixel, 0, "started with power off: the strip stays black")
light.set({"power": true})
at(200)
eq(dimmed.pixel, 0x00FF00, "started with power off: it runs at Power ON")
# Stop gives the strip back to the light, even while it is off, without switching it on
anim_1d.begin()
at(300)
eq(light.scheme(), 0, "Stop selects the plain light")
eq(dimmed.pixel, 0, "Stop sends a black frame")
load("anim a { draw 0xFF0000 }  run a")
at(100)
light.set({"power": false})
at(200)
anim_1d.begin()
at(300)
eq(light.scheme(), 0, "Stop with power off selects the plain light")
eq(light.get(0, "power"), false, "Stop with power off leaves the light off")
light.set({"power": true})
# the brightness of the light (Dimmer) is that of the WS2812-1 strip of the emulator too
anim_1d.use_strip(strip)
light.set({"bri": 128})
load("anim a { draw 0xFF0000 }  run a")
at(0)
eq(strip.get_bri(), 128, "Dimmer gives its brightness to the WS2812-1 strip")
light.set({"bri": 255})
# another strip is independent of the light: a pause ends when the program moves to it
light.set({"power": false})
at(100)
anim_1d.use_strip(other)
light.scheme(0)
at(200)
eq(other.get_pixel_color(0), 0xFF0000, "another strip ignores the power of the light")
eq(light.scheme(), 0, "another strip does not change the scheme")
anim_1d.begin()
at(300)
eq(light.scheme(), 0, "Stop on another strip does not change the scheme")
light.set({"power": true})
anim_1d.use_strip(strip)
light.scheme(0)

# performance counters: one count per frame, logged and cleared every 5 seconds
# (each `at` draws its first frame at the time where the previous one stopped)
load("anim a { draw 0xFF0000 }  run a")
at(100)
eq(anim_1d.pf[0], 11, "performance counters: frames are counted")
eq(size(anim_1d.pf), 13, "performance counters: frames, then sum, min and max of 4 times")
eq(anim_1d.pf[2], 0, "performance counters: minimum (the clock of the tests does not move during a frame)")
at(4990)
eq(anim_1d.pf[0], 501, "performance counters: same period before 5 seconds")
at(5000)
eq(anim_1d.pf[0], 0, "performance counters: a new period starts after 5 seconds")
eq(anim_1d.pf[2], 0x7FFFFFFF, "performance counters: cleared")
at(5010)
eq(anim_1d.pf[0], 2, "performance counters: counting in the new period")
counters = anim_1d.pf
anim_1d.perf(1, 2200)
global.tasmota = spy          # the engine reads `tasmota` by name
anim_1d.perf_log(0)
global.tasmota = real_tasmota
eq(spy.line, "A1D: frames=2 total=1100us(0-2200) seq=0us(0-0) anim=0us(0-0) hw=0us(0-0)", "performance counters: log line")
ok(counters[0] == 0 && counters[2] == 0x7FFFFFFF, "performance counters: the list is cleared in place, not replaced")

print(f"{checks} checks with the {kernels} kernels, {failures} failures")
if failures  raise "test_failed", "anim_1d tests failed"  end
