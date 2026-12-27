# Generated from chap_8_10_cylon_simple.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Two Cylon eyes from one reusable animation
# 
# # An animation with parameters is reusable: each copy of it gets its own values.
# # 0x00000000 is a transparent color (the first two digits are the opacity): it paints nothing.
# # @param period 500ms..10s
# anim cylon_eye(eye_color = 0xFF0000, back_color = 0x00000000, period = 5s) {
#   draw back_color
#   let pos = sin(saw(period), 0.5px, len - 0.5px)
#   draw eye_color * blob(pos, 3px, 2px)
# }
# 
# # `anim NAME = OTHER(...)` makes a copy with its own parameters.
# # Parameters that are not given keep their default: the first eye is red and takes 5 seconds.
# anim red_eye = cylon_eye()
# anim green_eye = cylon_eye(eye_color = 0x00FF00, period = 3s)
# # The background is transparent, so both eyes show. The last one is painted on top.
# run red_eye, green_eye
# 
import anim_1d
anim_1d.begin(0x0200)

class cylon_eye_c : anim_1d.anim
  var eye_color_,back_color_,period_
  static var P = "eye_color:C,back_color:C,period:t"
  def init()
    self.eye_color_ = 0xFFFF0000
    self.back_color_ = 0x00000000
    self.period_ = 5000
  end
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    anim_1d.paint(f,self.back_color_)
    var pos_ = anim_1d.wav(1,anim_1d.saw(t,self.period_),128,((n << 8) - 128))
    anim_1d.blob(s0,pos_,768,512)
    anim_1d.paint(f,self.eye_color_,nil,s0)
  end
end
var cylon_eye_ = cylon_eye_c()
var red_eye_ = cylon_eye_c()
var green_eye_ = cylon_eye_c()
green_eye_.eye_color_ = 0xFF00FF00
green_eye_.period_ = 3000
anim_1d.play(red_eye_,0)
anim_1d.play(green_eye_,0)
