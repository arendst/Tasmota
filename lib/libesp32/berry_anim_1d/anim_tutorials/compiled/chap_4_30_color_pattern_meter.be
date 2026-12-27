# Generated from chap_4_30_color_pattern_meter.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc VU-meter style animation with green-yellow-red gradient with sawtooth level
# 
# # A palette can give a position to each color, as a level: 0 to 255, or 0% to 100%.
# # Two colors at different positions make a flat zone when they are the same color.
# palette vue_meter_palette = [
#   0x00FF00 @ 0        # Green
#   0x00FF00 @ 143
#   0xFFFF00 @ 164      # Yellow
#   0xFFFF00 @ 207
#   0xFF0000 @ 228      # Red
#   0xFF0000 @ 255
# ]
# 
# anim back {
#   # `saw(2s, len)` rises from 0 to `len`, the length of the strip, every 2 seconds
#   let level = saw(2s, len)
#   # `bar(from, to)` is 100% between two positions and 0% elsewhere.
#   # Multiplying by it shows the palette only from the start of the strip up to `level`.
#   draw vue_meter_palette[x] * bar(0, level)
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)
var vue_meter_palette_ = bytes("0000FF008F00FF00A4FFFF00CFFFFF00E4FF0000FFFF0000")

class back_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var level_ = anim_1d.saw(t,2000,(n << 8))
    anim_1d.bar(s0,0,level_)
    anim_1d.paint(f,vue_meter_palette_,nil,s0,nil,256,0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
