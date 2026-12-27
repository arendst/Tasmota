# Generated from chap_4_15_color_pattern_spatial_osc.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Rainbow gradient with oscillating spatial period between 50% and 150%
# 
# palette rainbow_w = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC]
# 
# # `sin(phase, lo, hi)` moves smoothly from `lo` to `hi` and back while the phase goes
# # from 0% to 100%. With `saw(5s)` as phase, that is an oscillation of 5 seconds.
# # `tile(size)` is like `x`, but it goes from 0% to 100% every `size` instead of once
# # over the strip: here the palette is repeated every `period`.
# anim back {
#   let period = sin(saw(5s), len / 2, len * 3 / 2)    # between half the strip and 1.5 times the strip
#   draw rainbow_w[tile(period)]
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class back_c : anim_1d.anim
  def render(f,t,n)
    var period_ = anim_1d.wav(1,anim_1d.saw(t,5000),((n << 8) / 2),(((n << 8) * 3) / 2))
    anim_1d.paint(f,rainbow_w_,nil,nil,nil,anim_1d.tile(n,period_),0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
