# Generated from chap_1_10_plain.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Solid red background - the simplest animation
# 
# # An animation is a block of statements that runs for every frame.
# # `draw` followed by a color paints the whole strip.
# anim back {
#   draw 0xFF0000
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

class back_c : anim_1d.anim
  def render(f,t,n)
    anim_1d.paint(f,0xFFFF0000)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
