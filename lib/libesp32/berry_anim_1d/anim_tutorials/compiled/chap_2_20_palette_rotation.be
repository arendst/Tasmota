# Generated from chap_2_20_palette_rotation.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Rainbow colors cycling with custom palette
# 
# # Define a palette of rainbow colors including white with constant brightness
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
# # A parameter can be a palette. `colors.count` is the number of colors of the palette,
# # so `period / colors.count` is the time given to each color.
# # @param period 1s..30s
# anim back(colors = rainbow_with_white, period = 5s) {
#   draw pick(colors, t / (period / colors.count))
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_with_white_ = bytes("00FC000024FF800048FFFF006D00FF009100FFFFB60080FFDA8000FFFFCCCCCC")

class back_c : anim_1d.anim
  var colors_,period_
  static var P = "colors:P,period:t"
  def init()
    self.colors_ = rainbow_with_white_
    self.period_ = 5000
  end
  def render(f,t,n)
    anim_1d.paint(f,anim_1d.pick(self.colors_,(t / (self.period_ / (size(self.colors_) / 4)))))
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
