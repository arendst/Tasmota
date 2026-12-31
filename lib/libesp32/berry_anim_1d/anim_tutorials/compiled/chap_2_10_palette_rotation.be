# Generated from chap_2_10_palette_rotation.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Rainbow colors cycling through the entire strip over time
# 
# # 7 rainbow colors at roughly the same brightness, and white
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # `t` is the time since the animation started. `t / 625ms` counts how many times
# # 625 ms have passed: 0, 1, 2... `pick` takes the color with that number in the palette,
# # and starts again from the first color after the last one.
# anim back {
#   draw pick(rainbow_w, t / 625ms)     # 8 colors in 5 seconds
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class back_c : anim_1d.anim
  def render(f,t,n)
    anim_1d.paint(f,anim_1d.pick(rainbow_w_,(t / 625)))
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
