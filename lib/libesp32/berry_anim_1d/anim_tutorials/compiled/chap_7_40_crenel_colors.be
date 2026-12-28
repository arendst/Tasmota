# Generated from chap_7_40_crenel_colors.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Crenel static with variable color
# 
# palette rainbow_w2 = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC, 0xFC0000]
# 
# # The color of the crenel follows the palette in 5 seconds
# anim back {
#   draw 0x0000FF
#   draw rainbow_w2[saw(5s)] * (tile(4px) < 50%)
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w2_ = bytes("00FC00001FFF80003FFFFF005F00FF007F00FFFF9F0080FFBF8000FFDFCCCCCCFFFC0000")

class back_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    anim_1d.paint(f,0xFF0000FF)
    anim_1d.wave(s0,0,anim_1d.tile(n,1024),0)
    anim_1d.op(s0,s0,128,5)
    anim_1d.paint(f,anim_1d.pal(rainbow_w2_,(anim_1d.saw(t,5000) >> 8)),nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
