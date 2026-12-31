# Generated from chap_1_20_plain_custom_color.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Solid dark blue - using a custom color
# 
# # `let` gives a name to a value. A color is written 0xRRGGBB and is opaque.
# let space_blue = 0x000066
# 
# anim back {
#   draw space_blue
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

class back_c : anim_1d.anim
  def render(f,t,n)
    anim_1d.paint(f,0xFF000066)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
