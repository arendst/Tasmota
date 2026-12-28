# Animation DSL - Quick Start

This page teaches the language in 12 steps. Each step brings one idea and one complete program. Every block marked `anim` is transpiled and run by the test suite, so it can be pasted as it is.

| Document | Read it to |
|---|---|
| Quick Start (this page) | learn the language |
| [Writing Effects](Writing_Effects.md) | design a new effect: the method, the idioms, the usual mistakes and their fixes |
| [Language Reference](Dsl_Reference.md) | find the exact rule: every statement, function, unit rule and error message |
| `anim_tutorials/`, `anim_examples/` | read working programs: a tutorial in 8 chapters, and one effect per file |

## How it works

1. **There is no catalog of effects.** The language has no `twinkle` or `comet` to call. A program says what one frame looks like, and the engine computes that frame again and again, up to 50 times per second (see [Frames and timing](#frames-and-timing)).
2. **A frame is a list of `draw` statements.** Each one is a color, multiplied by where it shows and by how bright it is.
3. **Two things make a frame change:** the position along the strip, `x`, and the time.
4. **Every quantity has a unit:** `2s`, `3px`, `50%`. A number without its unit is an error, found before the program runs.

The same few building blocks give every effect: a breathing light is a color times a level that changes with time, a comet is a color times a dot that moves and leaves a trace.

## Run a program

| Where | How |
|---|---|
| Tasmota web interface | Tools, then **LED Anim-1D Editor**: paste the program, press **Transpile & Run**. **Stop Animation** stops it |
| Berry console or script | `import anim_1d_dsl` then `compile(anim_1d_dsl.transpile(source))()` |
| Browser, without a device | the simulator of the Tasmota Berry emulator repository (`dist/index.html`) |

The firmware needs `#define USE_BERRY_ANIM_1D` (16.4 KB of flash: the engine that runs a program) and `#define USE_BERRY_ANIM_1D_DSL` (34.3 KB more: the transpiler and its web page). See the library `README.md`. Starting a program stops the previous one. A mistake in the program raises `dsl_error` with `line N: message`; the transpiler stops at the first one.

## Step 1: one color

```anim
anim back {
  draw 0xFF0000
}

run back
```

- `anim NAME { ... }` defines an animation. Its body describes one frame. The frame starts black.
- `draw` followed by a color paints the whole strip.
- `run NAME` starts the animation. Without it nothing shows.
- A color is written `0xRRGGBB`, and it is opaque. There are no color names: write `let red = 0xFF0000` to make one.
- Two more digits in front give an opacity: `0x80FF0000` is red at 50%, `0x00000000` is fully transparent. Step 6 shows what transparency does.
- `#` starts a comment. Statements need no separator, and line breaks do not matter.

## Step 2: brightness that changes with time

```anim
anim breathe {
  draw 0xFF2000 * sin(saw(4s), 15%, 100%)
}

run breathe
```

A color times a level is a dimmer color: `0xFF2000 * 30%`. Here the level moves, and it is built in three parts:

| Part | What it gives |
|---|---|
| `saw(4s)` | a clock: a level that rises from 0% to 100% in 4 seconds, then starts again |
| `sin(...)` | a shape: it turns that rise into a smooth up and down |
| `15%, 100%` | a range: the result moves between these two values |

All periodic motion is written this way: a shape applied to a `saw`. The four shapes, for a clock that goes from 0% to 100%:

| Shape | at 0% | at 25% | at 50% | at 75% | at the end |
|---|---|---|---|---|---|
| `sin` | 0% | 50% | 100% | 50% | 0% |
| `tri` | 0% | 50% | 100% | 50% | 0% |
| `sq` | 100% | 100% | 0% | 0% | 0% |
| `ease` | 0% | 15% | 50% | 85% | 100% |

The values are rounded. `sin` and `tri` go up and come back, `sin` slowing down at both ends and `tri` in straight lines. `sq` is on for the first half. `ease` goes up only, slowly at both ends. `saw(4s, 15%, 100%)` is the clock itself with a range: it rises and jumps back.

There is no `cos`, because a shape starts elsewhere when a level is added to its clock. Inside a shape, the clock wraps around after 100%.

| Expression | Starts | Then |
|---|---|---|
| `sin(saw(4s))` | at the bottom | rises |
| `sin(saw(4s) + 25%)` | in the middle | rises: the sine of mathematics |
| `sin(saw(4s) + 50%)` | at the top | falls: the cosine of mathematics |

Two lights written with `saw(4s)` and `saw(4s) + 50%` breathe in turn.

## Step 3: units

| Unit | Written | Used for |
|---|---|---|
| time | `500ms` `2s` `1.5s` `10m` `1h` | durations and periods |
| position | `3px` `0.5px` | places and lengths along the strip, in LEDs |
| level | `0%` to `100%` | brightness, opacity, position in a palette, probability |
| plain number | `3` | counts and multipliers |
| color | `0xRRGGBB` | colors |

- `saw(4)` is rejected with `expected a time (s, ms)`. Write `saw(4s)`.
- `len` is the length of the strip, as a position. `len / 2` is the middle, `len * 25%` a quarter of the strip, `len - 3px` three LEDs before the end.
- A range gives its unit to the result: `saw(4s, len)` is a position that goes from 0 to the end of the strip, `saw(4s, 20%, 80%)` is a level.
- Two values are added or compared only when they have the same unit. `0` fits every unit.

## Step 4: colors from a palette

```anim
palette sunset = [0x191970, 0x800080, 0xFF69B4, 0xFF8000, 0xFFFF00, 0x191970]

anim sky {
  draw sunset[saw(20s)]
}

run sky
```

- A palette is a gradient. `sunset[level]` is the color at that place in the gradient, blended between its two nearest colors.
- The level wraps around: after 100% comes 0%. Repeat the first color at the end, as here, and the loop has no jump.
- `rainbow` is a palette that already exists, and it loops.
- A color can have a place in the gradient: `[0x00FF00 @ 0%, 0xFFFF00 @ 70%, 0xFF0000 @ 100%]`.
- `pick(sunset, 2)` is color number 2 of the list, counting from 0, not blended. `t` is the time since the animation started, so `pick(sunset, t / 1s)` jumps to the next color every second: a time divided by a time is a plain number.

## Step 5: along the strip with `x`

```anim
anim scroll {
  draw rainbow[x - saw(5s)]
}

run scroll
```

`x` is the position of each LED as a level: 0% at the first LED, 100% at the end. A palette indexed by `x` gives one color per LED.

| Expression | On the strip |
|---|---|
| `rainbow[x]` | the palette, spread once over the strip |
| `rainbow[x * 2]` | the palette twice |
| `rainbow[x - saw(5s)]` | the palette sliding toward the last LED, one strip length every 5 seconds |
| `rainbow[x + saw(5s)]` | the same, toward the first LED |
| `rainbow[tile(10px)]` | the palette repeated every 10 LEDs, whatever the length of the strip |

## Step 6: shapes, masks and layers

```anim
anim eye {
  draw 0x000030                                          # dark blue everywhere
  draw 0xFF0000 * blob(tri(saw(3s), len), 3px, 2px)      # a red eye over it
}

run eye
```

- `blob(center, size, soft)` is a **mask**: one level for each LED. It is 100% on `size` around `center`, and fades to 0% over `soft` on each side.
- A color times a mask shows the color where the mask is above 0%. Elsewhere, what was drawn before stays visible.
- `draw` statements are painted in the order they are written, the last one on top. `draw ... add` adds its light to what is below instead of covering it.
- The center is `tri(saw(3s), len)`: a position that goes to the end of the strip and back in 3 seconds. Positions are finer than one LED, so a slow move is smooth.

The usual masks:

| Mask | Where it is 100% |
|---|---|
| `bar(from, to)` | between two positions. A third argument fades the edges: `bar(5px, 12px, 3px)` |
| `blob(center, size, soft)` | around a position, with soft edges |
| `tile(4px) < 50%` | 2 LEDs out of every 4 |
| `x < saw(2s)` | from the first LED up to a point that moves to the end in 2 seconds |
| `sin(x * 3)` | 3 smooth bumps along the strip (levels between 0% and 100%) |

Masks combine: `a * b` keeps what is in both, `max(a, b)` what is in either, `100% - a` is the opposite of `a`. A palette can be seen through a mask: `rainbow[x] * blob(len / 2, 6px, 4px)`.

### Transparency

Every `draw` has an opacity for each LED. It is the product of three things: the opacity of the color, the mask, and the level. At 100% the color replaces what is below, at 0% it changes nothing, and in between the two are mixed.

| Statement | Over a blue strip |
|---|---|
| `draw 0xFF0000` | red |
| `draw 0x80FF0000` | half red, half blue |
| `draw 0xFF0000 * 50%` | the same |
| `draw 0x80FF0000 * 50%` | a quarter red, three quarters blue |
| `draw 0xFF0000 * bar(0, 5px)` | red on the first 5 LEDs, blue elsewhere |
| `draw 0x00000000` | blue: nothing is painted |
| `draw 0x80FF0000 add` | blue plus half of the red: violet |

- The frame starts black, so in the first `draw` a transparent color is only a dimmer color.
- The same holds between animations: where the second animation of `run a, b` is transparent, `a` shows.
- A literal with up to 6 digits is opaque. With more digits the first two are the opacity, so `0x00FF0000` is an invisible red, not a red.
- The colors of a palette are always opaque: a palette is made transparent by a mask or a level.
- `0x00000000` is a good default for a color parameter that is optional, such as a background.

### Positions finer than one LED

A position is kept in 1/256 of a LED. LED number `n` goes from position `n` to `n + 1` in `px`, so LED 0 goes from `0` to `1px` and its middle is at `0.5px`.

When the edge of a shape falls inside a LED, the mask lights that LED partly:

| Mask | LEDs lit |
|---|---|
| `bar(0, 2px)` | LEDs 0 and 1 at 100% |
| `bar(0, 2.5px)` | LEDs 0 and 1 at 100%, LED 2 at 50% |
| `blob(3.5px, 1px, 0)` | LED 3 at 100%: the blob is centered on it |
| `blob(3px, 1px, 0)` | LEDs 2 and 3 at 50% each: the blob sits between them |
| `blob(3.25px, 1px, 0)` | LED 2 at 15%, LED 3 at 85%: the edge is a smooth curve, not a straight line |

- A shape that moves slowly glides: the light leaves one LED while it enters the next, instead of jumping.
- To make a shape jump from LED to LED instead, round its position: `pos / 1px * 1px + 0.5px`. Dividing a position by `1px` gives a whole number of LEDs.
- What counts LEDs is a plain number: the index in `field[3]`, the count in `shift(field, 1)`. Convert a position with `pos / 1px`.
- A decimal literal is rounded to the nearest 1/256: `0.1px` is 26/256 of a LED. Speeds can be that small: `pos += 0.1px` in an `every 20ms` block moves about 5 LEDs per second.

## Step 7: random and organic motion

```anim
palette lava = [0xD03C1A, 0xF57A2C, 0xFF9030, 0xB02E14, 0xD03C1A]

anim lamp {
  draw lava[x + drift(20s)]                                           # the background slides back and forth
  draw 0xFFE4BC * blob(drift(11s, 3px, len - 3px), 2px, 8px) * 60%    # a pale blob wanders over it
}

run lamp
```

`drift(period)` is a number that wanders: it moves smoothly to a new random value every `period`. It takes a range like the other functions. Each `drift` written in the program has its own random sequence, so the background and the blob move independently.

| Function | What it gives |
|---|---|
| `drift(period, lo, hi)` | one number that wanders smoothly |
| `noise(x * 4, 5s)` | a mask of smooth random bumps, 4 along the strip, that changes completely every 5 seconds |
| `rand(lo, hi)` | one new random number each time it is evaluated |
| `spark(2%)` | a mask where each LED has a 2% chance to be at 100% |
| `randx(lo, hi)` | a mask with a different random level for each LED |

## Step 8: parameters and copies

```anim
anim night { draw 0x000030 }

anim eye(color = 0xFF0000, period = 3s, size = 3px) {
  draw color * blob(tri(saw(period), len), size, 2px)
}

anim slow_eye = eye(color = 0x00FF00, period = 7s)

run night, eye, slow_eye
```

- A parameter is declared with its default value. The default gives its type and unit: `period` is a time, `size` a position, `color` a color. A default can also be a palette.
- `anim NAME = OTHER(param = value, ...)` makes another copy of an animation with its own parameters. Those that are not given keep their default.
- `run a, b, c` starts several animations. They are painted in this order, the last one on top. `eye` draws no background, so `night` shows around it.
- This is how an effect is reused: an animation with parameters. There is no separate template.
- Parameters can change while the animation runs: from a sequence (step 11) or from Berry (step 12).

## Step 9: memory with `field` and `every`

```anim
anim comet(color = 0xFFFFFF, period = 3s) {
  field trail
  every 20ms { trail = trail * 85% }                      # 50 times per second: the trail loses 15%
  trail = max(trail, blob(saw(period, len), 1px, 1px))    # at every frame: add the head where it is now
  draw color * trail
}

run comet
```

Until now each frame was computed from nothing. A trail needs to remember the frame before.

- `field NAME` declares a mask that is kept from frame to frame. It starts at 0% everywhere.
- `every 20ms { ... }` advances its state in fixed 20 ms steps. The frame rate is not fixed, so anything that must happen at a steady pace (fading, moving step by step) goes in an `every` block. A late frame catches up as many as five steps; [Frames and timing](#frames-and-timing) explains the bound.
- `draw` stays outside `every`. Inside it, the strip would be black on all the other frames.

What is done to a field:

| Statement | Effect |
|---|---|
| `f = f * 85%` | fades, fast when bright and slow when dim |
| `f = f - 5%` | fades at a constant pace, down to 0% |
| `f = max(f, mask)` | adds new light without dimming what is there |
| `f = shift(f, 1)` | moves everything by one LED toward the end, filling the open edge with 0% |
| `f = rotate(f, 1)` | moves around a closed 1-D ring; content leaving one end re-enters at the other |
| `f = blur(f, 20%)` | spreads each LED into its neighbors |
| `f[3] += 50%` | changes one LED, here LED number 3 |

Twinkling stars are one line of the same kind: `every 50ms { stars = max(stars * 90%, spark(2%)) }`.

## Step 10: numbers that are kept, `if` and `for`

```anim
anim ball(color = 0xFFFFFF) {
  var pos = 0px, vel = 0px
  every 20ms {
    vel -= 0.1px                        # gravity
    pos += vel
    if pos <= 0 {                       # the floor: bounce with a new random speed
      pos = 0
      vel = rand(1.5px, 3px)
    }
  }
  draw color * blob(pos, 2px, 1px)
}

run ball
```

- `var NAME = value` declares a number that is kept from frame to frame. It gets its value each time the animation starts.
- `let NAME = value` only names a value for the rest of the block: it is computed again at each frame and cannot be assigned again.
- `if cond { ... } else { ... }` chooses between statements, `draw` included.
- `var pos[count] = 0px` declares `count` numbers, and `for i in count { ... }` runs a block for `i` from 0 to `count - 1`. See `anim_examples/bouncing_balls.anim` for several balls. Counts must be non-negative. One animation can own at most 256 array elements and execute at most 256 total `for` iterations in one frame; excessive values stop that animation cleanly.
- `field` and `var` are declared at the top of the animation, not inside a block.

## Step 11: a show over time with a sequence

```anim
anim solid(color = 0x0000FF) { draw color }
anim red = solid(color = 0xFF0000)
anim pulse(period = 2s) { draw 0xFFFFFF * sin(saw(period), 10%, 60%) }

seq show loop {
  play solid 5s fade 1s              # blue for 5 seconds, with 1 second to fade in and to fade out
  play red 5s fade 1s                # the same fade on both: blue fades out while red fades in
  repeat 3 {
    play pulse 2s
    wait 500ms
  }
  set pulse.period -= 200ms          # the pulses are faster at each round
  if pulse.period < 600ms { set pulse.period = 2s }
}

run show
```

A sequence is a list of steps that take time. `loop` starts it again at the end.

| Step | Meaning |
|---|---|
| `play A 5s` | start `A`, wait 5 seconds, stop it |
| `play A` | start `A` and go on at once; it runs until a `stop` |
| `play A, B 5s fade 1s` | several animations, with a fade in and a fade out |
| `stop A fade 2s`, `stop` | stop one animation, or everything |
| `wait 500ms` | wait |
| `repeat 3 { ... }`, `repeat { ... }` | 3 times, or forever |
| `set A.param = value` | change a parameter (also `+=` and `-=`) |
| `if cond { ... }` | steps that run only when the condition is true |

A sequence starts and stops animations; it draws nothing itself. Each `play` of a stopped animation starts its time `t` again from 0. An animation cannot contain a sequence: an effect that has stages computes them from `t`, as `t / period` did in step 4.

## Step 12: the outside world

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

- `on SOURCE "argument" { ... }` runs sequence steps each time something happens: a Tasmota rule (`rule`), a time of the day (`cron`), or a named event sent by Berry code (`event`). Inside the block, `value` is the value that came with it.
- `input("name")` reads a number that Berry code keeps up to date: a sound level, a sensor. `scale(v, a, b, lo, hi)` maps it from one range to another, here from 0..255 to a position on the strip.

The Berry side of this program:

```berry
import anim_1d
anim_1d.set_input("volume", 180)       # read by input("volume")
anim_1d.event("beat", 0)               # fires `on event "beat"`
```

Berry code also reaches the program by its names: the animation `flash` is the Berry global `flash_`, and its parameter `level` is `flash_.level_`. Berry sees the values without their units:

| In the language | In Berry |
|---|---|
| `2s` | `2000` (milliseconds) |
| `3px` | `768` (1/256 of a LED) |
| `50%` | `128` (0 to 255) |
| `0xFF0000` | `0xFFFF0000` (the first byte is the opacity) |

So `flash_.level_ = 255` does the same as `set flash.level = 100%`. A color set from Berry needs its opacity: in Berry `0xFF0000` has an opacity of 0 and shows nothing. Going the other way, a program can hold Berry code in a `berry """ ... """` block and call a Berry function declared with `extern NAME`; see section 12 of the reference.

## Frames and timing

- The engine draws **at most one frame every 20 ms**: 50 frames per second.
- Tasmota lets the engine run about every 5 ms, so a frame comes 20 to 25 ms after the one before. About 44 frames per second were measured on an ESP32.
- A frame is skipped while the strip is still sending the previous one, and a frame that takes long to compute delays the next. Nothing is computed when no animation runs.
- Time is real time. `t`, `saw`, `drift`, `noise` and the times of a sequence are in milliseconds of the clock, so their speed does not depend on the frame rate.
- `every` keeps a fixed-step deadline. If a frame is late, the block runs the missing updates, up to five in that frame. A longer backlog is discarded so the device stays responsive. With 20 ms frames, `every 30ms` is delivered on frame boundaries with alternating 20 ms and 40 ms gaps, but keeps an average 30 ms period. `every 10ms` can run twice in one frame. `every 0ms` runs once per delivered frame.

The language has no setting for the frame rate. Berry code can change it, for all programs and until the device restarts:

```berry
import anim_1d
anim_1d.tick_ms = 40         # at most 25 frames per second: less work for the device
anim_1d.tick_ms = 10         # at most 100 frames per second
```

The engine writes its real frame rate and the time spent per frame to the Tasmota log every 5 seconds, at log level 3 (`WebLog 3`): a line that starts with `A1D: frames=`. See Appendix A of the reference.

## Keep a program on the device

A program started with **Transpile & Run** on the web page of the device, or sent by the studio, is kept in a file and starts again after a restart. The name of the file says on which strip it runs:

| File | Strip |
|---|---|
| `anim_1d.be` | `WS2812 - 1`, the strip of the Tasmota light, with the number of LEDs of `Pixels` |
| `anim_1d_ch2_60.be` | `WS2812 - 2`, 60 LEDs (`ch3` for `WS2812 - 3`, and so on) |

- The web page chooses the strip and the number of LEDs, and shows which file is kept. **Stop Animation** removes it.
- At boot, the program of `WS2812 - 1` starts only if the light is in the Berry scheme: after **Stop Animation**, a `Color` command or another scheme, it does not start. A program of another strip starts if the GPIO of that strip is configured.
- Like `autoexec.be`, it does not start when Tasmota detected a boot loop, nor with `SetOption153 1`.
- The file holds the generated Berry code. Another file with one of these names, copied to the device, starts the same way.

A firmware with only `USE_BERRY_ANIM_1D` has no transpiler, which saves 34.3 KB of flash. It runs the generated Berry code: transpile on another machine (the web page of another device, the simulator, or `tools/transpile.be`), copy the result to the device as `/anim_1d.be` to start it at boot (see above), or under another name and start it with `load("/glow.be")`. Generated files call `anim_1d.begin(0x0200)`, where `0x0200` means that they require runtime contract version 2.00 or newer. An older runtime raises a version error before changing the program that is already running.

`anim_1d.begin()` stops the running program and clears the strip when called manually; omitting the minimum version disables only the compatibility check.

## Where to go next

| To learn | Read |
|---|---|
| how to go from a description to a program, and what goes wrong | [Writing Effects](Writing_Effects.md) |
| the exact rules and every built-in function | [Language Reference](Dsl_Reference.md) |
| fire, plasma, ocean, lava lamp, meteor, bouncing balls | `anim_examples/`, one effect per file |
| the same ideas in smaller steps | `anim_tutorials/`, in this order: |

| Chapter | Files | Subject |
|---|---|---|
| 1 | `chap_1_*` | solid colors, a field for twinkling stars, parameters, two animations layered |
| 2 | `chap_2_*` | stepping through the colors of a palette with `pick` |
| 3 | `chap_3_*` | smooth color changes with `palette[saw(...)]` |
| 4 | `chap_4_*` | patterns along the strip with `x` and `tile`, a meter, a Berry function |
| 5 | `chap_5_*` | `bar` and `blob`, a moving eye, a mask over a pattern |
| 6 | `chap_6_*` | shutters, and sequences that change parameters |
| 7 | `chap_7_*` | repeated patterns with `tile` and comparisons |
| 8 | `chap_8_*` | reusable animations: parameters, copies, stages computed from `t` |

`anim_tutorials/compiled/` holds the Berry code generated for each tutorial program.
