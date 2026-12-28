# Generated from chap_8_20_color_cycle.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Rainbow colors cycling with custom palette
# 
# palette rgb = [
#   0xFC0000        # Red
#   0x00FF00        # Green
#   0x0080FF        # Blue
# ]
# 
# # The palette is a parameter. Its default is a palette defined before.
# # @param period 500ms..20s
# anim color_cycle2(colors = rgb, period = 5s) {
#   draw pick(colors, t / (period / colors.count))
# }
# 
# # A copy with another period
# anim main = color_cycle2(colors = rgb, period = 2s)
# 
# run main
# 
import anim_1d
anim_1d.begin(0x0200)
var rgb_ = bytes("00FC00007F00FF00FF0080FF")

class color_cycle2_c : anim_1d.anim
  var colors_,period_
  static var P = "colors:P,period:t"
  def init()
    self.colors_ = rgb_
    self.period_ = 5000
  end
  def render(f,t,n)
    anim_1d.paint(f,anim_1d.pick(self.colors_,(t / (self.period_ / (size(self.colors_) / 4)))))
  end
end
var color_cycle2_ = color_cycle2_c()
var main_ = color_cycle2_c()
main_.colors_ = rgb_
main_.period_ = 2000
anim_1d.play(main_,0)
