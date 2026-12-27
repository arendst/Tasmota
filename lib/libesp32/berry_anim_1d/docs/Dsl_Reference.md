# Animation DSL v2 - Language Reference

A small language for animations on 1-D LED strips. A program is transpiled in a single pass to Berry source code. It is written first for AI agents: few rules, one way to do each thing, and strict checks at transpile time.

This document is the specification. To learn the language step by step, read the [Quick Start](Quick_Start.md). To design an effect (method, idioms, usual mistakes and their fixes), read [Writing Effects](Writing_Effects.md).

**Status.** The transpiler (module `anim_1d_dsl`) and the runtime (module `anim_1d`: engine in Berry, kernels in C) work in the emulator, natively and in the browser. They are packaged for the Tasmota firmware (`USE_BERRY_ANIM_1D`, `USE_BERRY_ANIM_1D_DSL`), which was built and runs on an ESP32. [Appendix A](#appendix-a-generated-code-and-runtime-contract) describes the generated code and the runtime. Every block marked `anim` in this document is a complete program that the test suite transpiles and runs.

## 1. Model

- An **animation** (`anim`) describes one frame as a list of `draw` statements. They are painted in source order, later ones on top.
- What is drawn is an expression of the position `x` along the strip and of time. The transpiler turns per-LED math into calls to native kernels that process the whole strip, so no Berry code runs per LED.
- An animation can keep **state** between frames: fields (one byte per LED), numbers and arrays.
- A **sequence** (`seq`) plays animations over time. A **trigger** (`on`) reacts to Tasmota rules, cron times and named events.
- Runtime math uses integers only.

```anim
palette lava = [0xD03C1A, 0xF57A2C, 0xFF9030, 0xEC6432, 0xB02E14, 0xD03C1A]

anim glow(period = 20s) {
  draw lava[x + drift(period)]
  draw 0xFFE4BC * blob(drift(11s, 5px, len - 3px), 1px, 8px) * 60%
}

run glow
```

## 2. Lexical rules

- `#` starts a comment that ends with the line.
- Spaces and line breaks only separate tokens. Statements need no terminator.
- Names start with a letter or `_`, followed by letters, digits or `_`. A name cannot be declared twice in the same animation, and cannot reuse a top-level name, a keyword or a built-in function. A name declared in a block (`let`, `for`) ends with the block.
- A name must be declared before it is used.
- Keywords: `palette anim seq on run berry extern let field var every if else for in draw add play stop wait repeat set fade loop`. Built-in names: `x t len value rainbow`.
- Strings are written `"..."`. A Berry block is written `"""..."""`.

## 3. Values and units

Every quantity is written with a unit. Units are checked at transpile time.

| Unit | Written | Meaning | Value at runtime |
|---|---|---|---|
| time | `500ms` `2s` `1.5s` `10m` `1h` | duration or period | milliseconds |
| position | `3px` `0.5px` | position or length along the strip | 1/256 of a LED |
| level | `0%` .. `100%` | brightness, opacity, phase, palette index, probability | 0 .. 255 |
| plain number | `3` | count, LED index, multiplier | integer |
| color | `0xRRGGBB` or `0xAARRGGBB` | color, opaque when alpha is omitted | 32 bits ARGB |

Rules:

- A decimal point is only allowed with a unit (`1.5s`, `0.5px`, `12.5%`). The conversion happens at transpile time.
- `0` fits any unit.
- A plain number is accepted where a level is expected (`128` is the same as `50%`). It is rejected where a time or a position is expected: `wait 5` is an error, `wait 5s` is correct.
- Positions have sub-LED precision: LED number `n` covers the positions from `n` to `n + 1` in `px`, and its middle is at `n + 0.5px`. A LED index is a plain number: convert with `pos / 1px`.
- A decimal literal is rounded to the nearest value at runtime: `0.1px` is 26/256 of a LED, `33.5%` is 85.
- A color literal with up to 6 digits is opaque. With more digits, the first two are the opacity (alpha): `0x80FF0000` is red at 50%, `0x00000000` paints nothing, and `0x00FF0000` is a transparent red.

## 4. Types

| Type | What it is | How to get one |
|---|---|---|
| number | one integer per frame, with a unit | literals, parameters, `var`, `let`, functions |
| color | one color per frame | `0xRRGGBB`, `palette[level]`, `hsv()`, `blend()` |
| palette | gradient of colors | `palette` statement, built-in `rainbow` |
| field | one level (0..255) per LED | `field` statement, `blob()`, `noise()`, `sin(x)`, field math |
| ramp | phase that grows along the strip | `x`, and `x` shifted or multiplied |
| image | one color and one opacity per LED | `palette[field]`, `palette[ramp]`, `color * field`, `color * level` |

Only `draw` accepts an image.

## 5. Program structure

Top-level statements, in any order as long as names are declared before use:

| Statement | Purpose |
|---|---|
| `palette NAME = [ ... ]` | define a palette |
| `let NAME = value` | name a constant number or color |
| `anim NAME(params) { ... }` | define an animation and create its instance `NAME` |
| `anim NAME = OTHER(param = value, ...)` | create another instance of animation `OTHER` with different parameters |
| `seq NAME [loop] { ... }` | define a sequence |
| `on SOURCE "argument" { ... }` | run sequence statements when a trigger fires |
| `run NAME, NAME ...` | start animations (layered in this order) or sequences |
| `berry """ ... """` | copy Berry code to the output |
| `extern NAME` | declare a Berry function usable in expressions |

## 6. Palettes

```text
palette NAME = [ color, color, ... ]                 # colors evenly spaced
palette NAME = [ color @ level, color @ level, ... ] # explicit positions, increasing from 0% to 100%
```

- Colors are literals. Give a position to every color or to none. Explicit positions must be strictly increasing; the first and last positions need not be 0% and 100%. Commas between colors are optional.
- `NAME[level]` is the interpolated color at that position. The index wraps: 100% + 1 is 0%.
- `pick(NAME, i)` is color number `i`, without interpolation; `i` wraps after the last color. `NAME.count` is the number of colors.
- A palette indexed by a moving ramp (`NAME[x + saw(10s)]`) shows a seam unless its first and last colors are equal.
- `rainbow` is a built-in palette that loops: red, orange, yellow, green, cyan, blue, violet, red.

## 7. Animations

```text
anim NAME ( param = default, ... ) {
  statements
}
```

The body runs once per frame. The frame starts black. `t` is the time since the animation started, `len` is the strip length (a position), `x` is the position ramp (section 8).

### Parameters

Parameters are the values that can be changed while the animation runs: by `set` in a sequence or a trigger, or from Berry. The default gives the type and unit: `2s` is a time, `0xFF0000` a color, `80%` a level, `3` a plain number, a palette name a palette. Inside the body a parameter is used and assigned like a `var`.

### State

| Statement | Meaning |
|---|---|
| `field NAME, NAME` | field kept between frames, 1 byte per LED, all 0 when the animation starts |
| `var NAME = value` | number or color kept between frames, set when the animation starts (0 when omitted) |
| `var NAME[count] = value` | array of `count` numbers, all set to `value` when the animation starts |

Array counts can depend on parameters and `len`. They must be non-negative when the animation starts. All arrays of one animation share a budget of 256 elements; an animation that exceeds it is stopped before it runs, with an error in the log. Arrays are intended for a bounded number of particles, not for one value per LED; use a `field` for that.

`field` and `var` are only allowed at the top of the body, not inside a block. The initial value of a `var` can use parameters, `len` and `rand()`.

### Statements

| Statement | Meaning |
|---|---|
| `draw image [add]` | paint on the strip, blended by opacity. With `add`, colors are added instead |
| `let NAME = value` | name a value for the rest of the block. It cannot be assigned again |
| `NAME = value`, `NAME += value`, `NAME -= value` | assign a parameter, a `var` or a field |
| `NAME[index] = value` (also `+=`, `-=`) | assign one LED of a field (saturates at 0% and 100%, an index outside the strip is ignored) or one element of an array |
| `every TIME { ... }` | run the block at fixed `TIME` steps. It runs on the first frame |
| `if cond { ... } else { ... }` | `else if` is allowed |
| `for NAME in count { ... }` | `NAME` goes from 0 to `count - 1`; loop iterations are bounded |

The frame rate is not fixed. Put state changes that must happen at a steady pace (fading, physics) in an `every` block. `draw` belongs outside `every`, otherwise the strip is black on the other frames.

The engine draws at most one frame every 20 ms (`anim_1d.tick_ms`, which Berry code can change; the language has no statement for it). On a device the interval is 20 to 25 ms, and longer when the strip is still sending the previous frame. `t` and the time functions follow real time. `every` keeps a fixed-step deadline: if a frame is late, it runs the missing state updates, up to five in one frame. A longer backlog is discarded and the deadline resynchronizes, which keeps the device responsive. The updates are delivered on frame boundaries, but they do not lose their average rate: with 20 ms frames, `every 30ms` alternates between one 20 ms and one 40 ms gap. `every 0ms` runs once per delivered frame.

All DSL `for` loops of one animation share a budget of 256 iterations per frame. Consecutive loops consume the same budget, and a nested loop consumes its count each time its parent enters it. A negative count or a total above 256 stops that animation with an error; zero runs no iterations. This is a CPU bound, not a substitute for a native field kernel: never loop over the LEDs in Berry.

```anim
anim comet(color = 0xFFFFFF, period = 3s) {
  field trail
  every 20ms { trail = trail * 85% }                    # fade the trail
  trail = max(trail, blob(saw(period, len), 1px, 1px))  # add the head
  draw color * trail
}

run comet
```

## 8. Expressions

### Numbers

Operators, from lowest to highest precedence: `||`, `&&`, comparisons (`== != < <= > >=`), `+ -`, `* / %`, then unary `-` and `!`. A percent literal has no space before `%`; the modulo operator needs one (`a % 2`).

Unit rules:

| Expression | Rule |
|---|---|
| `a + b`, `a - b`, comparisons | same unit on both sides; a plain number mixes with a level |
| `a * level` | scales `a`: `len * 50%` is half the strip, `period * 50%` half the period |
| `plain * a`, `a * plain` | plain multiplication, keeps the unit of `a` |
| `a / plain` | keeps the unit of `a` |
| `time / time`, `position / position`, `level / level` | plain number: `t / 5s` counts periods, `len / 10px` counts 10-LED chunks |
| `time / level`, `position / level` | scales up: `period / 50%` doubles the period |

### The position ramp `x`

`x` is the position along the strip as a phase: 0% at the first LED, one full turn at the end.

| Expression | Effect |
|---|---|
| `x * 3` | 3 turns along the strip |
| `x / 2` | half a turn |
| `tile(10px)` | another ramp: one turn every 10 LEDs, whatever the strip length |
| `x + phase` | pattern moves toward the first LED as `phase` grows |
| `x - phase` | pattern moves toward the last LED |

A ramp is turned into levels by a shape function (`sin(x * 3)`), by `noise()`, or by indexing a palette (`rainbow[x]`). Phases keep 16 bits of precision when they are added to `x`, so patterns move smoothly on long strips.

### Fields

| Expression | Result |
|---|---|
| `field + field`, `field + level` | sum, saturates at 100% |
| `field - field`, `field - level` | difference, saturates at 0% |
| `field * field`, `field * level` | scaled: 100% leaves the other side unchanged |
| `max(a, b)`, `min(a, b)` | per-LED maximum or minimum |
| `field < level`, `>`, `<=`, `>=` (also between two fields) | mask: 100% where the comparison is true, 0% elsewhere |
| `field[index]` | level of one LED (0 outside the strip) |

A ramp can be used wherever a field is expected: `x < saw(2s)` is a mask that grows from the start of the strip, `tile(4px) < 50%` is 2 LEDs on, 2 LEDs off. Fields cannot be divided.

### Colors and images

| Expression | Result |
|---|---|
| `palette[level]` | color |
| `palette[field]`, `palette[ramp]` | image: one color per LED |
| `color * field`, `image * field` | image with a per-LED opacity |
| `color * level`, `image * level` | image with a global opacity |

The opacity of what `draw` paints on a LED is the product of the opacity of the color, of the fields and of the levels it is multiplied by. `draw` mixes the color with what is already in the frame in that proportion; `draw ... add` adds that proportion of the color, and each of red, green and blue saturates. The colors of a palette are opaque: an opacity written in a `palette` statement is ignored. `hsv()`, `pick()` and `palette[level]` give opaque colors; `blend()` also mixes the opacities of its two colors.

## 9. Built-in functions

Range arguments are always `(hi)` for 0..hi or `(lo, hi)`. The result has the unit of `hi`.

| Function | Result | Meaning |
|---|---|---|
| `saw(period)` | level | rises from 0% to 100% every `period`, then restarts |
| `saw(period, [lo,] hi)` | number | same, between `lo` and `hi` |
| `drift(period)` | level | smooth random value: eases to a new random target every `period` |
| `drift(period, [lo,] hi)` | number | same, between `lo` and `hi`. Each call in the source has its own random sequence |
| `sin(v)` `tri(v)` `sq(v)` `ease(v)` | level or field | shape of a phase: sine, triangle, square, ease-in-out (see below). A level gives a level; a ramp or a field gives a field |
| `sin(v, [lo,] hi)` ... | number or field | same, between `lo` and `hi` |
| `rand(hi)`, `rand(lo, hi)` | number | random number, `lo` included, `hi` excluded, new at each evaluation |
| `scale(v, a, b, lo, hi)` | number | maps `v` from `a..b` to `lo..hi`, clamped |
| `min(a, b)` `max(a, b)` `abs(a)` | number | (also fields for `min` and `max`) |
| `input("name")` | number | current value of a named input (section 11), 0 when unknown |
| `pick(palette, i)` | color | color number `i` of the palette, from 0, wrapping after the last |
| `hsv(hue, sat, val)` | color | from three levels |
| `blend(c1, c2, level)` | color | 0% gives `c1`, 100% gives `c2` |
| `blob(pos, size, soft)` | field | 100% on `size` centered on `pos`, fading to 0% over `soft` on each side |
| `bar(from, to [, soft])` | field | 100% between two positions, fading to 0% over `soft` outside |
| `tile(size)` | ramp | one turn every `size`, starting at the first LED |
| `noise(ramp, period [, scroll])` | field | smooth random landscape: one random level per turn of the ramp, so `x * 4` gives 4 bumps along the strip. It changes completely every `period`. With `scroll`, it also slides by one turn every `scroll`, toward the end (negative time: toward the start) |
| `randx(hi)`, `randx(lo, hi)` | field | a different random level for each LED |
| `spark(density)` | field | each LED is at 100% with probability `density`, else 0% |
| `blur(field, amount)` | field | mixes each LED with its neighbors, `amount` is a level |
| `shift(field, count)` | field | moves the content by `count` LEDs toward the end (negative: toward the start), fills with 0% |
| `rotate(field, count)` | field | rotates a closed 1-D ring by `count` LEDs toward the end (negative: toward the start); content crossing an end re-enters at the other |

Shapes of a phase that goes from 0% to 100% (one turn):

| Shape | Result |
|---|---|
| `sin` | 0% at the start, smooth rise to 100% at half a turn, smooth fall back to 0% |
| `tri` | same with straight lines |
| `sq` | 100% during the first half of the turn, 0% during the second half |
| `ease` | rises from 0% to 100% over the turn, slowly at both ends |

There is no `cos`: add a level to the phase. A phase wraps around after 100%, so `sin(v + 50%)` starts at 100% and falls (a cosine), and `sin(v + 25%)` starts at 50% and rises (a sine that starts at its middle). This holds for every shape, and for ramps: `sin(x + 50%)`.

`rotate` is the ring counterpart of `shift`: use `shift` for an open strip whose state enters or leaves at an edge, and `rotate` only when the physical first and last LEDs are neighbors. Counts wrap modulo the strip length, so rotating by the full length changes nothing. `blur` keeps open-strip edges; there is no wrapped blur.

`blob` and `bar` light a LED partly when an edge falls inside it: `bar(0, 2.5px)` is 100% on LEDs 0 and 1 and 50% on LED 2. A hard edge is spread over one LED along a smooth curve, so a shape that moves by less than one LED per frame glides instead of jumping.

`saw`, `drift`, `noise` and `tile` are only allowed in an animation body. An oscillator is a shape applied to `saw`: `sin(saw(4s), 20%, 100%)` breathes between 20% and 100% every 4 s; `tri(saw(3s), len)` sweeps the strip back and forth.

## 10. Sequences

```text
seq NAME [loop] {
  statements
}
```

| Statement | Meaning |
|---|---|
| `play A, B` | start animations or sequences and continue |
| `play A, B TIME` | start, wait `TIME`, then stop them |
| `play ... fade TIME` | fade in when starting and fade out when stopping |
| `stop A, B [fade TIME]` | stop; without a name, stop everything |
| `wait TIME` | wait |
| `wait SOURCE "argument"` | wait until this trigger fires (section 11) |
| `repeat COUNT { ... }` | run the block `COUNT` times (at least once). Without a count, forever. At most 4 levels deep |
| `if cond { ... }` | run the block when `cond` is true (no `else`) |
| `set A.param = value` (also `+=`, `-=`) | change a parameter of an animation instance |

- With `loop`, the sequence restarts when it reaches the end.
- Starting an animation that is already running leaves it running.
- For a cross-fade, give the same `fade` to two consecutive `play` statements.
- Expressions in a sequence can use parameters (`A.param`), `rand()`, `input()` and `scale()`, not `t`, `x` or the time functions.

```anim
anim solid(color = 0x0000FF) { draw color }
anim red = solid(color = 0xFF0000)
anim pulse(period = 2s) { draw 0xFFFFFF * sin(saw(period), 10%, 60%) }

seq show loop {
  play solid 5s fade 1s
  play red 5s fade 1s
  repeat 3 {
    play pulse 2s
    wait 500ms
  }
  set pulse.period -= 200ms
  if pulse.period < 600ms { set pulse.period = 2s }
}

run show
```

## 11. Triggers and inputs

```text
on SOURCE "argument" { sequence statements }
```

The block is a sequence that starts each time the trigger fires. Inside it, `value` is the value that came with the trigger. If the same handler is triggered again while it is waiting, the previous wait is cancelled and the handler restarts from its first statement with the newest `value`; one later event can therefore resume it only once.

| Source | Argument | Fires when |
|---|---|---|
| `rule` | a Tasmota rule trigger, e.g. `"Button1#State=10"`, `"ANALOG#Temperature>30"` | the rule matches; `value` is the matched value |
| `cron` | a Tasmota cron expression, e.g. `"0 0 23 * * *"` | the time is reached |
| `event` | a name | Berry code calls `anim_1d.event(name, value)` |

Other sources can be registered from Berry (`anim_1d.source()`), for example an audio beat detector; the language needs no change to use them: `on audio "beat" { ... }`. A source that is not registered is an error when the program is loaded.

An **input** is a named number that Berry code updates (`anim_1d.set_input(name, value)`) and that any expression reads with `input("name")`. Use it for continuous values such as a sound level or a sensor reading.

```anim
palette meter = [0x00FF00, 0xFFFF00, 0xFF0000]

anim vu {
  draw meter[x] * bar(0, scale(input("volume"), 0, 255, 0, len))
}

anim flash(level = 0%) {
  every 20ms { level = level * 85% }
  draw 0xFFFFFF * level add
}

on event "beat" { set flash.level = 100% }
on rule "Button1#State=10" { stop fade 2s }
on cron "0 0 18 * * *" { play vu, flash fade 5s }

run vu, flash
```

## 12. Berry escape hatch and Berry API

```anim
berry """
def wifi_level()
  return 128
end
"""
extern wifi_level

anim signal { draw 0x00FF00 * wifi_level() }

run signal
```

- `berry """ ... """` is copied unchanged to the generated code, at that place.
- `extern NAME` declares a global Berry function. It can be called in expressions with numbers as arguments and returns a number without unit.
- Berry code gets no checks and sees runtime values: milliseconds, 1/256 LED, 0..255, 0xAARRGGBB.
- A DSL name `foo` is the Berry global `foo_`. A parameter `fire.cooling` is `fire_.cooling_`. This is the API to change parameters at runtime from Berry. The class of an animation has a static string `P` that lists its parameters and their types, for example `"cooling:l,sparking:l"` (`t` time, `p` position, `l` level, `n` plain, `C` color, `P` palette).

## 13. Errors

The transpiler stops at the first error and raises `dsl_error` with the message `line N: ...`.

| Message | Cause |
|---|---|
| `expected a time (s, ms)` / `position (px)` / `level (%)` / `plain number` | wrong or missing unit |
| `unit mismatch` | `+`, `-`, comparison or assignment between different units |
| `a decimal number needs a unit` | `2.5` instead of `2.5s`, `2.5px` or `2.5%` |
| `unknown name N`, `unknown function N`, `unknown parameter N`, `unknown statement N` | not declared before use, or misspelled |
| `name already used: N` | declared twice |
| `reserved name: N` | a keyword or a built-in name cannot be declared |
| `number expected`, `field expected`, `animation expected`, `color expected (0xRRGGBB)` | wrong type |
| `bad operands for OP` | operator not defined for these types (e.g. dividing a field) |
| `draw needs a color or an indexed palette` | `draw` of a number, a field or a bare palette |
| `cannot assign`, `cannot index`, `type mismatch` | assignment to a `let` name, index on a number, color given for a number |
| `N not allowed here` | `saw`, `drift`, `noise` or a field expression outside an animation body |
| `N not allowed in a block` | `field` or `var` inside `every`, `if` or `for` |
| `palette needs 2 colors or more, all or none with a position` | wrong palette |
| `palette positions must increase` | two explicit palette positions are equal or decrease |
| `cannot divide by a level`, `cannot name this value`, `too many nested repeat` | unsupported use |
| `missing argument for N`, `too many arguments for N`, `bad argument for N` | wrong call |
| `expected X`, `name expected`, `string expected`, `unterminated string`, `unknown unit U`, `unexpected end of program` | syntax error |

## 14. Grammar

```text
program   = { top } ;
top       = "palette" NAME "=" "[" COLOR [ "@" LEVEL ] { [ "," ] COLOR [ "@" LEVEL ] } "]"
          | "let" NAME "=" expr
          | "anim" NAME [ "(" [ NAME "=" expr { "," NAME "=" expr } ] ")" ] "{" { stmt } "}"
          | "anim" NAME "=" NAME "(" [ NAME "=" expr { "," NAME "=" expr } ] ")"
          | "seq" NAME [ "loop" ] "{" { step } "}"
          | "on" NAME STRING "{" { step } "}"
          | "run" NAME { "," NAME }
          | "berry" BLOCK
          | "extern" NAME ;

stmt      = "field" NAME { "," NAME }
          | "var" var { "," var }
          | "let" NAME "=" expr
          | "draw" expr [ "add" ]
          | "every" expr "{" { stmt } "}"
          | "if" expr "{" { stmt } "}" [ "else" ( "if" ... | "{" { stmt } "}" ) ]
          | "for" NAME "in" expr "{" { stmt } "}"
          | target assign expr ;
var       = NAME [ "[" expr "]" ] [ "=" expr ] ;
target    = NAME [ "[" expr "]" ] ;
assign    = "=" | "+=" | "-=" ;

step      = "play" NAME { "," NAME } [ expr ] [ "fade" expr ]
          | "stop" [ NAME { "," NAME } ] [ "fade" expr ]
          | "wait" ( expr | NAME STRING )
          | "repeat" [ expr ] "{" { step } "}"
          | "if" expr "{" { step } "}"
          | "set" NAME "." NAME assign expr ;

expr      = unary { binop unary } ;
binop     = "||" | "&&" | "==" | "!=" | "<" | "<=" | ">" | ">=" | "+" | "-" | "*" | "/" | "%" ;
unary     = ( "-" | "!" ) unary | primary ;
primary   = NUMBER | COLOR | STRING | "(" expr ")"
          | NAME "(" [ expr { "," expr } ] ")"
          | NAME [ "[" expr "]" | "." NAME ] ;
```

## 15. Cookbook

Each program is complete. They show the idioms behind the usual strip effects. The same effects are in `anim_examples/`, one per file. `anim_tutorials/` holds a tutorial in 8 chapters, and `anim_tutorials/compiled/` the Berry code generated for each of its programs. Tutorials and effects are the examples of the browser simulator.

**Rainbow, breathing, candle**

```anim
anim rainbow_scroll(period = 10s) { draw rainbow[x - saw(period)] }
anim breathe(color = 0xFF2000, period = 4s) { draw color * sin(saw(period), 15%, 100%) }
anim candle(color = 0xFF9329) { draw color * drift(150ms, 55%, 100%) }

run rainbow_scroll
```

**Scanner (Larson), theater chase, color wipe**

```anim
anim scanner(color = 0xFF0000, period = 3s) {
  draw color * blob(tri(saw(period), len), 2px, 3px)
}

anim chase(color = 0xFFAA00, period = 600ms) {
  draw color * sq(tile(6px) - saw(period))               # 3 LEDs on, 3 off, moving to the end
}

anim wipe(color = 0x00FF00, period = 2s) {
  draw color * bar(0, saw(period, len))                  # lit from the start up to a moving edge
}

run scanner
```

**Plasma and ocean: sums of waves and noise**

```anim
palette ocean = [0x000820, 0x003060, 0x0080A0, 0x40C0C0, 0x003060, 0x000820]

anim plasma {
  draw rainbow[sin(x * 3 + saw(4s)) * 50% + sin(x * 5 - saw(7s)) * 50%]
}

anim waves {
  draw ocean[noise(x * 3, 9s, 40s)]                        # 3 bumps, sliding slowly to the end
  draw 0xFFFFFF * noise(x * 6, 4s, -25s) * 20% add         # foam, sliding the other way
}

run waves
```

**Lava lamp: slow random blobs with soft edges**

```anim
palette lava = [0xD03C1A, 0xF57A2C, 0xFF9030, 0xEC6432, 0xB02E14, 0xD03C1A]

anim lava_lamp(period = 20s) {
  draw lava[x + drift(period)] * drift(period / 2, 80%, 100%)
  draw 0xD84422 * blob(drift(18s, 3px, len - 3px), 6px, 12px) * drift(14s, 25%, 60%)
  draw 0xA82A12 * blob(drift(12s, 6px, len - 6px), 5px, 9px) * drift(11s, 30%, 70%)
  draw 0xFFE4BC * blob(drift(11s, 5px, len - 3px), 2px, 8px) * drift(12s, 45%, 90%)
  draw 0xFFDA9C * blob(drift(14s, 2px, len - 6px), 4px, 10px) * drift(10s, 55%, 95%)
}

run lava_lamp
```

**Fire, twinkle, meteor: a field with feedback**

```anim
palette heat_pal = [0x000000, 0x800000, 0xFF4500, 0xFFFF00]

anim fire(cooling = 6%, sparking = 50%) {                               # less cooling: taller flames
  field heat
  every 40ms {
    heat = max(blur(shift(heat, 1), 15%), heat * 92%) - randx(cooling)  # rise and spread, keep embers, cool
    if rand(100%) < sparking { heat[rand(3)] += rand(60%, 100%) }       # new spark at the base
  }
  draw heat_pal[heat]
}

anim twinkle(color = 0xFFFFFF, density = 2%) {
  field stars
  every 50ms { stars = max(stars * 90%, spark(density)) }
  draw 0x000020
  draw color * stars
}

anim meteor(color = 0x80C0FF, period = 2s) {
  field trail
  every 30ms { trail = trail - randx(15%) }                           # uneven decay
  trail = max(trail, blob(saw(period, len), 2px, 1px))
  draw color * trail
}

run fire
```

**Bouncing balls: arrays and a loop for a few particles**

```anim
anim balls(count = 3) {
  var pos[count] = 0px
  var vel[count] = 0px
  every 20ms {
    for i in count {
      vel[i] -= 0.1px                         # gravity
      pos[i] += vel[i]
      if pos[i] <= 0 {                        # bounce with a new random speed
        pos[i] = 0
        vel[i] = rand(1.5px, 3.3px)           # 3.3px per step rises about 54 LEDs
      }
    }
  }
  for i in count { draw rainbow[i * 30%] * blob(pos[i], 2px, 1px) }
}

run balls
```

**Stepping through time without a sequence**

```anim
anim police {
  if t / 300ms % 2 == 0 {
    draw 0xFF0000 * bar(0, len / 2)
  } else {
    draw 0x0000FF * bar(len / 2, len)
  }
}

palette dawn = [0x000000, 0x400000, 0xFF4000, 0xFFB060, 0xFFF0E0]

anim sunrise(duration = 30m) {
  draw dawn[scale(t, 0, duration, 0%, 100%)]
}

run police
```

## Appendix A: generated code and runtime contract

This part is for the implementers of the runtime.

- The engine is written in Berry: `src/anim_1d.be`, class `anim_1d_engine`. `import anim_1d` returns its only instance.
- The kernels loop over the LEDs, so they are written in C: class `anim_1d_ntv`, in `src/be_anim_1d_ntv.c`. They are static functions, and the engine derives from this class, so generated code calls kernels and engine the same way, as `anim_1d.name(...)`.
- `src/tests/anim_1d_ref.be` holds the same kernels in Berry: class `anim_1d_ref`. It is the reference for their semantics. Both implementations give the same results, bit for bit; `src/tests/anim_1d_ntv_test.be` compares them on random arguments. The Berry kernels are not part of the firmware.
- In the firmware, the transpiler and the engine are solidified (compiled to C structures stored in flash), and the whole is compiled only with `#define USE_BERRY_ANIM_1D`. The engine and the kernels take 16.4 KB of flash. The transpiler also needs `#define USE_BERRY_ANIM_1D_DSL` (34.3 KB more, with its web page); a firmware without it runs programs transpiled elsewhere. With the transpiler comes a page of the Tasmota web interface, **LED Anim-1D Editor** in the Tools menu, to edit a program, transpile it and run it (`src/anim_1d_webui.be`).

### What is generated

- The code starts with the whole program, as comments, so that a generated file says what it does.
- It is indented by two spaces for each block, with a blank line before each animation, sequence and trigger. A `berry` block is copied as it is written.
- The program calls `anim_1d.begin(0x0200)` before doing anything else. The argument is the minimum runtime contract version it needs, encoded as `0xMMmm` (major, minor). The current runtime is version 2.00 (`0x0200`). `begin()` checks the requirement before it stops the previous program, so an incompatible generated file leaves that program running.
- A DSL name `foo` becomes the Berry global `foo_`; the class of an animation is `foo_c`.
- An animation becomes a class derived from `anim_1d.anim`:
  - `init()` sets the parameters to their defaults.
  - `start(n)` allocates fields and arrays and sets `var` values, for a strip of `n` LEDs. `stop()` releases them, so they exist only while the animation runs.
  - `render(f, t, n)` paints one frame into the frame buffer `f` (`bytes`, 4 bytes per LED, ARGB). `t` is the time in ms since the start.
  - Scratch fields come from a pool owned by the engine (`anim_1d.tmp(i)`), shared by all animations.
- A sequence or a trigger body becomes one function `def (s, pc)`. `s` is the runtime sequence object (`pc`, `value`, counters `c0`..`c3`). The function runs state `pc`, stores the next state in `s.pc`, and returns the time to wait in ms, `-1` to wait for a trigger, or `nil` when the sequence is over.

The `fire` animation of section 15, followed by `seq show loop { play fire 30s fade 2s  wait 1s }`, generates:

```berry
import anim_1d
anim_1d.begin(0x0200)
var heat_pal_ = bytes("0000000055800000AAFF4500FFFFFF00")

class fire_c : anim_1d.anim
  var cooling_,sparking_,heat_,e0
  static var P = "cooling:l,sparking:l"
  def init()
    self.cooling_ = 15
    self.sparking_ = 128
  end
  def start(n)
    self.heat_ = bytes(-n)
    self.e0 = nil
  end
  def stop()
    self.heat_ = nil
  end
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var s1 = anim_1d.tmp(1)
    do
      var e0p = 40, e0n = 0, e0m = 5
      if e0p <= 0
        e0p = 1
        e0m = 1
      end
      if self.e0 == nil
        self.e0 = t - e0p
      end
      while t - self.e0 >= e0p && e0n < e0m
        self.e0 += e0p
        e0n += 1
        anim_1d.shift(s0,self.heat_,1)
        anim_1d.blur(s0,s0,38)
        anim_1d.op(s1,self.heat_,235,2)
        anim_1d.op(s0,s0,s1,3)
        anim_1d.randx(s1,self.cooling_)
        anim_1d.op(s0,s0,s1,1)
        anim_1d.copy(self.heat_,s0)
        if (anim_1d.rand(255) < self.sparking_)
          anim_1d.add(self.heat_,anim_1d.rand(3),anim_1d.rand(153,255))
        end
      end
      if t - self.e0 >= e0p
        self.e0 = t
      end
    end
    anim_1d.paint(f,heat_pal_,nil,nil,nil,self.heat_)
  end
end
var fire_ = fire_c()

var show_ = anim_1d.seq(def (s,pc)
  if pc == 0
    anim_1d.play(fire_,2000)
    s.pc = 1 return 30000
  elif pc == 1
    anim_1d.stop(fire_,2000)
    s.pc = 2 return 1000
  elif pc == 2
    s.pc = 0 return 0
  end
end)
```

A running program allocates no Berry object, so that the garbage collector has nothing to do: the engine allocates nothing in a frame, and neither does the generated `render`. For this reason a `for` loop of the language becomes a Berry `while` loop, not a Berry `for`, which would create a range and an iterator each time:

```berry
do
var i_ = 0, i_n = anim_1d.loop_count(self.count_)
while i_ < i_n
...
i_ += 1
end
end
```

`anim_1d.loop_count()` rejects a negative count and reserves the iterations from the animation's 256-iteration budget before the loop starts. Fields and arrays are allocated when the animation starts, and scratch fields at their first use. All arrays of one animation share a 256-element startup budget.

### Conventions

- Palette: `bytes`, 4 bytes per color: position (0..255), R, G, B. Colors are interpolated between positions.
- Field: `bytes`, 1 byte per LED. Kernels that write a field take the destination first; it can be the same buffer as a source.
- Level: 0..255. Phase: 16 bits, 65536 is one turn. Position: 1/256 LED; LED `i` covers positions `i * 256` to `(i + 1) * 256`.
- Ramp: two integers, `cycles` (256 is one turn along the strip) and `offset` (16 bits phase). The phase of LED `i` is `offset + cycles * 256 * i / n`.
- Waveforms: 0 sawtooth (identity), 1 sine shape, 2 triangle, 3 square, 4 ease-in-out.
- All math fits in 32 bits integers.

### Kernels called by generated code

| Call | Meaning |
|---|---|
| `anim_1d.paint(f, src [, k [, alpha [, mode [, i0 [, i1]]]]])` | paint `src` (color, or palette indexed by field `i0` or by ramp `i0`, `i1`) with opacity `k` (level) times `alpha` (field) times the alpha of the color times the master opacity of the animation; `mode` 1 adds |
| `anim_1d.wave(dst, form, cycles, offset [, [lo,] hi])` | field from a ramp through a waveform |
| `anim_1d.map(dst, src, form [, [lo,] hi])` | field through a waveform, each level taken as a phase |
| `anim_1d.noise(dst, t, seed, cycles, offset, period [, scroll])` | noise field |
| `anim_1d.blob(dst, pos, size, soft)`, `anim_1d.bar(dst, from, to [, soft])` | field generators; a hard edge is smoothed over one LED |
| `anim_1d.randx(dst, [lo,] hi)`, `anim_1d.spark(dst, density)` | random field generators |
| `anim_1d.blur(dst, src, amount)`, `anim_1d.shift(dst, src, count)`, `anim_1d.rotate(dst, src, count)`, `anim_1d.copy(dst, src)` | field transforms; `shift` fills the open edge with zero, `rotate` wraps a closed ring, and `src` of `copy` can be a level |
| `anim_1d.op(dst, a, b, op)` | `a` and `b` are fields or levels; `op`: 0 add, 1 subtract, 2 scale, 3 max, 4 min, 5 `<`, 6 `>`, 7 `<=`, 8 `>=` (255 when true, else 0) |
| `anim_1d.get(field, i)`, `anim_1d.put(field, i, v)`, `anim_1d.add(field, i, v)` | one LED, clamped, index checked |
| `anim_1d.pal(palette, level)`, `anim_1d.pick(palette, i)`, `anim_1d.hsv(h, s, v)`, `anim_1d.blend(c1, c2, level)` | colors |
| `anim_1d.saw(t, period [, [lo,] hi])`, `anim_1d.drift(t, seed, period [, [lo,] hi])` | without range the result is a 16 bits phase |
| `anim_1d.wav(form, phase [, [lo,] hi])` | waveform of a 16 bits phase; without range the result is a 16 bits phase |
| `anim_1d.rand([lo,] hi)`, `anim_1d.scale(v, a, b, lo, hi)`, `anim_1d.min`, `anim_1d.max`, `anim_1d.abs` | numbers |
| `anim_1d.tile(n, size)` | cycles of a ramp that makes one turn every `size` on `n` LEDs |
| `anim_1d.arr(count, value)` | new list of `count` values; reserves from the 256-element budget of the animation that is starting |
| `anim_1d.loop_count(count)` | validate and reserve iterations from the animation's 256-iteration budget for this frame |
| `anim_1d.tmp(i)` | scratch field `i` |
| `anim_1d.rainbow` | the built-in palette |

### Engine

| Call | Meaning |
|---|---|
| `anim_1d.begin(min_version)` | require at least this runtime contract version, then stop the previous program (`anim_1d.reset()`) and start the engine; generated code passes `0x0200` |
| `anim_1d.play(obj, fade)`, `anim_1d.stop(obj, fade)` | start or stop an animation or a sequence; `stop(nil, fade)` stops all animations, and all sequences but the calling one |
| `anim_1d.seq(fn)` | sequence object for a state function |
| `anim_1d.on(source, arg, fn)` | run state function `fn` as a sequence each time the trigger fires |
| `anim_1d.wait(s, source, arg)` | resume sequence `s` the next time the trigger fires |
| `anim_1d.input(name)` | read an input |

For Berry code:

| Call | Meaning |
|---|---|
| `anim_1d.set_input(name, value)` | update an input |
| `anim_1d.event(name, value)` | fire an `event` trigger |
| `anim_1d.source(name, fn)` | register a trigger source; `fn(arg)` is called once for each argument used by a program, to subscribe |
| `anim_1d.fire(source, arg, value)` | a trigger of this source happened |
| `anim_1d.reset()` | stop everything and forget the program |
| `anim_1d.use_strip(strip)` | draw on this `Leds` object instead of the default strip, see below |
| `anim_1d.channel(ch, leds)` | draw on the strip `WS2812 - ch`, of `leds` LEDs (ignored for 1); the previous strip is cleared |
| `anim_1d.file(ch, leds)`, `anim_1d.kept()` | name of the file kept for the boot; the kept file, as `[name, ch, leds]`, or nil |
| `anim_1d.boot()` | start the kept program, see below; `anim_1d.dir` is its directory, `"/"` |
| `anim_1d.seed(n)` | fix the random sequences, for reproducible renderings |
| `anim_1d.abi` | runtime contract version, currently 2.00 encoded as `0x0200` |
| `anim_1d.array_max`, `anim_1d.loop_max` | startup array-element budget and per-animation, per-frame loop-iteration budget, both 256 |
| `anim_1d.tick_ms`, `anim_1d.errors` | minimum time between frames (20 ms); number of errors caught while starting or running animations and sequences |
| `anim_1d.pf` | performance counters of the current period, see below |
| `anim_1d.rseed(rs, salt)`, `anim_1d.set_ma(level)` | state of the kernels: random generator and salt of `drift` and `noise`; master opacity used by `paint` |
| `anim_1d.perf_str(frames, sum, min, max, ...)` | the log line of the performance counters, from the 13 values of `anim_1d.pf` |
| `anim_1d.studio()` | address of the studio that the web page opens (`BERRY_ANIM_1D_STUDIO_URL`), nil in a firmware without the web page |

An error raised while an animation starts or runs, or while a sequence runs, is logged and stops that animation or sequence; the others keep running. Startup validation happens before an excessive array is allocated, and loop validation happens before an excessive loop begins.

To run the engine with the Berry kernels instead of the C ones (the tests do it), replace the class before the first `import anim_1d`:

```berry
import global
import anim_1d_ref
global.anim_1d_ntv = anim_1d_ref
import anim_1d
```

### Strip and brightness

By default the engine draws on the Tasmota WS2812 strip, the GPIO `WS2812 - 1`, with the number of LEDs of the command `Pixels`. This strip is shared with the Tasmota light:

- A program selects the light scheme that leaves the strip to Berry, with `light.scheme("berry")` (scheme 15 in a standard firmware). The Tasmota driver then stops drawing on it. Selecting the scheme does not switch the light on.
- `Dimmer` sets the brightness of the animation, while it runs.
- `Power OFF` makes the strip dark and pauses the program: animations and sequences do not move. `Power ON` resumes them where they were. A program started while the light is off stays dark until `Power ON`. `on` blocks and `wait` triggers still react during the pause.
- Stop (`anim_1d.begin()`, or **Stop Animation** on the web page) selects scheme 0, the plain light, and leaves the power as it is. A program that ends by itself leaves the Berry scheme selected. While a program runs it draws over a `Color` command.

For a strip on the GPIO `WS2812 - 2`, give its `Leds` object to the engine. The second argument of `gpio.pin()` is the channel number minus 1:

```berry
import global
import gpio
import anim_1d
var strip = global.Leds(60, gpio.pin(gpio.WS2812, 1))    # 60 LEDs on the GPIO `WS2812 - 2`
strip.set_bri(255)                                # 0..255, 127 when not set
anim_1d.use_strip(strip)
```

- Such a strip is independent of the Tasmota light: `Power`, `Dimmer` and `Scheme` do not act on it, and its brightness is the one given by `set_bri()`. Exception: with `SetOption154`, Tasmota shows nothing sent by Berry to any strip unless the light is on with the Berry scheme.
- The engine keeps this strip for the programs started afterwards, until the next `use_strip()` or a restart.
- `anim_1d.channel(2, 60)` does the same in one call, and checks that the GPIO is configured. The web page uses it.
- The engine draws on one strip at a time.
- When the GPIO `WS2812 - 2` is not configured, `gpio.pin()` gives -1 and `Leds` draws on the default strip.
- A segment made by `create_segment()` cannot be used.

### Program kept for the boot

The web page keeps the program it runs in a file whose name gives the strip: `anim_1d.be` for `WS2812 - 1`, `anim_1d_ch<N>_<LEDS>.be` for `WS2812 - N` with `LEDS` LEDs (`anim_1d_ch2_60.be`). Nothing in the file is read to know where it runs. After `autoexec.be`, under the same conditions (no boot loop, `SetOption153 0`), the firmware calls `anim_1d.boot()` when such a file exists. It starts the program of `WS2812 - 1` only if `light.scheme()` is `"berry"`, and that of another strip only if its GPIO is configured.

### Performance counters

For every frame, the engine measures the time spent in the whole frame, in the sequences, in the animations, and in sending the frame to the strip. Every 5 seconds, and when a program starts, it writes one line to the Tasmota log at level 3 (debug), then clears the counters:

```
A1D: frames=250 total=1830us(1650-2900) seq=12us(9-140) anim=1210us(1100-2100) hw=608us(540-800)
```

The numbers above only show the format. Each time is the mean in microseconds, followed by the minimum and the maximum. The line is built only when log level 3 is shown. `anim_1d.pf` is the list of the counters of the period that is running: the number of frames, then the sum, the minimum and the maximum of each of the four times, in the same order.

## Appendix B: open points

- On a device, the RAM used has not been measured. The flash size is 16.4 KB for `USE_BERRY_ANIM_1D` and 34.3 KB more for `USE_BERRY_ANIM_1D_DSL`.
- An animation written in Berry can be started from its `berry` block with `anim_1d.play()`, but a sequence cannot refer to it yet.
- There are no named colors: write `0xRRGGBB` or `let red = 0xFF0000`.
- A sequence cannot be part of an animation, so a reusable effect that needs steps computes them from the time (`t / period`), as in `anim_tutorials/chap_8_30_shutter_bidir_flags.anim`.
- `repeat` runs its block at least once, even with a count of 0.
- A program cannot include another file yet. This is needed to keep a catalog of effects as source files.
