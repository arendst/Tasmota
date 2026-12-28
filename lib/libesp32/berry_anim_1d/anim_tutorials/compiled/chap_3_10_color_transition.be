# Generated from chap_3_10_color_transition.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Smooth cycling through rainbow colors
# 
# # `rainbow` is the built-in palette. A palette followed by a level in brackets gives the
# # color at that position in the palette, blended between its two nearest colors.
# # `saw(5s)` is a level that rises from 0% to 100% in 5 seconds, then starts again.
# anim back {
#   draw rainbow[saw(5s)]
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

class back_c : anim_1d.anim
  def render(f,t,n)
    anim_1d.paint(f,anim_1d.pal(anim_1d.rainbow,(anim_1d.saw(t,5000) >> 8)))
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
