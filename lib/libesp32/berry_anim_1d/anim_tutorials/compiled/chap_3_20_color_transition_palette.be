# Generated from chap_3_20_color_transition_palette.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Smooth cycling through rainbow colors with custom palette
# 
# # Define a palette of rainbow colors including white with constant brightness
# #
# # A comment `# @palette LABEL = [colors]` above a palette is a hint for the simulator: another
# # choice of colors, which it offers in a list. It writes the chosen colors into the palette
# # statement. The first hint repeats the colors of the statement, to come back to them.
# # @palette Rainbow and white = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC, 0xFC0000]
# # @palette Sunset = [0x191970, 0x800080, 0xFF69B4, 0xFF8000, 0xFFFF00, 0x191970]
# # @palette Ocean = [0x000820, 0x003060, 0x0080A0, 0x40C0C0, 0x003060, 0x000820]
# palette rainbow_with_white = [
#   0xFC0000        # Red
#   0xFF8000        # Orange
#   0xFFFF00        # Yellow
#   0x00FF00        # Green
#   0x00FFFF        # Cyan
#   0x0080FF        # Blue
#   0x8000FF        # Violet
#   0xCCCCCC        # White
#   0xFC0000        # Red - the first color again, so there is no jump when `saw` starts again
# ]
# 
# # The cycle is 10 seconds
# # @param period 1s..30s
# anim back(period = 10s) {
#   draw rainbow_with_white[saw(period)]
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_with_white_ = bytes("00FC00001FFF80003FFFFF005F00FF007F00FFFF9F0080FFBF8000FFDFCCCCCCFFFC0000")

class back_c : anim_1d.anim
  var period_
  static var P = "period:t"
  def init()
    self.period_ = 10000
  end
  def render(f,t,n)
    anim_1d.paint(f,anim_1d.pal(rainbow_with_white_,(anim_1d.saw(t,self.period_) >> 8)))
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
