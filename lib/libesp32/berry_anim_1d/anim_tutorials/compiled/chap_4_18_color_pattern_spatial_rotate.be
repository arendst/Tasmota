# Generated from chap_4_18_color_pattern_spatial_rotate.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Rainbow gradient rotating along the strip over 5 seconds
# 
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # Adding a level that grows with time moves the pattern toward the start of the strip
# # (subtracting it would move the pattern toward the end). The position wraps around.
# anim back {
#   draw rainbow_w[x + saw(5s)]
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class back_c : anim_1d.anim
  def render(f,t,n)
    anim_1d.paint(f,rainbow_w_,nil,nil,nil,256,anim_1d.saw(t,5000))
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
