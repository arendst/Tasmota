/********************************************************************
** Native kernels of the `anim_1d` runtime (Animation DSL)
**
** Class `anim_1d_ntv`: every kernel is a static function. The engine, class
** `anim_1d_engine` of anim_1d.be, derives from this class, so that generated
** code calls the kernels as `anim_1d.name(...)`.
**
** src/tests/anim_1d_ref.be holds the same kernels in Berry, which is the
** reference: for the same arguments both return the same values, bit
** for bit (src/tests/anim_1d_ntv_test.be compares them).
**
** This file is the same in Tasmota and in the Berry emulator.
**
** All math is done with 32 bits integers.
**
** Conventions
** - frame:   bytes, 4 per LED, 0xAARRGGBB little endian
** - field:   bytes, 1 per LED, level 0..255
** - palette: bytes, 4 per color: position 0..255, R, G, B
** - level 0..255, phase on 16 bits (65536 is one turn),
**   position in 1/256 of a LED, time in milliseconds
** - ramp: `cyc` (256 is one turn along the strip) and `off` (16 bits phase),
**   the phase of LED i is off + cyc * 256 * i / n
********************************************************************/
#ifdef USE_BERRY_ANIM_1D

#include "be_constobj.h"
#include "berry.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int32_t a1d_rs = 1;      /* state of the random generator */
static int32_t a1d_salt = 0;    /* mixed in the seeds of drift() and noise() */
static int32_t a1d_ma = 255;    /* master opacity of the animation being rendered */

/* arithmetic that wraps on 32 bits, as the Berry VM does */
#define MULW(a, b)  ((int32_t)((uint32_t)(a) * (uint32_t)(b)))
#define ADDW(a, b)  ((int32_t)((uint32_t)(a) + (uint32_t)(b)))
#define SUBW(a, b)  ((int32_t)((uint32_t)(a) - (uint32_t)(b)))
#define SHLW(a, n)  ((int32_t)((uint32_t)(a) << (n)))

/*******************************************************************
 * Integer helpers
 *******************************************************************/

/* a / b as a 16 bits fraction: a * 65536 / b
 * in:  0 <= a < b
 * out: 0..65535, 0 if b <= 0 */
static int32_t frac16(int32_t a, int32_t b)
{
    int32_t q, r;
    if (b <= 0) { return 0; }
    while (b >= 0x800000) {
        a >>= 1;
        b >>= 1;
    }
    q = SHLW(a, 8) / b;
    r = SHLW(a, 8) % b;
    return SHLW(q, 8) + SHLW(r, 8) / b;
}

/* linear interpolation: lo + (hi - lo) * v / 65536, without overflow
 * in:  v 0..65536, lo and hi in any order
 * out: from lo (v = 0) to hi (v = 65536) */
static int32_t lerp16(int32_t v, int32_t lo, int32_t hi)
{
    int32_t d = SUBW(hi, lo);
    return ADDW(ADDW(lo, MULW(d >> 8, v >> 1) >> 7), MULW(d & 0xFF, v) >> 16);
}

/* apply the optional range of a kernel to a 16 bits value
 * in:  v 0..65535; na number of range arguments: 0, 1 (a is hi) or 2 (a is lo, b is hi)
 * out: v if na = 0, else v mapped to 0..hi or lo..hi */
static int32_t rng(int32_t v, int na, int32_t a, int32_t b)
{
    if (na == 0) { return v; }
    v += v >> 15;
    return na == 1 ? lerp16(v, 0, a) : lerp16(v, a, b);
}

/* value of a waveform at a phase
 * in:  form 0 sawtooth (also any other value), 1 sine shape (0 at phase 0, top at half a turn),
 *      2 triangle, 3 square (high first), 4 ease-in-out;
 *      ph phase, only the low 16 bits are used
 * out: 0..65535 */
static int32_t wav16(int32_t form, int32_t ph)
{
    ph &= 0xFFFF;
    if (form == 1) {            /* sin(pi * phase)^2, with Bhaskara's approximation of the sine */
        int32_t p = ph >> 2;
        int32_t a = p * (16384 - p);
        int32_t s = (a * 16) / ((0x50000000 - 4 * a) >> 16);
        s = ((s >> 1) * (s >> 1)) >> 14;
        return s > 65535 ? 65535 : s;
    } else if (form == 2) {
        return ph < 32768 ? ph * 2 : (65535 - ph) * 2 + 1;
    } else if (form == 3) {
        return ph < 32768 ? 65535 : 0;
    } else if (form == 4) {     /* q*q*(3 - 2*q) with q on 15 bits */
        int32_t q = ph >> 1;
        return (((q * q) >> 15) * (49152 - q)) >> 13;
    }
    return ph;
}

/* hash of two integers: looks random, always the same for the same arguments
 * in:  a, b, only their low 16 bits are used
 * out: 0..65535 */
static int32_t hash16(int32_t a, int32_t b)
{
    int32_t x = ADDW(ADDW(MULW(a & 0xFFFF, 25173), MULW(b & 0xFFFF, 31153)), 12345) & 0x7FFFFFFF;
    x = x ^ (x >> 13);
    x = ADDW(ADDW(MULW(x & 0xFFFF, 25173), MULW(x >> 16, 13849)), 7) & 0x7FFFFFFF;
    x = x ^ (x >> 11);
    x = ADDW(MULW(x & 0xFFFF, 22699), x >> 16) & 0x7FFFFFFF;
    return (x ^ (x >> 15)) & 0xFFFF;
}

/* next value of the random generator (Park-Miller, Schrage's method)
 * in:  none; reads and updates the state a1d_rs
 * out: 0..65535 */
static int32_t rand16(void)
{
    int32_t x = a1d_rs;
    x = 16807 * (x % 127773) - 2836 * (x / 127773);
    if (x <= 0) { x += 0x7FFFFFFF; }
    a1d_rs = x;
    return (x >> 8) & 0xFFFF;
}

/* color of a palette, interpolated between the two entries around an index
 * in:  p palette of n bytes; ix 0..65535 (a palette position * 257)
 * out: 0xFFRRGGBB; the first or last color outside of the entries, black if fewer than 2 entries */
static int32_t pal16(const uint8_t *p, int32_t n, int32_t ix)
{
    int32_t j = 0, p0, d, f, r, g, b;
    if (n < 8) { return (int32_t) 0xFF000000; }
    while (j < n && p[j] * 257 <= ix) { j += 4; }
    if (j == 0) { j = 4; }
    if (j >= n) {
        j = n - 4;
        return (int32_t) (0xFF000000u | ((uint32_t) p[j + 1] << 16) | ((uint32_t) p[j + 2] << 8) | p[j + 3]);
    }
    p0 = p[j - 4] * 257;
    d = p[j] * 257 - p0;
    f = ix - p0;
    if (f < 0) { f = 0; }
    r = p[j - 3];
    g = p[j - 2];
    b = p[j - 1];
    r += (p[j + 1] - r) * f / d;
    g += (p[j + 2] - g) * f / d;
    b += (p[j + 3] - b) * f / d;
    return (int32_t) (0xFF000000u | ((uint32_t) r << 16) | ((uint32_t) g << 8) | (uint32_t) b);
}

/* phase of a ramp at one LED: off + cyc * 256 * i / n
 * in:  cyc (256 is one turn along the strip); off 16 bits phase; i LED index; n strip length > 0
 * out: phase, 65536 is one turn, not reduced to 16 bits */
static int32_t ramp(int32_t cyc, int32_t off, int32_t i, int32_t n)
{
    int32_t q = MULW(cyc, i);
    return ADDW(ADDW(off, MULW(q / n, 256)), MULW(q % n, 256) / n);
}

/* out: v limited to 0..255 */
static uint8_t clamp8(int32_t v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : (uint8_t) v);
}

/*******************************************************************
 * Arguments
 *******************************************************************/

/* in:  i argument index, the first is 1
 * out: true if it is present and not nil */
static int has(bvm *vm, int i)
{
    return be_top(vm) >= i && !be_isnil(vm, i);
}

/* out: argument `i` as an integer */
static int32_t geti(bvm *vm, int i)
{
    return (int32_t) be_toint(vm, i);
}

/* buffer of a bytes argument
 * in:  i argument index
 * out: pointer to the bytes, their number in *len; NULL and 0 if it is not a bytes object */
static uint8_t *getb(bvm *vm, int i, int32_t *len)
{
    size_t l = 0;
    uint8_t *p = be_top(vm) >= i ? (uint8_t *) be_tobytes(vm, i, &l) : NULL;
    *len = p ? (int32_t) l : 0;
    return p;
}

/* read the optional range arguments of a kernel
 * in:  i index of the first one
 * out: their number: 0, 1 (*a = hi) or 2 (*a = lo, *b = hi) */
static int range_args(bvm *vm, int i, int32_t *a, int32_t *b)
{
    if (!has(vm, i)) { return 0; }
    *a = geti(vm, i);
    if (!has(vm, i + 1)) { return 1; }
    *b = geti(vm, i + 1);
    return 2;
}

/* return `v` to the Berry caller, used as `return ret_int(vm, v);` */
static int ret_int(bvm *vm, int32_t v)
{
    be_pushint(vm, v);
    be_return(vm);
}

/*******************************************************************
 * State
 *******************************************************************/

/* rseed(rs, salt): start the random sequences from a known point
 * in:  rs state of the random generator (> 0); salt mixed in the seeds of drift() and noise()
 * out: nil */
static int a1d_rseed(bvm *vm)
{
    a1d_rs = geti(vm, 1);
    a1d_salt = geti(vm, 2);
    be_return_nil(vm);
}

/* set_ma(level): master opacity of the next calls of paint(), used to fade an animation
 * in:  level 0..255
 * out: nil */
static int a1d_set_ma(bvm *vm)
{
    a1d_ma = geti(vm, 1);
    be_return_nil(vm);
}

/*******************************************************************
 * Numbers and colors
 *******************************************************************/

/* saw(t, period [, [lo,] hi]): sawtooth, rises once every `period`
 * in:  t, period in ms; lo, hi output range
 * out: 0..65535, or 0..hi, or lo..hi; bottom of the range if period <= 0 */
static int a1d_saw(bvm *vm)
{
    int32_t t = geti(vm, 1), period = geti(vm, 2), a = 0, b = 0;
    int na = range_args(vm, 3, &a, &b);
    return ret_int(vm, rng(period > 0 ? frac16(t % period, period) : 0, na, a, b));
}

/* drift(t, seed, period [, [lo,] hi]): slow variation, eased from a random value to the next
 * in:  t ms; seed selects an independent sequence; period ms between two random values;
 *      lo, hi output range
 * out: 0..65535, or 0..hi, or lo..hi; bottom of the range if period <= 0 */
static int a1d_drift(bvm *vm)
{
    int32_t t = geti(vm, 1), seed = geti(vm, 2), period = geti(vm, 3), a = 0, b = 0, v = 0;
    int na = range_args(vm, 4, &a, &b);
    if (period > 0) {
        int32_t k = t / period, e = wav16(4, frac16(t % period, period));
        int32_t h0 = hash16(ADDW(seed, a1d_salt), k), h1 = hash16(ADDW(seed, a1d_salt), k + 1);
        v = h0 + (((h1 - h0) * (e >> 1)) >> 15);
    }
    return ret_int(vm, rng(v, na, a, b));
}

/* wav(form, phase [, [lo,] hi]): one value of a waveform
 * in:  form as in wav16(); phase, 65536 is one turn; lo, hi output range
 * out: 0..65535, or 0..hi, or lo..hi */
static int a1d_wav(bvm *vm)
{
    int32_t a = 0, b = 0;
    int na = range_args(vm, 3, &a, &b);
    return ret_int(vm, rng(wav16(geti(vm, 1), geti(vm, 2)), na, a, b));
}

/* rand([lo,] hi): random number
 * in:  range, lo is 0 when not given
 * out: from lo (included) to hi (excluded), for lo < hi */
static int a1d_rand(bvm *vm)
{
    int32_t a = geti(vm, 1);
    int32_t r = rand16();
    return ret_int(vm, has(vm, 2) ? lerp16(r, a, geti(vm, 2)) : lerp16(r, 0, a));
}

/* scale(v, a, b, lo, hi): map `v` from the range a..b to the range lo..hi
 * in:  v value; a, b input range; lo, hi output range; either range can be reversed
 * out: lo for v = a, hi for v = b, clamped outside; lo if a = b */
static int a1d_scale(bvm *vm)
{
    int32_t v = geti(vm, 1), a = geti(vm, 2), b = geti(vm, 3), lo = geti(vm, 4), hi = geti(vm, 5), f, x;
    if (b == a) { return ret_int(vm, lo); }
    if (b < a) {
        x = a; a = b; b = x;
        x = lo; lo = hi; hi = x;
    }
    if (v <= a) { return ret_int(vm, lo); }
    if (v >= b) { return ret_int(vm, hi); }
    f = frac16(v - a, b - a);
    return ret_int(vm, lerp16(f + (f >> 15), lo, hi));
}

/* min(a, b)
 * in:  two integers
 * out: the smaller one */
static int a1d_min(bvm *vm)
{
    int32_t a = geti(vm, 1), b = geti(vm, 2);
    return ret_int(vm, a < b ? a : b);
}

/* max(a, b)
 * in:  two integers
 * out: the larger one */
static int a1d_max(bvm *vm)
{
    int32_t a = geti(vm, 1), b = geti(vm, 2);
    return ret_int(vm, a > b ? a : b);
}

/* abs(a)
 * in:  integer
 * out: its absolute value */
static int a1d_abs(bvm *vm)
{
    int32_t a = geti(vm, 1);
    return ret_int(vm, a < 0 ? SUBW(0, a) : a);
}

/* pal(palette, level): color at a point of a palette, interpolated
 * in:  palette bytes; level 0..255 (wraps)
 * out: color 0xFFRRGGBB */
static int a1d_pal(bvm *vm)
{
    int32_t n;
    const uint8_t *p = getb(vm, 1, &n);
    return ret_int(vm, pal16(p, n, (geti(vm, 2) & 0xFF) * 257));
}

/* pick(palette, i): one color of a palette, not interpolated
 * in:  palette bytes; i number of the entry from 0, wraps (negative counts from the end)
 * out: color 0xFFRRGGBB, black for an empty palette */
static int a1d_pick(bvm *vm)
{
    int32_t n, i = geti(vm, 2);
    const uint8_t *p = getb(vm, 1, &n);
    n /= 4;
    if (n <= 0) { return ret_int(vm, (int32_t) 0xFF000000); }
    i = (i % n + n) % n * 4;
    return ret_int(vm, (int32_t) (0xFF000000u | ((uint32_t) p[i + 1] << 16) | ((uint32_t) p[i + 2] << 8) | p[i + 3]));
}

/* hsv(h, s, v): color from hue, saturation and value
 * in:  h 0..255 is one turn of hue (wraps); s, v 0..255
 * out: color 0xFFRRGGBB */
static int a1d_hsv(bvm *vm)
{
    int32_t h = (geti(vm, 1) & 0xFF) * 6, s = geti(vm, 2), v = geti(vm, 3);
    int32_t f = h & 0xFF, r = v, g = v, b = v;
    int32_t p = v * (255 - s) / 255, q = v * (255 - s * f / 255) / 255, u = v * (255 - s * (255 - f) / 255) / 255;
    switch (h >> 8) {
        case 0:  g = u; b = p; break;
        case 1:  r = q; b = p; break;
        case 2:  r = p; b = u; break;
        case 3:  r = p; g = q; break;
        case 4:  r = u; g = p; break;
        default: g = p; b = q; break;
    }
    return ret_int(vm, (int32_t) 0xFF000000 | SHLW(r, 16) | SHLW(g, 8) | b);
}

/* blend(c1, c2, level): mix two colors, the four channels including alpha
 * in:  c1, c2 colors 0xAARRGGBB; level 0..255
 * out: c1 for level <= 0, c2 for level >= 255, a mix in between */
static int a1d_blend(bvm *vm)
{
    int32_t c1 = geti(vm, 1), c2 = geti(vm, 2), level = geti(vm, 3), s, c = 0;
    if (level <= 0) { return ret_int(vm, c1); }
    if (level >= 255) { return ret_int(vm, c2); }
    for (s = 24; s >= 0; s -= 8) {
        int32_t x = (c1 >> s) & 0xFF;
        c |= SHLW(x + (((c2 >> s) & 0xFF) - x) * level / 255, s);
    }
    return ret_int(vm, c);
}

/* tile(n, size): cycles of a ramp that makes one turn every `size` on n LEDs
 * in:  n strip length in LEDs; size length of a turn in 1/256 of a LED
 * out: `cyc` of the ramp (256 is one turn along the strip), 0 if size <= 0
 * Rounded up: rounded down, a turn can end just after its first LED, which then belongs to the turn before */
static int a1d_tile(bvm *vm)
{
    int32_t n = geti(vm, 1), sz = geti(vm, 2);
    return ret_int(vm, sz > 0 ? (SHLW(n, 16) + sz - 1) / sz : 0);
}

/*******************************************************************
 * Fields
 *******************************************************************/

/* wave(dst, form, cyc, off [, [lo,] hi]): field from a ramp through a waveform
 * in:  form as in wav16(); cyc, off of the ramp; lo, hi levels 0..255
 * out: nil; dst[i] is the waveform at LED i, over 0..255 or the range */
static int a1d_wave(bvm *vm)
{
    int32_t n, i, v, form = geti(vm, 2), cyc = geti(vm, 3), off = geti(vm, 4), a = 0, b = 0;
    uint8_t *dst = getb(vm, 1, &n);
    int na = range_args(vm, 5, &a, &b);
    for (i = 0; i < n; i++) {
        v = wav16(form, ramp(cyc, off, i, n));
        dst[i] = (uint8_t) (na == 0 ? v >> 8 : rng(v, na, a, b));
    }
    be_return_nil(vm);
}

/* map(dst, src, form [, [lo,] hi]): field through a waveform, each level of `src` is a phase
 * in:  src field (255 is nearly one turn); form as in wav16(); lo, hi levels 0..255
 * out: nil; dst (can be src), over 0..255 or the range */
static int a1d_map(bvm *vm)
{
    int32_t n, ns, i, v, form = geti(vm, 3), a = 0, b = 0;
    uint8_t *dst = getb(vm, 1, &n);
    const uint8_t *src = getb(vm, 2, &ns);
    int na = range_args(vm, 4, &a, &b);
    if (ns < n) { n = ns; }
    for (i = 0; i < n; i++) {
        v = wav16(form, src[i] * 257);
        dst[i] = (uint8_t) (na == 0 ? v >> 8 : rng(v, na, a, b));
    }
    be_return_nil(vm);
}

/* noise(dst, t, seed, cyc, off, period [, scroll]): smooth random field that evolves
 * in:  t ms; seed selects an independent sequence;
 *      cyc, off of a ramp: one random value per turn, eased in between;
 *      period ms to change completely (<= 0: no change);
 *      scroll ms to move by one turn, > 0 toward the end, < 0 toward the start (0, nil: still)
 * out: nil; dst, levels 0..255 */
static int a1d_noise(bvm *vm)
{
    int32_t n, i, q, u, cx, lx = 0, e, a, b, cy = 0, fy = 0, h00 = 0, h10 = 0, h01 = 0, h11 = 0;
    int32_t t = geti(vm, 2), seed = ADDW(geti(vm, 3), a1d_salt), cyc = geti(vm, 4), off = geti(vm, 5);
    int32_t period = geti(vm, 6), scroll = has(vm, 7) ? geti(vm, 7) : 0;
    uint8_t *dst = getb(vm, 1, &n);
    int first = 1;
    if (period > 0) {
        cy = t / period;
        fy = wav16(4, frac16(t % period, period)) >> 1;
    }
    if (scroll != 0) {
        q = scroll < 0 ? -scroll : scroll;
        u = SHLW((t / q) & 0x3FFF, 16) + frac16(t % q, q);
        off = scroll > 0 ? SUBW(off, u) : ADDW(off, u);
    }
    for (i = 0; i < n; i++) {
        u = ramp(cyc, off, i, n);
        cx = u >> 16;
        if (first || cx != lx) {
            int32_t row = ADDW(seed, MULW(cy, 131));
            first = 0;
            lx = cx;
            h00 = hash16(row, cx);
            h10 = hash16(row, cx + 1);
            h01 = hash16(ADDW(row, 131), cx);
            h11 = hash16(ADDW(row, 131), cx + 1);
        }
        e = wav16(4, u) >> 1;
        a = h00 + (((h10 - h00) * e) >> 15);
        b = h01 + (((h11 - h01) * e) >> 15);
        dst[i] = (uint8_t) ((a + (((b - a) * fy) >> 15)) >> 8);
    }
    be_return_nil(vm);
}

/* 100% on `sz` centered on `pos`, fading to 0% over `soft` on each side
 * in:  n number of LEDs; pos, sz, soft in 1/256 of a LED.
 *      LED i covers i*256 to (i+1)*256; a hard edge is smoothed over one LED
 * out: dst, levels 0..255 */
static void blob(uint8_t *dst, int32_t n, int32_t pos, int32_t sz, int32_t soft)
{
    int32_t i, d;
    int32_t w = soft < 256 ? 256 : soft;        /* width of the fading zone */
    int32_t st = sz / 2 - (w - soft) / 2;       /* distance where fading starts */
    for (i = 0; i < n; i++) {
        d = i * 256 + 128 - pos;
        if (d < 0) { d = -d; }
        d -= st;
        dst[i] = d <= 0 ? 255 : (d >= w ? 0 : (uint8_t) (wav16(1, 32768 + frac16(d, w) / 2) >> 8));
    }
}

/* blob(dst, pos, size, soft): spot with soft edges, see blob() above
 * in:  center, width and width of each fading edge, in 1/256 of a LED
 * out: nil; dst, levels 0..255 */
static int a1d_blob(bvm *vm)
{
    int32_t n;
    uint8_t *dst = getb(vm, 1, &n);
    blob(dst, n, geti(vm, 2), geti(vm, 3), geti(vm, 4));
    be_return_nil(vm);
}

/* bar(dst, from, to [, soft]): lit segment between two positions
 * in:  from, to and fading width outside of them (default 0), in 1/256 of a LED
 * out: nil; dst, levels 0..255, all 0 if to <= from */
static int a1d_bar(bvm *vm)
{
    int32_t n, a = geti(vm, 2), b = geti(vm, 3);
    uint8_t *dst = getb(vm, 1, &n);
    if (b > a) {
        blob(dst, n, (a + b) / 2, b - a, has(vm, 4) ? geti(vm, 4) : 0);
    } else if (n > 0) {
        memset(dst, 0, n);
    }
    be_return_nil(vm);
}

/* randx(dst, [lo,] hi): a random level for each LED
 * in:  range as in rand(), levels 0..255
 * out: nil; dst */
static int a1d_randx(bvm *vm)
{
    int32_t n, i, a = geti(vm, 2), b = 0;
    uint8_t *dst = getb(vm, 1, &n);
    int two = has(vm, 3);
    if (two) { b = geti(vm, 3); }
    for (i = 0; i < n; i++) {
        int32_t r = rand16();
        dst[i] = (uint8_t) (two ? lerp16(r, a, b) : lerp16(r, 0, a));
    }
    be_return_nil(vm);
}

/* spark(dst, density): random sparks
 * in:  density: each LED is lit with probability density / 256
 * out: nil; dst, levels 0 or 255 */
static int a1d_spark(bvm *vm)
{
    int32_t n, i, density = geti(vm, 2);
    uint8_t *dst = getb(vm, 1, &n);
    for (i = 0; i < n; i++) {
        dst[i] = (rand16() >> 8) < density ? 255 : 0;
    }
    be_return_nil(vm);
}

/* blur(dst, src, amount): mix each LED with its two neighbors (0 outside the strip)
 * in:  src field; amount 0..255 (0: plain copy)
 * out: nil; dst (can be src) */
static int a1d_blur(bvm *vm)
{
    int32_t n, ns, i, prev = 0, cur, nxt, amount = geti(vm, 3);
    uint8_t *dst = getb(vm, 1, &n);
    const uint8_t *src = getb(vm, 2, &ns);
    int32_t keep = 255 - amount, seep = amount / 2;
    if (ns < n) { n = ns; }
    for (i = 0; i < n; i++) {
        cur = src[i];
        nxt = i + 1 < n ? src[i + 1] : 0;
        dst[i] = (uint8_t) ((cur * keep + (prev + nxt) * seep) / 255);
        prev = cur;
    }
    be_return_nil(vm);
}

/* shift(dst, src, count): move the content of a field
 * in:  src field; count in whole LEDs, > 0 toward the end, < 0 toward the start
 * out: nil; dst (can be src), the LEDs left empty are 0 */
static int a1d_shift(bvm *vm)
{
    int32_t n, ns, i, j, count = geti(vm, 3);
    uint8_t *dst = getb(vm, 1, &n);
    const uint8_t *src = getb(vm, 2, &ns);
    if (ns < n) { n = ns; }
    if (count >= 0) {
        for (i = n - 1; i >= 0; i--) {
            j = i - count;
            dst[i] = j >= 0 ? src[j] : 0;
        }
    } else {
        for (i = 0; i < n; i++) {
            j = i - count;
            dst[i] = j < n ? src[j] : 0;
        }
    }
    be_return_nil(vm);
}

/* Reverse the inclusive byte range lo..hi in place. */
static void reverse_field(uint8_t *field, int32_t lo, int32_t hi)
{
    while (lo < hi) {
        uint8_t v = field[lo];
        field[lo++] = field[hi];
        field[hi--] = v;
    }
}

/* rotate(dst, src, count): rotate a field as a closed one-dimensional ring
 * in:  src field; count in whole LEDs, > 0 toward the end, < 0 toward the start;
 *      counts outside the strip length wrap modulo that length
 * out: nil; dst (can be src), with content crossing either end re-entering at the other */
static int a1d_rotate(bvm *vm)
{
    int32_t n, ns, i, j, count = geti(vm, 3);
    uint8_t *dst = getb(vm, 1, &n);
    const uint8_t *src = getb(vm, 2, &ns);
    if (ns < n) { n = ns; }
    if (n <= 0) { be_return_nil(vm); }
    count %= n;
    if (count < 0) { count += n; }
    if (dst == src) {
        if (count > 0) {
            reverse_field(dst, 0, n - 1);
            reverse_field(dst, 0, count - 1);
            reverse_field(dst, count, n - 1);
        }
    } else {
        for (i = 0; i < n; i++) {
            j = i - count;
            if (j < 0) { j += n; }
            dst[i] = src[j];
        }
    }
    be_return_nil(vm);
}

/* copy(dst, src): copy a field, or fill with one level
 * in:  src field, or level (limited to 0..255)
 * out: nil; dst */
static int a1d_copy(bvm *vm)
{
    int32_t n, ns;
    uint8_t *dst = getb(vm, 1, &n);
    if (n > 0) {
        if (be_isint(vm, 2)) {
            memset(dst, clamp8(geti(vm, 2)), n);
        } else {
            const uint8_t *src = getb(vm, 2, &ns);
            if (ns > 0) { memmove(dst, src, ns < n ? ns : n); }
        }
    }
    be_return_nil(vm);
}

/* op(dst, a, b, op): operation between two operands, LED by LED
 * in:  a, b each a field or a level;
 *      op 0 add, 1 subtract, 2 scale (a * b / 255), 3 max, 4 min,
 *      5 a < b, 6 a > b, 7 a <= b, 8 a >= b (255 when true, else 0)
 * out: nil; dst (can be a or b), limited to 0..255 */
static int a1d_op(bvm *vm)
{
    int32_t n, na = 0, nb = 0, i, x = 0, y = 0, v, op = geti(vm, 4);
    uint8_t *dst = getb(vm, 1, &n);
    int ai = be_isint(vm, 2), bi = be_isint(vm, 3);
    const uint8_t *a = NULL, *b = NULL;
    if (ai) { x = geti(vm, 2); } else { a = getb(vm, 2, &na); if (na < n) { n = na; } }
    if (bi) { y = geti(vm, 3); } else { b = getb(vm, 3, &nb); if (nb < n) { n = nb; } }
    for (i = 0; i < n; i++) {
        if (!ai) { x = a[i]; }
        if (!bi) { y = b[i]; }
        switch (op) {
            case 0:  v = x + y; break;
            case 1:  v = x - y; break;
            case 2:  v = x * y / 255; break;
            case 3:  v = x > y ? x : y; break;
            case 4:  v = x < y ? x : y; break;
            case 5:  v = x < y ? 255 : 0; break;
            case 6:  v = x > y ? 255 : 0; break;
            case 7:  v = x <= y ? 255 : 0; break;
            default: v = x >= y ? 255 : 0; break;
        }
        dst[i] = clamp8(v);
    }
    be_return_nil(vm);
}

/* get(field, i): read one LED
 * in:  field; i LED index from 0
 * out: level 0..255, 0 outside the strip */
static int a1d_get(bvm *vm)
{
    int32_t n, i = geti(vm, 2);
    const uint8_t *f = getb(vm, 1, &n);
    return ret_int(vm, i >= 0 && i < n ? f[i] : 0);
}

/* put(field, i, v): write one LED
 * in:  i LED index (ignored outside the strip); v level, limited to 0..255
 * out: nil; field */
static int a1d_put(bvm *vm)
{
    int32_t n, i = geti(vm, 2);
    uint8_t *f = getb(vm, 1, &n);
    if (i >= 0 && i < n) { f[i] = clamp8(geti(vm, 3)); }
    be_return_nil(vm);
}

/* add(field, i, v): add to one LED
 * in:  i LED index (ignored outside the strip); v amount, can be negative
 * out: nil; field, limited to 0..255 */
static int a1d_add(bvm *vm)
{
    int32_t n, i = geti(vm, 2);
    uint8_t *f = getb(vm, 1, &n);
    if (i >= 0 && i < n) { f[i] = clamp8(ADDW(geti(vm, 3), f[i])); }
    be_return_nil(vm);
}

/* paint(f, src [, k [, alpha [, mode [, i0 [, i1]]]]]): paint `src` on the frame
 * in:  f frame;
 *      src color 0xAARRGGBB (its alpha is an opacity), or palette;
 *      k opacity 0..255 (nil: 255), multiplied by the master opacity of set_ma();
 *      alpha field, opacity of each LED (nil: none);
 *      mode nil or 0 blends over the frame, else adds to it;
 *      i0, i1 for a palette only: its index is a field (i0), or a ramp (i0 = cyc, i1 = off)
 * out: nil; f */
static int a1d_paint(bvm *vm)
{
    int32_t n, np = 0, nal = 0, nix = 0, i, a, c = 0, r, g, b, k, cyc = 0, off = 0;
    uint8_t *f = getb(vm, 1, &n);
    int col = be_isint(vm, 2), mode = has(vm, 5) && geti(vm, 5) != 0;
    int byf = !(has(vm, 6) && be_isint(vm, 6));
    const uint8_t *pal = NULL, *alpha = NULL, *ix = NULL;
    n /= 4;
    k = has(vm, 3) ? geti(vm, 3) : 255;
    k = k < 0 ? 0 : (k > 255 ? 255 : k);
    k = k * a1d_ma / 255;
    if (col) {
        c = geti(vm, 2);
        k = k * ((c >> 24) & 0xFF) / 255;
    } else {
        pal = getb(vm, 2, &np);
        if (byf) {
            ix = getb(vm, 6, &nix);
            if (nix < n) { n = nix; }
        } else {
            cyc = geti(vm, 6);
            off = has(vm, 7) ? geti(vm, 7) : 0;
        }
    }
    if (has(vm, 4)) {
        alpha = getb(vm, 4, &nal);
        if (nal < n) { n = nal; }
    }
    if (k <= 0) { be_return_nil(vm); }
    for (i = 0; i < n; i++, f += 4) {
        a = alpha ? k * alpha[i] / 255 : k;
        if (a <= 0) { continue; }
        if (!col) {
            c = pal16(pal, np, byf ? ix[i] * 257 : ramp(cyc, off, i, n) & 0xFFFF);
        }
        r = (c >> 16) & 0xFF;
        g = (c >> 8) & 0xFF;
        b = c & 0xFF;
        if (a < 255 || mode) {
            int32_t dr = f[2], dg = f[1], db = f[0];
            if (mode) {
                r = dr + r * a / 255;
                g = dg + g * a / 255;
                b = db + b * a / 255;
                if (r > 255) { r = 255; }
                if (g > 255) { g = 255; }
                if (b > 255) { b = 255; }
            } else {
                r = dr + (r - dr) * a / 255;
                g = dg + (g - dg) * a / 255;
                b = db + (b - db) * a / 255;
            }
        }
        f[0] = (uint8_t) b;
        f[1] = (uint8_t) g;
        f[2] = (uint8_t) r;
        f[3] = 0xFF;
    }
    be_return_nil(vm);
}

/* perf_str(frames, then sum, min and max of 4 times): the log line of the performance counters
 * of the engine: for each time the mean, then the minimum and the maximum.
 * in:  13 integers, the list `pf` of the engine: number of frames, then sum, min and max in us
 *      of the whole frame, the sequences, the animations and the sending to the strip
 * out: string "A1D: frames=..."
 * It is built here because format() in Berry allocates dozens of temporary strings. */
static int a1d_perf_str(bvm *vm)
{
    char s[160];
    int v[13], i, c;
    for (i = 0; i < 13; i++) { v[i] = has(vm, i + 1) ? (int) geti(vm, i + 1) : 0; }
    c = v[0] > 0 ? v[0] : 1;
    snprintf(s, sizeof(s), "A1D: frames=%i total=%ius(%i-%i) seq=%ius(%i-%i) anim=%ius(%i-%i) hw=%ius(%i-%i)",
        v[0], v[1] / c, v[2], v[3], v[4] / c, v[5], v[6], v[7] / c, v[8], v[9], v[10] / c, v[11], v[12]);
    be_pushstring(vm, s);
    be_return(vm);
}

/* Address of the LED Anim-1D Studio, the page that the web page of the device opens
** ("Open LED Anim-1D Studio") and from which it accepts a program to run.
** It can be defined in user_config_override.h. */
#ifndef BERRY_ANIM_1D_STUDIO_URL
#define BERRY_ANIM_1D_STUDIO_URL "https://ota.tasmota.com/led/ledstudio.html"
#endif

/* studio(): address of the studio
 * in:  none
 * out: BERRY_ANIM_1D_STUDIO_URL, or nil in a firmware without the web page */
static int a1d_studio(bvm *vm)
{
#ifdef USE_BERRY_ANIM_1D_DSL
    be_pushstring(vm, BERRY_ANIM_1D_STUDIO_URL);
    be_return(vm);
#else
    be_return_nil(vm);
#endif
}

/* @const_object_info_begin
class be_class_anim_1d_ntv (scope: global, name: anim_1d_ntv, strings: weak) {
    rseed, static_func(a1d_rseed)
    set_ma, static_func(a1d_set_ma)
    saw, static_func(a1d_saw)
    drift, static_func(a1d_drift)
    wav, static_func(a1d_wav)
    rand, static_func(a1d_rand)
    scale, static_func(a1d_scale)
    min, static_func(a1d_min)
    max, static_func(a1d_max)
    abs, static_func(a1d_abs)
    pal, static_func(a1d_pal)
    pick, static_func(a1d_pick)
    hsv, static_func(a1d_hsv)
    blend, static_func(a1d_blend)
    tile, static_func(a1d_tile)
    wave, static_func(a1d_wave)
    map, static_func(a1d_map)
    noise, static_func(a1d_noise)
    blob, static_func(a1d_blob)
    bar, static_func(a1d_bar)
    randx, static_func(a1d_randx)
    spark, static_func(a1d_spark)
    blur, static_func(a1d_blur)
    shift, static_func(a1d_shift)
    rotate, static_func(a1d_rotate)
    copy, static_func(a1d_copy)
    op, static_func(a1d_op)
    get, static_func(a1d_get)
    put, static_func(a1d_put)
    add, static_func(a1d_add)
    paint, static_func(a1d_paint)
    perf_str, static_func(a1d_perf_str)
    studio, static_func(a1d_studio)
}
@const_object_info_end */

#include "be_fixed_be_class_anim_1d_ntv.h"

#endif // USE_BERRY_ANIM_1D
