# Generated from chap_7_50_crenel_opacity.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Crenel used as opacity mask
# 
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # A rainbow that moves along the strip in 2 seconds, seen through the crenel mask.
# # The blue background shows where the mask is 0%.
# anim pattern {
#   draw 0x0000FF
#   draw rainbow_w[x + saw(2s)] * (tile(4px) < 50%)
# }
# 
# run pattern
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class pattern_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    anim_1d.paint(f,0xFF0000FF)
    anim_1d.wave(s0,0,anim_1d.tile(n,1024),0)
    anim_1d.op(s0,s0,128,5)
    anim_1d.paint(f,rainbow_w_,nil,s0,nil,256,anim_1d.saw(t,2000))
  end
end
var pattern_ = pattern_c()
anim_1d.play(pattern_,0)
