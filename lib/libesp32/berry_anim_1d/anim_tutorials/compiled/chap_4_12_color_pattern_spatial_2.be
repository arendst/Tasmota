# Generated from chap_4_12_color_pattern_spatial_2.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Rainbow gradient with 2 repetitions across the strip
# 
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # `x * 2` goes twice from 0% to 100% along the strip, so the palette is shown twice
# anim back_pattern {
#   draw rainbow_w[x * 2]
# }
# 
# run back_pattern
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class back_pattern_c : anim_1d.anim
  def render(f,t,n)
    anim_1d.paint(f,rainbow_w_,nil,nil,nil,(256 * 2),0)
  end
end
var back_pattern_ = back_pattern_c()
anim_1d.play(back_pattern_,0)
