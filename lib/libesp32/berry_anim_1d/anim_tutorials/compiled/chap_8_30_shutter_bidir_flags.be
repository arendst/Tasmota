# Generated from chap_8_30_shutter_bidir_flags.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Reusable shutter in-out-in, with parameters and flags
# 
# palette rainbow_with_white = [
#   0xFC0000        # Red
#   0xFF8000        # Orange
#   0xFFFF00        # Yellow
#   0x00FF00        # Green
#   0x00FFFF        # Cyan
#   0x0080FF        # Blue
#   0x8000FF        # Violet
#   0xCCCCCC        # White
# ]
# 
# # The same effect as chapter 6.40, without a sequence: the number of the shutter is
# # computed from the time, so the whole effect is one reusable animation.
# # `inout` and `outin` are flags: 1 enables that part, 0 disables it.
# # @param period 300ms..5s
# # @param inout 0..1
# # @param outin 0..1
# anim shutter_bidir(colors = rainbow_with_white, period = 2s, inout = 1, outin = 1) {
#   let n = t / period                    # number of the current shutter: 0, 1, 2...
#   let size = saw(period, len)           # its size grows from 0 to the strip length
#   # with both flags, the direction changes after each full round of the palette
#   let closing = outin && (!inout || n / colors.count % 2 == 1)
#   if closing {
#     draw pick(colors, n + 1)
#     draw pick(colors, n) * blob(len / 2, len - size, 0)
#   } else if inout {
#     draw pick(colors, n)
#     draw pick(colors, n + 1) * blob(len / 2, size, 0)
#   }
# }
# 
# anim main = shutter_bidir(period = 1.5s)
# 
# run main
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_with_white_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class shutter_bidir_c : anim_1d.anim
  var colors_,period_,inout_,outin_
  static var P = "colors:P,period:t,inout:n,outin:n"
  def init()
    self.colors_ = rainbow_with_white_
    self.period_ = 2000
    self.inout_ = 1
    self.outin_ = 1
  end
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var n_ = (t / self.period_)
    var size_ = anim_1d.saw(t,self.period_,(n << 8))
    var closing_ = (self.outin_ && ((!self.inout_) || (((n_ / (size(self.colors_) / 4)) % 2) == 1)))
    if closing_
      anim_1d.paint(f,anim_1d.pick(self.colors_,(n_ + 1)))
      anim_1d.blob(s0,((n << 8) / 2),((n << 8) - size_),0)
      anim_1d.paint(f,anim_1d.pick(self.colors_,n_),nil,s0)
    else
      if self.inout_
        anim_1d.paint(f,anim_1d.pick(self.colors_,n_))
        anim_1d.blob(s0,((n << 8) / 2),size_,0)
        anim_1d.paint(f,anim_1d.pick(self.colors_,(n_ + 1)),nil,s0)
      end
    end
  end
end
var shutter_bidir_ = shutter_bidir_c()
var main_ = shutter_bidir_c()
main_.period_ = 1500
anim_1d.play(main_,0)
