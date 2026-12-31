# Compare the native kernels (class `anim_1d_ntv`, in C) with the Berry reference (class `anim_1d_ref`):
# every kernel is called many times with random arguments, both must give the same result.
#
# Run from the repository root with:
#   lib/libesp32/berry_anim_1d/run_tests.sh

import sys
sys.path().push("lib/libesp32/berry_anim_1d/src/tests")

import anim_1d_ref

var ref = anim_1d_ref, ntv = anim_1d_ntv
var failures = 0, checks = 0
var ROUNDS = 400

# random generator of the test itself
var rs = 12345
def rnd(lo, hi)               # lo <= result <= hi
  rs = 16807 * (rs % 127773) - 2836 * (rs / 127773)
  if rs <= 0  rs += 0x7FFFFFFF  end
  return lo + (rs >> 3) % (hi - lo + 1)
end

def field(n)                  # random field
  var f = bytes(-n)
  for i : 0 .. n - 1  f[i] = rnd(0, 255)  end
  return f
end

def palette()                 # random palette: 2 to 8 colors at increasing positions
  var p = bytes(), pos = rnd(0, 40), k = rnd(2, 8)
  for i : 1 .. k
    p.add(pos, 1)
    p.add(rnd(0, 255), 1)
    p.add(rnd(0, 255), 1)
    p.add(rnd(0, 255), 1)
    pos += rnd(1, (255 - pos) / (k - i + 1) + 1)
    if pos > 255  pos = 255  end
  end
  return p
end

def color()
  return (rnd(0, 0xFFFF) << 16) | rnd(0, 0xFFFF)
end

# optional range arguments: none, (hi) or (lo, hi)
def with_range(l, lo, hi)
  var k = rnd(0, 2)
  if k >= 1  l.push(rnd(lo, hi))  end
  if k == 2  l.push(rnd(lo, hi))  end
  return l
end

# call kernel `name` of both implementations with arguments `args` and compare the results
# and the content of every bytes argument
def same(name, args)
  checks += 1
  var a = [], b = [], alias = nil
  for i : 0 .. size(args) - 1
    var v = args[i]
    if v == "="               # same buffer as the first argument: in place
      a.push(a[0])
      b.push(b[0])
    elif isinstance(v, bytes)
      a.push(v.copy())
      b.push(v.copy())
    else
      a.push(v)
      b.push(v)
    end
  end
  var ra, rb
  try
    ra = call(ref.(name), a)
    rb = call(ntv.(name), b)
  except .. as e, m
    failures += 1
    print(f"FAIL {name}{args}: {e} {m}")
    return
  end
  var ok = ra == rb
  for i : 0 .. size(args) - 1
    if isinstance(a[i], bytes) && a[i] != b[i]  ok = false  end
  end
  if !ok
    failures += 1
    if failures <= 10
      print(f"FAIL {name}{args}\n  berry:  {ra} {a}\n  native: {rb} {b}")
    end
  end
end

for round : 1 .. ROUNDS
  var n = rnd(1, 80), t = rnd(0, 10000000), seed = rnd(0, 1000)
  var r = rnd(1, 0x7FFFFFF), salt = rnd(0, 0xFFFF)

  # numbers
  same("saw", with_range([t, rnd(-5, 100000)], -1000000, 4000000))
  same("saw", [rnd(0, 0x7FFFFFFF), rnd(1, 0x7FFFFFFF)])
  ref.rseed(r, salt)
  ntv.rseed(r, salt)
  same("drift", with_range([t, seed, rnd(-5, 100000)], -1000000, 4000000))
  same("wav", with_range([rnd(0, 5), rnd(-70000, 140000)], -1000000, 4000000))
  same("rand", [rnd(-1000, 4000000)])
  same("rand", [rnd(-1000000, 4000000), rnd(-1000000, 4000000)])
  same("scale", [rnd(-1000000, 4000000), rnd(-1000, 100000), rnd(-1000, 100000), rnd(-1000000, 4000000), rnd(-1000000, 4000000)])
  same("scale", [rnd(0, 20), 5, 5, 10, 20])
  same("min", [rnd(-1000, 1000), rnd(-1000, 1000)])
  same("max", [rnd(-1000, 1000), rnd(-1000, 1000)])
  same("abs", [rnd(-1000, 1000)])
  same("pal", [palette(), rnd(-300, 600)])
  same("pick", [palette(), rnd(-20, 20)])
  same("hsv", [rnd(-10, 300), rnd(0, 255), rnd(0, 255)])
  same("blend", [color(), color(), rnd(-10, 300)])
  same("tile", [rnd(1, 2000), rnd(-10, 100000)])

  # field generators
  same("wave", with_range([bytes(-n), rnd(0, 5), rnd(-5000, 5000), rnd(-200000, 200000)], 0, 255))
  same("map", with_range([bytes(-n), field(n), rnd(0, 5)], 0, 255))
  same("map", with_range([field(n), "=", rnd(0, 5)], 0, 255))
  same("noise", [bytes(-n), t, seed, rnd(-3000, 3000), rnd(-200000, 200000), rnd(-2, 20000)])
  same("noise", [bytes(-n), t, seed, rnd(-3000, 3000), rnd(-200000, 200000), rnd(1, 20000), rnd(-60000, 60000)])
  same("blob", [bytes(-n), rnd(-30000, 30000), rnd(0, 20000), rnd(0, 5000)])
  same("blob", [bytes(-n), rnd(0, n * 256), rnd(0, 2000), rnd(0, 300)])
  same("bar", [field(n), rnd(-2000, n * 256), rnd(-2000, n * 300)])
  same("bar", [field(n), rnd(0, n * 256), rnd(0, n * 256), rnd(0, 2000)])
  same("randx", [bytes(-n), rnd(0, 255)])
  same("randx", [bytes(-n), rnd(0, 255), rnd(0, 255)])
  same("spark", [bytes(-n), rnd(-5, 260)])

  # field transforms
  same("blur", [bytes(-n), field(n), rnd(0, 255)])
  same("blur", [field(n), "=", rnd(0, 255)])
  same("shift", [bytes(-n), field(n), rnd(-n - 3, n + 3)])
  same("shift", [field(n), "=", rnd(-n - 3, n + 3)])
  same("rotate", [bytes(-n), field(n), rnd(-n * 3, n * 3)])
  same("rotate", [field(n), "=", rnd(-n * 3, n * 3)])
  same("copy", [field(n), field(n)])
  same("copy", [field(n), rnd(-10, 300)])
  for op : 0 .. 8
    same("op", [bytes(-n), field(n), field(n), op])
    same("op", [field(n), "=", rnd(-10, 300), op])
    same("op", [bytes(-n), rnd(-10, 300), field(n), op])
  end
  same("get", [field(n), rnd(-3, n + 3)])
  same("put", [field(n), rnd(-3, n + 3), rnd(-10, 300)])
  same("add", [field(n), rnd(-3, n + 3), rnd(-300, 300)])

  # paint
  var ma = rnd(0, 255)
  ref.set_ma(ma)
  ntv.set_ma(ma)
  var k = rnd(0, 3) == 0 ? nil : rnd(-10, 300)
  var alpha = rnd(0, 1) == 0 ? nil : field(n)
  var mode = [nil, 0, 1][rnd(0, 2)]
  same("perf_str", [rnd(0, 500), rnd(0, 5000000), rnd(0, 0x7FFFFFFF), rnd(0, 100000), rnd(0, 5000000), rnd(0, 0x7FFFFFFF), rnd(0, 100000),
                    rnd(0, 5000000), rnd(0, 0x7FFFFFFF), rnd(0, 100000), rnd(0, 5000000), rnd(0, 0x7FFFFFFF), rnd(0, 100000)])
  same("paint", [field(n * 4), color()])
  same("paint", [field(n * 4), color(), k, alpha, mode])
  same("paint", [field(n * 4), palette(), k, alpha, mode, field(n)])
  same("paint", [field(n * 4), palette(), k, alpha, mode, rnd(-3000, 3000), rnd(-200000, 200000)])
end

print(f"{checks} comparisons of native and Berry kernels, {failures} differences")
if failures  raise "test_failed", "native kernels differ from the reference"  end
