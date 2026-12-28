# Generated from chap_6_30_shutter_central_rotating_colors.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Shutter central inout with rotating colors, using sequence
# 
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # `blob` is centered: with the middle of the strip as center, the shutter opens to both sides
# # @param period 300ms..5s
# anim shutter(period = 1.5s, step = 0) {
#   draw pick(rainbow_w, step)
#   draw pick(rainbow_w, step + 1) * blob(len / 2, saw(period, len), 0)
# }
# 
# seq shutter_seq loop {
#   play shutter shutter.period
#   set shutter.step += 1
# }
# 
# run shutter_seq
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class shutter_c : anim_1d.anim
  var period_,step_
  static var P = "period:t,step:n"
  def init()
    self.period_ = 1500
    self.step_ = 0
  end
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    anim_1d.paint(f,anim_1d.pick(rainbow_w_,self.step_))
    anim_1d.blob(s0,((n << 8) / 2),anim_1d.saw(t,self.period_,(n << 8)),0)
    anim_1d.paint(f,anim_1d.pick(rainbow_w_,(self.step_ + 1)),nil,s0)
  end
end
var shutter_ = shutter_c()

var shutter_seq_ = anim_1d.seq(def (s,pc)
  if pc == 0
    anim_1d.play(shutter_,0)
    s.pc = 1 return shutter_.period_
  elif pc == 1
    anim_1d.stop(shutter_,0)
    shutter_.step_ += 1
    s.pc = 0 return 0
  end
end)
anim_1d.play(shutter_seq_,0)
