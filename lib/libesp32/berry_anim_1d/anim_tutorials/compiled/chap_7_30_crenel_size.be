# Generated from chap_7_30_crenel_size.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Crenel static with variable size
# 
# anim back {
#   # size of the red part: from 0 to 4 LEDs and back in 2 seconds.
#   # Dividing a length by 1px gives a plain number of LEDs: this rounds the size to whole LEDs.
#   let pulse = (tri(saw(2s), 4px) + 0.5px) / 1px * 1px
#   # the blue part stays 2 LEDs, so the pattern repeats every `pulse + 2px`
#   # and the red part is the share `pulse / (pulse + 2px)` of it, which `scale` computes as a level
#   let share = scale(pulse, 0, pulse + 2px, 0%, 100%)
#   draw 0x0000FF
#   draw 0xFF0000 * (tile(pulse + 2px) < share)
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

class back_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var pulse_ = (((anim_1d.wav(2,anim_1d.saw(t,2000),1024) + 128) / 256) * 256)
    var share_ = anim_1d.scale(pulse_,0,(pulse_ + 512),0,255)
    anim_1d.paint(f,0xFF0000FF)
    anim_1d.wave(s0,0,anim_1d.tile(n,(pulse_ + 512)),0)
    anim_1d.op(s0,s0,share_,5)
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
