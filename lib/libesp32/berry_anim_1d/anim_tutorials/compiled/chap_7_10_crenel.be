# Generated from chap_7_10_crenel.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Crenel static
# 
# # `tile(4px)` is like `x`, but it goes from 0% to 100% every 4 LEDs, again and again.
# # Comparing it with a level gives a mask: 100% where the comparison is true, 0% elsewhere.
# # Here the mask is on for the first half of every 4 LEDs: 2 LEDs red, 2 LEDs blue.
# anim back {
#   draw 0x0000FF
#   draw 0xFF0000 * (tile(4px) < 50%)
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
    anim_1d.wave(s0,0,anim_1d.tile(n,1024),0)
    anim_1d.op(s0,s0,128,5)
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
