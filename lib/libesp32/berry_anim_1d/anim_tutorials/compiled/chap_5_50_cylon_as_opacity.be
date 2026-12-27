# Generated from chap_5_50_cylon_as_opacity.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Moving beacon used as opacity filter on pattern
# 
# # A pattern that goes from red to blue to red across the strip
# palette red_blue_red = [0xFF0000, 0x3333FF, 0xFF0000]
# 
# # `palette[x]` gives a color for each LED, and `blob` gives an opacity for each LED:
# # the pattern is only visible through the moving eye.
# anim eye_pattern {
#   let pos = sin(saw(5s), 0.5px, len - 0.5px)
#   draw red_blue_red[x] * blob(pos, 3px, 2px)
# }
# 
# run eye_pattern
# 
import anim_1d
anim_1d.begin(0x0200)
var red_blue_red_ = bytes("00FF00007F3333FFFFFF0000")

class eye_pattern_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var pos_ = anim_1d.wav(1,anim_1d.saw(t,5000),128,((n << 8) - 128))
    anim_1d.blob(s0,pos_,768,512)
    anim_1d.paint(f,red_blue_red_,nil,s0,nil,256,0)
  end
end
var eye_pattern_ = eye_pattern_c()
anim_1d.play(eye_pattern_,0)
