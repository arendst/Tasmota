# Generated from chap_4_10_color_pattern.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Rainbow pattern
# 
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # `x` is the position along the strip: 0% at the first LED, 100% at the end.
# # A palette indexed by `x` is spread over the whole strip.
# anim back_pattern {
#   draw rainbow_w[x]
# }
# 
# run back_pattern
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class back_pattern_c : anim_1d.anim
  def render(f,t,n)
    anim_1d.paint(f,rainbow_w_,nil,nil,nil,256,0)
  end
end
var back_pattern_ = back_pattern_c()
anim_1d.play(back_pattern_,0)
