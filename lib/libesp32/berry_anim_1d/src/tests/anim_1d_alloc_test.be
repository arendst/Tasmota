# A running program must not allocate memory: on a device, every allocation ends in the
# garbage collector, which stops everything for a few milliseconds.
#
# Each program given as argument runs for 10 seconds on a strip that does nothing, and the
# memory allocated by each frame is measured. A program may allocate when a sequence starts
# an animation (the fields of the animation); it must not allocate at every frame.
#
# Run from the repository root with:
#   lib/libesp32/berry_anim_1d/run_tests.sh

import sys
sys.path().push("lib/libesp32/berry_anim_1d/src")

var files = _argv.copy()
files.remove(0)

import tasmota
import gc
import introspect
import anim_1d_dsl
import anim_1d

# strip that shows nothing: the emulated strip of the tests allocates at every frame
class NoStrip
  var n, _p                     # a null `_p`: the engine follows the light, as on the WS2812-1 strip
  def init(n)  self.n = n  self._p = introspect.toptr(0)  end
  def length()  return self.n  end
  def can_show()  return true  end
  def set_bri(bri)  end
  def push_pixels_buffer_argb(f)  end
  def show()  end
end

var FRAMES = 500              # 10 seconds
var failures = 0, total = 0
var t = 1000, m0, d, i, f, src, bytes_used, frames_used
anim_1d.tick_ms = 0
for file : files
  f = open(file)
  src = f.read()
  f.close()
  anim_1d.use_strip(NoStrip(60))
  tasmota.set_millis(t)
  compile(anim_1d_dsl.transpile(src))()
  i = 0
  while i < 50                # the first frames allocate the scratch fields
    t += 20
    tasmota.set_millis(t)
    anim_1d.tick(t)
    i += 1
  end
  i = 0
  bytes_used = 0
  frames_used = 0
  while i < FRAMES
    t += 20
    tasmota.set_millis(t)
    m0 = gc.allocated()
    anim_1d.tick(t)
    d = gc.allocated() - m0
    if d > 0
      bytes_used += d
      frames_used += 1
    end
    i += 1
  end
  total += bytes_used
  if frames_used * 50 > FRAMES          # more than 2% of the frames
    failures += 1
    print(f"FAIL: {file}: {bytes_used} bytes allocated, in {frames_used} of {FRAMES} frames")
  elif bytes_used
    print(f"note: {file}: {bytes_used} bytes allocated, in {frames_used} of {FRAMES} frames")
  end
  if anim_1d.errors
    failures += 1
    print(f"FAIL: {file}: {anim_1d.errors} runtime errors")
    anim_1d.errors = 0
  end
end
print(f"{size(files)} programs run for {FRAMES} frames each: {total} bytes allocated, {failures} failures")
if failures  raise "test_failed", "a running program allocates memory"  end
