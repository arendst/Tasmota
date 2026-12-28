# Generated from chap_6_40_shutter_central_inoutin.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Shutter central inout and outin with rotating colors, using sequence
# 
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # `closing` is used as a flag: 0 opens from the center, 1 closes toward the center
# # @param period 300ms..5s
# anim shutter(period = 1.5s, step = 0, closing = 0) {
#   let size = saw(period, len)
#   if closing == 0 {
#     draw pick(rainbow_w, step)
#     draw pick(rainbow_w, step + 1) * blob(len / 2, size, 0)
#   } else {
#     draw pick(rainbow_w, step + 1)
#     draw pick(rainbow_w, step) * blob(len / 2, len - size, 0)
#   }
# }
# 
# # `repeat` runs a block several times, here once for each color of the palette
# seq shutter_seq loop {
#   set shutter.closing = 0
#   repeat rainbow_w.count {
#     play shutter shutter.period
#     set shutter.step += 1
#   }
#   set shutter.closing = 1
#   repeat rainbow_w.count {
#     play shutter shutter.period
#     set shutter.step += 1
#   }
# }
# 
# run shutter_seq
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class shutter_c : anim_1d.anim
  var period_,step_,closing_
  static var P = "period:t,step:n,closing:n"
  def init()
    self.period_ = 1500
    self.step_ = 0
    self.closing_ = 0
  end
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var size_ = anim_1d.saw(t,self.period_,(n << 8))
    if (self.closing_ == 0)
      anim_1d.paint(f,anim_1d.pick(rainbow_w_,self.step_))
      anim_1d.blob(s0,((n << 8) / 2),size_,0)
      anim_1d.paint(f,anim_1d.pick(rainbow_w_,(self.step_ + 1)),nil,s0)
    else
      anim_1d.paint(f,anim_1d.pick(rainbow_w_,(self.step_ + 1)))
      anim_1d.blob(s0,((n << 8) / 2),((n << 8) - size_),0)
      anim_1d.paint(f,anim_1d.pick(rainbow_w_,self.step_),nil,s0)
    end
  end
end
var shutter_ = shutter_c()

var shutter_seq_ = anim_1d.seq(def (s,pc)
  if pc == 0
    shutter_.closing_ = 0
    s.c0 = 0
    s.pc = 1 return 0
  elif pc == 1
    anim_1d.play(shutter_,0)
    s.pc = 2 return shutter_.period_
  elif pc == 2
    anim_1d.stop(shutter_,0)
    shutter_.step_ += 1
    s.c0 += 1
    if s.c0 < (size(rainbow_w_) / 4) s.pc = 1 return 0 end
    shutter_.closing_ = 1
    s.c0 = 0
    s.pc = 3 return 0
  elif pc == 3
    anim_1d.play(shutter_,0)
    s.pc = 4 return shutter_.period_
  elif pc == 4
    anim_1d.stop(shutter_,0)
    shutter_.step_ += 1
    s.c0 += 1
    if s.c0 < (size(rainbow_w_) / 4) s.pc = 3 return 0 end
    s.pc = 0 return 0
  end
end)
anim_1d.play(shutter_seq_,0)
