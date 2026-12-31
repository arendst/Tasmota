# Generated from chap_6_10_shutter.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Shutter left to right
# 
# # `saw(1.5s, len)` is a position that grows from 0 to the strip length in 1.5 seconds
# anim shutter_lr {
#   draw 0x0000FF
#   draw 0xFF0000 * bar(0, saw(1.5s, len))
# }
# 
# run shutter_lr
# 
import anim_1d
anim_1d.begin(0x0200)

class shutter_lr_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    anim_1d.paint(f,0xFF0000FF)
    anim_1d.bar(s0,0,anim_1d.saw(t,1500,(n << 8)))
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var shutter_lr_ = shutter_lr_c()
anim_1d.play(shutter_lr_,0)
