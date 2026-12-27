# Animation DSL - Writing Effects

How to go from the description of an effect to a program that works on any strip. This page is written for whoever writes the program, most often an AI agent. It assumes the [Quick Start](Quick_Start.md). The exact rules are in the [Language Reference](Dsl_Reference.md); this page does not repeat them.

Every block marked `anim` is a complete program that the test suite transpiles and runs.

## 1. What the language does not have

These are the wrong guesses that other LED libraries and the first Animation DSL of Tasmota lead to.

| Do not expect | What there is instead |
|---|---|
| effects to call (`twinkle`, `comet`, `fire`, `breathe`...) | none: an effect is written with `draw`, masks and fields. `anim_examples/` has one file per classic effect to start from |
| color names (`red`, `blue`, `transparent`) | `0xRRGGBB`, or `let red = 0xFF0000`. Transparent is `0x00000000` |
| named arguments in function calls (`blob(pos = 3px)`) | arguments by position. Names are only used for the parameters of an animation: `anim b = a(period = 2s)` |
| a number that means milliseconds or LEDs | a unit on every time and position: `2s`, `3px` |
| a decimal number alone (`0.5`, `2.5`) | a decimal with its unit (`0.5px`, `2.5s`, `12.5%`), or a level (`50%`) |
| properties set from outside (`a.opacity = ...`, `a.priority = ...`) | opacity is a factor in each `draw`; the order of `run` and `play` is the order of the layers |
| an animation used as the mask of another | a mask is an expression inside the same animation |
| the keywords `color`, `animation`, `sequence`, `template`, `import`, `for 5s`, `times` | `let`, `anim`, `seq`, an `anim` with parameters, a `berry` block, `play a 5s`, `repeat 3 { }` |
| a per-LED loop | field math: one expression computes the whole strip |
| `cos` | a level added to the clock of a shape: `sin(v + 50%)` starts at the top, `sin(v + 25%)` in the middle |
| a frame rate to set in the program | at most 50 frames per second; Berry code can change it with `anim_1d.tick_ms` |

## 2. From a description to a program

Split the description with these questions. Each answer is a construct.

| Question | Answer | Construct |
|---|---|---|
| Which colors? | one color | `0xRRGGBB`, or a color parameter |
| | a gradient along the strip | `palette[x]` |
| | a gradient over time | `palette[saw(period)]` |
| | a color that depends on a value of each LED (heat, height) | `palette[field]` |
| Where is the light? | everywhere | `draw color` |
| | a zone | `bar(from, to, soft)` |
| | a dot or a blob | `blob(center, size, soft)` |
| | a pattern that repeats | `tile(size) < share`, `sq(tile(size))`, `sin(x * n)` |
| | an irregular texture | `noise(x * n, period)` |
| | random single LEDs | `spark(density)` in an `every` block |
| What moves, and how? | steadily, in a loop | `saw(period, lo, hi)` |
| | back and forth | `tri(saw(period), lo, hi)`, `sin(saw(period), lo, hi)` |
| | at random, smoothly | `drift(period, lo, hi)` |
| | with speed and acceleration | `var` for position and speed, updated in `every` |
| | once, then it stays | `scale(t, 0, duration, lo, hi)` |
| Does a LED depend on what it showed before? | yes: a trail, a decay, heat that spreads | `field`, updated in `every` |
| Are there stages? | inside one effect | computed from `t`: `t / period`, `t / period % 3` |
| | between several effects | `seq` with `play`, `wait`, `set` |
| Does something outside drive it? | an event | `on rule`, `on cron`, `on event` |
| | a value that changes all the time | `input("name")` |
| What will a user want to tune? | color, speed, size, density | parameters, with defaults that look right |

Then write each visible thing as one `draw`: a color (or an indexed palette), times a mask, times a level. Put the background first and the brightest details last.

### Worked example

"Northern lights: slow green curtains with violet edges, uneven brightness, and now and then a brighter streak."

| Part of the description | Decision |
|---|---|
| green with violet edges | a palette from dark green to green to violet, with the same color at both ends |
| curtains | the palette is indexed by a `noise` field: neighbors get close colors, and 2 bumps along the strip make wide zones |
| slow | long periods: the noise changes completely in 12 s and slides by one bump in 60 s |
| uneven brightness | a second `noise`, with 3 bumps and another period, as the opacity |
| a brighter streak, now and then | a pale blob with wide soft edges, at a `drift` position, with a `drift` opacity that goes down to 0%, drawn with `add` |
| tuning | one `speed` parameter that divides every period |

```anim
palette aurora = [0x002818, 0x00C060, 0x40FFB0, 0x8040FF, 0x002818]

anim northern_lights(speed = 100%) {
  draw aurora[noise(x * 2, 12s / speed, 60s / speed)] * noise(x * 3, 7s / speed)
  draw 0xC0FFE0 * blob(drift(9s / speed, 0, len), 2px, 10px) * drift(5s / speed, 0%, 50%) add
}

run northern_lights
```

Dividing a time by a level scales it: at `speed = 200%` every period is half as long.

## 3. Idioms

### Color

| Need | Write |
|---|---|
| whole strip in one color | `draw 0xFF0000` |
| palette along the strip, repeated n times | `pal[x]`, `pal[x * 2]` |
| palette repeated every N LEDs | `pal[tile(10px)]` |
| palette scrolling toward the end, toward the start | `pal[x - saw(5s)]`, `pal[x + saw(5s)]` |
| the whole strip changing color smoothly | `pal[saw(10s)]` |
| the whole strip stepping from color to color | `pick(pal, t / 1s)` |
| mix of two colors by a level | `blend(c1, c2, level)` |
| gradient between two color parameters | `draw c1` then `draw c2 * x` |
| color from hue, saturation, brightness | `hsv(saw(10s), 100%, 100%)` |
| a different palette for each copy of an animation | a palette parameter: `anim a(pal = lava) { draw pal[x] }` |

### Where

| Need | Write |
|---|---|
| segment between two positions | `bar(from, to)`, with soft edges `bar(from, to, soft)` |
| soft dot | `blob(center, size, soft)` |
| stripes sized in LEDs | `tile(4px) < 50%` (2 on, 2 off) |
| stripes that move | `sq(tile(6px) - saw(1s))` |
| n soft bumps along the strip, moving | `sin(x * n - saw(2s))` |
| the strip filling from the start | `bar(0, saw(2s, len))`, or `x < saw(2s)` |
| opening from the middle | `blob(len / 2, saw(2s, len), 0)` |
| organic texture | `noise(x * 4, 5s)`, sliding with a third argument: `noise(x * 4, 5s, 30s)` |
| hard-edged random zones | `noise(x * 4, 5s) > 60%` |
| both masks, either mask, the smaller of two, the opposite | `a * b`, `max(a, b)`, `min(a, b)`, `100% - a` |
| a meter | `pal[x] * bar(0, level_as_position)` |

### Motion

| Need | Write |
|---|---|
| oscillating level | `sin(saw(4s), 20%, 100%)` |
| the same, starting at the top (a cosine) | `sin(saw(4s) + 50%, 20%, 100%)` |
| two things that move in turn | the same clock with an offset: `saw(4s)` and `saw(4s) + 50%` |
| a wave along the strip that starts at its top | `sin(x + 50%)` |
| position sweeping back and forth | `tri(saw(3s), len)`, smoother at the ends: `sin(saw(3s), 0.5px, len - 0.5px)` |
| dot that enters and leaves the strip completely | `blob(saw(2s, -3px, len + 3px), 2px, 2px)` |
| slow random wandering | `drift(period, lo, hi)` |
| flicker | `drift(150ms, 55%, 100%)` |
| one move that ends and stays | `scale(t, 0, 30s, 0%, 100%)`, eased: `ease(scale(t, 0, 2s, 0%, 100%))` |
| one global speed control | a level parameter `speed = 100%`, and every period written `5s / speed` |
| speed in LEDs per second, whatever the strip | a period that grows with the strip: `saw(len / 1px * 50ms, len)` is 20 LEDs per second |

### Memory

| Need | Write |
|---|---|
| trail | `field trail`, `every 20ms { trail = trail * 85% }`, `trail = max(trail, blob(...))`, `draw color * trail` |
| uneven decay (meteor) | `every 30ms { trail = trail - randx(15%) }` |
| sparkles | `every 50ms { glow = max(glow * 90%, spark(3%)) }` |
| flow with feedback (fire) | `shift`, `blur` and `- randx(...)` on a field, a palette indexed by it: `anim_examples/fire2012.anim` |
| state moving across the join of a closed 1-D ring | `rotate(field, count)`; keep `shift` for an open strip. `blur` still has open edges |
| keep some LEDs unchanged in a field update | `new * (100% - mask) + old * mask` |
| a value that decays after a trigger | a level parameter, `every 20ms { level = level * 85% }`, set to 100% by `on event` |
| peak marker | `var peak = 0px`, `every 20ms { peak = peak - 0.3px }`, `if level > peak { peak = level }` |
| a few particles | `var pos[count]`, `for i in count { ... }`: `anim_examples/bouncing_balls.anim` |
| a counter | `var n = 0`, `every 1s { n += 1 }` |

### Stages and layers

| Need | Write |
|---|---|
| step number inside an animation | `t / period` (a plain number: 0, 1, 2...) |
| alternate between cases | `if t / 300ms % 2 == 0 { ... } else { ... }` |
| light added on top | `draw ... add` |
| a see-through layer | `draw image * 40%`, or a color with an opacity: `draw 0x66FF0000` |
| an optional background | a color parameter that is transparent by default: `back = 0x00000000`, then `draw back` |
| a color that fades in | `blend(0x00FF0000, 0xFFFF0000, level)`: `blend` also mixes the opacities |
| background shared by several effects | its own animation, first in `run back, effect` |
| cross-fade between two animations | the same `fade` on two `play` statements that follow each other |
| a reusable effect | parameters, then `anim copy = effect(param = value)` |

## 4. Sizes and strip length

A program does not know the length of the strip it will run on. Decide for each size and speed whether it follows the strip or stays the same in LEDs.

| Wanted | Write | On a strip twice as long |
|---|---|---|
| a share of the strip | `len / 2`, `len * 25%`, `x * 3` | twice as long in LEDs; the same number of repeats |
| a size in LEDs | `3px`, `tile(6px)` | the same size; twice as many repeats |
| a bump count | `noise(x * 4, 5s)` | 4 bumps, each twice as wide |
| a bump size | `noise(tile(15px), 5s)` | twice as many bumps, 15 LEDs each |
| one crossing per period | `saw(3s, len)` | twice as fast in LEDs per second |

- A dot, a spark or an eye is sized in `px`. A background gradient follows `x`.
- `len / 4px` is a whole number: on 30 LEDs it is 7, not 7.5. For a pattern sized in LEDs use `tile(4px)`, which needs no count.
- Look at every effect on 30, 60 and 150 LEDs. What depends on the length (the cooling of a fire, a fixed number of particles) looks right on one and wrong on another.

## 5. When it does not look right

| What is seen | Cause | Fix |
|---|---|---|
| the strip stays black | no `run` statement | `run NAME` |
| the strip is black most of the time, or flickers | a `draw` inside an `every` block | `draw` outside; only state changes inside |
| a color jump that travels along the strip, or one sudden change of color per period | a palette whose first and last colors differ, indexed by a value that wraps | repeat the first color at the end of the palette |
| the pattern moves the wrong way | `x + phase` moves toward the first LED | `x - phase` moves toward the last LED |
| the speed of a fade or of a move changes with the frame rate | a state change written outside `every` | put it in `every 20ms { ... }` |
| only the last animation shows | it draws an opaque color on the whole strip | draw only its shapes, or make the background its own animation, started first |
| everything is dimmer than expected | levels multiply: 50% of 50% is 25% | fewer factors, or wider ranges |
| a moving dot is half outside the strip at each end | its center goes from 0 to `len` | from half its size to `len` minus half its size to stay inside; from `-3px` to `len + 3px` to leave completely |
| stripes of uneven width | `x * n` on a strip whose length is not a multiple of `n` | `tile(size)` with a size in LEDs |
| a field that mixes two products loses light at each step | each product is rounded down: `a * 33% + b * 67%` is a little under the true mean | raise one weight by half a percent (`33.5%`), as `fire2012.anim` does |
| in a flow built with `shift`, the first LEDs go black | nothing feeds them between two sparks | keep them above a floor: `max(heat, 20%) * bar(0, 2px)`, see `fire2012.anim` |
| an animation started by a sequence begins again from its start | `play` of a stopped animation sets `t` to 0 and sets every `var` again | keep what must survive in a parameter: parameters keep their value |
| a dip to black between two animations of a sequence | `fade` on one `play` only | the same `fade` on both |
| `every 10ms` sometimes updates twice in one frame, and `every 30ms` alternates 20 ms and 40 ms gaps | `every` keeps its average fixed-step rate but can only deliver updates on frame boundaries | use a period that is a multiple of the 20 ms frame interval when evenly spaced visible steps matter |
| a color written with 8 digits shows nothing | `0x00FF0000` has an opacity of 0: with more than 6 digits the first two are the opacity | `0xFF0000`, or `0xFFFF0000` |
| a color set from Berry shows nothing | in Berry `0xFF0000` has an opacity of 0 | `0xFFFF0000` |
| a palette color written with an opacity is opaque | the colors of a palette have no opacity | a mask or a level on the `draw` |
| a slow shape jumps from LED to LED | its position was rounded (`/ 1px`), or it is a plain number of LEDs | keep the position in `px`: a mask lights a LED partly when the edge of the shape is inside it |
| `tri(saw(p), n)` almost never gives `n`; `rand(n)` never does | `tri` reaches its top for one instant; the upper bound of `rand` is excluded | ask for one more: `tri(saw(p), n + 1)` and `rand(n + 1)` give every whole number from 0 to `n` |
| an animation stops by itself | it raised an error, for example a division by zero, more than 256 array elements at startup, more than 256 total `for` iterations in a frame, or an error in Berry code it calls. The console shows `anim_1d: error in NAME_c: ...`; the other animations go on | fix the cause; `anim_1d.errors` counts these errors. Use a field instead of an array for per-LED state and native field expressions instead of a loop over LEDs |
| a trigger does nothing | the name in `on event "name"` and in `anim_1d.event("name", value)` differ, or the rule text is not a Tasmota trigger | same string on both sides. A source that is not `rule`, `cron`, `event` or registered from Berry raises `unknown trigger source` when the program starts |
| a random effect is different at each run | by design | for tests, `anim_1d.seed(1)` before the program fixes the random sequences |

## 6. When it does not transpile

The transpiler stops at the first error: `line N: message`. The complete list is in section 13 of the reference. The most frequent ones:

| Written | Message | Write |
|---|---|---|
| `draw red` | `unknown name red` | `draw 0xFF0000` |
| `cos(saw(4s))` | `unknown function cos` | `sin(saw(4s) + 50%)` |
| `saw(4)`, `wait 5`, `play a 5` | `expected a time (s, ms)` | `saw(4s)`, `wait 5s`, `play a 5s` |
| `blob(10, 2px, 1px)` | `expected a position (px)` | `blob(10px, 2px, 1px)` |
| `bar(0, 50%)` | `expected a position (px)` | `bar(0, len * 50%)` |
| `color * 2.5` | `a decimal number needs a unit` | `color * 40%` |
| `2s + 3px` | `unit mismatch` | values of the same unit |
| `draw rainbow` | `draw needs a color or an indexed palette` | `draw rainbow[x]` |
| `draw sin(x)` | `draw needs a color or an indexed palette` | `draw 0xFFFFFF * sin(x)` |
| `play a for 5s` | `unknown name for` | `play a 5s` |
| `field = field / 2` | `bad operands for /` | `field * 50%` |
| `anim fade { ... }`, a parameter named `on` | `reserved name: fade` | another name: keywords and built-in names cannot be declared (`fade`, `add`, `loop`, `on`, `min`, `max`, `scale`, `blur`, `shift`, `rand`...) |
| `set a.color = saw(2s)` in a sequence | `saw not allowed here` | compute it in the body of the animation |
| `draw color * other_anim` | `field expected` | write the mask as an expression in this animation |
| `let img = rainbow[x]` | `cannot name this value` | `let` names numbers, colors and masks; write the palette index in the `draw` |
| `rainbow[x] + rainbow[x * 2]` | `field expected` | two `draw` statements, the second with `add` |
| `blend(c1, c2, sin(x))` | `number expected` | `blend` takes one level; per LED, index a two-color palette: `pal[sin(x)]` |
| `field f` inside `every` | `field not allowed in a block` | declare it at the top of the animation |
| `anim b = a(speed = 3s)` | `unknown parameter speed`, or `unit mismatch` | the names and units of the parameters of `a` |

## 7. Check before delivering

1. **It transpiles.** `anim_1d_dsl.transpile(source)` returns Berry code, or raises `dsl_error`.
2. **It runs.** Read `anim_1d.errors` before starting the program and after a few seconds: the number must not grow.
3. **It fits any strip.** Section 4: look at it on 30, 60 and 150 LEDs.
4. **It can be tuned.** What a user would change is a parameter with a unit: a color, a period, a size, a density. Above the `anim`, one comment `# @param NAME MIN..MAX` per number parameter gives the range that makes sense, written with the unit of the parameter (`# @param period 500ms..10s`, `# @param density 0.5%..15%`). The simulator uses it as the range of the slider; the transpiler ignores it. An option that is on or off is a plain number, 0 or 1, tested with `if NAME > 0 { ... } else { ... }`; with the hint `# @param NAME 0..1` the simulator shows it as a checkbox (`anim_examples/wipe.anim`). Other colors that suit the effect are offered the same way: above a `palette` statement, one comment `# @palette LABEL = [colors]` per choice, written like the list of the statement and on one line (`# @palette Embers = [0xFF2000, 0xFF6000, 0xFFB000, 0xC01000, 0xFF2000]`). The simulator lists the labels and writes the chosen colors into the statement, so the first hint repeats the colors of the statement (`anim_examples/twinkle_fox.anim`).
5. **It is pure DSL.** A `berry` block is for what the language cannot say, and what it does at every frame must not create Berry objects.
6. **It explains itself.** One comment per `draw` or per state change, saying what is seen. A file of `anim_examples/` starts with `# @desc Name: one sentence`, then `# @category` and the section of the simulator list it belongs to (`# @category Fire and warm light`); the other files show the sections in use.

```berry
import anim_1d
import anim_1d_dsl
var before = anim_1d.errors
compile(anim_1d_dsl.transpile(source))()        # raises dsl_error "line N: message"
# ... a few seconds later
print(anim_1d.errors - before)                  # 0 when nothing failed
```

In the emulator repository, an effect is checked without a strip: `render.sh IN.anim OUT.png [leds] [seconds] [fps]` writes an image where each row is one frame (it fixes the random sequences, so two renders of a program are identical), and `run_tests.sh` transpiles and runs every example and checks that none allocates memory while it runs.

## 8. Coming from the first Animation DSL

Tasmota also has an earlier animation framework with its own DSL (`berry_animation`, modules `animation` and `animation_dsl`). Its programs do not run here, and none of its names exist here. The same ideas are written this way:

| First DSL | This DSL |
|---|---|
| `color c = 0xFF0000`, named colors, `transparent` | `let c = 0xFF0000`; no named colors; `0x00000000` |
| `set period = 2s` | `let period = 2s`, or a parameter |
| a number without unit taken as milliseconds or LEDs | an error: `2s`, `3px` |
| `palette p = [(0, red), (128, yellow)]` | `palette p = [0xFF0000 @ 0, 0xFFFF00 @ 128]` |
| `PALETTE_RAINBOW` and the other predefined palettes | `rainbow`; the others are written as `palette` statements |
| `strip_length()` | `len` |
| `animation a = solid(color = c)` | `anim a { draw c }` |
| `breathe(color, period)` | `draw c * sin(saw(period), lo, hi)` |
| `beacon(color, pos, beacon_size, slew_size)` | `draw c * bar(pos, pos + size, slew)`, or `blob(center, size, soft)` |
| `crenel(color, pulse_size, low_size)` | `draw c * (tile(pulse + low) < share)` |
| `palette_gradient(color_source, spatial_period, shift_period)` | `draw pal[x]`, `pal[tile(size)]`, `pal[x + saw(period)]` |
| `palette_meter(color_source, level)` | `draw pal[x] * bar(0, level)` |
| `rich_palette(colors, period)`, `rich_palette_color` | `draw pal[saw(period)]` |
| `color_cycle(colors, period)` | `pick(pal, t / step)` |
| `twinkle`, `comet`, fire | a `field` updated in `every`: `anim_examples/twinkle.anim`, `comet.anim`, `fire2012.anim` |
| `sawtooth`, `linear`, `ramp` `(min_value, max_value, duration)` | `saw(duration, lo, hi)` |
| `triangle`, `smooth`, `sine_osc`, `cosine_osc`, `square` | `tri(saw(d), lo, hi)`, `sin(saw(d), lo, hi)`, `sq(saw(d), lo, hi)` |
| `ease_in`, `ease_out`, `elastic`, `bounce` | `ease(saw(d), lo, hi)` (slow at both ends); a bounce is a `var` with a speed |
| `a.opacity = mask_animation` | the mask is a factor in the `draw` |
| `a.priority = n` | the order of `run` and `play` |
| `sequence s { }`, `sequence s repeat forever { }` | `seq s { }`, `seq s loop { }` |
| `play a for 3s` | `play a 3s` |
| `repeat 3 times { }`, `repeat forever { }` | `repeat 3 { }`, `repeat { }` |
| `a.param = value` in a sequence | `set a.param = value` |
| `restart a` | each `play` of a stopped animation starts it again |
| `template animation t { param p type color ... }` | `anim t(p = 0xFF0000) { ... }`, then `anim a = t(p = 0x00FF00)` |
| `import module`, registered user functions | a `berry """ ... """` block and `extern NAME` |
| arguments by name everywhere | by position for functions; by name only in `anim b = a(p = value)` |

## 9. What the language does not do

| Limit | What to do |
|---|---|
| a field holds one level per LED, not a color | index a palette with the field; for a color and a brightness per LED, two fields (program below) |
| the colors of a palette are literals | pass a palette as a parameter; mix two color parameters with `blend`, or `draw c1` then `draw c2 * mask` |
| an image (`palette[x]`, `color * mask`) cannot be named, added to another or stored | several `draw` statements |
| an animation cannot be the mask or the source of another one; it has no opacity of its own besides the fade of `play` and `stop` | masks in the same animation; a level parameter as a factor in each `draw` |
| no sequence inside an animation | stages computed from `t` |
| no function defined in the language | `let` names a value; a `berry` block and `extern` for a computation on numbers |
| integers only; fields cannot be divided | levels as factors: `field * 50%` |
| strips with one dimension only | |
| a program cannot include another file | everything in one program |

The reference lists the other open points in its Appendix B.

Two fields for a color and a brightness per LED:

```anim
anim confetti(density = 4%) {
  field hue, glow
  every 40ms {
    let fresh = spark(density)                          # the LEDs that light up at this step
    hue = hue * (100% - fresh) + randx(100%) * fresh    # they get a new random hue, the others keep theirs
    glow = max(glow * 92%, fresh)                       # they are at full brightness, the others fade
  }
  draw rainbow[hue] * glow
}

run confetti
```
