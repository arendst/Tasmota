# Tests of the Animation DSL v2 transpiler
#
# Run from the repository root with:
#   lib/libesp32/berry_anim_1d/run_tests.sh
#
# Generated code is also executed with the `anim_1d` runtime on the emulated strip:
# every animation is rendered for a few simulated seconds and every trigger is fired.
# This checks that the code runs without error, not what the LEDs show.

import sys
sys.path().push("lib/libesp32/berry_anim_1d/src")
sys.path().push("lib/libesp32/berry_anim_1d/src/tests")

import tasmota
import string
import global
import anim_1d_dsl
import anim_1d

# Read the arguments first: with `berry -g`, `_argv` was seen holding a wrong value
# after many allocations (interpreter issue, not investigated).
var arg_program = _argv[1]
var arg_docs = _argv[2 ..]

var failures = 0
var checks = 0

def fail(msg)
  failures += 1
  print("FAIL: " + msg)
end

# transpile `src` and check that every string of `wanted` is in the generated code
def expect(src, wanted)
  checks += 1
  var code
  try
    code = anim_1d_dsl.transpile(src)
  except .. as e, m
    fail(f"{m}\n  in: {src}")
    return
  end
  for w : wanted
    if string.find(code, w) < 0
      fail(f"missing '{w}'\n  in: {src}\n  got:\n{code}")
    end
  end
end

# check that `src` is rejected with an error message that contains `msg`
def rejects(src, msg)
  checks += 1
  try
    anim_1d_dsl.transpile(src)
    fail(f"no error, expected '{msg}'\n  in: {src}")
  except "dsl_error" as e, m
    if string.find(m, msg) < 0
      fail(f"got '{m}', expected '{msg}'\n  in: {src}")
    end
  end
end

# Generated code must pass its minimum runtime version to begin(), which rejects an
# incompatible file before it resets the program that is already running.
def rejects_abi()
  checks += 1
  var code = anim_1d_dsl.transpile("anim abi_test { }")
  code = string.replace(code, "anim_1d.begin(0x0200)", "anim_1d.begin(0x0201)")
  try
    compile(code)()
    fail("generated code accepted an incompatible runtime ABI")
  except "version_error" as e, m
    if m != "anim_1d 0x0201 required, runtime 0x0200"
      fail(f"wrong ABI error: {m}")
    end
  end
end

# transpile `src`, run the generated Berry, then render every animation and fire every trigger
def smoke(src, title)
  checks += 1
  var code
  try
    code = anim_1d_dsl.transpile(src)
    var known = {}
    for k : global()  known[k] = true  end
    anim_1d.errors = 0
    compile(code)()
    for k : global()                    # also play the animations that the program does not start
      if known.contains(k)  continue  end
      var obj = global.(k)
      if isinstance(obj, anim_1d.anim) && !obj.on  anim_1d.play(obj, 0)  end
    end
    var t = tasmota.millis()
    for h : anim_1d.handlers  anim_1d.fire(h[0], h[1], 20)  end
    for i : 0 .. 100                    # 2 seconds, then jump ahead to run the sequences
      t += i < 80 ? 25 : 60000
      tasmota.set_millis(t)
      anim_1d.tick(t)
    end
    if anim_1d.errors  fail(f"{title}: {anim_1d.errors} runtime errors\n{code}")  end
  except .. as e, m
    fail(f"{title}: {e} {m}\n{code}")
  end
end

#############################################################
# Layout of the generated code: the program as comments, then the indented code
#############################################################
# blocks of an animation and of a sequence, a `berry` block is copied as it is
expect("anim a { var v = 0\n if v > 1 { v = 0 } else if v > 0 { v = 2 } else { v += 1 } }",
       ["# anim a { var v = 0\n#  if v > 1",
        "  def render(f,t,n)\n    if (self.v_ > 1)\n      self.v_ = 0\n    else\n      if (self.v_ > 0)\n        self.v_ = 2\n      else\n        self.v_ += 1\n      end\n    end\n  end\nend\n"])
expect("anim a { }\nseq s { repeat 2 { wait 1s if 1 > 0 { play a } } }\nrun s",
       ["\n\nvar s_ = anim_1d.seq(def (s,pc)\n  if pc == 0\n    s.c0 = 0\n    s.pc = 1 return 0\n  elif pc == 1\n",
        "\n    if !(1 > 0) s.pc = ", "\n  end\nend)\nanim_1d.play(s_,0)"])
expect('berry """\ndef twice(x)\n    return x * 2\nend\n"""', ["\ndef twice(x)\n    return x * 2\nend\n"])
# a source line that starts like a block comment stays a line comment
smoke("#- not closed\nanim a { }\nrun a", "block comment in the source")

#############################################################
# Literals and units
#############################################################
expect("anim a { }", ["# anim a { }\nimport anim_1d\nanim_1d.begin(0x0200)\n\nclass a_c : anim_1d.anim\n  def render(f,t,n)\n  end\nend\nvar a_ = a_c()"])
rejects_abi()
expect("anim a(p = 2s, q = 500ms, r = 1.5s, s = 2m, u = 1h) { }", ["self.p_ = 2000", "self.q_ = 500", "self.r_ = 1500", "self.s_ = 120000", "self.u_ = 3600000"])
expect("anim a(p = 50%, q = 100%, r = 0%) { }", ["self.p_ = 128", "self.q_ = 255", "self.r_ = 0"])
expect("anim a(p = 3px, q = 0.5px) { }", ["self.p_ = 768", "self.q_ = 128"])
expect("anim a(c = 0xFF0000, d = 0x80FF0000) { }", ["self.c_ = 0xFFFF0000", "self.d_ = 0x80FF0000"])
expect("anim a(p = 2s, c = 0xFF0000, l = 50%, n = 3, x0 = 1px) { }", ['static var P = "p:t,c:C,l:l,n:n,x0:p"'])
expect("anim a(l = 0%, n = 0, p = 0px) { }", ['static var P = "l:l,n:n,p:p"'])
rejects("anim a(l = 0%) { l = 2s }", "unit mismatch")
expect("anim a(l = 0%, d = 2s) { l = 0  d = 0 }", ["self.l_ = 0", "self.d_ = 0"])
rejects("anim a(p = 2.5) { }", "decimal number needs a unit")
rejects("anim a(p = 2kg) { }", "unknown unit kg")

#############################################################
# Palettes
#############################################################
expect("palette p = [0xFF0000, 0x00FF00, 0x0000FF]", ['var p_ = bytes("00FF00007F00FF00FF0000FF")'])
expect("palette p = [0x000000 @ 0%, 0xFF0000 @ 30%, 0xFFFF00 @ 100%]", ['var p_ = bytes("000000004DFF0000FFFFFF00")'])
expect("palette p = [0x000000 @ 10%, 0xFF0000 @ 60%, 0xFFFF00 @ 90%]", ['var p_ = bytes("1A00000099FF0000E6FFFF00")'])
rejects("palette p = [0x000000 @ 20%, 0xFF0000 @ 20%]", "palette positions must increase")
rejects("palette p = [0x000000 @ 80%, 0xFF0000 @ 20%]", "palette positions must increase")
expect("palette p = [0xFF0000, 0x0000FF]  palette q = [0x00FF00, 0x000000]  anim a(pal = p) { draw pal[x] }  seq s1 { set a.pal = q }",
       ['static var P = "pal:P"', "self.pal_ = p_", "anim_1d.paint(f,self.pal_,nil,nil,nil,256,0)", "a_.pal_ = q_"])
rejects("palette p = [0xFF0000, 0x0000FF]  anim a(pal = p) { }  seq s1 { set a.pal = 3 }", "type mismatch")
rejects("palette p = [0xFF0000, 0x0000FF]  anim a(p = 1s) { }", "name already used: p")
expect("anim a(c = 1s) { for i in 2 { let k = i }  for i in 3 { let k = i } }  anim b(c = 2s) { }", ["self.c_ = 1000", "self.c_ = 2000"])
expect("palette p = [0x00FF00 @ 0, 0xFFFF00 @ 164, 0xFF0000 @ 255]", ['var p_ = bytes("0000FF00A4FFFF00FFFF0000")'])
rejects("palette p = [0x00FF00 @ 0, 0xFF0000 @ 2s]", "level expected")
expect("palette p = [0xFF0000  0x00FF00,\n 0x0000FF]", ['var p_ = bytes("00FF00007F00FF00FF0000FF")'])
rejects("palette p = []", "palette needs 2 colors")
rejects("palette p = [0xFF0000]", "palette needs 2 colors")
rejects("palette p = [0xFF0000 @ 0%, 0x00FF00]", "all or none")
rejects("palette p = [red, blue]", "color expected")

#############################################################
# Numbers: units
#############################################################
expect("anim a(p = 2s) { let h = p / 2 }", ["var h_ = (self.p_ / 2)"])
expect("anim a { let h = len * 50% }", ["var h_ = ((n << 8) * 128 / 255)"])
expect("anim a { let k = len / 10px }", ["var k_ = ((n << 8) / 2560)"])
expect("anim a { let k = t / 5s % 2 }", ["var k_ = ((t / 5000) % 2)"])
expect("anim a(b = 80%) { let k = b * 50% }", ["var k_ = (self.b_ * 128 / 255)"])
expect("anim a { let k = len - 3px  let j = 0 + k }", ["var k_ = ((n << 8) - 768)"])
expect("anim a { let k = 2 + 3 * 4  let j = 10 - 3 - 2 }", ["var k_ = (2 + (3 * 4))", "var j_ = ((10 - 3) - 2)"])
expect("anim a { let k = (2 + 3) * 4  let j = -1px  let i = 1 < 2 && !(3 > 4) || 0 }", ["var k_ = ((2 + 3) * 4)", "var j_ = (-256)", "var i_ = (((1 < 2) && (!(3 > 4))) || 0)"])
expect("anim a { let k = 3 * 50%  let j = 50% * 50%  let i = 2s / 50% }", ["var k_ = (3 * 128)", "var j_ = (128 * 128 / 255)", "var i_ = (2000 * 255 / 128)"])
rejects("anim a { for i in 4 * 50% { } }", "expected a plain number")
rejects("anim a { let k = 3 / 50% }", "unit mismatch")
rejects("anim a { let k = len - 3 }", "unit mismatch")
rejects("anim a { let k = len + 2s }", "unit mismatch")
rejects("anim a { let k = saw(5) }", "expected a time")
rejects("anim a { let k = blob(10, 2px, 2px) }", "expected a position")
rejects("anim a { let k = shift(x, 2px) }", "expected a plain number")
rejects("anim a { let k = rotate(x, 2px) }", "expected a plain number")
rejects("anim a { every 30 { } }", "expected a time")

#############################################################
# Numbers: 16 bits phases
#############################################################
expect("anim a { let k = saw(4s) }", ["var k_ = anim_1d.saw(t,4000)"])
expect("anim a { let k = saw(4s) + 10% }", ["var k_ = (anim_1d.saw(t,4000) + (26 << 8))"])
expect("anim a { let k = saw(4s, 5px, len) }", ["var k_ = anim_1d.saw(t,4000,1280,(n << 8))"])
expect("anim a { let k = sin(saw(4s), 0, len) }", ["var k_ = anim_1d.wav(1,anim_1d.saw(t,4000),0,(n << 8))"])
expect("anim a { let k = sin(50%) }", ["var k_ = anim_1d.wav(1,(128 << 8))"])
expect("anim a { let k = saw(4s) < 50% }", ["var k_ = ((anim_1d.saw(t,4000) >> 8) < 128)"])
expect("anim a { let k = drift(3s)  let j = drift(3s) }", ["anim_1d.drift(t,1,3000)", "anim_1d.drift(t,2,3000)"])

#############################################################
# Ramps and fields
#############################################################
expect("anim a { draw rainbow[x] }", ["anim_1d.paint(f,anim_1d.rainbow,nil,nil,nil,256,0)"])
expect("anim a { draw rainbow[x * 3 + saw(4s)] }", ["anim_1d.paint(f,anim_1d.rainbow,nil,nil,nil,(256 * 3),anim_1d.saw(t,4000))"])
expect("anim a { draw rainbow[x / 2 - 25%] }", ["(256 / 2),(0 - (64 << 8))"])
expect("anim a { draw rainbow[sin(x * 2)] }", ["anim_1d.wave(s0,1,(256 * 2),0)", "anim_1d.paint(f,anim_1d.rainbow,nil,nil,nil,s0)"])
expect("anim a { draw rainbow[noise(x * 4, 5s)] }", ["anim_1d.noise(s0,t,1,(256 * 4),0,5000)"])
expect("anim a { draw rainbow[noise(x * 4, 5s, -20s)] }", ["anim_1d.noise(s0,t,1,(256 * 4),0,5000,(-20000))"])
rejects("anim a { draw rainbow[noise(x * 4, 5s, 2)] }", "expected a time")
expect("anim a { draw 0xFFFFFF * x }", ["anim_1d.wave(s0,0,256,0)", "anim_1d.paint(f,0xFFFFFFFF,nil,s0)"])
expect("anim a { draw 0xFF0000 }", ["anim_1d.paint(f,0xFFFF0000)"])
expect("anim a { draw 0xFF0000 * 50% }", ["anim_1d.paint(f,0xFFFF0000,128)"])
expect("anim a { draw 0xFF0000 * blob(len / 2, 4px, 2px) add }", ["anim_1d.blob(s0,((n << 8) / 2),1024,512)", "anim_1d.paint(f,0xFFFF0000,nil,s0,1)"])
expect("anim a { draw rainbow[saw(10s)] }", ["anim_1d.paint(f,anim_1d.pal(anim_1d.rainbow,(anim_1d.saw(t,10000) >> 8)))"])
expect("anim a { field h  h = blur(shift(h, 1), 50%) - randx(20%) }",
       ["anim_1d.shift(s0,self.h_,1)", "anim_1d.blur(s0,s0,128)", "anim_1d.randx(s1,51)", "anim_1d.op(s0,s0,s1,1)", "anim_1d.copy(self.h_,s0)", "var s1 = anim_1d.tmp(1)"])
expect("anim a { field h  h = rotate(h, 2) }", ["anim_1d.rotate(s0,self.h_,2)", "anim_1d.copy(self.h_,s0)"])
expect("anim a { field h  h = max(h * 85%, spark(2%)) }", ["anim_1d.op(s0,self.h_,217,2)", "anim_1d.spark(s1,5)", "anim_1d.op(s0,s0,s1,3)"])
expect("anim a { field h  h += spark(2%)  h -= 4% }", ["anim_1d.op(self.h_,self.h_,s0,0)", "anim_1d.op(self.h_,self.h_,10,1)"])
expect("anim a { field h  h[3] = 50%  h[2] += 10%  h[1] -= rand(10%)  let k = h[0] }",
       ["anim_1d.put(self.h_,3,128)", "anim_1d.add(self.h_,2,26)", "anim_1d.add(self.h_,1,-anim_1d.rand(26))", "var k_ = anim_1d.get(self.h_,0)"])
expect("anim a { field h  h = x  h = 50% }", ["anim_1d.wave(self.h_,0,256,0)", "anim_1d.copy(self.h_,128)"])
expect("anim a { let m = blob(5px, 2px, 1px)  draw 0xFF0000 * m  draw 0x00FF00 * sin(m) }",
       ["anim_1d.blob(s0,1280,512,256)", "anim_1d.paint(f,0xFFFF0000,nil,s0)", "anim_1d.map(s1,s0,1)", "anim_1d.paint(f,0xFF00FF00,nil,s1)"])
expect("anim a { draw 0xFF0000 * (x * 5 < 25%) }", ["anim_1d.wave(s0,0,(256 * 5),0)", "anim_1d.op(s0,s0,64,5)", "anim_1d.paint(f,0xFFFF0000,nil,s0)"])
expect("anim a { field h  draw 0xFF0000 * (h >= 50%) * (20% > h) * (h <= x) }", ["anim_1d.op(s0,self.h_,128,8)", "anim_1d.op(s1,51,self.h_,6)", "anim_1d.op(s1,self.h_,s1,7)"])
expect("palette p = [0xFF0000, 0x0000FF]  anim a(n0 = 1) { draw pick(p, n0 + 1) }", ["anim_1d.paint(f,anim_1d.pick(p_,(self.n0_ + 1)))"])
rejects("palette p = [0xFF0000, 0x0000FF]  anim a { draw pick(p, 50%) }", "expected a plain number")
rejects("anim a { draw pick(0xFF0000, 1) }", "bad argument for pick")
rejects("anim a { field h  draw 0xFF0000 * (h == 50%) }", "bad operands for ==")
expect("anim a { draw 0xFF0000 * (tile(4px) < 50%) }", ["anim_1d.wave(s0,0,anim_1d.tile(n,1024),0)", "anim_1d.op(s0,s0,128,5)"])
expect("anim a { draw rainbow[tile(10px) - saw(2s)] * bar(2px, len / 2) }", ["anim_1d.bar(s0,512,((n << 8) / 2))", "anim_1d.paint(f,anim_1d.rainbow,nil,s0,nil,anim_1d.tile(n,2560),(0 - anim_1d.saw(t,2000)))"])
expect("anim a { draw 0xFF0000 * bar(0, 5px, 2px) }", ["anim_1d.bar(s0,0,1280,512)"])
expect("palette p = [0xFF0000, 0x0000FF]  anim a(c = p) { let k = t / (2s / c.count) }  seq s1 { repeat p.count { play a 1s } }", ["var k_ = (t / (2000 / (size(self.c_) / 4)))", "if s.c0 < (size(p_) / 4) s.pc = 1 return 0 end"])
rejects("anim a { let r = tile(4) }", "expected a position")
rejects("anim a(p = 1) { }  seq s1 { set a.p = tile(4px) }", "tile not allowed here")
rejects("palette p = [0xFF0000, 0x0000FF]  anim a { let k = p.size }", "unknown parameter size")
rejects("anim a { draw rainbow }", "draw needs a color")
rejects("anim a { draw x }", "draw needs a color")
rejects("anim a { field h  h = h / 2 }", "bad operands for /")
rejects("anim a { var v = x }", "unknown name x")
rejects("anim a { field h  h[1px] = 3 }", "expected a plain number")

#############################################################
# Animation state and control flow
#############################################################
expect("anim a(n0 = 3) { var p[n0] = 0px  var v = 2  for i in n0 { p[i] += 1px  v = v + i } }",
       ["self.p_ = anim_1d.arr(self.n0_,0)", "self.v_ = 2", "do\n      var i_ = 0, i_n = anim_1d.loop_count(self.n0_)\n      while i_ < i_n", "self.p_[i_] += 256", "self.v_ = (self.v_ + i_)"])
expect("anim a(n0 = 3) { field h, g  var p[n0]  var v = 2 }", ["  def stop()\n    self.h_ = nil\n    self.g_ = nil\n    self.p_ = nil\n  end\n"])
expect("anim a { every 30ms { } }", ["self.e0 = nil", "var e0p = 30, e0n = 0, e0m = 5", "self.e0 = t - e0p", "while t - self.e0 >= e0p && e0n < e0m", "self.e0 += e0p", "self.e0 = t"])
expect("anim a { every 0ms { } }", ["if e0p <= 0", "e0p = 1", "e0m = 1"])
expect("anim a { var v  if v > 2 { v = 0 } else if v < 0 { v = 1 } else { v += 1 } }", ["if (self.v_ > 2)", "else", "if (self.v_ < 0)", "self.v_ += 1"])
rejects("anim a { let k = 1  k = 2 }", "cannot assign")
rejects("anim a { if 1 { let k = 1 }  let j = k }", "unknown name k")
rejects("anim a { if 1 { var k = 1 } }", "not allowed in a block")
rejects("anim a { var k  var k }", "name already used")
rejects("anim a { var sin }", "reserved name: sin")
rejects("anim a { var draw }", "reserved name: draw")
rejects("anim a(fade = 2%) { }", "reserved name: fade")
rejects("anim a { foo = 3 }", "unknown name foo")
rejects("anim a { let k = foo(3) }", "unknown function foo")
rejects("anim a { let k = saw() }", "missing argument")
rejects("anim a { let k = abs(1, 2) }", "too many arguments")
rejects("anim a { var v = saw(2s) }", "not allowed here")
rejects("anim a { draw 0xFF0000", "unexpected end of program")
rejects("anim a { if x > 3 { } }", "number expected")
rejects("anim a { let k = blob(x, 1px, 1px) }", "number expected")

#############################################################
# Instances, sequences, triggers
#############################################################
expect("anim a(p = 2s, c = 0xFF0000) { }  anim b = a(p = 5s, c = 0x00FF00)", ["var b_ = a_c()", "b_.p_ = 5000", "b_.c_ = 0xFF00FF00"])
rejects("anim a(p = 2s) { }  anim b = a(q = 5s)", "unknown parameter q")
rejects("anim a(p = 2s) { }  anim b = a(p = 50%)", "unit mismatch")
expect("anim a { }  seq q { play a 5s fade 1s  wait 2s  stop }",
       ["var q_ = anim_1d.seq(def (s,pc)", "anim_1d.play(a_,1000)", "s.pc = 1 return 5000", "anim_1d.stop(a_,1000)", "s.pc = 2 return 2000", "anim_1d.stop(nil,0)", "return nil"])
expect("anim a { }  seq q loop { repeat 3 { play a 1s } }", ["s.c0 = 0", "s.c0 += 1", "if s.c0 < 3 s.pc = 1 return 0 end", "s.pc = 0 return 0"])
expect("anim a { }  seq q { repeat { play a 1s } }", ["s.pc = 1 return 0"])
expect('anim a { }  seq q { wait event "go"  play a }', ['anim_1d.wait(s,"event","go")', "return -1"])
expect('anim a(p = 50%) { }  seq q { if input("night") > 0 { set a.p = 10% }  play a }',
       ['if !(anim_1d.input("night") > 0) s.pc = 1 return 0 end', "a_.p_ = 26"])
expect('anim a(p = 50%) { }  on rule "Button1#State" { set a.p = scale(value, 0, 100, 0%, 100%) }',
       ['anim_1d.on("rule","Button1#State",def (s,pc)', "a_.p_ = anim_1d.scale(s.value,0,100,0,255)"])
expect("anim a { }  anim b { }  run a, b", ["anim_1d.play(a_,0)", "anim_1d.play(b_,0)"])
expect("let warm = 0xFFAA00  anim a { draw warm }", ["anim_1d.paint(f,0xFFFFAA00)"])
expect('berry """\ndef twice(v) return v * 2 end\n"""\nextern twice\nanim a { let k = twice(len) }', ["def twice(v) return v * 2 end", "var k_ = twice((n << 8))"])
rejects("anim a { }  seq q { play a 5 }", "expected a time")
rejects("anim a { }  seq q { play b }", "animation expected")
rejects("anim a(p = 1s) { }  seq q { set a.q = 1s }", "unknown parameter q")
rejects("anim a { }  seq q { draw 0xFF0000 }", "unknown statement draw")
rejects("anim a { }  run b", "animation expected")
rejects("foo", "unknown statement foo")
rejects("anim a { }\n\nanim b {\n  let k = len - 3\n}", "line 4:")

#############################################################
# Generated code compiles and runs
#############################################################
def smoke_file(fname)
  var f = open(fname)
  var src = f.read()
  f.close()
  smoke(src, fname)
end

smoke_file(arg_program)


# every program of the documentation (the blocks marked `anim`) must transpile, compile and run.
# The loop over the files is inside the function: written here at the top level, `for doc : arg_docs`
# fails with `berry -g` ('string' value is not callable). It is the compiler defect with named
# globals in a function that has more than 255 constants; without `-g` it works.
def doc_examples(fnames)
  for fname : fnames
    var f = open(fname)
    var doc = f.read()
    f.close()
    var pos = 0, n = 0
    while true
      var a = string.find(doc, "```anim\n", pos)
      if a < 0  break  end
      a += 8
      var b = string.find(doc, "```", a)
      n += 1
      smoke(doc[a .. b - 1], f"{fname} example {n}")
      pos = b + 3
    end
    print(f"{n} examples from {fname}")
  end
end

doc_examples(arg_docs)

# every file of anim_examples and anim_tutorials must transpile, compile and run
for sub : ["anim_examples/", "anim_tutorials/"]
  import os
  var dir = "lib/libesp32/berry_anim_1d/" + sub, n = 0
  for name : os.listdir(dir)
    if string.endswith(name, ".anim")
      smoke_file(dir + name)
      n += 1
    end
  end
  print(f"{n} files from {dir}")
end

print(f"{checks} checks, {failures} failures")
if failures  raise "test_failed", "transpiler tests failed"  end
