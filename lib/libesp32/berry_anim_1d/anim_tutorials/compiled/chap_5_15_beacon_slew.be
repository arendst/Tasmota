# Generated from chap_5_15_beacon_slew.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Static beacon with slew
# 
# # The third argument of `bar` fades the color over that length on each side
# anim back {
#   draw 0x0000FF
#   draw 0xFF0000 * bar(5px, 12px, 3px)
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

class back_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    anim_1d.paint(f,0xFF0000FF)
    anim_1d.bar(s0,1280,3072,768)
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
