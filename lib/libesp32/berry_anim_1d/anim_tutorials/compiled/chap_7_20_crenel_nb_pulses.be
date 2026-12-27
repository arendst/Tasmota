# Generated from chap_7_20_crenel_nb_pulses.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Crenel with variable number of pulses
# 
# anim back {
#   # `len / 4px` is how many times 4 LEDs fit in the strip: a plain number.
#   # `tri(saw(2s), n)` goes from 0 to n and back in 2 seconds, in whole numbers here.
#   let pulses = tri(saw(2s), len / 4px + 2)
#   draw 0x0000FF
#   # two masks multiplied: the crenel, and the part of the strip that holds `pulses` periods
#   draw 0xFF0000 * (tile(4px) < 50%) * bar(0, pulses * 4px)
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

class back_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var s1 = anim_1d.tmp(1)
    var pulses_ = anim_1d.wav(2,anim_1d.saw(t,2000),(((n << 8) / 1024) + 2))
    anim_1d.paint(f,0xFF0000FF)
    anim_1d.wave(s0,0,anim_1d.tile(n,1024),0)
    anim_1d.op(s0,s0,128,5)
    anim_1d.bar(s1,0,(pulses_ * 1024))
    anim_1d.op(s0,s0,s1,2)
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
