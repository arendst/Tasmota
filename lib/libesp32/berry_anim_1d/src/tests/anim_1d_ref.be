# anim_1d_ref - the kernels of the `anim_1d` runtime, written in Berry
#
# This is the reference for the semantics of the kernels. The same kernels exist in C
# (class `anim_1d_ntv`, be_anim_1d_ntv.c), and both give the same results, bit for bit:
# anim_1d_ntv_test.be compares them. Only the C kernels go in the firmware.
#
# `import anim_1d_ref` returns the class `anim_1d_ref`, whose static functions are the kernels.
# To run the engine with these kernels instead of the C ones, do this before the first
# `import anim_1d`:
#   import global
#   import anim_1d_ref
#   global.anim_1d_ntv = anim_1d_ref
#
# All math is done with 32 bits integers.
#
# Conventions
# - frame:   bytes, 4 per LED, 0xAARRGGBB little endian (same as the Leds frame buffer)
# - field:   bytes, 1 per LED, level 0..255
# - palette: bytes, 4 per color: position 0..255, R, G, B
# - level:   0..255            phase: 16 bits, 65536 is one turn
# - position: 1/256 of a LED   time: milliseconds
# - ramp:    `cyc` (256 is one turn along the strip) and `off` (16 bits phase),
#            the phase of LED i is off + cyc * 256 * i / n

var a1d_rs = 1        # state of the random generator
var a1d_salt = 0      # mixed in the seeds of drift() and noise()
var a1d_ma = 255      # master opacity of the animation being rendered

#############################################################
# Integer helpers
#############################################################

# a * 65536 / b, for 0 <= a < b
def frac16(a, b)
  if b <= 0  return 0  end
  while b >= 0x800000
    a = a >> 1
    b = b >> 1
  end
  var q = (a << 8) / b, r = (a << 8) % b
  return (q << 8) + (r << 8) / b
end

# lo + (hi - lo) * v / 65536, for v in 0..65536
def lerp16(v, lo, hi)
  var d = hi - lo
  return lo + (((d >> 8) * (v >> 1)) >> 7) + (((d & 0xFF) * v) >> 16)
end

# apply an optional range to a 16 bits value: none, (hi) or (lo, hi)
def rng(v, a, b)
  if a == nil  return v  end
  v += v >> 15                    # 0..65536, so that `hi` is reached
  return b == nil ? lerp16(v, 0, a) : lerp16(v, a, b)
end

# waveform of a 16 bits phase, result 0..65535
# 0 sawtooth, 1 sine shape (0 at phase 0, top at half a turn), 2 triangle, 3 square, 4 ease-in-out
def wav16(form, ph)
  ph = ph & 0xFFFF
  if form == 1                              # sin(pi * phase)^2, with Bhaskara's approximation of the sine
    var p = ph >> 2
    var a = p * (16384 - p)
    var s = (a * 16) / ((0x50000000 - 4 * a) >> 16)
    s = ((s >> 1) * (s >> 1)) >> 14
    return s > 65535 ? 65535 : s
  elif form == 2
    return ph < 32768 ? ph * 2 : (65535 - ph) * 2 + 1
  elif form == 3
    return ph < 32768 ? 65535 : 0
  elif form == 4
    var q = ph >> 1                         # q*q*(3 - 2*q) with q on 15 bits
    return (((q * q) >> 15) * (49152 - q)) >> 13
  end
  return ph
end

# pseudo-random 16 bits value for two integers, the same on every platform
def hash16(a, b)
  var x = ((a & 0xFFFF) * 25173 + (b & 0xFFFF) * 31153 + 12345) & 0x7FFFFFFF
  x = x ^ (x >> 13)
  x = ((x & 0xFFFF) * 25173 + (x >> 16) * 13849 + 7) & 0x7FFFFFFF
  x = x ^ (x >> 11)
  x = ((x & 0xFFFF) * 22699 + (x >> 16)) & 0x7FFFFFFF
  return (x ^ (x >> 15)) & 0xFFFF
end

# next 16 bits of the random generator (Park-Miller, Schrage's method)
def rand16()
  var x = a1d_rs
  x = 16807 * (x % 127773) - 2836 * (x / 127773)
  if x <= 0  x += 0x7FFFFFFF  end
  a1d_rs = x
  return (x >> 8) & 0xFFFF
end

# color of palette `p` at a 16 bits index
def pal16(p, ix)
  var n = size(p), j = 0
  while j < n && p[j] * 257 <= ix  j += 4  end
  if j == 0  j = 4  end                   # before the first color
  if j >= n                               # after the last color
    j = n - 4
    return 0xFF000000 | (p[j + 1] << 16) | (p[j + 2] << 8) | p[j + 3]
  end
  var p0 = p[j - 4] * 257, d = p[j] * 257 - p0, f = ix - p0
  if f < 0  f = 0  end
  var r = p[j - 3], g = p[j - 2], b = p[j - 1]
  r += (p[j + 1] - r) * f / d
  g += (p[j + 2] - g) * f / d
  b += (p[j + 3] - b) * f / d
  return 0xFF000000 | (r << 16) | (g << 8) | b
end

class anim_1d_ref
  #############################################################
  # Kernels: numbers and colors
  #############################################################

  static def saw(t, period, a, b)
    return rng(period > 0 ? frac16(t % period, period) : 0, a, b)
  end

  static def drift(t, seed, period, a, b)
    var v = 0
    if period > 0
      var k = t / period, e = wav16(4, frac16(t % period, period))
      var h0 = hash16(seed + a1d_salt, k), h1 = hash16(seed + a1d_salt, k + 1)
      v = h0 + (((h1 - h0) * (e >> 1)) >> 15)
    end
    return rng(v, a, b)
  end

  static def wav(form, ph, a, b)
    return rng(wav16(form, ph), a, b)
  end

  static def rand(a, b)
    return b == nil ? lerp16(rand16(), 0, a) : lerp16(rand16(), a, b)
  end

  static def scale(v, a, b, lo, hi)
    if b == a  return lo  end
    if b < a                        # reversed input range
      var x = a
      a = b
      b = x
      x = lo
      lo = hi
      hi = x
    end
    if v <= a  return lo  end
    if v >= b  return hi  end
    var f = frac16(v - a, b - a)
    return lerp16(f + (f >> 15), lo, hi)
  end

  static def min(a, b)  return a < b ? a : b  end
  static def max(a, b)  return a > b ? a : b  end
  static def abs(a)  return a < 0 ? -a : a  end

  static def pal(p, level)
    return pal16(p, (level & 0xFF) * 257)
  end

  # color number `i` of a palette, counting from 0 and wrapping
  static def pick(p, i)
    var n = size(p) / 4
    i = (i % n + n) % n * 4
    return 0xFF000000 | (p[i + 1] << 16) | (p[i + 2] << 8) | p[i + 3]
  end

  static def hsv(h, s, v)
    h = (h & 0xFF) * 6                  # 6 sectors of 256
    var f = h & 0xFF, r = v, g = v, b = v
    var p = v * (255 - s) / 255, q = v * (255 - s * f / 255) / 255, u = v * (255 - s * (255 - f) / 255) / 255
    var i = h >> 8
    if   i == 0  g = u  b = p
    elif i == 1  r = q  b = p
    elif i == 2  r = p  b = u
    elif i == 3  r = p  g = q
    elif i == 4  r = u  g = p
    else         g = p  b = q
    end
    return 0xFF000000 | (r << 16) | (g << 8) | b
  end

  static def blend(c1, c2, level)
    if level <= 0  return c1  end
    if level >= 255  return c2  end
    var s = 24, c = 0
    while s >= 0
      var x = (c1 >> s) & 0xFF
      c = c | ((x + (((c2 >> s) & 0xFF) - x) * level / 255) << s)
      s -= 8
    end
    return c
  end

  # cycles of a ramp that makes one turn every `sz` (a length) on a strip of `n` LEDs.
  # Rounded up: rounded down, a turn can end just after its first LED, which then belongs to the turn before
  static def tile(n, sz)
    return sz > 0 ? ((n << 16) + sz - 1) / sz : 0
  end


  #############################################################
  # Kernels: fields
  #############################################################

  # field from a ramp through a waveform
  static def wave(dst, form, cyc, off, a, b)
    var n = size(dst), i = 0, q, v
    while i < n
      q = cyc * i
      v = wav16(form, off + (q / n) * 256 + (q % n) * 256 / n)
      dst[i] = a == nil ? v >> 8 : rng(v, a, b)
      i += 1
    end
  end

  # field through a waveform: each level is a phase (255 is nearly one turn)
  static def map(dst, src, form, a, b)
    var n = size(dst), i = 0, v
    while i < n
      v = wav16(form, src[i] * 257)
      dst[i] = a == nil ? v >> 8 : rng(v, a, b)
      i += 1
    end
  end

  # smooth random landscape: one random value per turn of the ramp, eased in between,
  # that changes completely every `period`, and scrolls by one turn every `scroll`
  static def noise(dst, t, seed, cyc, off, period, scroll)
    var n = size(dst), i = 0, q, u, cx, lx, e, a, b
    var cy = 0, fy = 0, h00, h10, h01, h11
    seed += a1d_salt
    if period > 0
      cy = t / period
      fy = wav16(4, frac16(t % period, period)) >> 1
    end
    if scroll != nil && scroll != 0
      q = scroll < 0 ? -scroll : scroll
      u = (((t / q) & 0x3FFF) << 16) + frac16(t % q, q)
      off = scroll > 0 ? off - u : off + u
    end
    while i < n
      q = cyc * i
      u = off + (q / n) * 256 + (q % n) * 256 / n
      cx = u >> 16
      if cx != lx
        lx = cx
        h00 = hash16(seed + cy * 131, cx)
        h10 = hash16(seed + cy * 131, cx + 1)
        h01 = hash16(seed + cy * 131 + 131, cx)
        h11 = hash16(seed + cy * 131 + 131, cx + 1)
      end
      e = wav16(4, u) >> 1
      a = h00 + (((h10 - h00) * e) >> 15)
      b = h01 + (((h11 - h01) * e) >> 15)
      dst[i] = (a + (((b - a) * fy) >> 15)) >> 8
      i += 1
    end
  end

  # 100% on `size` centered on `pos`, fading to 0% over `soft` on each side.
  # LED i covers positions i*256 to (i+1)*256. A hard edge is smoothed over one LED.
  static def blob(dst, pos, sz, soft)
    var n = size(dst), i = 0, d
    var w = soft < 256 ? 256 : soft               # width of the fading zone
    var st = sz / 2 - (w - soft) / 2              # distance where fading starts
    while i < n
      d = i * 256 + 128 - pos
      if d < 0  d = -d  end
      d -= st
      dst[i] = d <= 0 ? 255 : (d >= w ? 0 : wav16(1, 32768 + frac16(d, w) / 2) >> 8)
      i += 1
    end
  end

  # 100% from position `a` to position `b`, fading to 0% over `soft` outside
  static def bar(dst, a, b, soft)
    if b > a
      anim_1d_ref.blob(dst, (a + b) / 2, b - a, soft == nil ? 0 : soft)
    else
      anim_1d_ref.copy(dst, 0)
    end
  end

  static def randx(dst, a, b)
    var n = size(dst), i = 0
    while i < n
      dst[i] = b == nil ? lerp16(rand16(), 0, a) : lerp16(rand16(), a, b)
      i += 1
    end
  end

  static def spark(dst, density)
    var n = size(dst), i = 0
    while i < n
      dst[i] = (rand16() >> 8) < density ? 255 : 0
      i += 1
    end
  end

  # mix each LED with its two neighbors
  static def blur(dst, src, amount)
    var n = size(dst), i = 0, prev = 0, cur, nxt
    var keep = 255 - amount, seep = amount / 2
    while i < n
      cur = src[i]
      nxt = i + 1 < n ? src[i + 1] : 0
      dst[i] = (cur * keep + (prev + nxt) * seep) / 255
      prev = cur
      i += 1
    end
  end

  # move the content by `count` LEDs toward the end
  static def shift(dst, src, count)
    var n = size(dst), i, j
    if count >= 0
      i = n - 1
      while i >= 0
        j = i - count
        dst[i] = j >= 0 ? src[j] : 0
        i -= 1
      end
    else
      i = 0
      while i < n
        j = i - count
        dst[i] = j < n ? src[j] : 0
        i += 1
      end
    end
  end

  # rotate a closed one-dimensional ring; positive counts move toward the end
  static def rotate(dst, src, count)
    var n = size(dst), ns = size(src), i, j, v
    if ns < n  n = ns  end
    if n <= 0  return  end
    count %= n
    if count < 0  count += n  end
    if dst == src
      if count > 0
        i = 0
        j = n - 1
        while i < j
          v = dst[i]  dst[i] = dst[j]  dst[j] = v
          i += 1  j -= 1
        end
        i = 0
        j = count - 1
        while i < j
          v = dst[i]  dst[i] = dst[j]  dst[j] = v
          i += 1  j -= 1
        end
        i = count
        j = n - 1
        while i < j
          v = dst[i]  dst[i] = dst[j]  dst[j] = v
          i += 1  j -= 1
        end
      end
    else
      i = 0
      while i < n
        j = i - count
        if j < 0  j += n  end
        dst[i] = src[j]
        i += 1
      end
    end
  end

  static def copy(dst, src)
    var n = size(dst), i = 0
    if type(src) == 'int'
      src = src < 0 ? 0 : (src > 255 ? 255 : src)
      while i < n
        dst[i] = src
        i += 1
      end
    else
      dst.setbytes(0, src)
    end
  end

  # op: 0 add, 1 subtract, 2 scale, 3 max, 4 min, 5 a < b, 6 a > b, 7 a <= b, 8 a >= b (255 when true, else 0)
  # `a` and `b` are fields or levels
  static def op(dst, a, b, op)
    var n = size(dst), i = 0, x, y, v
    var ai = type(a) == 'int', bi = type(b) == 'int'
    while i < n
      x = ai ? a : a[i]
      y = bi ? b : b[i]
      if   op == 0  v = x + y
      elif op == 1  v = x - y
      elif op == 2  v = x * y / 255
      elif op == 3  v = x > y ? x : y
      elif op == 4  v = x < y ? x : y
      elif op == 5  v = x < y ? 255 : 0
      elif op == 6  v = x > y ? 255 : 0
      elif op == 7  v = x <= y ? 255 : 0
      else          v = x >= y ? 255 : 0
      end
      dst[i] = v < 0 ? 0 : (v > 255 ? 255 : v)
      i += 1
    end
  end

  static def get(fld, i)
    return i >= 0 && i < size(fld) ? fld[i] : 0
  end

  static def put(fld, i, v)
    if i >= 0 && i < size(fld)  fld[i] = v < 0 ? 0 : (v > 255 ? 255 : v)  end
  end

  static def add(fld, i, v)
    if i >= 0 && i < size(fld)
      v += fld[i]
      fld[i] = v < 0 ? 0 : (v > 255 ? 255 : v)
    end
  end

  # paint `src` on the frame.
  # src: color, or palette indexed by a field (i0) or by a ramp (i0 = cyc, i1 = off)
  # k: opacity level (nil = 255), alpha: opacity field, mode: 1 adds instead of blending
  static def paint(f, src, k, alpha, mode, i0, i1)
    var n = size(f) / 4, i = 0, o = 0, a, c, d, q
    k = k == nil ? 255 : (k < 0 ? 0 : (k > 255 ? 255 : k))
    k = k * a1d_ma / 255
    var col = type(src) == 'int', byf = type(i0) != 'int'
    if col
      c = src
      k = k * ((c >> 24) & 0xFF) / 255
    end
    if k <= 0  return  end
    var r, g, b, x
    while i < n
      a = alpha != nil ? k * alpha[i] / 255 : k
      if a > 0
        if !col
          if byf
            c = pal16(src, i0[i] * 257)
          else
            q = i0 * i
            c = pal16(src, (i1 + (q / n) * 256 + (q % n) * 256 / n) & 0xFFFF)
          end
        end
        if a >= 255 && !mode
          f.set(o, c | 0xFF000000, 4)
        else
          d = f.get(o, 4)
          r = (d >> 16) & 0xFF
          g = (d >> 8) & 0xFF
          b = d & 0xFF
          if mode
            r += ((c >> 16) & 0xFF) * a / 255
            g += ((c >> 8) & 0xFF) * a / 255
            b += (c & 0xFF) * a / 255
            if r > 255  r = 255  end
            if g > 255  g = 255  end
            if b > 255  b = 255  end
          else
            r += (((c >> 16) & 0xFF) - r) * a / 255
            g += (((c >> 8) & 0xFF) - g) * a / 255
            b += ((c & 0xFF) - b) * a / 255
          end
          f.set(o, 0xFF000000 | (r << 16) | (g << 8) | b, 4)
        end
      end
      i += 1
      o += 4
    end
  end

  #############################################################
  # Kernels: state
  #############################################################

  # set the random generator and the salt of drift() and noise()
  static def rseed(rs, salt)
    a1d_rs = rs
    a1d_salt = salt
  end

  # master opacity applied by paint()
  static def set_ma(level)
    a1d_ma = level
  end

  # log line of the performance counters of the engine: frames, then sum, min and max of 4 times
  static def perf_str(n, s0, l0, h0, s1, l1, h1, s2, l2, h2, s3, l3, h3)
    var c = n > 0 ? n : 1
    return format("A1D: frames=%i total=%ius(%i-%i) seq=%ius(%i-%i) anim=%ius(%i-%i) hw=%ius(%i-%i)",
      n, s0 / c, l0, h0, s1 / c, l1, h1, s2 / c, l2, h2, s3 / c, l3, h3)
  end

  # for tests and tools
  static var frac16 = frac16, lerp16 = lerp16, wav16 = wav16, hash16 = hash16, pal16 = pal16
end

return anim_1d_ref
