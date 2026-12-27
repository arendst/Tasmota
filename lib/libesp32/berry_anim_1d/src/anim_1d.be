# anim_1d - runtime of the Animation DSL: the engine
#
# The transpiler (anim_1d_dsl.be) generates Berry code that only calls this module.
# `import anim_1d` returns the engine: the only instance of class `anim_1d_engine`.
#
# The kernels (everything that computes numbers, colors and fields) are the static
# functions of the native class `anim_1d_ntv` (be_anim_1d_ntv.c). The engine derives from it,
# so generated code calls both the kernels and the engine as `anim_1d.name(...)`.
# The same kernels written in Berry are in tests/anim_1d_ref.be: it is the reference
# for their semantics, and it is not part of the firmware.
#
# This file is solidified in the firmware. For this reason:
# - a function reads no global but `tasmota`: classes are reached through `self`,
#   modules are imported in the function that uses them,
# - the state of the engine is in the instance, not in the module.
#
# All math is done with 32 bits integers. Times are in milliseconds.

# Base class of the generated animations (one subclass per `anim` block).
# The engine calls start(n) when the animation is played, render() at every frame while it runs,
# and stop() when it ends.
#@ solidify:anim_1d_anim,weak
class anim_1d_anim
  var on              # nil stopped, 1 running, 2 fading out before it stops
  var t0              # start time
  var fa, fb, ft, fd  # fade: opacity from, to (0..255), start time, duration

  # `f`: frame buffer, `t`: time since the animation was played, `n`: strip length

  def start(n) end                # allocate the state for a strip of `n` LEDs
  def stop() end                  # release it
  def render(f, t, n) end         # paint one frame

  # opacity (0..255) at time `now`: goes from `fa` to `fb` in `fd` ms, then stays at `fb`
  def opacity(now)
    var d = now - self.ft
    return d >= self.fd ? self.fb : self.fa + (self.fb - self.fa) * d / self.fd
  end
end

# A sequence (`seq` block) or a trigger body (`on` block), run as a state machine.
# The transpiler cuts the body into numbered states, one at each point where it pauses or jumps.
# `fn(s, pc)` runs state `pc` (`s` is this object), sets the next state in `s.pc` and returns:
#   > 0   wait this many ms, then run the next state
#   0     run the next state at once (jump of `repeat`, `if` or `loop`)
#   -1    wait for a trigger (`wait rule`, `wait event`...)
#   nil   the sequence is over
#@ solidify:anim_1d_seq,weak
class anim_1d_seq
  var fn              # generated function `def (s, pc)`: the body of the sequence
  var pc              # state that `fn` runs next, 0 is the start
  var value           # value given by the trigger that started an `on` body (DSL `value`)
  var c0, c1, c2, c3  # iterations done by `repeat`, one counter per nesting level (4 at most)
  var due             # time (`millis()`) of the next step; nil when waiting for a trigger,
                      # over or stopped

  # the other variables are set when the sequence is started
  def init(fn)
    self.fn = fn
  end
end

# (solidified with the module, at the end of this file)
class anim_1d_engine : anim_1d_ntv
  static var anim = anim_1d_anim
  static var seq = anim_1d_seq
  static var abi = 0x0200        # runtime contract version 2.00, encoded major/minor
  static var array_max = 256     # maximum total array elements owned by one animation
  static var loop_max = 256      # maximum DSL `for` iterations in one animation frame
  # red, orange, yellow, green, cyan, blue, violet at about the same brightness, then red again
  static var rainbow = bytes("00FC0000" "24FF8000" "48FFFF00" "6D00FF00" "9100FFFF" "B60080FF" "DA8000FF" "FFFC0000")

  var tick_ms         # minimum time between two frames
  var seeded          # true when seed() fixed the random sequence
  var anims           # running animations, painted in this order
  var seqs            # running sequences
  var handlers        # `on` blocks: list of [source, arg, sequence]
  var waits           # sequences waiting for a trigger: list of [sequence, source, arg]
  var subs            # triggers subscribed to: source + "\n" + arg -> [source, arg, cron id]
  var sources         # trigger sources added by Berry code: name -> function(arg)
  var inputs          # named inputs set by Berry code: name -> value
  var pool            # scratch fields (`bytes` of `n` levels) for field math
  var array_left      # array elements still available while one animation starts
  var loop_left       # DSL `for` iterations still available to one animation this frame
  var strip           # LED strip, created at the first use
  var ch              # WS2812 channel of the strip chosen by `channel()`, 1 is WS2812-1; nil before
  var dir             # directory of the program kept for the boot: "/", changed by tests
  var n               # strip length
  var main            # true for the WS2812-1 strip of Tasmota, which follows the light settings
  var paused_at       # `millis()` when Power OFF paused the programs, nil while they run
  var skew            # time spent paused: the time of the programs is `millis()` minus this
  var want            # light scheme to select at the next tick, on the WS2812-1 strip: the Berry
                      # scheme for a program (true), the plain light after Stop (false), none (nil)
  var frame           # frame buffer
  var black           # black frame, to clear the frame buffer
  var now             # time of the current tick
  var last            # time of the previous tick
  var cur_tick        # true while a tick is running
  var cur             # sequence being run
  var lit             # true when the strip shows something
  var fl              # fast_loop closure
  var errors          # number of errors caught in animations and sequences
  var pf              # performance counters of the current period: number of frames, then the sum,
                      # minimum and maximum of the time spent (in microseconds) in a whole frame,
                      # in the sequences, in the animations, and in sending the frame to the strip
  var pft             # start time of the current period

  def init()
    self.tick_ms = 20
    self.anims = []
    self.seqs = []
    self.handlers = []
    self.waits = []
    self.subs = {}
    self.sources = {}
    self.inputs = {}
    self.pool = []
    self.array_left = self.array_max
    self.loop_left = self.loop_max
    self.n = 0
    self.now = 0
    self.skew = 0
    self.dir = "/"
    self.errors = 0
    self.perf_log(0)
  end

  # Allocate a list of `n` values while an animation starts. The budget is shared by
  # all arrays of that animation, so several individually small arrays cannot exhaust RAM.
  # `n`: number of elements, from 0 through `array_max`; `v`: initial element value.
  # Returns the allocated list, or raises before allocation for a negative/excessive count.
  def arr(n, v)
    if n < 0  raise "value_error", "negative animation array size"  end
    if n > self.array_left
      raise "value_error", f"animation array budget {self.array_max} exceeded"
    end
    self.array_left -= n
    var l = []
    while size(l) < n  l.push(v)  end
    return l
  end

  # Reserve `n` DSL loop iterations from this animation's per-frame budget.
  # Nested and consecutive loops share the budget because generated code calls this
  # method each time it enters a loop. Returns `n`, or raises before the loop starts.
  def loop_count(n)
    if n < 0  raise "value_error", "negative animation loop count"  end
    if n > self.loop_left
      raise "value_error", f"animation loop budget {self.loop_max} exceeded"
    end
    self.loop_left -= n
    return n
  end

  # current time of the programs: the time of the tick, or the real time outside of a tick,
  # minus the time spent paused. It stands still while the programs are paused.
  def clock()
    if self.cur_tick  return self.now  end
    return (self.paused_at != nil ? self.paused_at : tasmota.millis()) - self.skew
  end

  # report an error of an animation or a sequence: `what` says where, `e` and `m` are the exception
  def err(what, e, m)
    self.errors += 1
    print(f"anim_1d: error in {what}: {e} {m}")
  end

  # performance counters: add the time `d` to the counter at index `i` of `pf`
  def perf(i, d)
    var p = self.pf
    p[i] += d
    if d < p[i + 1]  p[i + 1] = d  end
    if d > p[i + 2]  p[i + 2] = d  end
  end

  # log the performance counters of the period that ends (log level 3, debug):
  # for each counter the mean, then the minimum and the maximum. Start a new period at time `t`.
  # The list is cleared in place, and the line is built only when it is shown:
  # nothing is allocated when the log level is lower, and one string when it is shown.
  def perf_log(t)
    var p = self.pf, i = 0
    if p == nil
      p = []
      p.resize(13)
      self.pf = p
    elif p[0] > 0 && tasmota.loglevel(3)
      tasmota.log(call(self.perf_str, p), 3)          # the line is built by the kernels: one string
    end
    while i < 13
      p[i] = i % 3 == 2 ? 0x7FFFFFFF : 0              # the minimums are at 2, 5, 8 and 11
      i += 1
    end
    self.pft = t
  end

  # Start or resize one animation with a fresh array budget. State is released first,
  # which avoids holding the old and new arrays at once when the strip length changes.
  # Returns true on success. A startup error is logged and leaves the animation stopped.
  def start_anim(o, n)
    self.array_left = self.array_max
    try
      o.stop()
      o.start(n)
      return true
    except .. as e, m
      try  o.stop()  except ..  end
      o.on = nil
      self.err(f"{classname(o)} start", e, m)
      return false
    end
  end

  # remove an animation from the running list and release its state
  def drop(o)
    var i = self.anims.find(o)
    if i != nil  self.anims.remove(i)  end
    o.on = nil
    o.stop()
  end

  # run sequence `s` until it waits or ends; on error, report it and remove the sequence.
  # `k` counts the states run at once: after 50, the sequence waits for the next frame.
  # The next `due` is counted from the previous one, so that the delays do not drift,
  # unless that would be in the past.
  def run_seq(s)
    var k = 0, d, prev = self.cur
    self.cur = s
    try
      while true
        d = s.fn(s, s.pc)
        if d == nil                                   # over
          s.due = nil
          var i = self.seqs.find(s)
          if i != nil  self.seqs.remove(i)  end
          break
        elif d < 0                                    # wait for a trigger
          s.due = nil
          break
        elif d > 0 || k >= 50                         # wait, or let a busy loop breathe
          s.due = (s.due != nil && s.due + d >= self.now ? s.due : self.now) + d
          break
        end
        k += 1
      end
    except .. as e, m
      self.err("sequence", e, m)
      var i = self.seqs.find(s)
      if i != nil  self.seqs.remove(i)  end
    end
    self.cur = prev
  end

  # Remove every trigger wait owned by sequence `s`. A sequence has at most one active
  # wait, but removing all matches also repairs state left by an older runtime or a fault.
  def unwait(s)
    var i = size(self.waits) - 1
    while i >= 0
      if self.waits[i][0] == s  self.waits.remove(i)  end
      i -= 1
    end
  end

  # (re)start sequence `s` now. Retriggering restarts from the beginning and cancels
  # the wait of the previous execution, rather than letting both executions resume.
  def start_seq(s)
    self.unwait(s)
    s.pc = 0
    s.due = self.now
    if self.seqs.find(s) == nil  self.seqs.push(s)  end
  end

  # make sure trigger `source` / `arg` is received
  def subscribe(source, arg)
    import introspect
    var key = source + "\n" + arg
    if self.subs.contains(key)  return  end
    var id = "anim_1d" + str(size(self.subs))
    if source == "rule"
      if introspect.get(tasmota, "add_rule") != nil
        tasmota.add_rule(arg, def (value) self.fire("rule", arg, value) end, "anim_1d")
      end
    elif source == "cron"
      if introspect.get(tasmota, "add_cron") != nil
        tasmota.add_cron(arg, def () self.fire("cron", arg, nil) end, id)
      end
    elif source != "event"
      var f = self.sources.find(source)
      if f == nil  raise "value_error", "unknown trigger source " + source  end
      f(arg)
    end
    self.subs[key] = [source, arg, id]
  end

  # create the default strip if none was given, and (re)allocate the buffers when the length changes
  def check_strip()
    import global
    if self.strip == nil  self.strip = global.Leds()  end
    var n = self.strip.length()
    if n != self.n
      self.n = n
      import introspect
      var p = introspect.get(self.strip, "_p")        # a null pointer in the `Leds` of the native driver
      self.main = p != nil && !p
      self.frame = bytes(-4 * n)                      # 4 bytes per LED: 0xAARRGGBB
      self.black = bytes(-4 * n)
      var i = 0, a
      while i < n
        self.black.set(i * 4, 0xFF000000, 4)
        i += 1
      end
      self.pool = []
      i = 0
      while i < size(self.anims)
        a = self.anims[i]
        if self.start_anim(a, n)
          i += 1
        else
          self.anims.remove(i)
        end
      end
    end
  end

  # start an animation (fading in over `fade` ms) or a sequence (`fade` is ignored).
  # An animation that is already running is not restarted: a fade starts from its current opacity.
  def play(o, fade)
    var t = self.clock()
    if isinstance(o, self.seq)
      self.now = t
      self.start_seq(o)
      return
    end
    var cur = 0
    if o.on
      cur = o.opacity(t)
    else
      self.check_strip()
      if !self.start_anim(o, self.n)  return  end
      o.t0 = t
      self.anims.push(o)
    end
    o.on = 1
    o.fa = fade > 0 ? cur : 255
    o.fb = 255
    o.ft = t
    o.fd = fade
  end

  # stop an animation (fading out over `fade` ms) or a sequence;
  # with nil, stop all animations and all sequences but the one that is calling
  def stop(o, fade)
    var t = self.clock()
    if o == nil
      var i = size(self.anims)                        # from the end: stopping removes from the list
      while i > 0
        i -= 1
        self.stop(self.anims[i], fade)
      end
      i = size(self.seqs)
      while i > 0
        i -= 1
        if self.seqs[i] != self.cur  self.stop(self.seqs[i], 0)  end
      end
    elif isinstance(o, self.seq)
      var i = self.seqs.find(o)
      if i != nil  self.seqs.remove(i)  end
      o.due = nil
      self.unwait(o)
    elif o.on
      if fade > 0
        o.fa = o.opacity(t)
        o.fb = 0
        o.ft = t
        o.fd = fade
        o.on = 2
      else
        self.drop(o)
      end
    end
  end

  # run state function `fn` as a sequence each time the trigger fires
  def on(source, arg, fn)
    self.subscribe(source, arg)
    self.handlers.push([source, arg, self.seq(fn)])
  end

  # resume sequence `s` the next time the trigger fires (only once)
  def wait(s, source, arg)
    self.unwait(s)
    self.subscribe(source, arg)
    self.waits.push([s, source, arg])
  end

  # a trigger happened: run its handlers and resume the sequences that wait for it.
  # `source`: "rule", "cron", "event" or an added source; `arg`: the rule, cron line or name;
  # `value`: given to the handlers as `value`
  def fire(source, arg, value)
    if !self.cur_tick  self.now = self.clock()  end
    for h : self.handlers
      if h[0] == source && h[1] == arg
        h[2].value = value
        self.start_seq(h[2])
        self.run_seq(h[2])
      end
    end
    var i = 0
    while i < size(self.waits)
      var w = self.waits[i]
      if w[1] == source && w[2] == arg
        self.waits.remove(i)
        w[0].due = self.now
        self.run_seq(w[0])
      else
        i += 1
      end
    end
  end

  # fire the trigger `event "name"`, from Berry code
  def event(name, value)
    self.fire("event", name, value)
  end

  # register a trigger source: `fn(arg)` subscribes to it
  def source(name, fn)
    self.sources[name] = fn
  end

  # value of input `name`, 0 when it was never set
  def input(name)
    return self.inputs.find(name, 0)
  end

  # give a value to input `name`, read by the programs with `input("name")`
  def set_input(name, value)
    self.inputs[name] = value
  end

  # fix the random sequences, for reproducible renderings
  def seed(n)
    self.rseed(n > 0 ? n : 1, n)
    self.seeded = true
  end

  # use this strip instead of the default one
  def use_strip(strip)
    self.strip = strip
    self.n = 0
    self.main = false                                 # found again by `check_strip`
  end
  # Draw on WS2812 strip `ch` (1 for WS2812-1, the strip of the Tasmota light, whose length is
  # the command `Pixels`; `leds` gives the length of the others). The previous strip is cleared.
  def channel(ch, leds)
    import global
    import gpio
    if ch < 1 || ch > 8 || !gpio.pin_used(gpio.WS2812, ch - 1)  raise "value_error", f"WS2812-{ch} is not configured"  end
    if ch > 1 && (leds == nil || leds < 1)  raise "value_error", "number of LEDs expected"  end
    if self.ch != nil && self.ch != ch && self.n > 0  self.strip.clear()  end
    self.use_strip(ch == 1 ? global.Leds() : global.Leds(leds, gpio.pin(gpio.WS2812, ch - 1)))
    self.ch = ch
  end
  # The program kept for the boot is a file of generated code. Its name says where it runs, so
  # that nothing in the file has to be read: `anim_1d.be` for WS2812-1, `anim_1d_ch2_60.be`
  # for 60 LEDs on WS2812-2.
  def file(ch, leds)
    return ch == 1 ? "anim_1d.be" : f"anim_1d_ch{ch}_{leds}.be"
  end
  # the kept program: [file name, channel, LEDs (nil for WS2812-1)], or nil
  def kept()
    import path
    import string
    if path.exists(self.dir + "anim_1d.be")  return ["anim_1d.be", 1, nil]  end
    for f : path.listdir(self.dir)
      var p = string.split(f, "_")
      if size(p) == 4 && p[2][0..1] == "ch"
        var ch = int(p[2][2..]), leds = int(p[3][0..-4])
        if ch > 1 && leds > 0 && f == self.file(ch, leds)  return [f, ch, leds]  end
      end
    end
  end
  # Start the kept program, at boot: on WS2812-1 only if its light is in the Berry scheme
  # (Stop, `Color` or another scheme leave it there), on another strip if its GPIO is configured.
  def boot()
    import light
    var k = self.kept()
    if k == nil  return  end
    if k[1] == 1 && light.scheme() != "berry"
      tasmota.log("A1D: anim_1d.be not started, the light scheme is not 'berry'", 2)
      return
    end
    try
      self.channel(k[1], k[2])
      compile(self.dir + k[0], "file")()
      tasmota.log(f"A1D: {k[0]} started", 2)
    except .. as e, m
      tasmota.log(f"A1D: {k[0]} not started: {e} {m}", 2)
    end
  end
  # Power OFF of the light pauses the programs that run on the WS2812-1 strip: the strip goes
  # black, then nothing moves until Power ON. `t`: `millis()`. Returns true while paused.
  def hold(t)
    import light
    if self.main && light.get(0, 'power') == false    # `get` builds no map: nothing is allocated
      if self.paused_at == nil
        self.paused_at = t
        self.strip.push_pixels_buffer_argb(self.black)
        self.strip.show()
      end
      return true
    end
    if self.paused_at != nil                          # resume where the programs were
      self.skew += t - self.paused_at
      self.paused_at = nil
    end
    return false
  end

  # scratch field number `i`, allocated at the first use and then reused at every frame
  def tmp(i)
    while size(self.pool) <= i  self.pool.push(bytes(-self.n))  end
    return self.pool[i]
  end

  # compute and show one frame: called by the fast loop, `t` is the time (nil: now).
  # Does nothing when less than `tick_ms` passed since the previous frame.
  def tick(t)
    if t == nil  t = tasmota.millis()  end
    if self.last != nil && t - self.last < self.tick_ms && t >= self.last  return  end
    if self.strip != nil && !self.strip.can_show()  return  end   # the previous frame is still being sent
    self.last = t
    # `main` must be known before the sequences run
    if self.n == 0 && (self.lit || size(self.seqs) > 0 || size(self.anims) > 0)  self.check_strip()  end
    if self.main && self.want != nil                  # the light does not draw on the strip in the Berry scheme
      import light
      light.scheme(self.want ? "berry" : 0)         # does not switch the light on
      self.want = nil
    end
    if (self.main || self.paused_at != nil) && self.hold(t)  return  end
    t -= self.skew                                    # from here on, the time of the programs
    self.now = t
    self.cur_tick = true
    var i = 0, s, a
    var u0 = tasmota.micros(), u1, u2, u3             # performance counters
    while i < size(self.seqs)                         # sequences first: they start animations
      s = self.seqs[i]
      if s.due != nil && t >= s.due  self.run_seq(s)  end
      if i < size(self.seqs) && self.seqs[i] == s  i += 1  end
    end
    if size(self.anims) > 0 || self.lit
      u1 = tasmota.micros()
      self.check_strip()
      var n = self.n, f = self.frame
      f.setbytes(0, self.black)                       # animations are painted over black
      i = 0
      while i < size(self.anims)
        a = self.anims[i]
        var ma = a.opacity(t)
        if a.on == 2 && ma <= 0                       # faded out
          self.drop(a)
          continue
        end
        self.set_ma(ma)
        self.loop_left = self.loop_max
        try
          a.render(f, t - a.t0, n)
        except .. as e, m
          self.err(classname(a), e, m)
          self.drop(a)
          continue
        end
        i += 1
      end
      self.set_ma(255)
      self.lit = size(self.anims) > 0                 # one last black frame when everything stopped
      u2 = tasmota.micros()
      if self.main  self.strip.set_bri()  end         # without argument: the brightness of the light
      self.strip.push_pixels_buffer_argb(f)
      self.strip.show()
      u3 = tasmota.micros()
      self.pf[0] += 1
      self.perf(1, u3 - u0)
      self.perf(4, u1 - u0)
      self.perf(7, u2 - u1)
      self.perf(10, u3 - u2)
      if t - self.pft >= 5000  self.perf_log(t)  end
    end
    self.cur_tick = false
  end

  # stop everything and forget the program
  def reset()
    import introspect
    var l = self.anims.copy()
    for a : l  self.drop(a)  end
    self.seqs = []
    self.handlers = []
    self.waits = []
    for k : self.subs.keys()
      var s = self.subs[k]
      if s[0] == "rule" && introspect.get(tasmota, "remove_rule") != nil  tasmota.remove_rule(s[1], "anim_1d")  end
      if s[0] == "cron" && introspect.get(tasmota, "remove_cron") != nil  tasmota.remove_cron(s[2])  end
    end
    self.subs = {}
    if self.fl != nil
      tasmota.remove_fast_loop(self.fl)
      self.fl = nil
    end
  end

  # Start a generated program that needs at least `min_version` of the runtime contract.
  # The version is checked before reset, so an incompatible file leaves the current program running.
  # A missing version keeps `anim_1d.begin()` useful as a manual stop operation.
  def begin(min_version)
    if min_version != nil && self.abi < min_version
      import string
      raise "version_error", string.format("anim_1d 0x%04X required, runtime 0x%04X", min_version, self.abi)
    end
    self.reset()
    if !self.seeded
      var r = (tasmota.millis() & 0xFFFFFF) + 1
      self.rseed(r, r & 0xFFFF)
    end
    self.perf_log(self.clock())
    self.lit = true                                   # clear the strip at the next frame
    self.want = min_version != nil                    # Stop gives the strip back to the light
    self.fl = def () self.tick() end
    tasmota.add_fast_loop(self.fl)
  end
end

# `import anim_1d` returns the engine instead of the module
# (Berry calls `init` once, and caches what it returns)
def anim_1d_init(m)
  return m.engine()
end

#@ solidify:anim_1d_module,weak
var anim_1d_module = module("anim_1d")
anim_1d_module.engine = anim_1d_engine
anim_1d_module.init = anim_1d_init

return anim_1d_module
