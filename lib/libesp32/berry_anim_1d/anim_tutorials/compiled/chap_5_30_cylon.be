# Generated from chap_5_30_cylon.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Moving red beacon - Cylon style
# 
# # `len` is the length of the strip.
# # `blob(center, size, soft)` is 100% on `size` around `center`, fading over `soft` on each side.
# # Positions have a finer step than one LED, so slow moves are smooth.
# anim back {
#   let pos = sin(saw(5s), 0.5px, len - 0.5px)    # from one end to the other and back in 5 seconds
#   draw 0xFF0000 * blob(pos, 3px, 2px)           # small 3 LEDs eye, with 2 LEDs of shading around
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

class back_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var pos_ = anim_1d.wav(1,anim_1d.saw(t,5000),128,((n << 8) - 128))
    anim_1d.blob(s0,pos_,768,512)
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
