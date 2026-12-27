# Generated from chap_5_10_beacon.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Static beacon
# 
# # A beacon is a `bar` of color over a background.
# # Positions are written in LEDs with the unit `px`. LED 0 goes from position 0 to 1px.
# anim back {
#   draw 0x0000FF                        # blue background
#   draw 0xFF0000 * bar(5px, 12px)       # red from position 5 to 12: the 7 LEDs number 5 to 11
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
    anim_1d.bar(s0,1280,3072)
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
